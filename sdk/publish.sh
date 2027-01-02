#!/bin/sh
# Writes the SDK into a checkout of its repository and pushes what has changed: sdk/publish.sh ADDRESS. `make publish-sdk` runs it.
set -eu
cd "$(dirname "$0")/.."
name=$(git log -1 --format=%an)
mail=$(git log -1 --format=%ae)
there=build/sdk-published
if [ -d "$there/.git" ]; then git -C "$there" pull -q --ff-only; else git clone -q "$1" "$there"; fi
python3 sdk/make.py "$there"
cd "$there"
git add -A
if git diff --cached --quiet; then echo "nothing has changed"; exit 0; fi
git -c user.name="$name" -c user.email="$mail" commit -q -m "${MESSAGE:-Update from PureBlood}"
git push -q origin HEAD:main
git log --oneline -1
