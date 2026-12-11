# macOS Apple Silicon package validation

The macOS ARM64 workflow builds and uploads a versioned DMG in `build-upload`, then validates only that artifact in `validate-installed-dmg` on a fresh `macos-15` runner. The validation job does not check out the repository or install Qt, Python, or build tools. It copies the app from the DMG to a private runner home before launching it.

## Recorded runtime and evidence

The bundled OCR runtime is CPython 3.11.14, RapidOCR 3.10.1, ONNX Runtime 1.32.0, and the dependency versions pinned with hashes in [`requirements-macos-arm64.lock`](../../prototype/desktop/requirements-macos-arm64.lock). The app bundle includes Qt 6.8.3 and its packaged plugins. After adding all runtime files, the build ad-hoc signs the complete bundle and verifies it in strict mode before making the DMG. The validation job verifies that signature again after copying the app out of the DMG, checks the executable architecture with `lipo -archs`, and requires the installed app's reported version and 12-character commit to match the build job outputs. It records the DMG SHA-256, runner macOS version and host architecture, signature details, and installed-app OCR evidence. This ad-hoc signature supports integrity verification for normal DMG copy-and-launch. Developer ID signing and notarization are separate release work.

`--verify-offline-ocr` opens a normal app window, creates a blank independent notebook, connects to the app's local context socket, and simulates a handwritten sample. It succeeds only when a nonempty OCR line references the active unfinished stroke and the OCR and canvas revisions match. This is evidence of a genuine midstroke transcription update through the installed package's OCR worker, rather than a startup or model-load check.

## Scope and limits

The clean install check records the actual `sw_vers` product version and host architecture in the OCR evidence. The workflow requires macOS major version 15 or newer and Apple Silicon `arm64`, so runner security updates do not require a patch-version edit. The lowest recorded passing system is macOS 15.8.2 arm64. This does not establish macOS 14 compatibility, which remains the app's declared deployment target. The workflow denies outbound and inbound remote-IP networking in the installed-app process tree, while allowing loopback networking and local IPC. A sandboxed public-IP probe verifies that remote access is blocked. The app is copied from the DMG while the same network-denied profile is active, then launched with an empty environment and a private HOME. The sandbox denies reads from Xcode/CommandLineTools, hosted tool caches, Homebrew, build workspace, external Python locations and runner model/cache directories.

The runner sandbox and clean HOME establish isolation from common development tools and caches on that hosted image. They are not a separate physical Mac, do not test a real pen tablet or pressure input, and do not prove compatibility with every user's machine. Normal DMG copy-and-launch remains the installation path; the app bundle is versioned and its signature is verified before and after transfer.

## Install and verify

Open the downloaded DMG, drag InkMatePrototype.app into Applications, eject the disk image, and open the installed app. The preview uses an ad-hoc signature. On a Mac where Gatekeeper requires explicit approval for this trusted preview, use Privacy & Security → Open Anyway.

The [fresh-runner validation](https://github.com/clingto7/InkMate/actions/runs/48764203788/job/149913266424) installed commit `0924d9008e13` on macOS 15.8.2 arm64. The subscriber received `y = ×` during stroke 6 with matching OCR and canvas revision 20.
