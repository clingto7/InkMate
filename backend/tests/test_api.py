"""End-to-end FastAPI contract tests for InkMate Phase 3 backend."""

from __future__ import annotations

from pathlib import Path

from fastapi.testclient import TestClient

from app.config import Settings
from app.main import create_app

EST3306_SHA256 = "c3e560b5af032d3d9c37935ea0a64973885a3ce458c7cb7055dedf2ac045f117"
KNOWLEDGE_DIR = Path(__file__).resolve().parent.parent / "knowledge"


def _build_client(tmp_path: Path) -> TestClient:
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


def test_health_and_lecture_index_roundtrip(tmp_path: Path) -> None:
    client = _build_client(tmp_path)

    health = client.get("/health")
    assert health.status_code == 200
    assert health.json() == {"status": "ok", "provider": "mock", "model": "mock-tutor-v1"}

    before = client.get(f"/api/v1/lectures/{EST3306_SHA256}")
    assert before.status_code == 200
    assert before.json() == {
        "pdfSha256": EST3306_SHA256,
        "indexed": False,
        "pageCount": 61,
        "hasKnowledgeCard": True,
    }

    indexed = client.post(
        f"/api/v1/lectures/{EST3306_SHA256}/index",
        json={
            "title": "EST3306 Communication-ch7-Optimal Receiver",
            "pages": [
                {"pageIndex": 9, "text": "似然比检验 λ0 = P(H0)/P(H1) Bayes 公式"},
                {"pageIndex": 13, "text": "例7-1 最佳判决门限 y_T = 1/2 + ln(P(H0)/P(H1))"},
            ],
        },
    )
    assert indexed.status_code == 200
    assert indexed.json()["indexed"] is True
    assert indexed.json()["pageCount"] == 2
    assert indexed.json()["hasKnowledgeCard"] is True


def test_margin_note_and_discuss_echo_anchor_and_use_correction(tmp_path: Path) -> None:
    client = _build_client(tmp_path)
    client.post(
        f"/api/v1/lectures/{EST3306_SHA256}/index",
        json={
            "title": "EST3306 Ch7",
            "pages": [
                {"pageIndex": 9, "text": "根据最大后验概率准则 似然比检验 门限 λ0 = P(H0)/P(H1)"},
                {"pageIndex": 13, "text": "例7-1 最佳判决门限 y_T = 1/2 + ln(P(H0)/P(H1))"},
            ],
        },
    )

    margin = client.post(
        "/api/v1/tutor/margin-note",
        json={
            "notebookId": "nb-1",
            "pageId": "page-14",
            "anchorId": "anchor-7-1",
            "strokeIds": [5, 6, 7],
            "anchorHash": "hash-abc",
            "requestVersion": 1,
            "pdfSha256": EST3306_SHA256,
            "sourcePdfPage": 13,
            "ocrLines": [{"strokeIds": [5, 6, 7], "text": "y_T = 1/2 - ln(P(H0)/P(H1))", "score": 0.9}],
        },
    )
    assert margin.status_code == 200
    m_data = margin.json()
    assert m_data["anchorId"] == "anchor-7-1"
    assert m_data["anchorHash"] == "hash-abc"
    assert m_data["requestVersion"] == 1
    assert "符号" in m_data["hint"]
    assert m_data["lectureRefs"][0]["pageIndex"] == 13

    # Corrected transcription increments requestVersion without changing anchorHash
    corrected = client.post(
        "/api/v1/tutor/margin-note",
        json={
            "notebookId": "nb-1",
            "pageId": "page-14",
            "anchorId": "anchor-7-1",
            "strokeIds": [5, 6, 7],
            "anchorHash": "hash-abc",
            "requestVersion": 2,
            "pdfSha256": EST3306_SHA256,
            "sourcePdfPage": 13,
            "ocrLines": [{"strokeIds": [5, 6, 7], "text": "y_T = 1/2 - ln(P(H0)/P(H1))", "score": 0.9}],
            "correctedText": "y_T = 1/2 + ln(P(H1)/P(H0))",
        },
    )
    assert corrected.status_code == 200
    c_data = corrected.json()
    assert c_data["requestVersion"] == 2
    assert c_data["tentativeText"] == "y_T = 1/2 + ln(P(H1)/P(H0))"
    assert "P(H1)" in c_data["hint"] or "Bayes" in c_data["hint"]

    discuss = client.post(
        "/api/v1/tutor/discuss",
        json={
            "notebookId": "nb-1",
            "pageId": "page-14",
            "anchorId": "anchor-7-1",
            "strokeIds": [5, 6, 7],
            "anchorHash": "hash-abc",
            "requestVersion": 3,
            "pdfSha256": EST3306_SHA256,
            "sourcePdfPage": 13,
            "correctedText": "y_T = 1/2 + ln(P(H1)/P(H0))",
            "question": "为什么分子是 P(H0)？",
        },
    )
    assert discuss.status_code == 200
    d_data = discuss.json()
    assert d_data["requestVersion"] == 3
    assert "为什么分子是 P(H0)？" in d_data["reply"]
    assert d_data["lectureRefs"]


def test_pdf_region_lasso_accepts_empty_stroke_ids(tmp_path: Path) -> None:
    client = _build_client(tmp_path)
    margin = client.post(
        "/api/v1/tutor/margin-note",
        json={
            "notebookId": "nb-pdf",
            "pageId": "page-1",
            "anchorId": "anchor-pdf-1",
            "strokeIds": [],
            "anchorHash": "b" * 64,
            "requestVersion": 1,
            "pdfSha256": EST3306_SHA256,
            "sourcePdfPage": 13,
            "cropImageBase64": "Q1JPUA==",
            "ocrLines": [],
        },
    )
    assert margin.status_code == 200
    assert margin.json()["tentativeText"] == "PDF 讲义选区"

    discuss = client.post(
        "/api/v1/tutor/discuss",
        json={
            "notebookId": "nb-pdf",
            "pageId": "page-1",
            "anchorId": "anchor-pdf-1",
            "strokeIds": [],
            "anchorHash": "b" * 64,
            "requestVersion": 2,
            "pdfSha256": EST3306_SHA256,
            "sourcePdfPage": 13,
            "cropImageBase64": "Q1JPUA==",
            "ocrLines": [],
            "question": "这里为什么采用最大后验准则？",
        },
    )
    assert discuss.status_code == 200
    assert "最大后验准则" in discuss.json()["reply"]
