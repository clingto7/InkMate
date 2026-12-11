import importlib.util
import json
import pathlib
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location("release_contract", ROOT / "packaging/release/validate.py")
release = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(release)


class ReleaseContractTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = pathlib.Path(self.temp.name)
        self.targets = ["macos-arm64", "windows-x64", "windows-arm64", "ubuntu-x64", "ubuntu-arm64"]
        filenames = {"macos-arm64": "inkmate-macos-arm64-1.2.3.dmg",
                     "windows-x64": "inkmate-windows-x64-0123456789abcdef.zip",
                     "windows-arm64": "inkmate-windows-arm64-0123456789abcdef.zip",
                     "ubuntu-x64": "inkmate-ubuntu-x64.deb", "ubuntu-arm64": "inkmate-ubuntu-arm64.deb"}
        for target in self.targets:
            artifact = self.root / f"inkmate-{target}-1.2.3"
            artifact.mkdir()
            (artifact / filenames[target]).write_bytes(b"package")
            (artifact / "build-info.txt").write_text(
                "version=1.2.3\ncommit=0123456789abcdef\nchannel=preview\n", encoding="utf-8"
            )

    def tearDown(self):
        self.temp.cleanup()

    def test_accepts_five_tag_scoped_artifacts_with_matching_metadata(self):
        found = release.validate_artifacts(self.root, "v1.2.3", "0123456789abcdef")
        self.assertEqual(set(found), set(self.targets))

    def test_rejects_missing_target(self):
        (self.root / "inkmate-ubuntu-arm64-1.2.3").rename(self.root / "ubuntu-arm64")
        with self.assertRaisesRegex(ValueError, "ubuntu-arm64"):
            release.validate_artifacts(self.root, "v1.2.3", "0123456789abcdef")

    def test_rejects_mismatched_metadata(self):
        info = self.root / "inkmate-windows-arm64-1.2.3" / "build-info.txt"
        info.write_text("version=1.2.3\ncommit=ffffffffffffffff\nchannel=preview\n", encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "windows-arm64.*commit"):
            release.validate_artifacts(self.root, "v1.2.3", "0123456789abcdef")

    def test_rejects_wrong_channel(self):
        info = self.root / "inkmate-macos-arm64-1.2.3" / "build-info.txt"
        info.write_text("version=1.2.3\ncommit=0123456789abcdef\nchannel=development\n", encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "macos-arm64.*channel"):
            release.validate_artifacts(self.root, "v1.2.3", "0123456789abcdef")

    def test_rejects_tag_version_mismatch(self):
        info = self.root / "inkmate-ubuntu-x64-1.2.3" / "build-info.txt"
        info.write_text("version=9.9.9\ncommit=0123456789abcdef\nchannel=preview\n", encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "ubuntu-x64.*version"):
            release.validate_artifacts(self.root, "v1.2.3", "0123456789abcdef")

    def test_rejects_mislabeled_package_file(self):
        package = self.root / "inkmate-windows-x64-1.2.3" / "inkmate-windows-x64-0123456789abcdef.zip"
        package.rename(package.with_name("other-windows-x64.zip"))
        with self.assertRaisesRegex(ValueError, "windows-x64"):
            release.validate_artifacts(self.root, "v1.2.3", "0123456789abcdef")

    def test_rejects_missing_or_incorrect_classroom_evidence(self):
        evidence = self.root / "acceptance"
        for target in self.targets:
            target_dir = evidence / target
            target_dir.mkdir(parents=True)
            record = {"ok": True, "version": "1.2.3", "commit": "0123456789ab", "mode": "installed-app-independent-notebook", "ocrRuntime": "bundled", "pages": 2, "paperSettingsRestored": True, "inkRestored": True, "reopened": True, "ocrStatus": "current", "ocrText": "x = 2", "ocrRevision": 4, "canvasRevision": 4}
            if target == "macos-arm64":
                record.update({"hostOS": "macOS 15.8.2", "hostArchitecture": "arm64"})
            elif target.startswith("windows-"):
                record.update({"os": "Microsoft Windows Server 2022 Datacenter 10.0.20348.0", "architecture": "X64" if target.endswith("x64") else "ARM64", "workflowRunUrl": "https://github.com/clingto7/InkMate/actions/runs/123"})
            else:
                record.update({"os": "Ubuntu 24.04", "architecture": "amd64" if target.endswith("x64") else "arm64"})
            (target_dir / "classroom-notebook-evidence.json").write_text(json.dumps(record))
            (target_dir / "offline-ocr-evidence.json").write_text("{}")
        scratch = evidence / "windows-x64" / "classroom-lecture-scratch"
        scratch.mkdir()
        (scratch / "classroom-verification.json").write_text(json.dumps({
            "ok": True, "phase": "complete", "version": "1.2.3", "commit": "0123456789ab",
            "networkCutWaitReleased": True, "originalInputUnchanged": True, "exportPages": 6,
            "annotationVisibleInPdf": True, "sourceStillEditable": True,
            "packageName": "inkmate-windows-x64-0123456789abcdef.zip", "packageSha256": "a" * 64,
            "fixtureSha256": "3cd9de3b648bad935039514190b16b1bac98f05e8b9a5ab495dfa5a968f90726",
            "os": "Microsoft Windows Server 2022 Datacenter 10.0.20348.0", "architecture": "X64",
            "workflowRunUrl": "https://github.com/clingto7/InkMate/actions/runs/456", "pdfBytes": 123456,
            "fixturePageOrder": [0, 1, 2, -1, -1, 3],
            "exportDimensionsMm": [[209.9028, 297.0389], [297.0389, 209.9028], [279.4, 215.9], [279.4, 215.9], [279.4, 215.9], [139.7, 197.2028]],
            "pageStrokeCountsAfterContinuation": [0, 0, 6, 10, 10, 1],
            "annotationVisualCheck": {"insertedPageVisibleStrokeCounts": [10, 10]},
            "activeBlockedProgramPaths": ["c:/users/runner/app.exe", "c:/users/runner/python.exe"],
        }))
        with self.assertRaisesRegex(ValueError, "macos-arm64.*classroom-notebook"):
            (evidence / "macos-arm64" / "classroom-notebook-evidence.json").unlink()
            release.validate_classroom_evidence(evidence, "v1.2.3", "0123456789abcdef")

    def test_accepts_emitted_classroom_evidence_and_summarizes_pdf_geometry(self):
        evidence = self.root / "acceptance"
        for target in self.targets:
            target_dir = evidence / target
            target_dir.mkdir(parents=True)
            record = {"ok": True, "version": "1.2.3", "commit": "0123456789ab", "mode": "installed-app-independent-notebook", "ocrRuntime": "bundled", "pages": 2, "paperSettingsRestored": True, "inkRestored": True, "reopened": True, "ocrStatus": "current", "ocrText": "x = 2", "ocrRevision": 4, "canvasRevision": 4}
            if target == "macos-arm64":
                record.update({"hostOS": "macOS 15.8.2", "hostArchitecture": "arm64"})
            elif target.startswith("windows-"):
                record.update({"os": "Microsoft Windows Server 2022 Datacenter 10.0.20348.0", "architecture": "X64" if target.endswith("x64") else "ARM64"})
            else:
                record.update({"os": "Ubuntu 24.04", "architecture": "amd64" if target.endswith("x64") else "arm64"})
            (target_dir / "classroom-notebook-evidence.json").write_text(json.dumps(record))
        dropout = {
            "ok": True, "phase": "complete", "version": "1.2.3", "commit": "0123456789ab",
            "networkCutWaitReleased": True, "originalInputUnchanged": True, "exportPages": 6,
            "annotationVisibleInPdf": True, "sourceStillEditable": True,
            "packageName": "inkmate-windows-x64-0123456789abcdef.zip", "packageSha256": "a" * 64,
            "fixtureSha256": "3cd9de3b648bad935039514190b16b1bac98f05e8b9a5ab495dfa5a968f90726",
            "os": "Microsoft Windows Server 2022 Datacenter 10.0.20348.0", "architecture": "X64",
            "workflowRunUrl": "https://github.com/clingto7/InkMate/actions/runs/456", "pdfBytes": 123456,
            "fixturePageOrder": [0, 1, 2, -1, -1, 3],
            "exportDimensionsMm": [[209.9028, 297.0389], [297.0389, 209.9028], [279.4, 215.9], [279.4, 215.9], [279.4, 215.9], [139.7, 197.2028]],
            "pageStrokeCountsAfterContinuation": [0, 0, 6, 10, 10, 1],
            "annotationVisualCheck": {"insertedPageVisibleStrokeCounts": [10, 10]},
            "activeBlockedProgramPaths": ["c:/users/runner/app.exe", "c:/users/runner/python.exe"],
        }
        scratch = evidence / "windows-x64" / "classroom-lecture-scratch"
        scratch.mkdir()
        (scratch / "classroom-verification.json").write_text(json.dumps(dropout))
        records = release.validate_classroom_evidence(evidence, "v1.2.3", "0123456789abcdef")
        notes = release.render_classroom_notes(records)
        self.assertIn("123456 bytes", notes)
        self.assertIn("209.903 × 297.039", notes)
        self.assertIn("inserted note", notes)
        for field, invalid, error in [
            ("pageStrokeCountsAfterContinuation", [0, 0, 6, 0, 10, 1], "saved stroke counts"),
            ("annotationVisualCheck", {"insertedPageVisibleStrokeCounts": [10, 9]}, "inserted page ink"),
        ]:
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, error):
                (scratch / "classroom-verification.json").write_text(json.dumps({**dropout, field: invalid}))
                release.validate_classroom_evidence(evidence, "v1.2.3", "0123456789abcdef")

    def test_rejects_nonpositive_or_mismatched_notebook_revisions(self):
        evidence = self.root / "acceptance"
        for target in self.targets:
            target_dir = evidence / target
            target_dir.mkdir(parents=True)
            record = {"ok": True, "version": "1.2.3", "commit": "0123456789ab", "mode": "installed-app-independent-notebook", "ocrRuntime": "bundled", "pages": 2, "paperSettingsRestored": True, "inkRestored": True, "reopened": True, "ocrStatus": "current", "ocrText": "x = 2", "ocrRevision": 0, "canvasRevision": 0}
            if target == "macos-arm64":
                record.update({"hostOS": "macOS 15", "hostArchitecture": "arm64"})
            elif target.startswith("windows-"):
                record.update({"os": "Microsoft Windows Server 2022 Datacenter 10.0.20348.0", "architecture": "X64" if target.endswith("x64") else "ARM64"})
            else:
                record.update({"os": "Ubuntu 24.04", "architecture": "amd64" if target.endswith("x64") else "arm64"})
            (target_dir / "classroom-notebook-evidence.json").write_text(json.dumps(record))
        with self.assertRaisesRegex(ValueError, "macos-arm64.*positive integers"):
            release.validate_classroom_evidence(evidence, "v1.2.3", "0123456789abcdef")


if __name__ == "__main__":
    unittest.main()
