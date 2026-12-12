"""Tests for 6-digit pairing sessions and Android handoff actions."""

from __future__ import annotations

from pathlib import Path

from fastapi.testclient import TestClient

from app.config import Settings
from app.main import create_app

EST3306_SHA256 = "c3e560b5af032d3d9c37935ea0a64973885a3ce458c7cb7055dedf2ac045f117"
KNOWLEDGE_DIR = Path(__file__).resolve().parent.parent / "knowledge"


def _client(tmp_path: Path) -> TestClient:
    settings = Settings(
        provider="mock",
        base_url="",
        api_key="",
        model="mock-tutor-v1",
        timeout_seconds=5.0,
        knowledge_dir=KNOWLEDGE_DIR,
        data_dir=tmp_path,
    )
    return TestClient(create_app(settings=settings))


def test_six_digit_pairing_handoff_lifecycle_and_conflict_guard(tmp_path: Path) -> None:
    client = _client(tmp_path)

    pair_resp = client.post(
        "/api/v1/sessions/pair",
        json={
            "notebookId": "nb-est3306",
            "title": "EST3306 第7章",
            "pdfSha256": EST3306_SHA256,
            "sourcePdfPage": 13,
            "cropImageBase64": "Q1JPUA==",
            "ocrLines": [{"strokeIds": [1, 2], "text": "y_T = 1/2 - ln(P(H0)/P(H1))", "score": 0.72}],
            "activeAnchor": {
                "anchorId": "a-ex7-1",
                "pageId": "p-14",
                "strokeIds": [1, 2],
                "anchorHash": "hash-strokes-1",
                "requestVersion": 1,
                "status": "open",
                "tentativeText": "y_T = 1/2 - ln(P(H0)/P(H1))",
                "hint": "再核对一次符号。",
                "lectureRefs": [{"pageIndex": 13, "label": "讲义第 14 页", "snippet": "例7-1"}],
                "messages": [],
            },
        },
    )
    assert pair_resp.status_code == 200
    pair_data = pair_resp.json()
    code = pair_data["pairCode"]
    assert len(code) == 6 and code.isdigit()
    assert pair_data["revision"] == 1

    # Android fetches snapshot
    fetched = client.get(f"/api/v1/sessions/{code}")
    assert fetched.status_code == 200
    assert fetched.json()["activeAnchor"]["anchorId"] == "a-ex7-1"

    # Android corrects transcription -> triggers SymPy re-verification and bumps revision
    corrected = client.post(
        f"/api/v1/sessions/{code}/actions",
        json={
            "actionType": "correct_transcription",
            "baseRevision": 1,
            "source": "android",
            "correctedText": "y_T = 1/2 + ln(P(H0)/P(H1))",
        },
    )
    assert corrected.status_code == 200
    c_snap = corrected.json()
    assert c_snap["revision"] == 2
    assert c_snap["activeAnchor"]["requestVersion"] == 2
    assert c_snap["activeAnchor"]["correctedText"] == "y_T = 1/2 + ln(P(H0)/P(H1))"
    assert c_snap["activeAnchor"]["verification"]["method"] == "sympy"
    assert c_snap["activeAnchor"]["verification"]["passed"] is True

    # Stale baseRevision is rejected with 409
    stale = client.post(
        f"/api/v1/sessions/{code}/actions",
        json={
            "actionType": "mark_understood",
            "baseRevision": 1,
            "source": "android",
        },
    )
    assert stale.status_code == 409
    assert stale.json()["detail"]["currentRevision"] == 2

    # Android asks follow-up and marks understood
    asked = client.post(
        f"/api/v1/sessions/{code}/actions",
        json={
            "actionType": "ask_followup",
            "baseRevision": 2,
            "source": "android",
            "question": "为什么单位方差时门限常数项是 1/2？",
        },
    )
    assert asked.status_code == 200
    a_snap = asked.json()
    assert a_snap["revision"] == 3
    assert len(a_snap["activeAnchor"]["messages"]) == 2
    assert a_snap["activeAnchor"]["messages"][0]["source"] == "android"

    done = client.post(
        f"/api/v1/sessions/{code}/actions",
        json={"actionType": "mark_understood", "baseRevision": 3, "source": "android"},
    )
    assert done.status_code == 200
    assert done.json()["revision"] == 4
    assert done.json()["activeAnchor"]["status"] == "understood"
