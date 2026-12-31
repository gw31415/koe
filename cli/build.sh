#!/bin/sh
# cli/build/koe と、遅れを測る cli/measure/build/koe-measure を組み立てる。
set -eu
cd "$(dirname "$0")"

nice -n 10 blood build koe.main --release --opt z --lto full -o build/koe
if test "${1:-}" != --app; then
    (cd measure && nice -n 10 blood build koe.measure.main --release -o build/koe-measure)
fi
echo "$PWD/build/koe"
