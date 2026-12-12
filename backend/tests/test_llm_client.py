"""Tests for OpenAI-compatible multimodal payloads (DeepSeek & GLM) and fallbacks."""

from __future__ import annotations

import json
from pathlib import Path

import httpx
import pytest

from app.config import Settings
from app.llm_client import OpenAICompatibleTutorClient, build_openai_messages
from app.schemas import LectureRef, OcrLineInput, TutorMarginNoteRequest


def _sample_request(corrected: str | None = None) -> TutorMarginNoteRequest:
    return TutorMarginNoteRequest(
        notebookId="nb-1",
        pageId="page-1",
        anchorId="anchor-1",
        strokeIds=[10, 11],
        anchorHash="abc123",
        requestVersion=2,
        pdfSha256="c3e560b5af032d3d9c37935ea0a64973885a3ce458c7cb7055dedf2ac045f117",
        sourcePdfPage=13,
        contextImageBase64="Q09OVEVYVA==",
        cropImageBase64="Q1JPUA==",
        ocrLines=[OcrLineInput(strokeIds=[10, 11], text="y_T = 1/2 - ln(P(H0)/P(H1))", score=0.81)],
        correctedText=corrected,
    )


def test_build_openai_messages_includes_images_and_correction() -> None:
    req = _sample_request(corrected="y_T = 1/2 + ln(P(H1)/P(H0))")
    refs = [LectureRef(pageIndex=13, label="讲义第 14 页", snippet="y_T = 1/2 + ln(P(H0)/P(H1))")]
    messages = build_openai_messages(req, refs=refs, knowledge_card={"course": "EST3306", "pitfalls": []})

    assert messages[0]["role"] == "system"
    user_parts = messages[1]["content"]
    assert user_parts[0]["type"] == "text"
    assert "已由学生纠正" in user_parts[0]["text"]
    assert "y_T = 1/2 + ln(P(H1)/P(H0))" in user_parts[0]["text"]
    assert user_parts[1] == {
        "type": "image_url",
        "image_url": {"url": "data:image/png;base64,Q1JPUA=="},
    }
    assert user_parts[2] == {
        "type": "image_url",
        "image_url": {"url": "data:image/png;base64,Q09OVEVYVA=="},
    }


@pytest.mark.asyncio
@pytest.mark.parametrize(
    ("provider", "base_url", "model"),
    [
        ("deepseek", "https://api.deepseek.com/v1", "deepseek-flash"),
        ("glm", "https://open.bigmodel.cn/api/paas/v4", "glm-4.5v"),
    ],
)
async def test_openai_compatible_client_works_for_deepseek_and_glm(
    tmp_path: Path, provider: str, base_url: str, model: str
) -> None:
    captured: dict[str, object] = {}

    def handler(request: httpx.Request) -> httpx.Response:
        captured["url"] = str(request.url)
        captured["auth"] = request.headers.get("Authorization")
        captured["body"] = json.loads(request.content.decode("utf-8"))
        return httpx.Response(
            200,
            json={
                "choices": [
                    {
                        "message": {
                            "content": json.dumps(
                                {
                                    "tentativeText": "y_T = 1/2 + ln(P(H1)/P(H0))",
                                    "hint": "检查第 10 页 λ0 分子分母顺序。",
                                    "reply": "",
                                    "notes": "ok",
                                },
                                ensure_ascii=False,
                            )
                        }
                    }
                ]
            },
        )

    transport = httpx.MockTransport(handler)
    async with httpx.AsyncClient(transport=transport) as http_client:
        settings = Settings(
            provider=provider,  # type: ignore[arg-type]
            base_url=base_url,
            api_key="test-key",
            model=model,
            timeout_seconds=10.0,
            knowledge_dir=tmp_path,
            data_dir=tmp_path,
        )
        client = OpenAICompatibleTutorClient(settings=settings, http_client=http_client)
        out = await client.generate_margin_note(
            _sample_request(corrected="y_T = 1/2 + ln(P(H1)/P(H0))"),
            refs=[],
            knowledge_card=None,
        )

    assert captured["url"] == f"{base_url}/chat/completions"
    assert captured["auth"] == "Bearer test-key"
    assert captured["body"]["model"] == model  # type: ignore[index]
    assert out.degraded is False
    assert out.hint == "检查第 10 页 λ0 分子分母顺序。"


@pytest.mark.asyncio
async def test_openai_client_degrades_gracefully_on_upstream_error(tmp_path: Path) -> None:
    def failing_handler(request: httpx.Request) -> httpx.Response:
        return httpx.Response(503, json={"error": "unavailable"})

    transport = httpx.MockTransport(failing_handler)
    async with httpx.AsyncClient(transport=transport) as http_client:
        settings = Settings(
            provider="deepseek",
            base_url="https://api.deepseek.com/v1",
            api_key="test-key",
            model="deepseek-flash",
            timeout_seconds=5.0,
            knowledge_dir=tmp_path,
            data_dir=tmp_path,
        )
        client = OpenAICompatibleTutorClient(settings=settings, http_client=http_client)
        out = await client.generate_margin_note(_sample_request(), refs=[], knowledge_card=None)

    assert out.degraded is True
    assert out.passed is False
    assert "HTTPStatusError" in out.notes
