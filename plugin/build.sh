#!/bin/sh
set -eu
cd "$(dirname "$0")"
(cd sdk && shasum -a 256 -cs ../sdk.sha256)
test "$(uname -m)" = arm64
case ${1:-internal} in
  internal) dir=build; id=dev.amas.koe.clap; set -- ;;
  external) dir=build/external; id=dev.amas.koe.external; set -- -DKOE_EXTERNAL ;;
  *) echo "usage: $0 [internal|external]" >&2; exit 2 ;;
esac
contents=$dir/Koe.clap/Contents
mkdir -p "$contents/MacOS" "$contents/Resources"
cp sdk/LICENSE "$contents/Resources/CLAP-LICENSE.txt"
version=$(plutil -extract CFBundleShortVersionString raw ../app/Info.plist)
info=$contents/Info.plist
plutil -create xml1 "$info"
plutil -insert CFBundleIdentifier -string "$id" "$info"
plutil -insert CFBundleExecutable -string Koe "$info"
plutil -insert CFBundleName -string Koe "$info"
plutil -insert CFBundlePackageType -string BNDL "$info"
plutil -insert CFBundleVersion -string "$version" "$info"
plutil -insert CFBundleShortVersionString -string "$version" "$info"
plutil -insert LSMinimumSystemVersion -string 15.0 "$info"
if test "$dir" = build/external; then
  plutil -insert CLAPDescriptors -json "[\"$id\"]" "$info"
fi
nice -n 10 blood build koe_monitor --release --opt 2 --lto full --emit staticlib --emit-header "$dir/monitor.h" -o "$dir/libmonitor.a"
xcrun clang -arch arm64 -mmacosx-version-min=15.0 -bundle -O3 -Wall -Wextra -Werror \
  "$@" -DKOE_VERSION="\"$version\"" -I"$dir" plugin.c "$dir/libmonitor.a" \
  -Wl,-x,-dead_strip -Wl,-exported_symbol,_clap_entry -o "$contents/MacOS/Koe"
