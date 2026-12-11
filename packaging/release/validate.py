#!/usr/bin/env python3
"""Validate the five packaged release payloads before creating a GitHub Release."""
from __future__ import annotations

import argparse
import json
import pathlib

TARGETS = ("macos-arm64", "windows-x64", "windows-arm64", "ubuntu-x64", "ubuntu-arm64")
EXTENSIONS = {"macos-arm64": ".dmg", "windows-x64": ".zip", "windows-arm64": ".zip",
              "ubuntu-x64": ".deb", "ubuntu-arm64": ".deb"}
PACKAGE_PREFIXES = {"macos-arm64": "inkmate-macos-arm64-", "windows-x64": "inkmate-windows-x64-",
                    "windows-arm64": "inkmate-windows-arm64-", "ubuntu-x64": "inkmate-ubuntu-x64.",
                    "ubuntu-arm64": "inkmate-ubuntu-arm64."}
PLATFORMS = {"macos-arm64": ("hostOS", "hostArchitecture"), "windows-x64": ("os", "architecture"),
             "windows-arm64": ("os", "architecture"), "ubuntu-x64": ("os", "architecture"),
             "ubuntu-arm64": ("os", "architecture")}


def _read_json(path: pathlib.Path) -> dict:
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError) as error:
        raise ValueError(f"cannot read {path.name}: {error}") from error
    if not isinstance(value, dict):
        raise ValueError(f"{path.name}: expected a JSON object")
    return value


def validate_classroom_evidence(root: pathlib.Path, tag: str, commit: str,
                                windows_package: pathlib.Path | None = None,
                                fixture: pathlib.Path | None = None,
                                exported_pdf: pathlib.Path | None = None) -> dict[str, dict]:
    """Require matching per-target notebook records and Windows dropout evidence."""
    version = tag.removeprefix("v")
    records: dict[str, dict] = {}
    notebook_fields = {
        "ok": True, "version": version, "commit": commit[:12],
        "mode": "installed-app-independent-notebook", "ocrRuntime": "bundled",
        "pages": 2, "paperSettingsRestored": True, "inkRestored": True,
        "reopened": True, "ocrStatus": "current",
    }
    for target in TARGETS:
        path = root / target / "classroom-notebook-evidence.json"
        if not path.is_file():
            raise ValueError(f"{target}: missing classroom-notebook-evidence.json")
        record = _read_json(path)
        for key, expected in notebook_fields.items():
            if record.get(key) != expected:
                raise ValueError(f"{target}: classroom-notebook {key} {record.get(key)!r} does not match {expected!r}")
        if not isinstance(record.get("ocrText"), str) or not record["ocrText"].strip():
            raise ValueError(f"{target}: classroom-notebook OCR text is empty")
        if record.get("ocrRevision") != record.get("canvasRevision"):
            raise ValueError(f"{target}: classroom-notebook OCR revision differs from canvas")
        if any(isinstance(record.get(key), bool) or not isinstance(record.get(key), int) or record[key] <= 0
               for key in ("ocrRevision", "canvasRevision")):
            raise ValueError(f"{target}: classroom-notebook OCR and canvas revisions must be positive integers")
        platform_os, platform_arch = PLATFORMS[target]
        if not isinstance(record.get(platform_os), str) or not record[platform_os].strip():
            raise ValueError(f"{target}: classroom-notebook {platform_os} is missing")
        if not isinstance(record.get(platform_arch), str) or not record[platform_arch].strip():
            raise ValueError(f"{target}: classroom-notebook {platform_arch} is missing")
        workflow_url = record.get("workflowRunUrl")
        if workflow_url is not None and (not isinstance(workflow_url, str) or not workflow_url.startswith("https://")):
            raise ValueError(f"{target}: classroom-notebook workflowRunUrl is invalid")
        records[target] = record

    dropout_path = root / "windows-x64" / "classroom-lecture-scratch" / "classroom-verification.json"
    if not dropout_path.is_file():
        raise ValueError("windows-x64: missing classroom-verification.json")
    dropout = _read_json(dropout_path)
    dropout_fields = {
        "ok": True, "phase": "complete", "version": version, "commit": commit[:12],
        "networkCutWaitReleased": True, "originalInputUnchanged": True, "exportPages": 6,
        "annotationVisibleInPdf": True, "sourceStillEditable": True,
        "packageName": "inkmate-windows-x64-", "architecture": "X64",
    }
    for key, expected in dropout_fields.items():
        actual = dropout.get(key)
        valid = actual.startswith(expected) if key == "packageName" and isinstance(actual, str) else actual == expected
        if not valid:
            raise ValueError(f"windows-x64: dropout {key} {actual!r} does not match {expected!r}")
    windows_record = records["windows-x64"]
    if dropout.get("os") != windows_record.get("os") or dropout.get("architecture") != windows_record.get("architecture"):
        raise ValueError("windows-x64: dropout observed OS/architecture differs from classroom-notebook record")
    for key in ("packageSha256", "fixtureSha256"):
        value = dropout.get(key)
        if not isinstance(value, str) or len(value) != 64 or any(c not in "0123456789abcdef" for c in value.lower()):
            raise ValueError(f"windows-x64: dropout {key} is not a SHA-256 digest")
    if windows_package is not None:
        import hashlib
        actual = hashlib.sha256(windows_package.read_bytes()).hexdigest()
        if dropout["packageSha256"] != actual:
            raise ValueError("windows-x64: dropout packageSha256 differs from the downloaded package")
    if fixture is not None:
        import hashlib
        actual = hashlib.sha256(fixture.read_bytes()).hexdigest()
        if dropout["fixtureSha256"] != actual:
            raise ValueError("windows-x64: dropout fixtureSha256 differs from the checked-in fixture")
    if exported_pdf is not None:
        import hashlib
        pdf_bytes = exported_pdf.read_bytes()
        if len(pdf_bytes) != dropout["pdfBytes"]:
            raise ValueError("windows-x64: dropout pdfBytes differs from the uploaded PDF evidence")
        if dropout.get("pdfSha256") != hashlib.sha256(pdf_bytes).hexdigest():
            raise ValueError("windows-x64: dropout pdfSha256 differs from the uploaded PDF evidence")
    if not isinstance(dropout.get("workflowRunUrl"), str) or not dropout["workflowRunUrl"].startswith("https://"):
        raise ValueError("windows-x64: dropout workflowRunUrl is missing or invalid")
    blocked_paths = dropout.get("activeBlockedProgramPaths")
    if not isinstance(blocked_paths, list) or len(blocked_paths) != 2 or any(not isinstance(path, str) or not path for path in blocked_paths):
        raise ValueError("windows-x64: dropout activeBlockedProgramPaths must list the installed app and private Python")
    if isinstance(dropout.get("pdfBytes"), bool) or not isinstance(dropout.get("pdfBytes"), int) or dropout["pdfBytes"] <= 0:
        raise ValueError("windows-x64: dropout pdfBytes must be a positive integer")
    if dropout.get("fixturePageOrder") != [0, 1, 2, -1, -1, 3]:
        raise ValueError("windows-x64: dropout fixturePageOrder does not match the six-page classroom fixture")
    dimensions = dropout.get("exportDimensionsMm")
    if (not isinstance(dimensions, list) or len(dimensions) != 6
            or any(not isinstance(pair, list) or len(pair) != 2
                   or any(isinstance(value, bool) or not isinstance(value, (int, float)) or value <= 0 for value in pair)
                   for pair in dimensions)):
        raise ValueError("windows-x64: dropout exportDimensionsMm must contain six positive width/height pairs")
    expected_dimensions = [[209.9028, 297.0389], [297.0389, 209.9028], [279.4, 215.9],
                           [279.4, 215.9], [279.4, 215.9], [139.7, 197.2028]]
    if any(abs(actual - expected) > 0.12 for actual_pair, expected_pair in zip(dimensions, expected_dimensions)
           for actual, expected in zip(actual_pair, expected_pair)):
        raise ValueError("windows-x64: dropout exportDimensionsMm differs from measured classroom fixture dimensions")
    stroke_counts = dropout.get("pageStrokeCountsAfterContinuation")
    if (stroke_counts != [0, 0, 6, 10, 10, 1] or any(type(n) is not int for n in stroke_counts)):
        raise ValueError("windows-x64: dropout saved stroke counts differ from the continued lecture")
    visual = dropout.get("annotationVisualCheck")
    if not isinstance(visual, dict) or visual.get("insertedPageVisibleStrokeCounts") != [10, 10]:
        raise ValueError("windows-x64: dropout inserted page ink missing from the rendered PDF")
    records["windows-dropout"] = dropout
    return records


