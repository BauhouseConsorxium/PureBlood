#!/bin/sh
# Builds a guest device that is written in Blood: guests/build.sh NAME [FILE] makes build/guests/NAME.pbd of the folder NAME.
# Needs blood, clang with wasm32 in BLOOD_CC, and wasm-ld. docs/guest-devices.md says what a device has to have.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
[ -x "$root/.toolchain/bin/blood" ] && PATH="$root/.toolchain/bin:$PATH"
[ -x "$root/.toolchain/lld/bin/wasm-ld" ] && PATH="$PATH:$root/.toolchain/lld/bin"
[ -z "${BLOOD_CC-}" ] && [ -x "$root/.toolchain/clang/bin/clang" ] && export BLOOD_CC="$root/.toolchain/clang/bin/clang"
name=${1:?which device: the name of a folder beside this script}
out=${2:-$here/../build/guests/$name.pbd}
mkdir -p "$(dirname "$out")"
case $out in /*) ;; *) out=$PWD/$out ;; esac
(cd "$here/$name" && blood build . --release --lto full --target wasm32 --emit cdylib -o "$out")
chmod 644 "$out"
echo "$out"
