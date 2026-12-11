import importlib.util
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
        extensions = {"macos-arm64": ".dmg", "windows-x64": ".zip", "windows-arm64": ".zip",
                      "ubuntu-x64": ".deb", "ubuntu-arm64": ".deb"}
        for target in self.targets:
            artifact = self.root / f"inkmate-{target}-1.2.3"
            artifact.mkdir()
            (artifact / f"package{extensions[target]}").write_bytes(b"package")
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


if __name__ == "__main__":
    unittest.main()
