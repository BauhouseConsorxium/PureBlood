#!/bin/sh
# Builds build/web/PureBlood, a folder for any web server. Needs blood, clang with wasm32 in BLOOD_CC, wasm-ld and python3,
# and ffmpeg for a smaller download.
# With --library, all recordings and photos of ../library/SonicLab come along, and not only those of the first desk and the talempong.
set -eu
cd "$(dirname "$0")/.."
root=$(cd .. && pwd)
[ -x "$root/.toolchain/bin/blood" ] && PATH="$root/.toolchain/bin:$PATH"
[ -x "$root/.toolchain/lld/bin/wasm-ld" ] && PATH="$PATH:$root/.toolchain/lld/bin"
[ -z "${BLOOD_CC-}" ] && [ -x "$root/.toolchain/clang/bin/clang" ] && export BLOOD_CC="$root/.toolchain/clang/bin/clang"
out=build/web
mkdir -p "$out/PureBlood"

# The program speaks of the Mac and its folders. This is a copy of it with the words for a browser; app/ stays as it is.
rm -rf "$out/src"
mkdir -p "$out/src/manticore"
cp -R ../workspace.blood ../pd-blood "$out/src/"
cp -R app package.blood "$out/src/manticore/"
perl -pi -e "s/CMD Z/CTRL Z/g; s/Cmd Z/Ctrl Z/g; s/MACOS REFUSED/THE BROWSER REFUSED/; s/input of your Mac/input of your computer/; s/FROM THE FOLDER MANTICORE IN YOUR MUSIC\./KEPT IN THIS BROWSER./; s/ISN'T IN THE FOLDER MANTICORE\/CARTRIDGES IN MUSIC/ISN'T KEPT IN THIS BROWSER/; s/Opens Music\/Manticore\/Library in the Finder\. Folders with sounds go there/Only the program for the Mac or Linux can open this folder/" \
    "$out"/src/manticore/app/*.blood
(cd "$out/src/manticore" && blood build . --release --lto full --target wasm32 --emit cdylib -o ../../PureBlood/pureblood.wasm)

cp web/index.html LICENSE-CLOUDS.txt ../pd-blood/LICENSE-PD.txt "$out/PureBlood/"
# The page, the audio thread and the worker that tries guest devices out each run guests, and none can load a second file.
for name in host sound trial; do cat web/guest.js "web/$name.js" > "$out/PureBlood/$name.js"; done
# The example of a guest device, for dropping on the desk.
guests/build.sh warm "$out/PureBlood/warm.pbd"
python3 web/sounds.py "$out/PureBlood/Library" "$@"
echo "$out/PureBlood"
