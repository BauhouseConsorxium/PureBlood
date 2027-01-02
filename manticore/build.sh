#!/bin/sh
# Builds build/PureBlood.app for this Mac. Needs blood, and clang for it in BLOOD_CC. The first time it also needs the
# network, to fetch Wasmtime.
set -eu
cd "$(dirname "$0")"
app=build/PureBlood.app/Contents
mkdir -p "$app/MacOS"
blood build manticore --release --emit staticlib --emit-header build/manticore.h -o build/libmanticore.a
# Wasmtime runs guest devices. It is fetched once; see native/wasmtime.sh.
wasmtime=$(sh native/wasmtime.sh)
/usr/bin/clang -O2 -fobjc-arc -Wall -mmacosx-version-min=15.0 -Ibuild -I"$wasmtime/include" mac/host.m native/guest.c build/libmanticore.a \
    "$wasmtime/lib/libwasmtime.a" -Wl,-dead_strip \
    -framework Cocoa -framework QuartzCore -framework IOSurface -framework AudioToolbox -framework AVFoundation -framework UniformTypeIdentifiers -o "$app/MacOS/PureBlood"
mkdir -p "$app/Resources"
cp LICENSE-CLOUDS.txt ../pd-blood/LICENSE-PD.txt "$app/Resources/"
cp "$wasmtime/LICENSE" "$app/Resources/LICENSE-WASMTIME.txt"
# The recordings that the first desk plays, with the words of the library about who made them.
rm -rf "$app/Resources/Library"
sed -n 's/^ *sound [0-9 ]*lib //p' app/starter.blood | while read -r name; do
    mkdir -p "$app/Resources/Library/$(dirname "$name")"
    cp "../library/$name" "$app/Resources/Library/$name"
done
sed '/^group /,$d' ../library/SonicLab/library.txt > "$app/Resources/Library/SonicLab/CREDITS.txt"
cp mac/Info.plist "$app/Info.plist"
codesign --force --sign - build/PureBlood.app
echo build/PureBlood.app
