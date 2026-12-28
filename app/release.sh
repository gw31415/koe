#!/bin/bash
# Run after app/build.sh with the name of a notarytool keychain profile.
set -euo pipefail
cd "$(dirname "$0")/build"
../../plugin/tests/run.sh "$PWD/Koe.app"
xcrun notarytool submit Koe.zip --keychain-profile "${1:?keychain profile required}" --wait
xcrun stapler staple Koe.app
xcrun stapler validate Koe.app
spctl --assess --type execute --verbose Koe.app
rm -rf package
mkdir package
ditto Koe.app package/Koe.app
ditto Koe.app/Contents/Resources/Koe.driver package/Koe.driver
ditto -c -k package Koe-macos-arm64.zip
shasum -a 256 Koe-macos-arm64.zip
