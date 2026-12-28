#!/bin/bash
# No audio devices or user settings are accessed.
set -euo pipefail
cd "$(dirname "$0")/../.."
app=${1:-"$PWD/app/build/Koe.app"}
plist="$app/Contents/Info.plist"
bundle="$app/Contents/PlugIns/Koe.clap"
bin="$bundle/Contents/MacOS/Koe"
codesign --verify --deep --strict "$app"
codesign --verify --strict -R='identifier "dev.amas.koe.clap" and anchor apple generic and certificate leaf[subject.OU] = "P5X9736J6B"' "$bundle"
test "$(plutil -extract CLAPProvider.LibrarySHA256 raw "$plist")" = "$(shasum -a 256 "$bin" | awk '{print $1}')"
test "$(plutil -extract CLAPProvider.PluginID raw "$plist")" = dev.amas.koe.clap
test "$(nm -gjU "$bin")" = _clap_entry
test "$(find "$app/Contents/Frameworks" -type f -name '*.dylib' -exec basename {} \;)" = KoeUI.dylib
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
xcrun clang -std=c11 -Wall -Wextra -Werror -O2 plugin/tests/test.c -o "$tmp/test"
"$tmp/test" "$bin" ${KOE_FIXTURE:+"$KOE_FIXTURE"}
xcrun clang -O2 -Wall -Wextra -Wno-four-char-constants -Wno-multichar -Wno-nonnull \
  driver/tests/host.c -framework CoreFoundation -o "$tmp/host"
"$tmp/host" "$app/Contents/Resources/Koe.driver" clap "$bin"
