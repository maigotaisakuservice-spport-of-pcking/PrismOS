/* PrismOS — Git リポジトリ解析・作成の純粋ロジック
 * (110 本プログラム第 29 弾)
 *
 * Git のオブジェクトモデル (blob / tree / commit /
 * tag)、loose オブジェクト、packfile + idx (OFS/REF
 * デルタ含む)、参照 (HEAD・loose 参照・packed-refs)、
 * index v2 を自前で読み、blob / tree / commit の作成と
 * 参照・index の更新まで行う。ハードウェアに触らない
 * ので、ホスト単体テスト (tests/test_gitcore.c) と
 * 分離ゲスト (apps/app-gitclient.c) で同じソースを
 * 使う。浮動小数点は使わない。圧縮は既存の inflate /
 * deflate、SHA-1 は kernel/totp.c の実装を使う。
 *
 * リポジトリの置き方:
 *   PrismOS の VFS はファイル名が 31 文字までで、通常の
 *   .git/objects/xx/... 配置をそのまま置けない。その
 *   ため「.git ディレクトリを ZIP に固めたファイル」を
 *   1 つのリポジトリとして開く (先頭に 1 段のフォルダ
 *   が付いた ZIP も可)。開くときに全エントリを展開
 *   して呼び出し側の arena に置き、コミット等の変更は
 *   エントリ表へ反映して ZIP として書き直す。書き直し
 *   た ZIP を展開すれば通常の .git として使える。
 *   ZIP 内の作業ツリーファイル ( .git の外) は中身を
 *   解釈せず、書き直しのときにそのまま残す。
 *
 * 読めるもの:
 *   - SHA-1 リポジトリ。loose オブジェクト (zlib)、
 *     packfile v2 + idx v2 (デルタ連鎖上限つき)、
 *     注釈タグの peel、HEAD (参照・detached)、
 *     loose 参照、packed-refs、index v2 (拡張は読み
 *     飛ばし、衝突ステージは件数を数える)、config の
 *     user.name / user.email / objectformat。
 *   - オブジェクトの SHA-1 は読み取り時に検証する
 *     (loose は名前と照合、pack は末尾チェックサムと
 *     idx の記録を照合、index は末尾チェックサムを
 *     照合)。壊れた入力はエラー番号で返し、範囲外を
 *     読まない。
 *
 * 書けるもの:
 *   - blob / tree / commit の作成 (loose オブジェクト
 *     として追加)、ブランチ参照の更新・作成・削除、
 *     軽量タグの作成、HEAD の切り替え、index v2 の
 *     再生成、reflog への追記、ZIP としての書き出し
 *     (格納形式、CRC32 つき)。
 *
 * 読めない・やらないもの (画面にも出す):
 *   - SHA-256 リポジトリ (検出して理由つきで拒否)。
 *   - index v3 / v4、packfile の idx v1、ZIP64、
 *     暗号化 ZIP、格納・DEFLATE 以外の ZIP 圧縮方式。
 *   - リモート操作 (clone / fetch / push)。認証情報を
 *     ゲストへ渡さないためで、シェル委譲の通信路が
 *     別途必要になる。
 *   - マージの実行、リベース、サブモジュールの中身、
 *     シンボリックリンクの作業ツリー展開 (一覧には
 *     出す)。
 *
 * 上限 (超えたらエラー。黙って切り捨てない):
 *   ZIP エントリ 256 件、エントリパス 95 文字、参照
 *   64 件、履歴 256 コミット、平坦化した tree / index
 *   256 件、パス 79 文字、単体オブジェクト展開後
 *   64KB、pack 8 個、デルタ連鎖 64 段、tree の深さ
 *   16 段。展開後の総量は呼び出し側 arena の容量で
 *   止まる。
 */
#ifndef PRISM_GITCORE_H
#define PRISM_GITCORE_H

#include <stddef.h>
#include <stdint.h>

/* エラー番号 (0 = 成功)。 */
#define GIT_OK 0
#define GIT_ERR_FORMAT (-1)      /* 形式として不正・破損 */
#define GIT_ERR_LIMIT (-2)       /* 上限超過 */
#define GIT_ERR_ARG (-3)         /* 引数が不正 */
#define GIT_ERR_NOTFOUND (-4)    /* 対象が無い */
#define GIT_ERR_UNSUPPORTED (-5) /* 未対応形式 */

