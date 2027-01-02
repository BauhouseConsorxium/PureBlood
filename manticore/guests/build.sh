#!/bin/sh
# Builds a guest device: guests/build.sh NAME [FILE] makes build/guests/NAME.pbd of the folder NAME, which can also be a path.
# A folder with device.c is C and needs clang with wasm32 in PBD_CC or BLOOD_CC, and wasm-ld. Every other folder is Blood, and
# needs blood besides. docs/guest-devices.md says what a device has to have.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
[ -x "$root/.toolchain/bin/blood" ] && PATH="$root/.toolchain/bin:$PATH"
[ -x "$root/.toolchain/lld/bin/wasm-ld" ] && PATH="$PATH:$root/.toolchain/lld/bin"
[ -z "${BLOOD_CC-}" ] && [ -x "$root/.toolchain/clang/bin/clang" ] && export BLOOD_CC="$root/.toolchain/clang/bin/clang"
name=${1:?which device: the name of a folder beside this script, or a path}
case $name in */*) from=$(cd "$name" && pwd); name=$(basename "$from") ;; *) from=$here/$name ;; esac
out=${2:-$here/../build/guests/$name.pbd}
mkdir -p "$(dirname "$out")"
case $out in /*) ;; *) out=$PWD/$out ;; esac
if [ -f "$from/device.c" ]; then
    # Without -ffp-contract=off the last bits differ between computers that build it.
    "${PBD_CC:-${BLOOD_CC:-clang}}" --target=wasm32 -std=c17 -O2 -Wall -Wextra -Wno-unused-function -ffreestanding -nostdlib -ffp-contract=off -mbulk-memory \
        -Wl,--no-entry -Wl,--strip-all -Wl,-z,stack-size=65536 -Wl,--stack-first -o "$out" "$from/device.c"
else
    (cd "$from" && blood build . --release --lto full --target wasm32 --emit cdylib -o "$out")
fi
chmod 644 "$out"
echo "$out"
