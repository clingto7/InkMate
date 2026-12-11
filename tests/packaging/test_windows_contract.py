import importlib.util
import pathlib
import shutil
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location("package_windows", ROOT / "packaging/windows/package.py")
package = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(package)


def write_pe(path, machine):
    path.parent.mkdir(parents=True, exist_ok=True)
    data = bytearray(128)
    data[:2] = b"MZ"
    data[0x3C:0x40] = (64).to_bytes(4, "little")
    data[64:68] = b"PE\0\0"
    data[68:70] = machine.to_bytes(2, "little")
    path.write_bytes(data)


class WindowsPackagingContractTests(unittest.TestCase):
    def test_targets_pin_the_requested_runtime_and_architectures(self):
        self.assertEqual(package.PYTHON_VERSION, "3.11.9")
        self.assertEqual(package.RAPIDOCR_VERSION, "3.10.1")
        self.assertEqual(package.ONNXRUNTIME_VERSION, "1.32.0")
        self.assertEqual(set(package.TARGETS), {"x64", "arm64"})

    def test_arm64_target_uses_the_qt_cross_compiled_repository(self):
        self.assertEqual(package.TARGETS["arm64"].qt_arch, "win64_msvc2022_arm64_cross_compiled")
        self.assertEqual(package.TARGETS["x64"].qt_arch, "win64_msvc2022_64")

    def test_installer_embeds_the_matching_package_version(self):
        with tempfile.TemporaryDirectory() as temp:
            installer = package.write_installer(pathlib.Path(temp), "1.2.3")
            self.assertIn("Installed InkMate 1.2.3", installer.read_text())

    def test_stage_validation_requires_runtime_qt_plugins_and_models_of_target_arch(self):
        with tempfile.TemporaryDirectory() as temp:
            stage = pathlib.Path(temp)
            write_pe(stage / "bin/InkMatePrototype.exe", 0x8664)
            (stage / "build-info.txt").write_text("version=0.1.0\n")
            (stage / "plugins/platforms").mkdir(parents=True)
            write_pe(stage / "plugins/platforms/qwindows.dll", 0x8664)
            write_pe(stage / "plugins/platforms/qoffscreen.dll", 0x8664)
            with self.assertRaisesRegex(ValueError, "missing"):
                package.validate_stage(stage, "x64")
            write_pe(stage / "bin/ocr-runtime/python.exe", 0x8664)
            write_pe(stage / "bin/ocr-runtime/site-packages/onnxruntime/capi/onnxruntime.dll", 0x8664)
            write_pe(stage / "bin/ocr-runtime/site-packages/onnxruntime/capi/_pybind_state.pyd", 0x8664)
            write_pe(stage / "bin/ocr-runtime/site-packages/rapidocr/_native.pyd", 0x8664)
            write_pe(stage / "bin/ocr-runtime/site-packages/pypdfium2_raw/libpdfium.dll", 0x8664)
            (stage / "bin/ocr-runtime/models/det.onnx").parent.mkdir(parents=True)
            (stage / "bin/ocr-runtime/models/det.onnx").touch()
            (stage / "bin/ocr-runtime/python311._pth").touch()
            package.validate_stage(stage, "x64")
            with self.assertRaisesRegex(ValueError, "PE machine"):
                package.validate_stage(stage, "arm64")


if __name__ == "__main__":
    unittest.main()
