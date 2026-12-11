#!/bin/sh
set -eu

if [ "$#" -ne 1 ]; then
  printf 'usage: %s /path/to/installed/InkMatePrototype[.app/Contents/MacOS/InkMatePrototype]\n' "$0" >&2
  exit 2
fi

app_executable=$1
if [ -d "$app_executable" ]; then
  app_executable="$app_executable/Contents/MacOS/InkMatePrototype"
fi
if [ ! -x "$app_executable" ]; then
  printf 'installed InkMate executable is not runnable: %s\n' "$app_executable" >&2
  exit 2
fi

profile=$(mktemp -d "${TMPDIR:-/tmp}/inkmate-classroom-smoke.XXXXXX")
trap 'rm -rf "$profile"' EXIT HUP INT TERM
mkdir -p "$profile/home" "$profile/cache" "$profile/config" "$profile/data"
HOME="$profile/home" \
XDG_CACHE_HOME="$profile/cache" \
XDG_CONFIG_HOME="$profile/config" \
XDG_DATA_HOME="$profile/data" \
QT_QPA_PLATFORM=offscreen \
INKMATE_REQUIRE_BUNDLED_OCR=1 \
"$app_executable" --verify-classroom-notebook
