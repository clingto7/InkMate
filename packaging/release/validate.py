#!/usr/bin/env python3
"""Validate the five packaged release payloads before creating a GitHub Release."""
from __future__ import annotations

import argparse
import pathlib

TARGETS = ("macos-arm64", "windows-x64", "windows-arm64", "ubuntu-x64", "ubuntu-arm64")
EXTENSIONS = {"macos-arm64": ".dmg", "windows-x64": ".zip", "windows-arm64": ".zip",
              "ubuntu-x64": ".deb", "ubuntu-arm64": ".deb"}
PACKAGE_PREFIXES = {"macos-arm64": "inkmate-macos-arm64-", "windows-x64": "inkmate-windows-x64-",
                    "windows-arm64": "inkmate-windows-arm64-", "ubuntu-x64": "inkmate-ubuntu-x64.",
                    "ubuntu-arm64": "inkmate-ubuntu-arm64."}


def _read_metadata(path: pathlib.Path) -> dict[str, str]:
    values: dict[str, str] = {}
    for line in path.read_text(encoding="utf-8").splitlines():
        if "=" in line:
            key, value = line.split("=", 1)
            values[key.strip()] = value.strip()
    return values


def validate_artifacts(root: pathlib.Path, tag: str, commit: str) -> dict[str, pathlib.Path]:
    """Require one correctly named, self-contained artifact per target."""
    version = tag.removeprefix("v")
    found: dict[str, pathlib.Path] = {}
    for target in TARGETS:
        directory = root / f"inkmate-{target}-{version}"
        if not directory.is_dir():
            raise ValueError(f"{target}: missing artifact directory {directory.name}")
        payloads = [path for path in directory.iterdir()
                    if path.is_file() and path.name != "build-info.txt"]
        metadata_files = [path for path in directory.rglob("build-info.txt") if path.is_file()]
        if (len(payloads) != 1 or not payloads[0].name.startswith(PACKAGE_PREFIXES[target])
                or not payloads[0].name.endswith(EXTENSIONS[target])
                or len(metadata_files) != 1):
            raise ValueError(f"{target}: expected one {EXTENSIONS[target]} package and one build-info.txt")
        metadata = _read_metadata(metadata_files[0])
        for key, expected in (("version", version), ("commit", commit), ("channel", "preview")):
            if metadata.get(key) != expected:
                raise ValueError(
                    f"{target}: embedded {key} {metadata.get(key)!r} does not match {expected!r}"
                )
        found[target] = payloads[0]
    return found


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=pathlib.Path, required=True)
    parser.add_argument("--tag", required=True)
    parser.add_argument("--commit", required=True)
    args = parser.parse_args()
    for target, path in validate_artifacts(args.root, args.tag, args.commit).items():
        print(f"{target}\t{path}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
