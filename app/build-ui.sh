#!/bin/bash
set -euo pipefail
dest=${1:?output dylib path required}
[[ $dest == /* ]] || dest="$PWD/$dest"
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
xcrun clang -arch arm64 -mmacosx-version-min=15.0 -O2 -c cli/shim.c -o "$tmp/shim.o"
xcrun swiftc -target arm64-apple-macos15.0 -O -D KOE_EMBEDDED -module-name KoeUI \
  -emit-library -Xlinker -install_name -Xlinker @rpath/KoeUI.dylib \
  -import-objc-header cli/config.h app/*.swift "$tmp/shim.o" -o "$dest"
