#!/bin/sh
set -eu

repo_root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
default_build_dir="$repo_root/build/desktop-regression"
if [ "$(uname -s)" = Darwin ]; then default_build_dir="$default_build_dir.noindex"; fi
build_dir=${INKMATE_BUILD_DIR:-"$default_build_dir"}
ocr_python=${INKMATE_OCR_PYTHON:-python3}

cmake -S "$repo_root/prototype/desktop" -B "$build_dir" \
  -DBUILD_TESTING=ON \
  -DCMAKE_BUILD_TYPE=Release \
  -DINKMATE_OCR_PYTHON="$ocr_python"
cmake --build "$build_dir" --config Release
QT_QPA_PLATFORM=offscreen ctest --test-dir "$build_dir" -C Release --output-on-failure
