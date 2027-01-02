#!/bin/sh
# Builds build/linux/PureBlood for this computer. Needs blood, a C compiler and SDL2; the program itself needs ffmpeg and zenity.
# The first time it also needs curl and the network, to fetch Wasmtime for guest devices.
# blood and the headers of SDL2 may also lie in .toolchain, for whoever can't install them: bin/blood and sdl/usr/include.
set -eu
cd "$(dirname "$0")/.."
root=$(cd .. && pwd)
[ -x "$root/.toolchain/bin/blood" ] && PATH="$root/.toolchain/bin:$PATH"
out=build/linux
mkdir -p "$out/PureBlood"

# The program speaks of the Mac and its keys. This is a copy of it with the words for Linux; app/ stays as it is.
rm -rf "$out/src"
mkdir -p "$out/src/manticore"
cp -R ../workspace.blood ../pd-blood "$out/src/"
cp -R app package.blood "$out/src/manticore/"
sed -i -e 's/CMD Z/CTRL Z/g' -e 's/Cmd Z/Ctrl Z/g' -e 's/MACOS REFUSED/LINUX REFUSED/' -e 's/input of your Mac/input of your computer/' -e 's/in the Finder/in the file manager/' \
    "$out"/src/manticore/app/*.blood
[ "${1-}" = --source ] && exit
(cd "$out/src/manticore" && blood build . --release --emit staticlib --emit-header ../../manticore.h -o ../../libmanticore.a)

if pkg-config --exists sdl2 2>/dev/null; then sdl="$(pkg-config --cflags --libs sdl2)"
else sdl="-I$root/.toolchain/sdl/usr/include/SDL2 -I$root/.toolchain/sdl/usr/include -I$root/.toolchain/sdl/usr/include/$(cc -dumpmachine) -l:libSDL2-2.0.so.0"; fi
# Wasmtime runs guest devices. It is fetched once; see native/wasmtime.sh.
wasmtime=$(sh native/wasmtime.sh)
# shellcheck disable=SC2086
cc -O2 -std=gnu17 -Wall -ffunction-sections -I"$out" -I"$wasmtime/include" linux/host.c native/guest.c "$out/libmanticore.a" "$wasmtime/lib/libwasmtime.a" \
    -Wl,--gc-sections $sdl -lm -lpthread -ldl -o "$out/PureBlood/PureBlood"

cp LICENSE-CLOUDS.txt ../pd-blood/LICENSE-PD.txt "$out/PureBlood/"
cp "$wasmtime/LICENSE" "$out/PureBlood/LICENSE-WASMTIME.txt"
# The recordings that the first desk plays, with the words of the library about who made them.
rm -rf "$out/PureBlood/Library"
sed -n 's/^ *sound [0-9 ]*lib //p' app/starter.blood | while read -r name; do
    mkdir -p "$out/PureBlood/Library/$(dirname "$name")"
    cp "../library/$name" "$out/PureBlood/Library/$name"
done
sed '/^group /,$d' ../library/SonicLab/library.txt > "$out/PureBlood/Library/SonicLab/CREDITS.txt"
for program in ffmpeg zenity; do command -v $program >/dev/null || echo "warning: install $program, which PureBlood uses" >&2; done
echo "$out/PureBlood/PureBlood"
