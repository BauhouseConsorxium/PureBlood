#!/bin/sh
# Gets Wasmtime, which runs guest devices on the Mac and on Linux, and prints the folder where it lies.
# It comes from the project's own releases, as the library with its C headers, in one version that is written down here
# with the SHA-256 of each file. It is fetched once, into .runtime beside the toolchain, and Git leaves that folder out.
# After that a build needs no network. To move to another version, change `version` and the four numbers, which the
# page of the release shows for each file.
set -eu
version=v48.0.12
case "$(uname -s)-$(uname -m)" in
    Darwin-arm64) kind=aarch64-macos sum=68d78134443917d4b57c32c5c899f48a78d0c0916c82f12e448ee52ada45876d ;;
    Darwin-x86_64) kind=x86_64-macos sum=6003b71bfc41a1bc9ca327e14c45236206438ff8f2124c0b8a9d5ad8bbbfa3ee ;;
    Linux-x86_64) kind=x86_64-linux sum=90dc896b79480ac4725cad43cb2a3b9173eaf7501e3bdae919dc1c285723455c ;;
    Linux-aarch64 | Linux-arm64) kind=aarch64-linux sum=2c2407ed739838156898a7b07f66ff79785a50ecf05340e942b3ea5f29057423 ;;
    *) echo "guest devices: there is no Wasmtime here for $(uname -s) on $(uname -m)" >&2; exit 1 ;;
esac
root=$(cd "$(dirname "$0")/../.." && pwd)
name=wasmtime-$version-$kind-c-api
to=$root/.runtime/$name
if [ ! -f "$to/lib/libwasmtime.a" ]; then
    mkdir -p "$root/.runtime"
    file=$root/.runtime/$name.tar.xz
    echo "fetching $name" >&2
    curl -fsSL --retry 2 -o "$file.part" "https://github.com/bytecodealliance/wasmtime/releases/download/$version/$name.tar.xz"
    if command -v sha256sum >/dev/null; then got=$(sha256sum "$file.part" | cut -d' ' -f1); else got=$(shasum -a 256 "$file.part" | cut -d' ' -f1); fi
    if [ "$got" != "$sum" ]; then
        rm -f "$file.part"
        echo "guest devices: $name.tar.xz is not the file that is written down here. Its SHA-256 is $got" >&2
        exit 1
    fi
    mv "$file.part" "$file"
    rm -rf "$to.part"
    mkdir -p "$to.part"
    tar -xJf "$file" -C "$to.part" --strip-components 1
    rm -rf "$to"
    mv "$to.part" "$to"
    rm -f "$file"
fi
echo "$to"
