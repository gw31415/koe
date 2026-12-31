#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
cli/build.sh --app
driver/build.sh
plugin/build.sh
app=app/build/Koe.app
rm -rf "$app"
mkdir -p "$app"/Contents/{MacOS,Helpers,Resources,Frameworks,PlugIns}
cp app/Info.plist "$app/Contents/"
plugin="$app/Contents/PlugIns/Koe.clap"
ditto plugin/build/Koe.clap "$plugin"
codesign --force --sign "Developer ID Application" --options runtime --timestamp "$plugin"
digest=$(shasum -a 256 "$plugin/Contents/MacOS/Koe" | awk '{print $1}')
plutil -insert CLAPProvider.LibrarySHA256 -string "$digest" "$app/Contents/Info.plist"
app/sign-ui.sh "$app"
xcrun swift app/icon/make.swift
iconutil -c icns app/build/Koe.iconset -o "$app/Contents/Resources/Koe.icns"
python3 app/icon/compress.py "$app/Contents/Resources/Koe.icns"
cp cli/build/koe "$app/Contents/Helpers/"
ditto driver/build/Koe.driver "$app/Contents/Resources/Koe.driver"
codesign --force --sign "Developer ID Application" --options runtime --timestamp "$app/Contents/Resources/Koe.driver"
for item in "$app/Contents/Helpers/koe" "$app"; do
  codesign --force --sign "Developer ID Application" --options runtime --timestamp "$item"
done
codesign --verify --deep --strict "$app"
plugin/tests/run.sh "$PWD/$app"
ditto -c -k --keepParent "$app" app/build/Koe.zip
