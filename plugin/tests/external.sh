#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
bundle=build/external/Koe.clap
bin=$bundle/Contents/MacOS/Koe
codesign --verify --strict "$bundle"
test "$(nm -gjU "$bin")" = _clap_entry
for test in test external; do
    xcrun clang -std=c11 -Wall -Wextra -Werror -O2 -DKOE_EXTERNAL "tests/$test.c" -o "build/external/$test"
done
build/external/test "$bin"
build/external/external "$bin" build/Koe.clap/Contents/MacOS/Koe
