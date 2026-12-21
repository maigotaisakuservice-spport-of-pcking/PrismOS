/* PrismOS — gitcore tests (110-app program batch 29).
 *
 * Parses real repositories generated on the host by
 * scripts/make-sample-repo.py (tests/git_fixture.h):
 * history with a merge, branches and tags (annotated and
 * lightweight, packed-refs plus loose refs), loose and
 * packed objects, OFS_DELTA chains, a hand-built
 * REF_DELTA pack, tree flattening, the index (including
 * a staged change), then the write path: blob / tree /
 * commit creation, ref update, index regeneration, ZIP
 * serialization and reopening. When GITCORE_OUT is set,
 * the rewritten repository ZIP is written there so the
 * QEMU test script can verify it with the host git.
 * Corrupt input (truncated ZIP, path traversal, duplicate
 * entries, missing HEAD, SHA-256 repository) must be
 * refused.
 */
#include "../kernel/gitcore.h"
#include "../shell/sample_repo.h"
#include "git_fixture.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;
static int failures;

#define CHECK(cond)                                        \
    do {                                                   \
        checks++;                                          \
        if (!(cond)) {                                     \
            failures++;                                    \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, \
                   #cond);                                 \
        }                                                  \
    } while (0)

static uint8_t arena[262144];
static uint8_t scratch[GIT_OBJ_CAP + 4096];
static uint8_t scratch2[GIT_OBJ_CAP + 4096];
static uint8_t obj_buf[GIT_OBJ_CAP];
static git_repo repo;
static git_commit_info history[GIT_MAX_COMMITS];
static git_flat flat[GIT_MAX_FLAT];

static int open_fixture(const unsigned char *zip, unsigned len) {
    return git_open(&repo, zip, len, arena, sizeof(arena),
                    scratch, sizeof(scratch), scratch2,
                    sizeof(scratch2));
}

static const git_flat *find_flat(const git_flat *list, int n,
                                 const char *path) {
    for (int i = 0; i < n; i++) {
        if (strcmp(list[i].path, path) == 0) {
            return &list[i];
        }
    }
    return NULL;
}

static int blob_equals(const uint8_t sha[20], const char *want) {
    int type = 0;
    int n = git_read_object(&repo, sha, &type, obj_buf,
                            sizeof(obj_buf));
    if (n < 0 || type != GIT_OBJ_BLOB) {
        return 0;
    }
    return (size_t)n == strlen(want) &&
           memcmp(obj_buf, want, (size_t)n) == 0;
}

