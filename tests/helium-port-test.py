#!/usr/bin/env python3
"""Compile the Ninja-OS build flag against exact pinned Chromium headers."""
import importlib.util
import pathlib
import shutil
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
PORT = ROOT / "browser-source/ninja-port"
spec = importlib.util.spec_from_file_location("prepare", PORT / "prepare.py")
p = importlib.util.module_from_spec(spec)
spec.loader.exec_module(p)

with tempfile.TemporaryDirectory() as tmp:
    tree = pathlib.Path(tmp) / "src"
    shutil.copytree(PORT / "fixtures/chromium", tree)
    p.verify_tree(tree)
    p.apply_ninja_patch(tree)
    code = """
#include "build/build_config.h"
#if EXPECT_NINJA
#if !BUILDFLAG(IS_NINJA_OS) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_POSIX)
#error Ninja-OS must not inherit another OS ABI
#endif
#else
#if BUILDFLAG(IS_NINJA_OS) || !BUILDFLAG(IS_LINUX) || !BUILDFLAG(IS_POSIX)
#error Ordinary Linux build must be preserved
#endif
#endif
#ifndef ARCH_CPU_X86_64
#error AMD64 required
#endif
int main(void) { return 0; }
"""
    cmd = ["cc", "-std=c11", "-Werror", "-I", str(tree), "-x", "c", "-fsyntax-only", "-"]
    subprocess.run(cmd + ["-DEXPECT_NINJA=1", "-D__NINJA_OS__"], input=code, text=True, check=True)
    subprocess.run(cmd + ["-DEXPECT_NINJA=0"], input=code, text=True, check=True)
    bad = subprocess.run(cmd + ["-DEXPECT_NINJA=1", "-D__NINJA_OS__", "-DOS_CHROMEOS"], input=code, text=True, capture_output=True)
    assert bad.returncode and "standalone AMD64" in bad.stderr
    bad = subprocess.run(cmd + ["-DEXPECT_NINJA=1", "-D__NINJA_OS__", "-fshort-wchar"], input=code, text=True, capture_output=True)
    assert bad.returncode and "32-bit wchar_t" in bad.stderr
    try:
        p.apply_ninja_patch(tree)
    except ValueError:
        pass
    else:
        raise AssertionError("already patched source accepted")
    wrong = pathlib.Path(tmp) / "wrong.zip"
    wrong.write_bytes(b"not the original upload")
    try:
        p.audit(wrong)
    except ValueError:
        pass
    else:
        raise AssertionError("unverified archive accepted")
if p.ARCHIVE.exists():
    print(p.audit(p.ARCHIVE))
print("PASS: pinned Chromium headers, Ninja-OS platform flag, host isolation, wrong source refusal")
