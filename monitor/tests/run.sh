#!/bin/sh
# app/build.sh のあとに実行する。音声デバイスは開かない。
set -eu
cd "$(dirname "$0")/../.."
app="$PWD/app/build/Koe.app"
lib="$app/Contents/Frameworks/AudioMonitor.dylib"
codesign --verify --deep --strict "$app"
test "$(plutil -extract AudioMonitorProvider.LibrarySHA256 raw "$app/Contents/Info.plist")" = "$(shasum -a 256 "$lib" | awk '{print $1}')"
driver/tests/run.sh monitor "$lib"
