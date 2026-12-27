#!/bin/sh
# app/build.sh のあとに実行する。音声デバイスは開かない。
set -eu
cd "$(dirname "$0")/../.."
app=${1:-"$PWD/app/build/Koe.app"}
lib="$app/Contents/Frameworks/AudioMonitor.dylib"
codesign --verify --deep --strict "$app"
test "$(plutil -extract AudioMonitorProvider.LibrarySHA256 raw "$app/Contents/Info.plist")" = "$(shasum -a 256 "$lib" | awk '{print $1}')"
node="$app/Contents/Frameworks/AudioNode.dylib"
test "$(plutil -extract AudioNodeProvider.LibrarySHA256 raw "$app/Contents/Info.plist")" = "$(shasum -a 256 "$node" | awk '{print $1}')"
codesign --verify --strict -R='identifier "dev.amas.koe.AudioNode" and anchor apple generic and certificate leaf[subject.OU] = "P5X9736J6B"' "$node"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
xcrun clang -std=c11 -Wall -Wextra -Werror -O2 monitor/tests/node.c -o "$tmp/node"
"$tmp/node" "$lib" "$node"
# Check the exact driver shipped with this app, even during a separate DSP build.
xcrun clang -O2 -Wall -Wextra -Wno-four-char-constants -Wno-multichar -Wno-nonnull \
  driver/tests/host.c -framework CoreFoundation -o "$tmp/host"
"$tmp/host" "$app/Contents/Resources/Koe.driver" monitor "$lib"
