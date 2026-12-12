#!/bin/sh
set -eu

case "$#:${1:-}" in
    0:)
        case "$(uname -s)" in
            Darwin)
                app=/Applications/InkMatePrototype.app
                if [ -x "$app/Contents/MacOS/InkMatePrototype" ]; then
                    exec /usr/bin/open "$app"
                fi ;;
            Linux)
                if [ -x /usr/bin/inkmate ]; then exec /usr/bin/inkmate; fi ;;
            MINGW*|MSYS*|CYGWIN*)
                exec powershell.exe -NoProfile -Command '
                    $link = Join-Path ([Environment]::GetFolderPath("Programs")) "InkMate.lnk"
                    if (Test-Path -LiteralPath $link) { Invoke-Item -LiteralPath $link }
                    else { Write-Error "Install the InkMate preview first."; exit 1 }'
                ;;
        esac
        echo "请先从项目 Releases 安装当前试用版，再从系统应用列表打开墨伴。" >&2
        exit 1 ;;
    1:--dev) ;;
    *) echo "用法: $0 [--dev]" >&2; exit 2 ;;
esac

cd "$(dirname "$0")"
build="${TMPDIR:-/tmp}/inkmate-qt-prototype"
if [ "$(uname -s)" = Darwin ]; then build="$build.noindex"; fi
cmake -S . -B "$build" -DCMAKE_BUILD_TYPE=Release
cmake --build "$build" --config Release
if [ "$(uname)" = Darwin ]; then
    exec open "$build/InkMatePrototype.app"
fi
exec "$build/InkMatePrototype"
