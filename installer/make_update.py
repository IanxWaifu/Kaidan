"""Builds one release's update files (used by installer/make_release.ps1).

    python installer/make_update.py --version 0.2.0 --notes "New cards" [--prev path/to/manifest.txt]

Writes into dist/release-<version>/:
    manifest.unsigned.txt   every file of this version with its SHA-256, plus the
                            history of update packs (make_release.ps1 signs it
                            into manifest.txt)
    update-<version>.kpk    only the files that changed since the previous
                            release (none for the very first release)

The previous release's manifest is found in dist/releases/<version>/manifest.txt
(make_release.ps1 keeps a copy there) unless --prev names one. KEEP dist/releases:
it is what the next update is worked out against.
"""
import argparse, hashlib, os, re, sys, zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

def ver_key(v):
    return tuple(int(x) for x in re.findall(r"\d+", v)[:3]) + (0,) * (3 - len(re.findall(r"\d+", v)[:3]))

def content_files():
    """The same set the installer ships (installer/kaidan.iss)."""
    out = []
    def add_tree(top, skip_dirs=(), skip_files=()):
        base = ROOT / top
        for dp, dn, fn in os.walk(base):
            rel_dir = Path(dp).relative_to(ROOT).as_posix()
            dn[:] = [d for d in dn if d not in skip_dirs]
            for f in fn:
                if f in skip_files: continue
                out.append(f"{rel_dir}/{f}")
    for f in sorted((ROOT / "bin").iterdir()):
        if f.is_file() and (f.name == "kaidan-client.exe" or f.suffix.lower() == ".dll"):
            out.append(f"bin/{f.name}")
    # The bot opponents; their logs are written on each run (kaidan.iss).
    add_tree("bin/windbot", skip_files=("windbot_log.txt", "bridge_log.txt", "crash.log"))
    add_tree("assets", skip_files=("kaidan.rc",))
    # Skips match installer/kaidan.iss: the card editor's source pictures (artwork)
    # and its test card stay out,
    # and so does its settings file (.card_editor.cfg: the target database,
    # set code and archetypes last used), which is each player's own. The *-test
    # folders hold cards being tried out, and a loose script/c999*.lua is a working
    # copy of a repository card's script, which would override the repository's.
    add_tree("expansions", skip_dirs=("exports", "artwork"),
             skip_files=("kaidan-cdb.cdb", "c31514905.lua", "31514905.png",
                         "31514905.jpg", "31514905.crop", ".card_editor.cfg"))
    out = [f for f in out if not re.match(r"expansions/((.*/)?[^/]*-test/|script/c999[^/]*\.lua$)", f)]
    for f in ("configs/strings.conf", "configs/README.txt", "configs/relay.cfg"):
        if (ROOT / f).is_file(): out.append(f)
    return sorted(set(out))

def sha256(p):
    h = hashlib.sha256()
    with open(p, "rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""): h.update(chunk)
    return h.hexdigest()

def read_manifest(path):
    files, packs, version = {}, [], None
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        if line.startswith("version "): version = line[8:].strip()
        elif line.startswith("pack "): packs.append(line)
        elif line.startswith("file "):
            sha, size, rel = line[5:].split(" ", 2)
            files[rel] = (sha, int(size))
    return version, files, packs

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--version", required=True)
    ap.add_argument("--notes", default="")
    ap.add_argument("--prev", default="")
    a = ap.parse_args()
    ver = a.version
    if "\n" in a.notes: sys.exit("notes must be one line")

    prev = a.prev
    if not prev:
        hist = ROOT / "dist" / "releases"
        older = [d for d in hist.iterdir() if d.is_dir() and ver_key(d.name) < ver_key(ver)] if hist.is_dir() else []
        if older:
            prev = str(max(older, key=lambda d: ver_key(d.name)) / "manifest.txt")
    prev_ver, prev_files, packs = (None, {}, [])
    if prev:
        prev_ver, prev_files, packs = read_manifest(prev)
        if ver_key(prev_ver) >= ver_key(ver): sys.exit(f"previous release {prev_ver} is not older than {ver}")
        print(f"previous release: {prev_ver} ({len(prev_files)} files)")
    else:
        print("no previous release: this is the first (no update pack)")

    out = ROOT / "dist" / f"release-{ver}"
    out.mkdir(parents=True, exist_ok=True)

    files = {}
    for rel in content_files():
        p = ROOT / rel
        files[rel] = (sha256(p), p.stat().st_size)
    print(f"{len(files)} files in this version")

    if prev_ver:
        changed = [r for r in files if prev_files.get(r, (None,))[0] != files[r][0]]
        removed = [r for r in prev_files if r not in files]
        print(f"{len(changed)} changed or new, {len(removed)} removed")
        name = f"update-{ver}.kpk"
        kpk = out / name
        blobs = []
        with open(kpk, "wb") as fh:
            head = [b"KPK1", f"from {prev_ver}".encode(), f"to {ver}".encode()]
            for r in changed:
                data = (ROOT / r).read_bytes()
                comp = zlib.compress(data, 9)
                blobs.append(comp)
                old = prev_files.get(r, ("-",))[0]
                head.append(f"put {files[r][0]}\t{len(data)}\t{len(comp)}\t{old}\t{r}".encode("utf-8"))
            for r in removed:
                head.append(f"del {prev_files[r][0]}\t{r}".encode("utf-8"))
            head.append(b"end")
            fh.write(b"\n".join(head) + b"\n")
            for b in blobs: fh.write(b)
        packs.append(f"pack {ver} {prev_ver} {sha256(kpk)} {kpk.stat().st_size} {name}")
        print(f"{name}: {kpk.stat().st_size / 1048576:.1f} MB")

    lines = ["KAIDAN-UPDATE 1", f"version {ver}", f"notes {a.notes}"]
    lines += packs
    lines += [f"file {sha} {size} {rel}" for rel, (sha, size) in sorted(files.items())]
    (out / "manifest.unsigned.txt").write_bytes(("\n".join(lines) + "\n").encode("utf-8"))
    print(f"manifest: {out / 'manifest.unsigned.txt'}")

if __name__ == "__main__":
    main()
