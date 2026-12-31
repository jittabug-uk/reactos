#!/usr/bin/env python3
"""Compile actual Helium overlay headers against our pinned Ninja platform flags.
Not a full Chromium checkout or browser build. The archive stays outside CI."""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

if len(sys.argv) != 2:
    raise SystemExit("usage: check-helium-source.py <Helium archive>")
archive = Path(sys.argv[1])
port = Path(__file__).resolve().parent
if hashlib.sha256(archive.read_bytes()).hexdigest() != "5a7422a649e7d27fce7b18233bba90bb1c54f6330284f4311163e10fc6b36bb6":
    raise SystemExit("unexpected Helium archive; re-audit its version")
with zipfile.ZipFile(archive) as z, tempfile.TemporaryDirectory() as temp:
    target = Path(temp)
    root = "imputnet-helium-3a97b38/"
    assert z.read(root + "chromium_version.txt").decode().strip() == "159.0.8154.107"
    for name in ("chrome/common/importer/importer_constants.h",
                 "components/helium_services/pref_names.h",
                 "chrome/browser/ui/views/helium/frame_corner_radius.h",
                 "chrome/browser/ui/views/helium/frame_corner_radius.cc"):
        path = target / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(z.read(root + "chromium/" + name))
    probe = target / "probe.cc"
    probe.write_text('''#include "chrome/common/importer/importer_constants.h"
#include "components/helium_services/pref_names.h"
static_assert(BUILDFLAG(IS_NINJA) && !BUILDFLAG(IS_LINUX));
static_assert(prefs::kHeliumPrefPrefix[0] == 'h');
static_assert(kChromiumBrowser[0] == 'C');
''')
    flags = ["g++", "-std=gnu++20", "-D__ninja__", "-ffreestanding", "-nostdinc",
             "-I" + str(port / "chromium-probe"), "-I" + str(target), "-fsyntax-only"]
    subprocess.run(flags + [str(probe)], check=True)
    print("PASS: actual Helium 0.23.2 overlay headers on Ninja platform configuration")
    # Report the actual dependency blocker, not a fake stand-in implementation.
    result = subprocess.run(flags + [str(target / "chrome/browser/ui/views/helium/frame_corner_radius.cc")],
                            text=True, capture_output=True)
    if result.returncode:
        print("Actual Helium frame source compilation blocked:")
        print(result.stderr)
        raise SystemExit(2)
    print("PASS: actual Helium frame source syntax check")
