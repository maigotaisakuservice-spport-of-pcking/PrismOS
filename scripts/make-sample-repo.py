#!/usr/bin/env python3
"""サンプルリポジトリと単体テスト用フィクスチャの生成。

ホストの git で本物のリポジトリを作り、.git ディレクトリ
を ZIP に固めて C のバイト列として書き出す:

  shell/sample_repo.h  組み込みファイル sample-repo.zip
                       (Gitクライアントの試用用)
  tests/git_fixture.h  tests/test_gitcore.c 用の検証
                       フィクスチャ (同じサンプルと、
                       SHA-256 形式リポジトリの拒否確認用)

PrismOS の VFS はファイル名が 31 文字までで、通常の
.git/objects/xx/... 配置をそのまま置けない。そのため
Gitクライアントは「.git を ZIP に固めたファイル」を
リポジトリとして開く。生成物はリポジトリに置き、
ビルドでは再生成しない (形式の検証は固定バイト列に
対して行う)。作者・日時は固定して再現可能にする。
"""
import os
import subprocess
import tempfile
import zipfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                    "..")

ENV = dict(os.environ)
ENV.update({
    "GIT_AUTHOR_NAME": "Sample Author",
    "GIT_AUTHOR_EMAIL": "sample@example.com",
    "GIT_COMMITTER_NAME": "Sample Author",
    "GIT_COMMITTER_EMAIL": "sample@example.com",
    "GIT_CONFIG_NOSYSTEM": "1",
    "HOME": tempfile.gettempdir(),
})


def git(cwd, *args, date=None):
    env = dict(ENV)
    if date:
        env["GIT_AUTHOR_DATE"] = date
        env["GIT_COMMITTER_DATE"] = date
    subprocess.run(["git"] + list(args), cwd=cwd, env=env,
                   check=True, capture_output=True, text=True)


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)