def render_classroom_notes(records: dict[str, dict], workflow_run_url: str | None = None) -> str:
    """Create concise release-note evidence summaries from validated records."""
    lines = ["### Classroom workflow evidence", "",
             "Independent notebook checks passed on all five target packages (two pages, brush switch, undo, save/reopen, restored paper and ink, current bundled OCR).",
             "", "| Platform | Observed system / architecture | Workflow |", "| --- | --- | --- |"]
    for target in TARGETS:
        record = records[target]
        os_key, arch_key = PLATFORMS[target]
        platform = f"{record[os_key]} / {record[arch_key]}"
        url = record.get("workflowRunUrl") or workflow_run_url
        workflow = f"[classroom notebook run]({url})" if url else "classroom notebook acceptance in this release workflow"
        lines.append(f"| {target} | {platform} | {workflow} |")
    dropout = records["windows-dropout"]
    lines += ["", "### Windows x64 dropout and PDF evidence", "",
              f"Installed package on {dropout['os']} / {dropout['architecture']}: writing continued after the network cut; the original input stayed unchanged; the six-page annotated export was visible and the source notebook remained editable.",
              "", f"PDF size: {dropout['pdfBytes']} bytes. Export order: {', '.join('inserted note' if page == -1 else f'lecture page {page + 1}' for page in dropout['fixturePageOrder'])}.",
              "", "Exported page dimensions (mm): " + "; ".join(f"{index + 1}: {pair[0]:g} × {pair[1]:g}" for index, pair in enumerate(dropout["exportDimensionsMm"])) + ". Two inserted pages follow lecture page 3.",
              "Continued stroke counts by exported page: " + ", ".join(map(str, dropout["pageStrokeCountsAfterContinuation"])) + ".",
              f"Workflow: [Windows classroom dropout run]({dropout['workflowRunUrl']}). Download the `inkmate-windows-x64-classroom-evidence` artifact from that run for the JSON record, exported PDF, editable notebook, and logs.", ""]
    return "\n".join(lines)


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
    parser.add_argument("--acceptance-root", type=pathlib.Path)
    parser.add_argument("--windows-package", type=pathlib.Path)
    parser.add_argument("--fixture", type=pathlib.Path)
    parser.add_argument("--exported-pdf", type=pathlib.Path)
    parser.add_argument("--workflow-run-url")
    args = parser.parse_args()
    for target, path in validate_artifacts(args.root, args.tag, args.commit).items():
        print(f"{target}\t{path}")
    if args.acceptance_root:
        records = validate_classroom_evidence(args.acceptance_root, args.tag, args.commit,
                                              args.windows_package, args.fixture, args.exported_pdf)
        print(render_classroom_notes(records, args.workflow_run_url))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
