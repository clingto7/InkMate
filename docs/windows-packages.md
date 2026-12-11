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
shortcut. Validation downloads the finished archive on a separate native runner, blocks network access for the installer, app and private Python, installs under a fresh profile, then opens the installed app using the native Windows platform plugin.

## Verified packages

Both installed applications reported version `0.1.0-preview.7` and commit `7cb02647bfbd`. In each native window, mouse input created a sample on a blank notebook. The local subscriber received `y = ×` during stroke 6 with matching OCR and canvas revision 20.

| Architecture | Tested system | Installation and first launch |
| --- | --- | --- |
| x64 | Windows Server 2022 Datacenter 10.0.20348.0 | [Verified offline](https://github.com/clingto7/InkMate/actions/runs/48764069002/job/149914401402) |
| ARM64 | Windows 11 Enterprise 10.0.26200.0 | [Verified offline](https://github.com/clingto7/InkMate/actions/runs/48764069002/job/149914401233) |
