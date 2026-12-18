#!/bin/sh
# Makes neoGUI's .deb and .rpm in target/package/ from a release build.
#
#   dist/linux/package.sh                  builds with sadl first
#   dist/linux/package.sh --binary FILE    packs FILE instead, such as a
#                                          CMake build's neogui
#
# Needs nFPM: `go install github.com/goreleaser/nfpm/v2/cmd/nfpm@latest`, or
# a release from https://github.com/goreleaser/nfpm/releases. The packages
# need the C library the program was built against or newer, so build on the
# oldest system they are for.
set -eu

dist=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$dist/../.." && pwd)
binary=

while [ $# -gt 0 ]; do
    case $1 in
    --binary) binary=${2:?--binary needs a file}; shift ;;
    -h | --help) sed -n '2,11s/^# \{0,1\}//p' "$0"; exit 0 ;;
    *) echo "package.sh: unknown option $1" >&2; exit 2 ;;
    esac
    shift
done

if ! command -v nfpm >/dev/null 2>&1; then
    echo "package.sh: nfpm is not installed; see the top of this file." >&2
    exit 1
fi

if [ -z "$binary" ]; then
    (cd "$top" && sadl build --release)
    binary=$top/target/linux/release/neogui
fi

version=$(sed -n 's/^version *= *"\(.*\)"$/\1/p' "$top/Sadl.toml" | head -n 1)
metainfo=$dist/io.github.drewdalmedo.neogui.metainfo.xml
if ! grep -q "<release version=\"$version\"" "$metainfo"; then
    echo "package.sh: $metainfo has no <release> for $version, the version in Sadl.toml." >&2
    exit 1
fi
case $(uname -m) in
x86_64) arch=amd64 ;;
aarch64 | arm64) arch=arm64 ;;
*) arch=$(uname -m) ;;
esac
# The newest C library version the program asks for.
glibc=$(objdump -T "$binary" | grep -o 'GLIBC_[0-9.]*' | sed 's/GLIBC_//' | sort -uV | tail -n 1)

out=$top/target/package
stage=$out/stage
rm -rf "$stage"
mkdir -p "$out"
"$dist/install.sh" --prefix /usr --destdir "$stage" --binary "$binary" >/dev/null

export NEOGUI_VERSION="$version" NEOGUI_ARCH="$arch" NEOGUI_GLIBC="$glibc"
cd "$out"
for packager in deb rpm; do
    nfpm package --config "$dist/nfpm.yaml" --packager "$packager" --target "$out/"
done
rm -rf "$stage"
