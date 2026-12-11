#!/usr/bin/env python3
"""Assemble Windows runtime payload, installer script, and inspectable archive."""
from __future__ import annotations

import argparse
import hashlib
import pathlib
import shutil
import struct
import zipfile

PYTHON_VERSION = "3.11.9"
RAPIDOCR_VERSION = "3.10.1"
ONNXRUNTIME_VERSION = "1.32.0"
PYPDFIUM2_VERSION = "5.15.2"


class Target:
    def __init__(self, arch: str, qt_arch: str, python_arch: str, opencv: str):
        self.arch, self.qt_arch, self.python_arch, self.opencv = arch, qt_arch, python_arch, opencv


TARGETS = {
    "x64": Target("x64", "win64_msvc2022_64", "amd64", "4.13.0.92"),
    "arm64": Target("arm64", "win64_msvc2022_arm64_cross_compiled", "arm64", "5.1.0.95"),
}


def pe_machine(path: pathlib.Path) -> int:
    with path.open("rb") as file:
        if file.read(2) != b"MZ":
            raise ValueError(f"not a PE executable: {path}")
        file.seek(0x3C)
        offset = struct.unpack("<I", file.read(4))[0]
        file.seek(offset)
        if file.read(4) != b"PE\0\0":
            raise ValueError(f"invalid PE signature: {path}")
        return struct.unpack("<H", file.read(2))[0]


def validate_stage(stage: pathlib.Path, arch: str) -> None:
    expected = 0x8664 if arch == "x64" else 0xAA64
    runtime = stage / "bin/ocr-runtime"
    required = [stage / "bin/InkMatePrototype.exe", stage / "plugins/platforms/qwindows.dll",
                stage / "plugins/platforms/qoffscreen.dll", stage / "build-info.txt",
                runtime / "python.exe", runtime / "python311._pth", runtime / "site-packages/onnxruntime/capi/onnxruntime.dll"]
    missing = [path for path in required if not path.is_file()]
    if missing:
        raise ValueError("staged package is missing: " + ", ".join(str(p.relative_to(stage)) for p in missing))
    models = list(runtime.rglob("*.onnx"))
    if not models:
        raise ValueError("staged OCR runtime contains no ONNX model files")
    pdfium = list(runtime.rglob("*pdfium*.dll"))
    if not pdfium:
        raise ValueError("staged OCR runtime contains no pypdfium2 native PDFium library")
    binaries = [stage / "bin/InkMatePrototype.exe", runtime / "python.exe"]
    binaries += list((stage / "bin").glob("Qt6*.dll")) + list((stage / "plugins").rglob("*.dll"))
    binaries += list(runtime.rglob("*.dll")) + list(runtime.rglob("*.pyd"))
    for binary in binaries:
        machine = pe_machine(binary)
        # The signed CPython 3.11.9 ARM64 embed includes this ARM64EC DLL.
        # Its COFF Machine is AMD64; LLVM identifies its load config as ARM64EC.
        if (arch == "arm64" and binary == runtime / "vcruntime140_1.dll"
                and hashlib.sha256(binary.read_bytes()).hexdigest()
                == "00bd8b1681b1ef538ef74e345a8cc054817ce01a73ab757636413b7de41082c3"):
            continue
        if machine != expected:
            raise ValueError(f"{binary.relative_to(stage)} has PE machine 0x{machine:04x}, expected 0x{expected:04x}")


def stage_runtime(stage: pathlib.Path, runtime_source: pathlib.Path) -> None:
    if not runtime_source.is_dir():
        raise ValueError(f"runtime source does not exist: {runtime_source}")
    destination = stage / "bin/ocr-runtime"
    destination.mkdir(parents=True, exist_ok=True)
    shutil.copytree(runtime_source, destination, dirs_exist_ok=True,
                    ignore=shutil.ignore_patterns("wheelhouse", "__pycache__", "*.pyc"))
    runtime = destination
    if not (runtime / "python.exe").is_file() or not (runtime / "python311._pth").is_file():
        raise ValueError("runtime source must contain embeddable python.exe and python311._pth")
    if not (runtime / "site-packages").is_dir():
        raise ValueError("runtime source must contain installed site-packages")
    pdfium = list((runtime / "site-packages").rglob("*pdfium*.dll"))
    if not pdfium:
        raise ValueError("runtime source must contain pypdfium2's native PDFium library")


def write_installer(stage: pathlib.Path, version: str) -> pathlib.Path:
    installer = stage / "Install-InkMate.ps1"
    installer.write_text(r'''param([string]$InstallRoot)
$ErrorActionPreference = 'Stop'
$source = Split-Path -Parent $MyInvocation.MyCommand.Path
if ([string]::IsNullOrWhiteSpace($InstallRoot)) {
    $InstallRoot = Join-Path $env:LOCALAPPDATA 'Programs/InkMate'
}
$destination = $InstallRoot
New-Item -ItemType Directory -Force $destination | Out-Null
Copy-Item (Join-Path $source 'bin') $destination -Recurse -Force
Copy-Item (Join-Path $source 'plugins') $destination -Recurse -Force
Copy-Item (Join-Path $source 'build-info.txt') $destination -Force
$exe = Join-Path $destination 'bin/InkMatePrototype.exe'
$shortcutPath = Join-Path $env:APPDATA 'Microsoft/Windows/Start Menu/Programs/InkMate.lnk'
New-Item -ItemType Directory -Force (Split-Path -Parent $shortcutPath) | Out-Null
$shortcut = (New-Object -ComObject WScript.Shell).CreateShortcut($shortcutPath)
$shortcut.TargetPath = $exe
$shortcut.WorkingDirectory = Join-Path $destination 'bin'
$shortcut.Save()
Write-Output "Installed InkMate __INKMATE_VERSION__ to $destination"
'''.replace("__INKMATE_VERSION__", version), encoding="utf-8")
    return installer


def make_archive(stage: pathlib.Path, output: pathlib.Path) -> None:
    output.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(output, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as archive:
        for path in sorted(stage.rglob("*")):
            if path.is_file():
                archive.write(path, pathlib.PurePosixPath("InkMate") / path.relative_to(stage))


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--version", required=True)
    parser.add_argument("--arch", choices=TARGETS, required=True)
    parser.add_argument("--stage", type=pathlib.Path, required=True)
    parser.add_argument("--runtime-source", type=pathlib.Path, required=True)
    parser.add_argument("--output", type=pathlib.Path, required=True)
    args = parser.parse_args()
    stage_runtime(args.stage, args.runtime_source)
    validate_stage(args.stage, args.arch)
    write_installer(args.stage, args.version)
    make_archive(args.stage, args.output)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