#define GIT_MAX_ENTRIES 256
#define GIT_MAX_PATH 96    /* ZIP エントリパス (NUL 含む) */
#define GIT_MAX_REFS 64
#define GIT_REF_NAME 64    /* refs/heads/main 等 (NUL 含む) */
#define GIT_MAX_COMMITS 256
#define GIT_MAX_FLAT 256   /* tree / index の平坦化件数 */
#define GIT_FLAT_PATH 80   /* 作業ツリーパス (NUL 含む) */
#define GIT_OBJ_CAP 65536  /* 単体オブジェクト展開上限 */
#define GIT_MAX_PACKS 8
#define GIT_MAX_DELTA_DEPTH 64
#define GIT_MAX_TREE_DEPTH 16

/* オブジェクト種別 (packfile の番号と同じ)。 */
#define GIT_OBJ_COMMIT 1
#define GIT_OBJ_TREE 2
#define GIT_OBJ_BLOB 3
#define GIT_OBJ_TAG 4

/* ZIP エントリ 1 件。data は呼び出し側 arena 内を指す。 */
typedef struct {
    char path[GIT_MAX_PATH];
    uint8_t *data;
    uint32_t size;
    uint8_t deleted;
} git_entry;

typedef struct {
    char name[GIT_REF_NAME]; /* refs/heads/main 等 */
    uint8_t sha[20];
} git_ref;

typedef struct {
    const uint8_t *pack;
    uint32_t pack_size;
    const uint8_t *idx;
    uint32_t idx_size;
    uint32_t count;
} git_pack;

typedef struct {
    git_entry entries[GIT_MAX_ENTRIES];
    int nentries;
    uint8_t *arena;
    size_t arena_cap;
    size_t arena_used;
    /* ".git/" の前置き ("" か "repo/" 等)。 */
    char prefix[GIT_MAX_PATH];
    char head_ref[GIT_REF_NAME]; /* 空なら detached */
    uint8_t head_sha[20];
    int head_valid; /* HEAD が指すコミットが解決できた */
    git_ref refs[GIT_MAX_REFS];
    int nrefs;
    git_pack packs[GIT_MAX_PACKS];
    int npacks;
    int index_conflicts; /* index 内の衝突ステージ件数 */
    char user_name[64];
    char user_email[96];
    /* 作業用バッファ (呼び出し側が用意する)。オブジェクト
     * 読み取りとデルタ適用に使う。 */
    uint8_t *scratch;
    size_t scratch_cap;
    uint8_t *scratch2;
    size_t scratch2_cap;
} git_repo;

/* ZIP バイト列を開く。arena / scratch / scratch2 は
 * 呼び出し側が用意し、repo が生きている間保持する。
 * scratch は GIT_OBJ_CAP 以上、scratch2 も同程度を
 * 推奨する。成功で GIT_OK。 */
int git_open(git_repo *repo, const uint8_t *zip, size_t zip_len,
             uint8_t *arena, size_t arena_cap,
             uint8_t *scratch, size_t scratch_cap,
             uint8_t *scratch2, size_t scratch2_cap);

/* エントリ検索 (prefix 込みの完全パス)。無ければ NULL。 */
git_entry *git_find_entry(git_repo *repo, const char *path);
/* .git 相対パス ("HEAD"、"refs/heads/main" 等) で検索。 */
git_entry *git_find_git_entry(git_repo *repo, const char *rel);

/* 参照名から SHA を引く (loose 参照が packed-refs より
 * 優先されるのは開く時点で解決済み)。 */
int git_lookup_ref(const git_repo *repo, const char *name,
                   uint8_t sha_out[20]);

/* オブジェクトを読む。type_out に種別、戻り値は長さ
 * (負はエラー)。buf は GIT_OBJ_CAP 以上を推奨する。
 * SHA-1 を検証し、不一致は GIT_ERR_FORMAT。 */
int git_read_object(git_repo *repo, const uint8_t sha[20],
                    int *type_out, uint8_t *buf, size_t cap);

/* 注釈タグを辿ってコミット SHA にする。コミットで
 * なければ GIT_ERR_FORMAT。 */
int git_peel_to_commit(git_repo *repo, const uint8_t sha[20],
                       uint8_t out[20]);

/* コミット 1 件の要約。 */
typedef struct {
    uint8_t sha[20];
    uint8_t parents[2][20];
    int nparents; /* 3 以上は数だけ数え、先頭 2 件を保持 */
    int64_t time; /* committer 時刻 (Unix 秒) */
    char subject[72];
    char author[48];
} git_commit_info;

