#!/bin/sh
# driver/build.sh のあとに実行する。何も導入しない。
set -eu
cd "$(dirname "$0")/.."
nice -n 10 xcrun clang -O2 -Wall -Wextra -Wno-four-char-constants -Wno-multichar -Wno-nonnull tests/host.c -framework CoreFoundation -o build/host
# hardened runtime のホストは相対パスの dlopen を断る。
nice -n 10 build/host "$PWD/build/Koe.driver" "$@"
