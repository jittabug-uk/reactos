#!/usr/bin/env python3
"""Build the genuine prepared Chromium libc++ subset for Ninja ring 3."""
import argparse
import hashlib
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("tree", type=Path)
parser.add_argument("clang", type=Path)
parser.add_argument("output", type=Path)
args = parser.parse_args()
tree, out = args.tree.resolve(), args.output.resolve()
clang = args.clang.absolute()  # Preserve the clang++ driver name through symlinks.
root = Path(__file__).resolve().parents[2]
config = tree / "buildtools/third_party/libc++"
libcxx = tree / "third_party/libc++/src"
libc = tree / "third_party/llvm-libc/src"
source = (config / "__config_site").read_bytes()
if hashlib.sha256(source).hexdigest() != "0535ef6fe76cbed9dd39a9aff5f75b5e82c23a44a7eeb80fca1092512f10cafb":
    raise SystemExit("Unreviewed upstream Chromium libc++ configuration")
assertion = config / "__assertion_handler"
if not assertion.is_file() or hashlib.sha256(assertion.read_bytes()).hexdigest() != "6f9934bea04c9e23f264a82725925354274af6ca2651a1056a737f96a73d0193":
    raise SystemExit("Missing or unreviewed upstream Chromium libc++ assertion handler")
version = subprocess.check_output([clang, "--version"], text=True)
if "c3223914b508" not in version:
    raise SystemExit("Use the prepared Chromium tree's pinned Clang 24")
if "#  define _LIBCPP_VERSION 240000" not in (libcxx / "include/__config").read_text():
    raise SystemExit("Unexpected libc++ version")
site = source.decode()
for feature in ("THREADS", "MONOTONIC_CLOCK", "TERMINAL", "THREAD_API_PTHREAD",
                "FILESYSTEM", "RANDOM_DEVICE", "LOCALIZATION", "UNICODE",
                "WIDE_CHARACTERS", "TIME_ZONE_DATABASE"):
    before = f"#define _LIBCPP_HAS_{feature} 1"
    if site.count(before) != 1:
        raise SystemExit(f"Unexpected configuration for {feature}")
    site = site.replace(before, f"#define _LIBCPP_HAS_{feature} 0")
site = site.replace("_LIBCPP_PSTL_BACKEND_STD_THREAD", "_LIBCPP_PSTL_BACKEND_SERIAL")
out.mkdir(parents=True, exist_ok=True)
(out / "__config_site").write_text(site)
resource = Path(subprocess.check_output([clang, "-print-resource-dir"], text=True).strip())
flags = ["--target=x86_64-unknown-none-elf", "-std=c++23", "-O2",
         "-ffreestanding", "-fno-exceptions", "-fno-rtti", "-fno-pic",
         "-fno-pie", "-mno-red-zone", "-march=x86-64", "-mcmodel=large",
         "-mno-avx", "-mno-avx2", "-fno-stack-protector", "-fno-unwind-tables",
         "-fno-asynchronous-unwind-tables", "-nostdinc", "-D__ninja__",
         "-DOFFICIAL_BUILD", "-D_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_FAST"]
for include in (out, config, libcxx / "include", libc / "include", resource / "include",
                root / "browser-source/ninja-port/libcxx-overlay",
                root / "browser-source/ninja-port/sdk/include"):
    flags += ["-isystem", str(include)]
# Compile original upstream string.cpp unmodified; only the platform ABI
# declarations are supplied here. Unused numeric functions must not become
# callable until their original libc providers are linked.
flags += ["-ffunction-sections", "-fdata-sections", "-include",
          str(root / "browser-source/ninja-port/libcxx-string-abi.h")]
for source, name in ((root / "tests/helium-libcxx-probe.cc", "probe.o"),
                     (libcxx / "src/algorithm.cpp", "algorithm.o"),
                     (libcxx / "src/string.cpp", "string.o"),
                     (root / "browser-source/ninja-port/libcxx-platform.cc", "platform.o")):
    subprocess.run([clang, *flags, "-c", source, "-o", out / name], check=True)
# Compile the original C-library objects in public packaging (overlay) mode.
# This uses Ninja's existing thread-local errno, not a host library.
libc_flags = [*flags, "-I", str(libc), "-DLIBC_NAMESPACE=__ninja_llvm_libc",
              "-DLIBC_COPT_PUBLIC_PACKAGING"]
for name in ("div", "ldiv", "lldiv", "strtol", "strtoul", "strtoll", "strtoull", "strtof", "strtod", "strtold"):
    subprocess.run([clang, *libc_flags, "-c", libc / f"src/stdlib/{name}.cpp",
                    "-o", out / f"libc-{name}.o"], check=True)
print("Genuine Chromium libc++ and LLVM libc objects built (string, integer and floating-point parsing)")