/* tip から履歴を辿る (committer 時刻の新しい順)。
 * max 件まで out に入れ、件数を返す (負はエラー)。
 * まだ先がある場合は *truncated に 1。 */
int git_history(git_repo *repo, const uint8_t tip[20],
                git_commit_info *out, int max,
                int *truncated);

/* コミットの詳細。message / author_line / committer_line
 * は呼び出し側バッファへ写す (NULL 可)。 */
typedef struct {
    uint8_t tree[20];
    uint8_t parents[2][20];
    int nparents;
    int64_t author_time;
    int64_t commit_time;
} git_commit_detail;
int git_read_commit(git_repo *repo, const uint8_t sha[20],
                    git_commit_detail *detail,
                    char *message, size_t message_cap,
                    char *author_line, size_t author_cap,
                    char *committer_line, size_t committer_cap);

/* tree / index の平坦化 1 件。mode は Git のモード
 * (0100644、0100755、0120000、0160000)。 */
typedef struct {
    char path[GIT_FLAT_PATH];
    uint32_t mode;
    uint8_t sha[20];
} git_flat;

/* tree を再帰的に平坦化する (パス順)。件数を返す
 * (負はエラー)。上限超過は GIT_ERR_LIMIT。 */
int git_flatten_tree(git_repo *repo, const uint8_t tree_sha[20],
                     git_flat *out, int max);

/* index を読む (パス順)。index が無ければ 0 件。
 * 衝突ステージは repo->index_conflicts に数え、結果
 * には含めない。 */
int git_read_index(git_repo *repo, git_flat *out, int max);

/* ---- 書き込み ---- */

/* blob を loose オブジェクトとして追加し SHA を返す。
 * 既にあれば何もしない。 */
int git_write_blob(git_repo *repo, const uint8_t *data,
                   size_t len, uint8_t sha_out[20]);

/* 平坦化リスト (パス順) から tree 群を作り、ルート
 * tree の SHA を返す。mode 0160000 (gitlink) と
 * 0120000 (リンク) もそのまま記録できる。 */
int git_build_tree(git_repo *repo, const git_flat *flat, int n,
                   uint8_t sha_out[20]);

/* コミットオブジェクトを作る。tz は "+0900" 形式。
 * message は末尾改行を補う。 */
int git_write_commit(git_repo *repo, const uint8_t tree[20],
                     const uint8_t (*parents)[20], int nparents,
                     const char *author_name,
                     const char *author_email,
                     int64_t time, const char *tz,
                     const char *message,
                     uint8_t sha_out[20]);

/* 参照を更新する (loose 参照ファイルを書く)。reflog
 * にも追記する (identity は "名前 <メール>" 形式の
 * 文字列、log_message は 1 行)。 */
int git_update_ref(git_repo *repo, const char *name,
                   const uint8_t sha[20], const char *identity,
                   int64_t time, const char *tz,
                   const char *log_message);

/* 参照を削除する (loose と packed-refs の両方から)。
 * reflog ファイルも消す。 */
int git_delete_ref(git_repo *repo, const char *name);

/* HEAD を参照へ向ける ("ref: refs/heads/main\n")。
 * reflog (logs/HEAD) にも追記する。old/new は記録用。 */
int git_set_head_ref(git_repo *repo, const char *name,
                     const uint8_t old_sha[20],
                     const uint8_t new_sha[20],
                     const char *identity, int64_t time,
                     const char *tz, const char *log_message);

/* index v2 を平坦化リストから再生成する。 */
int git_write_index(git_repo *repo, const git_flat *flat, int n);

/* 現在のエントリ表を ZIP (格納形式) として書き出す。
 * 戻り値は長さ (負はエラー)。 */
int git_serialize(git_repo *repo, uint8_t *out, size_t cap);

/* ---- 小物 ---- */

/* SHA の 16 進表記 (40 文字 + NUL)。 */
void git_sha_hex(const uint8_t sha[20], char out[41]);
/* 16 進 40 文字を SHA にする。成功で 0。 */
int git_parse_hex(const char *s, uint8_t sha_out[20]);
/* パスが作業ツリーへ出して安全か (絶対パス・".."・
 * ".git" 要素・制御文字・空要素を拒否)。 */
int git_path_safe(const char *path);
/* 参照名として妥当か (refs/ 配下、".." 等を拒否)。 */
int git_ref_name_ok(const char *name);

#endif /* PRISM_GITCORE_H */
