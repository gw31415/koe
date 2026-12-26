#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
cli/build.sh
driver/build.sh
app=app/build/Koe.app
rm -rf "$app"
mkdir -p "$app"/Contents/{MacOS,Helpers,Resources}
cp app/Info.plist "$app/Contents/"
xcrun swift app/icon/make.swift
iconutil -c icns app/build/Koe.iconset -o "$app/Contents/Resources/Koe.icns"
cp cli/build/koe "$app/Contents/Helpers/"
ditto driver/build/Koe.driver "$app/Contents/Resources/Koe.driver"
xcrun clang -mmacosx-version-min=15.0 -O2 -c cli/shim.c -o app/build/shim.o
xcrun swiftc -target arm64-apple-macos15.0 -O -import-objc-header cli/config.h app/*.swift app/build/shim.o -o "$app/Contents/MacOS/Koe"
codesign --force --sign "Developer ID Application" --options runtime --timestamp "$app/Contents/Resources/Koe.driver"
for item in "$app/Contents/Helpers/koe" "$app"; do
  codesign --force --sign "Developer ID Application" --options runtime --timestamp --entitlements app/Audio.entitlements "$item"
  codesign -d --entitlements - --xml "$item" 2>/dev/null | /usr/bin/python3 -c 'import plistlib, sys; sys.exit(plistlib.loads(sys.stdin.buffer.read()).get("com.apple.security.device.audio-input") is not True)'
done
codesign --verify --deep --strict "$app"
ditto -c -k --keepParent "$app" app/build/Koe.zip
