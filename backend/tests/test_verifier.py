"""Tests for SymPy EST3306 Ch7 symbolic verifier and graceful fallback."""

from __future__ import annotations

import json
from pathlib import Path

from fastapi.testclient import TestClient

from app.config import Settings
from app.main import create_app
from app.verifier import verify_derivation_step

EST3306_SHA256 = "c3e560b5af032d3d9c37935ea0a64973885a3ce458c7cb7055dedf2ac045f117"
KNOWLEDGE_DIR = Path(__file__).resolve().parent.parent / "knowledge"
CARD = json.loads((KNOWLEDGE_DIR / "est3306_ch7_optimal_receiver.json").read_text(encoding="utf-8"))


def test_ex7_1_equivalent_forms_and_error_cases() -> None:
    # Exact canonical & algebraically equivalent rewrite
    ok1 = verify_derivation_step("y_T = 1/2 + ln(P(H0)/P(H1))", CARD)
    assert ok1.method == "sympy"
    assert ok1.applied is True
    assert ok1.passed is True

    ok2 = verify_derivation_step(r"y_T = \frac{1}{2} - \ln\frac{P(H_1)}{P(H_0)}", CARD)
    assert ok2.method == "sympy"
    assert ok2.passed is True

    # Benchmark case-7-1-sign-error
    err_sign = verify_derivation_step("y_T = 1/2 - ln(P(H0)/P(H1))", CARD)
    assert err_sign.method == "sympy"
    assert err_sign.passed is False
    assert err_sign.pitfall_id == "log_sign_flip"
    assert err_sign.ref is not None and err_sign.ref.pageIndex == 13

    # Benchmark case-7-1-prior-inverted
    err_prior = verify_derivation_step("y_T = 1/2 + ln(P(H1)/P(H0))", CARD)
    assert err_prior.method == "sympy"
    assert err_prior.passed is False
    assert err_prior.pitfall_id == "prior_ratio_inverted"
    assert err_prior.ref is not None and err_prior.ref.pageIndex == 9


def test_ex7_4_2ask_and_binary_ber_cases() -> None:
    ok = verify_derivation_step(r"P_e = \frac{1}{2} \operatorname{erfc}\left(\sqrt{\frac{A^2 T}{8 N_0}}\right)", CARD)
    assert ok.method == "sympy"
    assert ok.passed is True

    # Benchmark case-7-4-missing-half
    err_half = verify_derivation_step("P_e = erfc(sqrt(A^2*T/(8*N_0)))", CARD)
    assert err_half.method == "sympy"
    assert err_half.passed is False
    assert err_half.pitfall_id == "missing_half_in_erfc"
    assert err_half.ref is not None and err_half.ref.pageIndex == 38

    # Benchmark case-7-4-energy-avg
    err_energy = verify_derivation_step("P_e = 1/2 * erfc(sqrt(A^2*T/(4*N_0)))", CARD)
    assert err_energy.method == "sympy"
    assert err_energy.passed is False
    assert err_energy.pitfall_id == "average_energy_vs_s1"
    assert err_energy.ref is not None and err_energy.ref.pageIndex == 44


def test_out_of_scope_falls_back_gracefully() -> None:
    prose = verify_derivation_step("先画出高斯概率密度曲线并讨论积分区间", CARD)
    assert prose.applied is False
    assert prose.method == "vlm-only"
    assert prose.passed is True

    other_eq = verify_derivation_step("f(t) = cos(2*t) + sin(t)", CARD)
    assert other_eq.applied is False
    assert other_eq.method == "vlm-only"


def test_api_margin_note_sympy_flips_on_transcription_correction(tmp_path: Path) -> None:
    settings = Settings(
        provider="mock",
        base_url="",
        api_key="",
        model="mock-tutor-v1",
        timeout_seconds=5.0,
        knowledge_dir=KNOWLEDGE_DIR,
        data_dir=tmp_path,
    )
    client = TestClient(create_app(settings=settings))

    # Bad OCR missing sign -> SymPy catches sign flip
    r1 = client.post(
        "/api/v1/tutor/margin-note",
        json={
            "notebookId": "nb-1",
            "pageId": "p-14",
            "anchorId": "a-1",
            "strokeIds": [1, 2],
            "anchorHash": "h-1",
            "requestVersion": 1,
            "pdfSha256": EST3306_SHA256,
            "sourcePdfPage": 13,
            "ocrLines": [{"strokeIds": [1, 2], "text": "y_T = 1/2 - ln(P(H0)/P(H1))", "score": 0.7}],
        },
    )
    assert r1.status_code == 200
    d1 = r1.json()
    assert d1["verification"]["method"] == "sympy"
    assert d1["verification"]["passed"] is False
    assert any(ref["pageIndex"] == 13 for ref in d1["lectureRefs"])

    # Student corrects transcription to valid formula -> SymPy passes
    r2 = client.post(
        "/api/v1/tutor/margin-note",
        json={
            "notebookId": "nb-1",
            "pageId": "p-14",
            "anchorId": "a-1",
            "strokeIds": [1, 2],
            "anchorHash": "h-1",
            "requestVersion": 2,
            "pdfSha256": EST3306_SHA256,
            "sourcePdfPage": 13,
            "ocrLines": [{"strokeIds": [1, 2], "text": "y_T = 1/2 - ln(P(H0)/P(H1))", "score": 0.7}],
            "correctedText": "y_T = 1/2 + ln(P(H0)/P(H1))",
        },
    )
    assert r2.status_code == 200
    d2 = r2.json()
    assert d2["requestVersion"] == 2
    assert d2["verification"]["method"] == "sympy"
    assert d2["verification"]["passed"] is True
