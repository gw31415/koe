#!/bin/sh
# Run before signing the containing application.
set -eu
app=${1:?Koe.app path required}
lib="$app/Contents/Frameworks/AudioNode.dylib"
plist="$app/Contents/Info.plist"
cp "$(dirname "$0")/../monitor/build/AudioNode.dylib" "$lib"
codesign --force --sign "Developer ID Application" --identifier dev.amas.koe.AudioNode \
  --options runtime "${2:---timestamp}" "$lib"
digest=$(shasum -a 256 "$lib" | awk '{print $1}')
plutil -insert AudioNodeProvider -json '{
  "ABIVersion":1, "Kind":"Effect", "NodeID":"Koe_UID", "DeviceUID":"Koe_UID",
  "DriverBundleID":"dev.amas.koe.driver", "ParameterSelector":"ac01"
}' "$plist"
plutil -insert AudioNodeProvider.LibrarySHA256 -string "$digest" "$plist"
