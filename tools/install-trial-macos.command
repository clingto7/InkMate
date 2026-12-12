#!/usr/bin/env bash
# Builds and installs a self-contained InkMatePrototype.app (with bundled OCR runtime + tutor backend)
# into the single macOS trial location /Applications/InkMatePrototype.app.
set -euo pipefail

if [ "$(uname -s)" != Darwin ] || [ "$(uname -m)" != arm64 ]; then
    echo "仅支持 Apple Silicon macOS 本机试用打包。" >&2
    exit 2
fi

replace_running=0
if [ "${1:-}" = "--replace-running" ]; then
    replace_running=1
    shift
fi
if [ "$#" -ne 0 ]; then
    echo "用法：$0 [--replace-running]" >&2
    exit 2
fi

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
APP="/Applications/InkMatePrototype.app"
BUILD_DIR="/tmp/inkmate-trial-build.noindex"
STAGE_DIR="/tmp/inkmate-trial-stage.noindex"
BACKUP_APP="/tmp/inkmate-trial-backup.noindex/InkMatePrototype.app"
OCR_BACKUP="/tmp/inkmate-trial-ocr.noindex"

if [ ! -d "$APP/Contents/Resources/ocr-runtime/bin" ] && [ ! -d "$OCR_BACKUP/bin" ]; then
    echo "缺少已安装的随包 ocr-runtime（预期在 $APP/Contents/Resources/ocr-runtime）。" >&2
    exit 1
fi

running_pids=$(pgrep -f '/Applications/InkMatePrototype\.app/Contents/MacOS/InkMatePrototype$' || true)
if [ -n "$running_pids" ]; then
    if [ "$replace_running" -eq 1 ]; then
        echo "正在退出当前运行的 InkMatePrototype..."
        osascript -e 'tell application id "org.inkmate.desktop" to quit' >/dev/null 2>&1 || true
        for _ in $(seq 1 20); do
            if ! pgrep -f '/Applications/InkMatePrototype\.app/Contents/MacOS/InkMatePrototype$' >/dev/null 2>&1; then
                break
            fi
            sleep 0.25
        done
        if pgrep -f '/Applications/InkMatePrototype\.app/Contents/MacOS/InkMatePrototype$' >/dev/null 2>&1; then
            kill $running_pids >/dev/null 2>&1 || true
            sleep 1
        fi
    else
        echo "InkMatePrototype 正在运行，请先保存并退出，或使用 --replace-running。" >&2
        exit 1
    fi
fi

# Resolve version and commit exactly matching desktop CMake & release convention.
COMMIT_FULL=$(git -C "$ROOT" rev-parse HEAD)
COMMIT_SHORT=$(printf '%.12s' "$COMMIT_FULL")
EXACT_TAG=$(git -C "$ROOT" describe --tags --exact-match HEAD 2>/dev/null || true)
if [ -n "$EXACT_TAG" ]; then
    VERSION="${EXACT_TAG#v}"
else
    VERSION="0.1.0-preview+${COMMIT_SHORT}"
fi

echo "正在构建 InkMate ${VERSION} (${COMMIT_SHORT})..."
rm -rf "$BUILD_DIR" "$STAGE_DIR" "$OCR_BACKUP" "$(dirname "$BACKUP_APP")"

# Preserve verified self-contained ocr-runtime (cpython 3.11.14 + rapidocr + onnxruntime + pypdfium2).
mkdir -p "$OCR_BACKUP"
cp -a "$APP/Contents/Resources/ocr-runtime/." "$OCR_BACKUP/"

cmake -S "$ROOT/prototype/desktop" -B "$BUILD_DIR" \
    -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_TESTING=OFF \
    -DINKMATE_BUILD_CHANNEL=preview \
    -DINKMATE_BUILD_VERSION="$VERSION" \
    -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0

cmake --build "$BUILD_DIR" --config Release --parallel
cmake --install "$BUILD_DIR" --config Release --prefix "$STAGE_DIR"

