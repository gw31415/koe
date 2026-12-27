#!/bin/sh
set -eu
cd "$(dirname "$0")"
mkdir -p build
nice -n 10 blood build koe_monitor --release --emit staticlib --emit-header build/monitor.h -o build/libmonitor.a
xcrun clang -mmacosx-version-min=15.0 -dynamiclib -O3 -Wall -Wextra -Werror \
  -Ibuild provider.c build/libmonitor.a -Wl,-dead_strip -Wl,-exported_symbol,'_audio_monitor_*' \
  -install_name @rpath/AudioMonitor.dylib -o build/AudioMonitor.dylib
./build-node.sh
