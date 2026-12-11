# Windows offline packages

`package-windows.yml` is independent of desktop CI. It supports `workflow_call`
and runs on pushes to `ticket/5-windows`. Build jobs use native x64 and ARM64
runners and the Qt 6.8.3 repositories below. Each archive contains the staged
application, an offline per-user installer script, and a private OCR runtime at
`bin/ocr-runtime/`. The embedded Python is CPython 3.11.9; RapidOCR 3.10.1,
ONNX Runtime 1.32.0, and pypdfium2 5.15.2 are locked. The runtime includes the
pypdfium2 native PDFium library.

| Target | Runner | Qt repository | OpenCV |
| --- | --- | --- | --- |
| Windows x64 | `windows-2022` | `win64_msvc2022_64` | `opencv-python-headless==4.13.0.92` |
| Windows ARM64 | `windows-11-arm` | `win64_msvc2022_arm64_cross_compiled` | `opencv-python-headless==5.1.0.95` |

ARM64 OpenCV uses the verified 5.1.0.95 native wheel because 4.13.0.92 has no
Windows ARM64 wheel. The ARM build runs on native ARM64 and builds pyclipper and
PyYAML wheels from source where native wheels are unavailable. Runtime imports
are checked with the shipped embedded Python and `PYTHONPATH` unset. PE machine
headers and model presence are checked before archiving. Build-only wheelhouse
files and duplicated root-level DLLs are excluded from the runtime payload.

The archive includes an offline installer documented in
[packaging/windows/README.md](../packaging/windows/README.md). It copies the
application under `%LOCALAPPDATA%\\Programs\\InkMate` and adds a Start Menu
shortcut, without network access or administrator rights. Validation downloads
the finished artifact in a separate native Windows job, runs this installer,
then installs outbound firewall blocks for the installed app and its private
Python before first launch.

Issue #4 owns app runtime discovery and the installed-app `--verify-offline-ocr`
entry, which must draw through the application and confirm updated local IPC
transcription. The validation job fails explicitly while that verifier is
absent; the build job still uploads the artifact for inspection. When present, it must emit a JSON object on stdout with a nonempty
`transcription` value.

## Evidence status

A CI artifact is not a supported target until its corresponding native install
and offline OCR validation job passes. Record OS version, architecture,
installation, application launch and nonempty OCR result separately for x64 and
ARM64. This branch cannot claim acceptance before #4 supplies the verifier.
