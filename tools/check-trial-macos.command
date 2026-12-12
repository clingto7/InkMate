#!/bin/sh
# Read-only acceptance check for the Mac used for handwriting trials.
set -eu
if [ "$(uname -s)" != Darwin ] || [ "$#" -ne 1 ]; then
    echo "用法：在试用 Mac 上运行 $0 <本轮发布标签>" >&2
    exit 2
fi
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
app=/Applications/InkMatePrototype.app
tag=$1
commit=$(git -C "$root" rev-parse --verify "refs/tags/$tag^{commit}")
short=$(printf '%.12s' "$commit")
version=$("$app/Contents/MacOS/InkMatePrototype" --build-info)
if [ "$version" != "InkMate ${tag#v} | preview | commit $short" ]; then
    echo "已安装 $version，与本轮 $tag ($short) 不符。" >&2
    exit 1
fi
registered=$(/usr/bin/osascript -l JavaScript -e 'ObjC.import("AppKit"); $.NSWorkspace.sharedWorkspace.URLsForApplicationsWithBundleIdentifier("org.inkmate.desktop").js.map(u => u.path.js).join("\n")')
matches=$(/usr/bin/mdfind 'kMDItemContentType == "com.apple.application-bundle" && (kMDItemCFBundleIdentifier == "org.inkmate.desktop" || kMDItemFSName == "*InkMate*"cd || kMDItemFSName == "*墨伴*"cd || kMDItemDisplayName == "*InkMate*"cd || kMDItemDisplayName == "*墨伴*"cd)')
if [ "$registered" != "$app" ] || [ "$matches" != "$app" ]; then
    printf '系统登记：\n%s\nSpotlight 应用结果：\n%s\n' "$registered" "$matches" >&2
    exit 1
fi
other=$(/bin/ps -axo comm= | /usr/bin/awk -v expected="$app/Contents/MacOS/InkMatePrototype" '/\/Contents\/MacOS\/InkMatePrototype$/ && $0 != expected')
if [ -n "$other" ]; then echo "另有试用程序在运行：$other" >&2; exit 1; fi
printf '%s\n%s\n' "$app" "$version"
