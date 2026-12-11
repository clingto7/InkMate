import importlib.util
import pathlib
import struct
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "tools" / "prepare_icons.py"
spec = importlib.util.spec_from_file_location("prepare_icons", SCRIPT)
prepare_icons = importlib.util.module_from_spec(spec)
spec.loader.exec_module(prepare_icons)


class IconPackageTests(unittest.TestCase):
    def test_extracts_three_unselected_svg_masters_from_trial(self):
        candidates = prepare_icons.extract_candidates(ROOT / "prototype/desktop/classroom-trial.html")
        self.assertEqual(list(candidates), ["candidate-1", "candidate-2", "candidate-3"])
        for svg in candidates.values():
            self.assertIn('viewBox="0 0 96 96"', svg)
            self.assertIn("<svg", svg)

    def test_explicit_candidate_bundle_is_emitted_at_requested_root(self):
        candidates = prepare_icons.extract_candidates(ROOT / "prototype/desktop/classroom-trial.html")
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            prepare_icons.write_package(candidates["candidate-1"], "candidate-1", root)
            self.assertTrue((root / "InkMate.svg").is_file())
            self.assertTrue((root / "InkMate.icns").is_file())
            self.assertTrue((root / "InkMate.ico").is_file())
            prepare_icons.verify_package(root)

    def test_builds_icns_and_ico_with_required_small_sizes(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = pathlib.Path(temporary)
            prepare_icons.write_package(SIMPLE_SVG, "test-master", root)
            prepare_icons.verify_package(root)
            pngs = {size: prepare_icons.render_png(SIMPLE_SVG, size) for size in prepare_icons.SIZES}
            icns = prepare_icons.make_icns(pngs)
            ico = prepare_icons.make_ico(pngs)
            self.assertEqual(icns[:4], b"icns")
            self.assertEqual(struct.unpack(">I", icns[4:8])[0], len(icns))
            self.assertEqual(ico[:4], b"\x00\x00\x01\x00")
            ico_sizes = [size for size in prepare_icons.SIZES if size <= 256]
            self.assertEqual(struct.unpack("<H", ico[4:6])[0], len(ico_sizes))
            sizes = {entry[0] or 256 for entry in struct.iter_unpack("<BBBBHHII", ico[6:6 + 16 * len(ico_sizes)])}
            self.assertIn(16, sizes)
            self.assertIn(32, sizes)
            self.assertEqual({size for size in pngs if len(pngs[size]) > 0}, set(prepare_icons.SIZES))


SIMPLE_SVG = '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 96 96"><rect width="96" height="96" fill="#275b4d"/></svg>'


if __name__ == "__main__":
    unittest.main()
