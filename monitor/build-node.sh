#!/bin/sh
set -eu
cd "$(dirname "$0")"
xcrun clang -mmacosx-version-min=15.0 -dynamiclib -O3 -Wall -Wextra -Werror \
  -Ibuild node.c build/libmonitor.a -Wl,-dead_strip -Wl,-exported_symbol,_audio_node_get_api \
  -install_name @rpath/AudioNode.dylib -o build/AudioNode.dylib
