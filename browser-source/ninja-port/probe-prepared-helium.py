#!/usr/bin/env python3
"""Test the actual, strictly patched Helium source tree (not a browser build).

Use a disposable source tree prepared from the pinned Helium archive and
Chromium download. The only mutation is the exact version-checked platform
header. Hosted diagnostic intentionally uses the build host's C++ runtime.
"""
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile

BASE_BLOB = "0e3bcb4558393b36ac8b5b62693ed1fcbdf13e6b"


def git_blob(data):
    return hashlib.sha1(b"blob " + str(len(data)).encode() + b"\0" + data).hexdigest()


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: probe-prepared-helium.py <patched Chromium source tree>")
    tree = Path(sys.argv[1]).resolve()
    port = Path(__file__).resolve().parent
    version = dict(line.split("=", 1) for line in (tree / "chrome/VERSION").read_text().splitlines())
    if ".".join(version[k] for k in ("MAJOR", "MINOR", "BUILD", "PATCH")) != "159.0.8154.107":
        raise SystemExit("wrong Chromium version")
    frame = tree / "chrome/browser/ui/views/helium/frame_corner_radius.cc"
    if not frame.is_file() or "kHeliumBasePadding" not in (tree / "chrome/browser/ui/layout_constants.h").read_text():
        raise SystemExit("Helium patches/overlay not installed")
    config = tree / "build/build_config.h"
    adapted = (port / "chromium-probe/build/build_config.h").read_bytes()
    current = config.read_bytes()
    if current != adapted:
        if git_blob(current) != BASE_BLOB:
            raise SystemExit("platform configuration differs; refusing to overwrite")
        config.write_bytes(adapted)
    with tempfile.TemporaryDirectory() as temp:
        probe = Path(temp) / "probe.cc"
        probe.write_text(
            '#include "chrome/common/importer/importer_constants.h"\n'
            '#include "components/helium_services/pref_names.h"\n'
            'static_assert(BUILDFLAG(IS_NINJA) && !BUILDFLAG(IS_LINUX));\n'
            'static_assert(prefs::kHeliumPrefPrefix[0] == \'h\');\n'
            'static_assert(kChromiumBrowser[0] == \'C\');\n'
        )
        subprocess.run(["g++", "-std=gnu++20", "-D__ninja__", "-ffreestanding",
                        "-nostdinc", "-I" + str(tree), "-fsyntax-only", str(probe)], check=True)
    print("PASS: full-tree Helium headers, Ninja platform, no host includes", flush=True)
    subprocess.run(["g++", "-std=gnu++23", "-D__ninja__", "-I" + str(tree),
                    "-I" + str(tree / "third_party/abseil-cpp"), "-fsyntax-only",
                    str(frame)], check=True)
    print("PASS: original Helium frame source, HOSTED syntax diagnostic only")
    print("No native C++ runtime or browser executable is proven by this check.")


if __name__ == "__main__":
    main()
