#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
mkdir -p app/build
xcrun clang -c cli/shim.c -o app/build/test-shim.o
xcrun swiftc -import-objc-header cli/config.h app/Engine.swift app/Router.swift app/Handoff.swift app/tests/Config.swift app/build/test-shim.o -o app/build/config-tests
app/build/config-tests
xcrun swiftc -import-objc-header cli/config.h app/Engine.swift app/Router.swift app/tests/Control.swift app/build/test-shim.o -o app/build/control-tests
python3 app/tests/control.py "$PWD/app/build/control-tests"
if [[ -n ${KOE_TEST_APP:-} ]]; then
    python3 app/tests/provider.py "$KOE_TEST_APP"
    xcrun clang -fobjc-arc -framework AppKit app/tests/Embedded.m -o app/build/embedded-tests
    python3 app/tests/embedded.py "$PWD/app/build/embedded-tests" "$KOE_TEST_APP/Contents/Frameworks/KoeUI.dylib"
fi
