#!/bin/sh
set -eu
cd "$(dirname "$0")"
bundle=build/Koe.clap/Contents
mkdir -p "$bundle/MacOS" "$bundle/Resources"
cp sdk/LICENSE "$bundle/Resources/CLAP-LICENSE.txt"
version=$(plutil -extract CFBundleShortVersionString raw ../app/Info.plist)
plutil -create xml1 "$bundle/Info.plist"
plutil -insert CFBundleIdentifier -string dev.amas.koe.clap "$bundle/Info.plist"
plutil -insert CFBundleExecutable -string Koe "$bundle/Info.plist"
plutil -insert CFBundleName -string Koe "$bundle/Info.plist"
plutil -insert CFBundlePackageType -string BNDL "$bundle/Info.plist"
plutil -insert CFBundleVersion -string "$version" "$bundle/Info.plist"
plutil -insert CFBundleShortVersionString -string "$version" "$bundle/Info.plist"
nice -n 10 blood build koe_monitor --release --emit staticlib --emit-header build/monitor.h -o build/libmonitor.a
xcrun clang -mmacosx-version-min=15.0 -bundle -O3 -Wall -Wextra -Werror \
  -DKOE_VERSION="\"$version\"" -Ibuild plugin.c build/libmonitor.a \
  -Wl,-dead_strip -Wl,-exported_symbol,_clap_entry -o "$bundle/MacOS/Koe"
