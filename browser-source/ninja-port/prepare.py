#!/usr/bin/env python3
"""Prepare the user's real Helium sources for an experimental Ninja-OS port."""
import argparse
import hashlib
import json
import pathlib
import shutil
import stat
import subprocess
import sys
import zipfile

HERE = pathlib.Path(__file__).resolve().parent
ARCHIVE = HERE.parent / "0.23.2 source code.zip"
HELIUM_SHA256 = "5a7422a649e7d27fce7b18233bba90bb1c54f6330284f4311163e10fc6b36bb6"
HELIUM_COMMIT = "3a97b388de678b2e0f4f818dbbeb4f477a46b93e"
ROOT = "imputnet-helium-3a97b38"
VERSION = "159.0.8154.107"
PINNED = {
    "chrome/VERSION": "3eff5cd5563dc339c7522108cee2d5fe2a53ba45",
    "build/build_config.h": "0e3bcb4558393b36ac8b5b62693ed1fcbdf13e6b",
    "build/buildflag.h": "634697986ceae78f0c9239e8824f40f551332b8c",
}
PATCH = HERE / "0001-ninja-platform.patch"


def sha256(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def git_blob(data):
    return hashlib.sha1(b"blob " + str(len(data)).encode() + b"\0" + data).hexdigest()


def audit(archive):
    if sha256(archive) != HELIUM_SHA256:
        raise ValueError("Helium archive SHA-256 mismatch")
    with zipfile.ZipFile(archive) as z:
        names = set()
        for info in z.infolist():
            name = pathlib.PurePosixPath(info.filename)
            if (name.is_absolute() or ".." in name.parts or not name.parts
                    or name.parts[0] != ROOT or "\\" in info.filename
                    or stat.S_ISLNK(info.external_attr >> 16)
                    or info.filename in names):
                raise ValueError("Unexpected ZIP path/type")
            names.add(info.filename)
        def read(name):
            return z.read(ROOT + "/" + name).decode("utf-8")
        if z.comment.decode() != HELIUM_COMMIT or read("chromium_version.txt").strip() != VERSION:
            raise ValueError("Unexpected Helium/Chromium version")
        series = [line.strip() for line in read("patches/series").splitlines()
                  if line.strip() and not line.lstrip().startswith("#")]
        for patch in series:
            if ROOT + "/patches/" + patch not in names:
                raise ValueError("Missing upstream patch: " + patch)
        return {"helium_commit": HELIUM_COMMIT, "chromium_version": VERSION,
                "archive_sha256": HELIUM_SHA256, "upstream_patches": len(series),
                "helium_source_files": sum(n.startswith(ROOT + "/chromium/") and
                                           not n.endswith("/") for n in names)}


def verify_tree(tree):
    for rel, expected in PINNED.items():
        path = tree / rel
        if not path.is_file() or path.is_symlink() or git_blob(path.read_bytes()) != expected:
            raise ValueError("Chromium source pin mismatch: " + rel)


def run(args, cwd=None):
    subprocess.run([str(a) for a in args], cwd=cwd, check=True)


def apply_ninja_patch(tree):
    verify_tree(tree)
    # Do not use fuzz, reverse detection, or silently accept an already-patched tree.
    cmd = ["patch", "--batch", "--forward", "--fuzz=0", "-p1", "-i", PATCH]
    run(cmd + ["--dry-run"], cwd=tree)
    run(cmd, cwd=tree)


def prepare(archive, output, cache):
    metadata = audit(archive)
    if output.exists():
        raise ValueError("Use a new output directory; partial trees are not reusable")
    if not shutil.which("patch"):
        raise ValueError("GNU patch required")
    output.mkdir(parents=True)
    with zipfile.ZipFile(archive) as z:
        z.extractall(output)
    helium = output / ROOT
    tree = output / "chromium-src"
    cache.mkdir(parents=True, exist_ok=True)
    # Upstream verifies its own pinned archive/dependency hashes. No fallback to
    # arbitrary Chromium main, no skipping missing assets or patch failures.
    for ini in ("downloads.ini", "deps.ini"):
        run([sys.executable, "utils/downloads.py", "retrieve", "-i", ini, "-c", cache], cwd=helium)
    for ini in ("downloads.ini", "deps.ini"):
        run([sys.executable, "utils/downloads.py", "unpack", "-i", ini, "-c", cache, tree], cwd=helium)
    verify_tree(tree)
    run([sys.executable, "utils/patches.py", "apply", "--no-fuzz", tree, helium / "patches"], cwd=helium)
    apply_ninja_patch(tree)
    metadata["ninja_patch_sha256"] = sha256(PATCH)
    metadata["status"] = "source-prepared-only; not a compiled or runnable browser"
    (output / "NINJA-SOURCE-PREPARED.json").write_text(json.dumps(metadata, indent=2) + "\n")
    return metadata


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", type=pathlib.Path, default=ARCHIVE)
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("audit", help="Validate the original archive without network access")
    prep = sub.add_parser("prepare", help="Download and patch the exact Chromium source (large)")
    prep.add_argument("--output", type=pathlib.Path, required=True)
    prep.add_argument("--cache", type=pathlib.Path, required=True)
    args = parser.parse_args()
    try:
        if args.command == "audit":
            result = audit(args.archive)
        else:
            result = prepare(args.archive.resolve(), args.output.resolve(), args.cache.resolve())
    except (OSError, ValueError, zipfile.BadZipFile, subprocess.CalledProcessError) as e:
        parser.exit(1, f"Helium source preparation refused: {e}\n")
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
