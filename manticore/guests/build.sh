#!/bin/sh
# Builds a guest device: build.sh NAME [FILE] makes NAME.pbd of the folder NAME, which can also be a path, and prints where it is.
# A folder with device.c is C. It needs a clang that can make WebAssembly, in PBD_CC or found by itself, and wasm-ld. Every other
# folder is Blood, and needs blood besides. docs/guest-devices.md says what a device has to have.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
# PureBlood has its tools in .toolchain, and the SDK, which has the folder host/, takes those of the computer.
if [ -d "$here/host" ]; then tools=$here/.toolchain; made=$here/build; else tools=$(cd "$here/../.." && pwd)/.toolchain; made=$here/../build/guests; fi
[ -x "$tools/bin/blood" ] && PATH="$tools/bin:$PATH"
for more in "$tools/lld/bin" /opt/homebrew/opt/lld/bin /opt/homebrew/opt/llvm/bin /usr/local/opt/lld/bin /usr/local/opt/llvm/bin; do [ -x "$more/wasm-ld" ] && PATH="$PATH:$more"; done
makes_wasm() { command -v "$1" >/dev/null 2>&1 && "$1" --print-targets 2>/dev/null | grep wasm32 >/dev/null; }
cc=${PBD_CC:-${BLOOD_CC:-}}
if [ -z "$cc" ]; then
    for try in "$tools/clang/bin/clang" clang /opt/homebrew/opt/llvm/bin/clang /usr/local/opt/llvm/bin/clang; do if makes_wasm "$try"; then cc=$try; break; fi; done
fi
[ -n "$cc" ] || { echo "No clang here can make WebAssembly. On a Mac: brew install llvm lld. On Debian or Ubuntu: apt install clang lld" >&2; exit 1; }
command -v wasm-ld >/dev/null || { echo "wasm-ld is missing. On a Mac: brew install lld. On Debian or Ubuntu: apt install lld" >&2; exit 1; }
name=${1:?which device: the name of a folder here, or a path}
case $name in
    */*) from=$(cd "$name" && pwd); name=$(basename "$from") ;;
    *) from=$here/$name
       for part in devices examples; do [ -d "$here/$part/$name" ] && from=$here/$part/$name; done ;;
esac
[ -d "$from" ] || { echo "There is no device $name" >&2; exit 1; }
out=${2:-$made/$name.pbd}
mkdir -p "$(dirname "$out")"
out=$(cd "$(dirname "$out")" && pwd)/$(basename "$out")
if [ -f "$from/device.c" ]; then
    # Without -ffp-contract=off the last bits differ between computers that build it.
    "$cc" --target=wasm32 -std=c17 -O2 -Wall -Wextra -Wno-unused-function -ffreestanding -nostdlib -ffp-contract=off -mbulk-memory \
        -Wl,--no-entry -Wl,--strip-all -Wl,-z,stack-size=65536 -Wl,--stack-first -o "$out" "$from/device.c"
else
    command -v blood >/dev/null || { echo "blood is missing: https://github.com/anomalyco/blood. A device in C doesn't need it" >&2; exit 1; }
    (cd "$from" && BLOOD_CC=$cc blood build . --release --lto full --target wasm32 --emit cdylib -o "$out")
fi
chmod 644 "$out"
echo "$out"