STAGED_APP="$STAGE_DIR/InkMatePrototype.app"
mkdir -p "$STAGED_APP/Contents/Resources/ocr-runtime" "$STAGED_APP/Contents/Resources/tutor-backend"
cp -a "$OCR_BACKUP/." "$STAGED_APP/Contents/Resources/ocr-runtime/"

# Bundle FastAPI + SymPy tutor backend (code + curated knowledge cards only; never copy backend/.data secrets).
cp -a "$ROOT/backend/app" "$STAGED_APP/Contents/Resources/tutor-backend/app"
cp -a "$ROOT/backend/knowledge" "$STAGED_APP/Contents/Resources/tutor-backend/knowledge"
find "$STAGED_APP/Contents/Resources/tutor-backend" -type d -name '__pycache__' -exec rm -rf {} +

BUNDLED_PYTHON="$STAGED_APP/Contents/Resources/ocr-runtime/bin/python3"
BACKEND_SITE="$STAGED_APP/Contents/Resources/tutor-backend/site-packages"
echo "正在打包后端 Python 运行时依赖..."
uv pip install --target "$BACKEND_SITE" --python "$BUNDLED_PYTHON" \
    "fastapi>=0.115.0" "httpx>=0.28.0" "pydantic>=2.10.0" "rank-bm25>=0.2.2" "sympy>=1.14.0" "uvicorn[standard]>=0.32.0"

PYTHONPATH="$BACKEND_SITE:$STAGED_APP/Contents/Resources/tutor-backend" \
    "$BUNDLED_PYTHON" -c 'import fastapi, uvicorn, sympy, httpx, rank_bm25, app.main; print("tutor-backend imports ok")'

/usr/libexec/PlistBuddy -c 'Delete :LSMinimumSystemVersion' "$STAGED_APP/Contents/Info.plist" >/dev/null 2>&1 || true
/usr/libexec/PlistBuddy -c 'Add :LSMinimumSystemVersion string 14.0' "$STAGED_APP/Contents/Info.plist"

# Re-sign the complete bundle cleanly (matching macos-package.yml).
/usr/bin/codesign --force --deep --sign - "$STAGED_APP"
/usr/bin/codesign --verify --deep --strict "$STAGED_APP"

# Atomically replace single installation location /Applications/InkMatePrototype.app.
mkdir -p "$(dirname "$BACKUP_APP")"
if [ -d "$APP" ]; then
    mv "$APP" "$BACKUP_APP"
fi
mv "$STAGED_APP" "$APP"
rm -rf "$BUILD_DIR" "$STAGE_DIR" "$OCR_BACKUP" "$(dirname "$BACKUP_APP")"

# Refresh Launch Services registration for the updated bundle.
/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister -f "$APP" >/dev/null 2>&1 || true

ACTUAL_INFO=$("$APP/Contents/MacOS/InkMatePrototype" --build-info)
echo "已安装版本：$ACTUAL_INFO"
if [[ "$ACTUAL_INFO" != *"commit $COMMIT_SHORT"* ]]; then
    echo "安装校验失败：提交号不匹配 $COMMIT_SHORT" >&2
    exit 1
fi

echo "正在校验包内离线 OCR 自包含能力..."
"$APP/Contents/MacOS/InkMatePrototype" --verify-offline-ocr

registered=$(/usr/bin/osascript -l JavaScript -e 'ObjC.import("AppKit"); $.NSWorkspace.sharedWorkspace.URLsForApplicationsWithBundleIdentifier("org.inkmate.desktop").js.map(u => u.path.js).join("\n")')
matches=$(/usr/bin/mdfind 'kMDItemContentType == "com.apple.application-bundle" && (kMDItemCFBundleIdentifier == "org.inkmate.desktop" || kMDItemFSName == "*InkMate*"cd || kMDItemFSName == "*墨伴*"cd || kMDItemDisplayName == "*InkMate*"cd || kMDItemDisplayName == "*墨伴*"cd)')
echo "Launch Services: $registered"
echo "Spotlight: $matches"
if [ "$registered" != "$APP" ] || [ "$matches" != "$APP" ]; then
    echo "警告：系统登记或 Spotlight 存在多份 InkMate 应用，请检查。" >&2
    exit 1
fi
