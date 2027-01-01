#!/usr/bin/env bash
# Reproduce the upstream C/C++ dependency subset for Helium 0.23.2.
# Pinned by Chromium 159.0.8154.107 DEPS and clang/scripts/update.py.
# No browser source substitutions, system installs, or host libc linkage.
set -euo pipefail
if [[ $# != 1 ]]; then
    echo "Usage: $0 NEW_OUTPUT_DIRECTORY" >&2
    exit 2
fi
if [[ $(uname -s) != Linux || $(uname -m) != x86_64 ]]; then
    echo "Pinned compiler package requires Linux x86_64" >&2
    exit 2
fi
root=$1
mkdir -- "$root"
root=$(cd "$root" && pwd)
tree="$root/chromium"
mirror=https://chromium.googlesource.com/external/github.com/llvm/llvm-project
chromium=159.0.8154.107
config_sha=0535ef6fe76cbed9dd39a9aff5f75b5e82c23a44a7eeb80fca1092512f10cafb
assertion_sha=6f9934bea04c9e23f264a82725925354274af6ca2651a1056a737f96a73d0193
clang_package=clang-llvmorg-24-init-17044-gc3223914-1.tar.xz
clang_sha=4312432fd57f94766b62264161ec4afabeaca066fc812cf038efa88c154ef4da
clang_generation=1793384402930380
get_source() {
    local project=$1 revision=$2 destination=$3
    mkdir -p -- "$destination"
    git -C "$destination" init -q
    git -C "$destination" -c protocol.version=2 fetch --no-tags --depth=1 "$mirror/$project.git" "$revision"
    git -C "$destination" checkout -q --detach FETCH_HEAD
    [[ $(git -C "$destination" rev-parse HEAD) == "$revision" ]]
    test -f "$destination/LICENSE.TXT"
    printf '%s %s\n' "$project" "$revision" >> "$root/revisions.txt"
}
mkdir -p "$tree/buildtools/third_party/libc++" "$tree/third_party"
config="$tree/buildtools/third_party/libc++/__config_site"
curl --fail --location --retry 3 --connect-timeout 20 \
    "https://raw.githubusercontent.com/chromium/chromium/$chromium/buildtools/third_party/libc++/__config_site" -o "$config"
printf '%s  %s\n' "$config_sha" "$config" | sha256sum --check --strict
assertion="$tree/buildtools/third_party/libc++/__assertion_handler"
curl --fail --location --retry 3 --connect-timeout 20 \
    "https://raw.githubusercontent.com/chromium/chromium/$chromium/buildtools/third_party/libc++/__assertion_handler" -o "$assertion"
printf '%s  %s\n' "$assertion_sha" "$assertion" | sha256sum --check --strict
get_source libcxx def01bd012f56d2fd8f5e2dc75dc28a846ab9cdb "$tree/third_party/libc++/src"
get_source libcxxabi de3f73284c8614bb9408e45d70649f8e7933172e "$tree/third_party/libc++abi/src"
get_source libunwind 9e44ea2ff4f53a60c2a3d2b6f511d7bab9ab12f0 "$tree/third_party/libunwind/src"
get_source libc 885e2a900ba002ef0ba7b4757da90b0f3aa309e8 "$tree/third_party/llvm-libc/src"
# Compiler package is pinned by digest, exact byte length and GCS generation.
curl --fail --location --retry 3 --connect-timeout 20 \
    "https://storage.googleapis.com/chromium-browser-clang/Linux_x64/$clang_package?generation=$clang_generation" \
    -o "$root/$clang_package"
[[ $(stat -c %s "$root/$clang_package") == 58862184 ]]
printf '%s  %s\n' "$clang_sha" "$root/$clang_package" | sha256sum --check --strict
mkdir "$root/clang"
tar -xJf "$root/$clang_package" -C "$root/clang"
"$root/clang/bin/clang++" --version | tee "$root/compiler-version.txt"
grep -q c3223914b508 "$root/compiler-version.txt"
printf 'Chromium %s config SHA256 %s\nChromium assertion handler SHA256 %s\nClang %s SHA256 %s generation %s\n' \
    "$chromium" "$config_sha" "$assertion_sha" "$clang_package" "$clang_sha" "$clang_generation" >> "$root/revisions.txt"
echo "Verified upstream dependency subset: $root"
