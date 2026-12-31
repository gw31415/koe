#!/bin/sh
# Koe.driver を driver/build/ に組み立てて署名する。導入はしない。
set -eu
cd "$(dirname "$0")"

bundle=build/Koe.driver
rm -rf "$bundle"
mkdir -p "$bundle/Contents/MacOS"
nice -n 10 blood build koe_driver --release --opt 2 --lto full --emit cdylib -o "$bundle/Contents/MacOS/Koe"
cp Info.plist "$bundle/Contents/Info.plist"
plutil -lint "$bundle/Contents/Info.plist" >/dev/null
# blood build が隣に置くものは束の封印に入れない。
find "$bundle/Contents/MacOS" -mindepth 1 ! -name Koe -exec rm -rf {} +
codesign --force --sign "Developer ID Application" --options runtime --timestamp=none "$bundle"
codesign --verify --strict "$bundle"
echo "$PWD/$bundle"
