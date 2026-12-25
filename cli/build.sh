#!/bin/sh
# cli/build/koe と、遅れを測る cli/measure/build/koe-measure を組み立てる。
set -eu
cd "$(dirname "$0")"

nice -n 10 blood build koe.main --release -o build/koe
(cd measure && nice -n 10 blood build koe.measure.main --release -o build/koe-measure)
echo "$PWD/build/koe"
