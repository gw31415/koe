#!/bin/sh
set -eu
cd "$(dirname "$0")"
./build.sh external
bundle=build/external/Koe.clap
if test -n "${KOE_SIGN_IDENTITY:-}"; then
  codesign --force --sign "$KOE_SIGN_IDENTITY" --options runtime --timestamp "$bundle"
else
  codesign --force -s - "$bundle"
fi
codesign --verify --strict "$bundle"
