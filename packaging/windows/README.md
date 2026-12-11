# Installing the Windows preview package

1. Extract the matching `inkmate-windows-<architecture>-<commit>.zip`.
2. In PowerShell, run `powershell -NoProfile -ExecutionPolicy Bypass -File .\\Install-InkMate.ps1` from the extracted `InkMate` directory.
3. Launch InkMate from the Start Menu. The app and its private OCR interpreter are installed under `%LOCALAPPDATA%\\Programs\\InkMate`; no Python, model download, administrator permission, or network access is required.

The archive is the offline installer distribution. `Install-InkMate.ps1` copies
only the runtime application folders and build metadata into the per-user
installation directory.
