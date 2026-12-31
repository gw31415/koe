#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
mkdir -p app/build
swift=(xcrun swiftc -package-name Koe -import-objc-header cli/config.h app/Engine.swift app/Router.swift)
xcrun clang -c cli/shim.c -o app/build/test-shim.o
"${swift[@]}" app/Handoff.swift app/tests/Config.swift app/build/test-shim.o -o app/build/config-tests
app/build/config-tests
"${swift[@]}" app/tests/Control.swift app/build/test-shim.o -o app/build/control-tests
python3 app/tests/control.py "$PWD/app/build/control-tests"
if [[ -n ${KOE_TEST_APP:-} ]]; then
    KOE_TEST_APP=$(cd "$KOE_TEST_APP" && pwd)
    python3 app/tests/launch.py "$KOE_TEST_APP"
    python3 app/tests/provider.py "$KOE_TEST_APP"
    xcrun clang -fobjc-arc -framework AppKit app/tests/Embedded.m -o app/build/embedded-tests
    # Snapshot files belong in the build directory, never the repo root.
    mkdir -p app/build/test-images
    root="$PWD"
    (cd app/build/test-images && python3 "$root/app/tests/embedded.py" "$root/app/build/embedded-tests" "$KOE_TEST_APP/Contents/Frameworks/KoeUI.dylib")
fi