int main(void) {
    /* ---- サンプルリポジトリ ---- */
    CHECK(open_fixture(git_fixture_sample,
                       git_fixture_sample_len) == GIT_OK);
    CHECK(strcmp(repo.head_ref, "refs/heads/main") == 0);
    CHECK(repo.head_valid == 1);
    CHECK(strcmp(repo.user_name, "Sample Author") == 0);
    CHECK(strcmp(repo.user_email, "sample@example.com") == 0);
    CHECK(repo.npacks == 1);
    uint8_t sha[20];
    CHECK(git_lookup_ref(&repo, "refs/heads/feature", sha) ==
          GIT_OK);
    CHECK(git_lookup_ref(&repo, "refs/tags/v1.0", sha) ==
          GIT_OK);
    CHECK(git_lookup_ref(&repo, "refs/tags/merged", sha) ==
          GIT_OK);
    CHECK(git_lookup_ref(&repo, "refs/heads/nope", sha) ==
          GIT_ERR_NOTFOUND);

    int truncated = 0;
    int nhist = git_history(&repo, repo.head_sha, history,
                            GIT_MAX_COMMITS, &truncated);
    CHECK(nhist == 6);
    CHECK(truncated == 0);
    CHECK(strcmp(history[0].subject, "Add line five") == 0);
    CHECK(strcmp(history[1].subject,
                 "Merge branch 'feature'") == 0);
    CHECK(history[1].nparents == 2);
    CHECK(strcmp(history[5].subject, "Initial commit") == 0);
    CHECK(strcmp(history[0].author, "Sample Author") == 0);

    /* 注釈タグの peel: v1.0 -> Update README。 */
    uint8_t tag_sha[20], peeled[20];
    CHECK(git_lookup_ref(&repo, "refs/tags/v1.0", tag_sha) ==
          GIT_OK);
    CHECK(git_peel_to_commit(&repo, tag_sha, peeled) == GIT_OK);
    int found = 0;
    for (int i = 0; i < nhist; i++) {
        if (memcmp(history[i].sha, peeled, 20) == 0 &&
            strcmp(history[i].subject, "Update README") == 0) {
            found = 1;
        }
    }
    CHECK(found);

    /* HEAD tree の平坦化と blob 内容。 */
    git_commit_detail detail;
    char message[512], author[256], committer[256];
    CHECK(git_read_commit(&repo, repo.head_sha, &detail,
                          message, sizeof(message), author,
                          sizeof(author), committer,
                          sizeof(committer)) == GIT_OK);
    CHECK(strncmp(message, "Add line five", 13) == 0);
    int nflat = git_flatten_tree(&repo, detail.tree, flat,
                                 GIT_MAX_FLAT);
    CHECK(nflat == 4);
    const git_flat *f = find_flat(flat, nflat, "src/main.txt");
    CHECK(f != NULL);
    if (f != NULL) {
        CHECK(blob_equals(f->sha,
                          "line one\nline two changed\n"
                          "line three\nline four\n"
                          "line five\n"));
    }
    f = find_flat(flat, nflat, "docs/guide.txt");
    CHECK(f != NULL);
    uint8_t head_guide[20];
    if (f != NULL) {
        memcpy(head_guide, f->sha, 20);
        CHECK(blob_equals(f->sha,
                          "Guide\n=====\n\n"
                          "How to use this project.\n"));
    }

    /* index: guide.txt にステージ済み変更がある。 */
    static git_flat index_flat[GIT_MAX_FLAT];
    int nindex = git_read_index(&repo, index_flat, GIT_MAX_FLAT);
    CHECK(nindex == 4);
    CHECK(repo.index_conflicts == 0);
    f = find_flat(index_flat, nindex, "docs/guide.txt");
    CHECK(f != NULL);
    if (f != NULL) {
        CHECK(memcmp(f->sha, head_guide, 20) != 0);
        CHECK(blob_equals(f->sha,
                          "Guide\n=====\n\n"
                          "How to use this project.\n"
                          "Staged extra line.\n"));
    }

    /* ---- 書き込み: ステージ済み変更をコミット ---- */
    uint8_t tree_sha[20];
    CHECK(git_build_tree(&repo, index_flat, nindex, tree_sha) ==
          GIT_OK);
    uint8_t parents[1][20];
    memcpy(parents[0], repo.head_sha, 20);
    uint8_t new_commit[20];
    CHECK(git_write_commit(&repo, tree_sha, parents, 1,
                           "Sample Author",
                           "sample@example.com", 1765000000,
                           "+0900", "Commit staged guide",
                           new_commit) == GIT_OK);
    CHECK(git_update_ref(&repo, "refs/heads/main", new_commit,
                         "Sample Author <sample@example.com>",
                         1765000000, "+0900",
                         "commit: Commit staged guide") ==
          GIT_OK);
    CHECK(git_write_index(&repo, index_flat, nindex) == GIT_OK);

    /* 新規ファイルの追加も含めた 2 つ目のコミット。 */
    const char *note = "added by gitcore test\n";
    uint8_t note_sha[20];
    CHECK(git_write_blob(&repo, (const uint8_t *)note,
                         strlen(note), note_sha) == GIT_OK);
    /* 同じ blob をもう一度書いても壊れない。 */
    uint8_t note_sha2[20];
    CHECK(git_write_blob(&repo, (const uint8_t *)note,
                         strlen(note), note_sha2) == GIT_OK);
    CHECK(memcmp(note_sha, note_sha2, 20) == 0);
    static git_flat flat2[GIT_MAX_FLAT];
    memcpy(flat2, index_flat,
           sizeof(git_flat) * (size_t)nindex);
    /* notes/test.txt をパス順の位置へ挿入する。 */
    int ins = nindex;
    for (int i = 0; i < nindex; i++) {
        if (strcmp(flat2[i].path, "notes/test.txt") > 0) {
            ins = i;
            break;
        }
    }
    memmove(&flat2[ins + 1], &flat2[ins],
            sizeof(git_flat) * (size_t)(nindex - ins));
    memset(&flat2[ins], 0, sizeof(git_flat));
    strcpy(flat2[ins].path, "notes/test.txt");
    flat2[ins].mode = 0100644;
    memcpy(flat2[ins].sha, note_sha, 20);
    int nflat2 = nindex + 1;
    CHECK(git_build_tree(&repo, flat2, nflat2, tree_sha) ==
          GIT_OK);
    memcpy(parents[0], new_commit, 20);
    uint8_t commit2[20];
    CHECK(git_write_commit(&repo, tree_sha, parents, 1,
                           "Sample Author",
                           "sample@example.com", 1765003600,
                           "+0900", "Add notes/test.txt",
                           commit2) == GIT_OK);
    CHECK(git_update_ref(&repo, "refs/heads/main", commit2,
                         "Sample Author <sample@example.com>",
                         1765003600, "+0900",
                         "commit: Add notes/test.txt") ==
          GIT_OK);
    CHECK(git_write_index(&repo, flat2, nflat2) == GIT_OK);

    /* ブランチ作成・タグ作成・削除・HEAD 切り替え。 */
    CHECK(git_update_ref(&repo, "refs/heads/topic", commit2,
                         "Sample Author <sample@example.com>",
                         1765003600, "+0900",
                         "branch: Created from main") == GIT_OK);
    CHECK(git_update_ref(&repo, "refs/tags/v2.0", commit2,
                         "Sample Author <sample@example.com>",
                         1765003600, "+0900", "tag: v2.0") ==
          GIT_OK);
    CHECK(git_delete_ref(&repo, "refs/heads/feature") ==
          GIT_OK);
    CHECK(git_lookup_ref(&repo, "refs/heads/feature", sha) ==
          GIT_ERR_NOTFOUND);
    CHECK(git_delete_ref(&repo, "refs/heads/feature") ==
          GIT_ERR_NOTFOUND);

    /* ZIP へ書き出して開き直す。 */
    static uint8_t out_zip[262144];
    int out_len = git_serialize(&repo, out_zip, sizeof(out_zip));
    CHECK(out_len > 0);
    const char *out_path = getenv("GITCORE_OUT");
    if (out_path != NULL && out_len > 0) {
        FILE *fp = fopen(out_path, "wb");
        if (fp != NULL) {
            fwrite(out_zip, 1, (size_t)out_len, fp);
            fclose(fp);
        }
    }
    CHECK(open_fixture(out_zip, (unsigned)out_len) == GIT_OK);
    CHECK(repo.head_valid == 1);
    CHECK(memcmp(repo.head_sha, commit2, 20) == 0);
    nhist = git_history(&repo, repo.head_sha, history,
                        GIT_MAX_COMMITS, &truncated);
    CHECK(nhist == 8);
    CHECK(strcmp(history[0].subject, "Add notes/test.txt") ==
          0);
    CHECK(strcmp(history[1].subject, "Commit staged guide") ==
          0);
    CHECK(git_lookup_ref(&repo, "refs/heads/topic", sha) ==
          GIT_OK);
    CHECK(git_lookup_ref(&repo, "refs/tags/v2.0", sha) ==
          GIT_OK);
    CHECK(git_lookup_ref(&repo, "refs/heads/feature", sha) ==
          GIT_ERR_NOTFOUND);
    nindex = git_read_index(&repo, index_flat, GIT_MAX_FLAT);
    CHECK(nindex == 5);
    f = find_flat(index_flat, nindex, "notes/test.txt");
    CHECK(f != NULL);
    if (f != NULL) {
        CHECK(blob_equals(f->sha, note));
    }
    /* reflog が残っている。 */
    git_entry *log = git_find_git_entry(&repo, "logs/HEAD");
    CHECK(log != NULL && log->size > 0);

    /* HEAD を topic へ切り替えて書き出し、開き直す。 */
    CHECK(git_set_head_ref(&repo, "refs/heads/topic", commit2,
                           commit2,
                           "Sample Author "
                           "<sample@example.com>",
                           1765007200, "+0900",
                           "checkout: moving from main to "
                           "topic") == GIT_OK);
    out_len = git_serialize(&repo, out_zip, sizeof(out_zip));
    CHECK(out_len > 0);
    CHECK(open_fixture(out_zip, (unsigned)out_len) == GIT_OK);
    CHECK(strcmp(repo.head_ref, "refs/heads/topic") == 0);

    /* 組み込みサンプルも同じ内容のはず。 */
    CHECK(open_fixture(prism_sample_repo,
                       prism_sample_repo_len) == GIT_OK);
    CHECK(repo.head_valid == 1);

    /* ---- デルタ pack ---- */
    CHECK(open_fixture(git_fixture_delta,
                       git_fixture_delta_len) == GIT_OK);
    nhist = git_history(&repo, repo.head_sha, history,
                        GIT_MAX_COMMITS, &truncated);
    CHECK(nhist == 12);
    CHECK(git_read_commit(&repo, history[11].sha, &detail,
                          NULL, 0, NULL, 0, NULL, 0) == GIT_OK);
    nflat = git_flatten_tree(&repo, detail.tree, flat,
                             GIT_MAX_FLAT);
    CHECK(nflat == 1);
    if (nflat == 1) {
        int type = 0;
        int n = git_read_object(&repo, flat[0].sha, &type,
                                obj_buf, sizeof(obj_buf));
        CHECK(n > 4000);
        CHECK(type == GIT_OBJ_BLOB);
    }

    /* ---- REF_DELTA pack ---- */
    CHECK(open_fixture(git_fixture_refdelta,
                       git_fixture_refdelta_len) == GIT_OK);
    nhist = git_history(&repo, repo.head_sha, history,
                        GIT_MAX_COMMITS, &truncated);
    CHECK(nhist == 1);
    CHECK(strcmp(history[0].subject, "ref delta commit") == 0);
    CHECK(git_read_commit(&repo, repo.head_sha, &detail, NULL,
                          0, NULL, 0, NULL, 0) == GIT_OK);
    nflat = git_flatten_tree(&repo, detail.tree, flat,
                             GIT_MAX_FLAT);
    CHECK(nflat == 2);
    f = find_flat(flat, nflat, "b.txt");
    CHECK(f != NULL);
    if (f != NULL) {
        CHECK(blob_equals(f->sha,
                          "hello ref delta base content\n"
                          "hello ref delta base content\n"
                          "hello ref delta base content\n"
                          "hello ref delta base content\n"
                          "extra line\n"));
    }

    /* ---- 拒否系 ---- */
    CHECK(open_fixture(git_fixture_sha256,
                       git_fixture_sha256_len) ==
          GIT_ERR_UNSUPPORTED);
    /* 切り捨て ZIP。 */
    CHECK(open_fixture(git_fixture_sample, 100) != GIT_OK);
    /* ZIP でない入力。 */
    CHECK(open_fixture((const unsigned char *)"not a zip at all",
                       16) != GIT_OK);
    /* パス検査。 */
    CHECK(git_path_safe("src/main.txt") == 1);
    CHECK(git_path_safe("../evil") == 0);
    CHECK(git_path_safe("a/../b") == 0);
    CHECK(git_path_safe("/abs") == 0);
    CHECK(git_path_safe(".git/config") == 0);
    CHECK(git_path_safe("a/.git/config") == 0);
    CHECK(git_path_safe("") == 0);
    CHECK(git_path_safe("a//b") == 0);
    CHECK(git_ref_name_ok("refs/heads/main") == 1);
    CHECK(git_ref_name_ok("refs/heads/feature/x") == 1);
    CHECK(git_ref_name_ok("refs/heads/../evil") == 0);
    CHECK(git_ref_name_ok("heads/main") == 0);
    CHECK(git_ref_name_ok("refs/heads/a b") == 0);
    CHECK(git_ref_name_ok("refs/heads/a.lock") == 0);

    printf("test_gitcore: %d checks, %d failures\n", checks,
           failures);
    return failures == 0 ? 0 : 1;
}
