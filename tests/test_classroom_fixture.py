import hashlib
import json
import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
FIXTURE = ROOT / "tests/fixtures/classroom-lecture-six-pages.inkmate"
EXPECTED_SHA256 = "3cd9de3b648bad935039514190b16b1bac98f05e8b9a5ab495dfa5a968f90726"


class ClassroomLectureFixtureTests(unittest.TestCase):
    def test_ubuntu_classroom_verifier_evidence_survives_failure(self):
        workflow = (ROOT / ".github/workflows/ubuntu-packages.yml").read_text()
        acceptance = workflow.split("Offline install and installed-app OCR and classroom acceptance", 1)[1]
        self.assertIn("classroom_status=0", acceptance)
        self.assertIn("classroom_status=$?", acceptance)
        self.assertIn("cp /home/learner/classroom-notebook-evidence.json /out/classroom-notebook-evidence.json", acceptance)
        self.assertIn("cat /out/classroom-notebook-evidence.json", acceptance)
        self.assertIn("exit \"$classroom_status\"", acceptance)

    def test_classroom_shortcut_verification_targets_active_window(self):
        source = (ROOT / "prototype/desktop/main.cpp").read_text()
        self.assertIn("activeWindow->requestActivate()", source)
        self.assertIn("desk.isActiveWindow()", source)
        self.assertIn("QApplication::sendEvent(activeWindow,&penShortcut)", source)
        self.assertIn("QApplication::sendEvent(activeWindow,&penRelease)", source)

    def test_release_workflow_gates_tags_on_the_windows_classroom_acceptance(self):
        workflow = (ROOT / ".github/workflows/desktop-release.yml").read_text()
        self.assertIn("tests/fixtures/classroom-lecture-six-pages.inkmate -text", (ROOT / ".gitattributes").read_text())
        self.assertIn("branches: ['verify/classroom-packages']", workflow)
        self.assertIn("tags: ['v*']", workflow)
        self.assertIn("windows-classroom-lecture:\n    needs: [windows]\n    runs-on: windows-2022", workflow)
        self.assertIn("needs: [macos, windows, ubuntu, windows-classroom-lecture]", workflow)
        self.assertIn("if: github.ref_type == 'tag'", workflow)
        script = workflow.split("windows-classroom-lecture:", 1)[1].split("\n  publish:", 1)[0]
        for required in (
            "--verify-classroom-lecture", "awaiting_network_cut", "New-NetFirewallRule",
            "Get-NetFirewallApplicationFilter", "continue", "phase -ne 'complete'",
            "lecture-annotated.pdf", "lecture-copy.inkmate", "sourceStillEditable",
            "rapidocr=3.10.1", "onnxruntime=1.32.0", "Get-NetFirewallRule -Group $group",
        ):
            self.assertIn(required, script)

    def test_fixture_is_the_provenanced_final_six_page_mac_ui_notebook(self):
        payload = FIXTURE.read_bytes()
        self.assertEqual(len(payload), 40248)
        self.assertEqual(hashlib.sha256(payload).hexdigest(), EXPECTED_SHA256)
        notebook = json.loads(payload)
        self.assertEqual(len(notebook["pages"]), 6)
        self.assertEqual([page["sourcePdfPage"] for page in notebook["pages"]], [0, 1, 2, -1, -1, 3])
        self.assertTrue(notebook["sourcePdfBase64"])
        self.assertNotIn("originalPdf", notebook)


if __name__ == "__main__":
    unittest.main()
