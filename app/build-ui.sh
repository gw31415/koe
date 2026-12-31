#!/bin/bash
set -euo pipefail
dest=${1:?output dylib path required}
[[ $dest == /* ]] || dest="$PWD/$dest"
exe=${2:-}
if [[ -n $exe && $exe != /* ]]; then exe="$PWD/$exe"; fi
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
xcrun clang -arch arm64 -mmacosx-version-min=15.0 -Oz -c cli/shim.c -o "$tmp/shim.o"
swift=(xcrun swiftc -target arm64-apple-macos15.0 -Osize -whole-module-optimization -package-name Koe -Xlinker -dead_strip -Xlinker -x)
"${swift[@]}" -module-name KoeUI -emit-module-path "$tmp/KoeUI.swiftmodule" \
  -emit-library -Xlinker -install_name -Xlinker @rpath/KoeUI.dylib \
  -import-objc-header cli/config.h app/{Panel,Embedded,Engine,Router}.swift "$tmp/shim.o" -o "$dest"
if [[ -n $exe ]]; then
  "${swift[@]}" -I "$tmp" app/{Koe,Handoff}.swift "$dest" \
    -Xlinker -rpath -Xlinker @executable_path/../Frameworks -o "$exe"
fi
