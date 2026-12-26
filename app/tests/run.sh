#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
mkdir -p app/build
xcrun clang -c cli/shim.c -o app/build/test-shim.o
xcrun swiftc -import-objc-header cli/config.h app/Engine.swift app/tests/Config.swift app/build/test-shim.o -o app/build/config-tests
app/build/config-tests
