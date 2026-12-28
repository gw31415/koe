#!/bin/sh
set -eu
cd "$(dirname "$0")"
(cd sdk && shasum -a 256 -cs ../sdk.sha256)
test "$(uname -m)" = arm64
dir=build/external
bundle=$dir/Koe.clap
contents=$bundle/Contents
mkdir -p "$contents/MacOS" "$contents/Resources"
cp sdk/LICENSE "$contents/Resources/CLAP-LICENSE.txt"
version=$(plutil -extract CFBundleShortVersionString raw ../app/Info.plist)
info=$contents/Info.plist
plutil -create xml1 "$info"
plutil -insert CFBundleIdentifier -string dev.amas.koe.external "$info"
plutil -insert CFBundleExecutable -string Koe "$info"
plutil -insert CFBundleName -string Koe "$info"
plutil -insert CFBundlePackageType -string BNDL "$info"
plutil -insert CFBundleVersion -string "$version" "$info"
plutil -insert CFBundleShortVersionString -string "$version" "$info"
plutil -insert LSMinimumSystemVersion -string 15.0 "$info"
plutil -insert CLAPDescriptors -json '["dev.amas.koe.external"]' "$info"
nice -n 10 blood build koe_monitor --release --emit staticlib --emit-header "$dir/monitor.h" -o "$dir/libmonitor.a"
xcrun clang -arch arm64 -mmacosx-version-min=15.0 -bundle -O3 -Wall -Wextra -Werror \
  -DKOE_EXTERNAL -DKOE_VERSION="\"$version\"" -I"$dir" plugin.c "$dir/libmonitor.a" \
  -Wl,-dead_strip -Wl,-exported_symbol,_clap_entry -o "$contents/MacOS/Koe"
if test -n "${KOE_SIGN_IDENTITY:-}"; then
  codesign --force --sign "$KOE_SIGN_IDENTITY" --options runtime --timestamp "$bundle"
else
  codesign --force -s - "$bundle"
fi
codesign --verify --strict "$bundle"