def zip_gitdir(repo_dir):
    """repo_dir/.git を決定的な ZIP バイト列にする。"""
    gitdir = os.path.join(repo_dir, ".git")
    names = []
    for base, dirs, files in os.walk(gitdir):
        dirs.sort()
        for fn in sorted(files):
            full = os.path.join(base, fn)
            rel = os.path.relpath(full, repo_dir)
            names.append(rel)
    names.sort()
    import io
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED,
                         compresslevel=6) as z:
        for rel in names:
            with open(os.path.join(repo_dir, rel), "rb") as f:
                data = f.read()
            info = zipfile.ZipInfo(rel.replace(os.sep, "/"),
                                   date_time=(1980, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o100644 << 16
            z.writestr(info, data)
    return buf.getvalue()


def build_sample(tmp):
    repo = os.path.join(tmp, "sample")
    os.makedirs(repo)
    git(repo, "init", "-q", "-b", "main")
    git(repo, "config", "user.name", "Sample Author")
    git(repo, "config", "user.email", "sample@example.com")

    write(os.path.join(repo, "README.md"),
          "# Sample Project\n"
          "\n"
          "A small repository for the Git client.\n")
    write(os.path.join(repo, "src/main.txt"),
          "line one\nline two\nline three\n")
    git(repo, "add", "-A")
    git(repo, "commit", "-q", "-m", "Initial commit",
        date="2026-12-01T09:00:00+09:00")

    write(os.path.join(repo, "src/main.txt"),
          "line one\nline two changed\nline three\n"
          "line four\n")
    write(os.path.join(repo, "docs/guide.txt"),
          "Guide\n=====\n\nHow to use this project.\n")
    git(repo, "add", "-A")
    git(repo, "commit", "-q", "-m", "Add guide and extend main",
        date="2026-12-02T09:00:00+09:00")

    git(repo, "checkout", "-q", "-b", "feature")
    write(os.path.join(repo, "src/feature.txt"),
          "feature work in progress\n")
    git(repo, "add", "-A")
    git(repo, "commit", "-q", "-m", "Start feature",
        date="2026-12-03T09:00:00+09:00")

    git(repo, "checkout", "-q", "main")
    write(os.path.join(repo, "README.md"),
          "# Sample Project\n"
          "\n"
          "A small repository for the Git client.\n"
          "See docs/guide.txt for details.\n")
    git(repo, "add", "-A")
    git(repo, "commit", "-q", "-m", "Update README",
        date="2026-12-04T09:00:00+09:00")
    git(repo, "tag", "-a", "v1.0", "-m", "Version 1.0",
        date="2026-12-04T10:00:00+09:00")

    git(repo, "merge", "-q", "--no-ff", "-m",
        "Merge branch 'feature'", "feature",
        date="2026-12-05T09:00:00+09:00")
    git(repo, "tag", "merged")

    # ここまでを pack 化し、最後のコミットだけ loose に
    # 残して両方の読み取り経路を試せるようにする。
    # 参照も packed-refs に寄せ、最後のコミットで loose
    # 参照が上書きする形にする。
    git(repo, "repack", "-a", "-d", "-q")
    git(repo, "prune")
    git(repo, "pack-refs", "--all", "--prune")
    # フックの見本は容量を食うだけなので除く。
    hooks = os.path.join(repo, ".git", "hooks")
    for fn in os.listdir(hooks):
        if fn.endswith(".sample"):
            os.remove(os.path.join(hooks, fn))

    write(os.path.join(repo, "src/main.txt"),
          "line one\nline two changed\nline three\n"
          "line four\nline five\n")
    git(repo, "add", "-A")
    git(repo, "commit", "-q", "-m", "Add line five",
        date="2026-12-06T09:00:00+09:00")

    # 作業ツリーの変更とステージ済み変更を 1 つずつ残す。
    # ZIP には .git だけ入るため、index のステージ状態が
    # そのまま残る (作業ツリー側は開いた側で再現する)。
    write(os.path.join(repo, "docs/guide.txt"),
          "Guide\n=====\n\nHow to use this project.\n"
          "Staged extra line.\n")
    git(repo, "add", "docs/guide.txt")
    return zip_gitdir(repo)


def build_sha256(tmp):
    repo = os.path.join(tmp, "sha256")
    os.makedirs(repo)
    try:
        git(repo, "init", "-q", "-b", "main",
            "--object-format=sha256")
    except subprocess.CalledProcessError:
        return None
    git(repo, "config", "user.name", "Sample Author")
    git(repo, "config", "user.email", "sample@example.com")
    write(os.path.join(repo, "a.txt"), "hello\n")
    git(repo, "add", "-A")
    git(repo, "commit", "-q", "-m", "sha256 commit",
        date="2026-12-01T09:00:00+09:00")
    return zip_gitdir(repo)


def build_delta(tmp):
    """デルタ圧縮を強制した pack を持つリポジトリ。"""
    repo = os.path.join(tmp, "delta")
    os.makedirs(repo)
    git(repo, "init", "-q", "-b", "main")
    git(repo, "config", "user.name", "Sample Author")
    git(repo, "config", "user.email", "sample@example.com")
    lines = ["line %04d padding padding padding" % i
             for i in range(200)]
    for v in range(12):
        lines[v * 7] = "changed in version %d" % v
        write(os.path.join(repo, "big.txt"),
              "\n".join(lines) + "\n")
        git(repo, "add", "-A")
        git(repo, "commit", "-q", "-m", "version %d" % v,
            date="2026-12-%02dT09:00:00+09:00" % (v + 1))
    git(repo, "repack", "-a", "-d", "-q", "--depth=20",
        "--window=20")
    git(repo, "prune")
    hooks = os.path.join(repo, ".git", "hooks")
    for fn in os.listdir(hooks):
        if fn.endswith(".sample"):
            os.remove(os.path.join(hooks, fn))
    return zip_gitdir(repo)


def _pack_entry(otype, data, base_sha=None):
    """pack エントリ 1 件 (通常 or REF_DELTA)。"""
    import zlib
    size = len(data)
    first = (otype << 4) | (size & 15)
    size >>= 4
    out = bytearray()
    while size:
        out.append(first | 0x80)
        first = size & 0x7F
        size >>= 7
    out.append(first)
    if base_sha is not None:
        out += base_sha
    out += zlib.compress(data)
    return bytes(out)


def _delta(base, target):
    """単純なデルタ: 共通接頭辞を copy、残りを insert。"""
    out = bytearray()

    def varint(v):
        while True:
            b = v & 0x7F
            v >>= 7
            if v:
                out.append(b | 0x80)
            else:
                out.append(b)
                break

    varint(len(base))
    varint(len(target))
    common = 0
    while (common < len(base) and common < len(target)
           and base[common] == target[common]):
        common += 1
    if common:
        # copy 命令 (offset 0、長さ common)
        op = 0x80
        extra = bytearray()
        if common & 0xFF:
            op |= 0x10
            extra.append(common & 0xFF)
        if common & 0xFF00:
            op |= 0x20
            extra.append((common >> 8) & 0xFF)
        out.append(op)
        out += extra
    rest = target[common:]
    while rest:
        chunk = rest[:127]
        out.append(len(chunk))
        out += chunk
        rest = rest[127:]
    return bytes(out)


def build_refdelta(tmp):
    """REF_DELTA を含む pack を手作りしたリポジトリ。

    blob A (通常) と、それを基底にした blob B
    (REF_DELTA)、tree、commit を 1 つの pack に入れ、
    idx v2 も組み立てる。"""
    import hashlib
    import io
    import struct
    import zlib

    def obj(otype_name, data):
        hdr = ("%s %d\0" % (otype_name, len(data))).encode()
        return hashlib.sha1(hdr + data).digest(), data

    blob_a_data = b"hello ref delta base content\n" * 4
    blob_b_data = b"hello ref delta base content\n" * 4 + \
        b"extra line\n"
    sha_a, _ = obj("blob", blob_a_data)
    sha_b, _ = obj("blob", blob_b_data)
    tree_data = (b"100644 a.txt\0" + sha_a +
                 b"100644 b.txt\0" + sha_b)
    sha_tree, _ = obj("tree", tree_data)
    commit_data = (
        "tree %s\n"
        "author Sample Author <sample@example.com> "
        "1764547200 +0900\n"
        "committer Sample Author <sample@example.com> "
        "1764547200 +0900\n"
        "\nref delta commit\n" % sha_tree.hex()).encode()
    sha_commit, _ = obj("commit", commit_data)

    entries = []  # (sha, pack bytes)
    entries.append((sha_a, _pack_entry(3, blob_a_data)))
    entries.append((sha_b, _pack_entry(
        7, _delta(blob_a_data, blob_b_data), base_sha=sha_a)))
    entries.append((sha_tree, _pack_entry(2, tree_data)))
    entries.append((sha_commit, _pack_entry(1, commit_data)))

    pack = bytearray(b"PACK" + struct.pack(">II", 2,
                                           len(entries)))
    offsets = {}
    for sha, blob in entries:
        offsets[sha] = len(pack)
        pack += blob
    pack_sha = hashlib.sha1(bytes(pack)).digest()
    pack += pack_sha

    # idx v2
    ordered = sorted(entries, key=lambda e: e[0])
    idx = bytearray(b"\xfftOc" + struct.pack(">I", 2))
    fanout = [0] * 256
    for sha, _b in ordered:
        fanout[sha[0]] += 1
    total = 0
    for i in range(256):
        total += fanout[i]
        idx += struct.pack(">I", total)
    for sha, _b in ordered:
        idx += sha
    for _sha, blob in ordered:
        idx += struct.pack(">I", zlib.crc32(blob))
    for sha, _b in ordered:
        idx += struct.pack(">I", offsets[sha])
    idx += pack_sha
    idx += hashlib.sha1(bytes(idx)).digest()

    pack_name = "pack-%s" % pack_sha.hex()
    files = {
        ".git/HEAD": b"ref: refs/heads/main\n",
        ".git/config": (b"[core]\n\trepositoryformatversion"
                        b" = 0\n[user]\n\tname = Sample "
                        b"Author\n\temail = "
                        b"sample@example.com\n"),
        ".git/refs/heads/main": (sha_commit.hex() +
                                 "\n").encode(),
        ".git/objects/pack/%s.pack" % pack_name: bytes(pack),
        ".git/objects/pack/%s.idx" % pack_name: bytes(idx),
    }
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED,
                         compresslevel=6) as z:
        for name in sorted(files):
            info = zipfile.ZipInfo(name,
                                   date_time=(1980, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o100644 << 16
            z.writestr(info, files[name])
    return buf.getvalue()


def emit_header(path, arrays, comment):
    lines = ["/* %s */" % comment]
    for name, data in arrays:
        lines.append("static const unsigned char %s[] = {"
                     % name)
        for i in range(0, len(data), 12):
            chunk = data[i:i + 12]
            lines.append("    " + " ".join(
                "0x%02x," % b for b in chunk))
        lines.append("};")
        lines.append("static const unsigned int %s_len = %d;"
                     % (name, len(data)))
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")


def main():
    with tempfile.TemporaryDirectory() as tmp:
        sample = build_sample(tmp)
        sha256 = build_sha256(tmp)
        delta = build_delta(tmp)
        refdelta = build_refdelta(tmp)
    print("sample-repo.zip: %d bytes" % len(sample))
    emit_header(
        os.path.join(ROOT, "shell", "sample_repo.h"),
        [("prism_sample_repo", sample)],
        "組み込みサンプルリポジトリ (sample-repo.zip)。"
        "scripts/make-sample-repo.py が生成する。"
        "手で編集しないこと。")
    print("delta fixture: %d bytes" % len(delta))
    print("refdelta fixture: %d bytes" % len(refdelta))
    arrays = [("git_fixture_sample", sample),
              ("git_fixture_delta", delta),
              ("git_fixture_refdelta", refdelta)]
    if sha256 is not None:
        print("sha256 fixture: %d bytes" % len(sha256))
        arrays.append(("git_fixture_sha256", sha256))
    emit_header(
        os.path.join(ROOT, "tests", "git_fixture.h"),
        arrays,
        "gitcore 単体テスト用フィクスチャ。"
        "scripts/make-sample-repo.py が生成する。"
        "手で編集しないこと。")


if __name__ == "__main__":
    main()
