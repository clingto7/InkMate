#!/bin/sh
set -eu
cd "$(dirname "$0")"
build="${TMPDIR:-/tmp}/inkmate-qt-prototype"
cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$build" --config Release
if [ "$(uname)" = Darwin ]; then
    exec open "$build/InkMatePrototype.app"
fi
exec "$build/InkMatePrototype"
