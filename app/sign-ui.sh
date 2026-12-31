#!/bin/bash
# Run before signing the containing application.
set -euo pipefail
app=${1:?Koe.app path required}
lib="$app/Contents/Frameworks/KoeUI.dylib"
plist="$app/Contents/Info.plist"
manifest="$app/Contents/Resources/AudioRouterDeviceProvider.json"
"$(dirname "$0")/build-ui.sh" "$lib" "$app/Contents/MacOS/Koe"
codesign --force --sign "Developer ID Application" --identifier dev.amas.koe.KoeUI \
  --options runtime "${2:---timestamp}" "$lib"
cp "$(dirname "$0")/AudioRouterDeviceProvider.json" "$manifest"
digest() { shasum -a 256 "$1" | awk '{print $1}'; }
root=$(cd "$(dirname "$0")/.." && pwd)
helper="$app/Contents/Helpers/AudioRouterDeviceProvider"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
xcrun clang -arch arm64 -mmacosx-version-min=15.0 -O2 -c "$root/cli/shim.c" -o "$tmp/shim.o"
xcrun swiftc -target arm64-apple-macos15.0 -Osize -whole-module-optimization -Xlinker -x -Xlinker -dead_strip -import-objc-header "$root/cli/config.h" \
  "$root/app/provider/main.swift" "$tmp/shim.o" -o "$helper"
codesign --force --sign "Developer ID Application" --identifier dev.amas.koe.AudioRouterDeviceProvider \
  --options runtime "${2:---timestamp}" "$helper"
plutil -replace helperSHA256 -string "$(digest "$helper")" "$manifest"
plutil -convert json "$manifest"
plutil -replace AudioDeviceOptions -json '{
  "ABIVersion":1, "Library":"KoeUI.dylib", "Identifier":"dev.amas.koe.KoeUI",
  "SymbolPrefix":"audio_device_ui",
  "ManagerContentSize":{"Width":320,"Height":198},
  "PreferredContentSize":{"Width":320,"Height":198},
  "MinimumContentSize":{"Width":320,"Height":198}
}' "$plist"
plutil -insert AudioDeviceOptions.LibrarySHA256 -string "$(digest "$lib")" "$plist"
plutil -replace AudioRouterDeviceProviderSHA256 -string "$(digest "$manifest")" "$plist"
