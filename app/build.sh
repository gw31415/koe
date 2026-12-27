#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
cli/build.sh
driver/build.sh
monitor/build.sh
app=app/build/Koe.app
rm -rf "$app"
mkdir -p "$app"/Contents/{MacOS,Helpers,Resources,Frameworks}
cp app/Info.plist "$app/Contents/"
lib="$app/Contents/Frameworks/AudioMonitor.dylib"
cp monitor/build/AudioMonitor.dylib "$lib"
codesign --force --sign "Developer ID Application" --identifier dev.amas.koe.AudioMonitor --options runtime --timestamp "$lib"
app/sign-ui.sh "$app"
digest=$(shasum -a 256 "$lib" | awk '{print $1}')
plutil -insert AudioMonitorProvider.LibrarySHA256 -string "$digest" "$app/Contents/Info.plist"
app/sign-node.sh "$app"
xcrun swift app/icon/make.swift
iconutil -c icns app/build/Koe.iconset -o "$app/Contents/Resources/Koe.icns"
cp cli/build/koe "$app/Contents/Helpers/"
ditto driver/build/Koe.driver "$app/Contents/Resources/Koe.driver"
xcrun clang -mmacosx-version-min=15.0 -O2 -c cli/shim.c -o app/build/shim.o
xcrun swiftc -target arm64-apple-macos15.0 -O -import-objc-header cli/config.h app/*.swift app/build/shim.o -o "$app/Contents/MacOS/Koe"
codesign --force --sign "Developer ID Application" --options runtime --timestamp "$app/Contents/Resources/Koe.driver"
for item in "$app/Contents/Helpers/koe" "$app"; do
  codesign --force --sign "Developer ID Application" --options runtime --timestamp "$item"
done
codesign --verify --deep --strict "$app"
ditto -c -k --keepParent "$app" app/build/Koe.zip
