"""Tests for Voxt-style LLM provider configuration, masking, hot-reload, and failover."""

from __future__ import annotations

import json
from pathlib import Path

import httpx
import pytest
from fastapi.testclient import TestClient

from app.config import Settings
from app.main import create_app

KNOWLEDGE_DIR = Path(__file__).resolve().parent.parent / "knowledge"


def test_provider_list_masks_keys_preserves_saved_key_and_strips_whitespace(tmp_path: Path) -> None:
    app = create_app(
        settings=Settings(
            provider="mock",
            base_url="",
            api_key="",
            model="mock-tutor-v1",
            timeout_seconds=10.0,
            knowledge_dir=KNOWLEDGE_DIR,
            data_dir=tmp_path,
        )
    )
    client = TestClient(app)

    initial = client.get("/api/v1/providers")
    assert initial.status_code == 200
    snap = initial.json()
    assert snap["activeProvider"] == "mock"
    ids = [p["id"] for p in snap["providers"]]
    assert ids[:2] == ["deepseek", "glm"]

    # Configure DeepSeek with accidental spaces/newlines in pasted key
    saved = client.put(
        "/api/v1/providers/deepseek",
        json={
            "apiKey": "sk-test1234\n  abcd9999 ",
            "model": "deepseek-flash",
            "thinking": "off",
            "activate": True,
            "fallbackOrder": ["glm"],
        },
    )
    assert saved.status_code == 200
    s_data = saved.json()
    assert s_data["activeProvider"] == "deepseek"
    assert s_data["fallbackOrder"] == ["glm"]
    ds = next(p for p in s_data["providers"] if p["id"] == "deepseek")
    assert ds["hasKey"] is True
    assert ds["keyHint"] == "sk-t...9999"
    assert "sk-test1234" not in saved.text
    assert ds["ready"] is True

    # Live /health reflects active provider immediately without restarting
    health = client.get("/health")
    assert health.status_code == 200
    assert health.json() == {"status": "ok", "provider": "deepseek", "model": "deepseek-flash"}

    # Updating model with empty apiKey preserves existing key on disk
    updated = client.put(
        "/api/v1/providers/deepseek",
        json={"model": "deepseek-v4-pro", "apiKey": "", "activate": True},
    )
    assert updated.status_code == 200
    ds2 = next(p for p in updated.json()["providers"] if p["id"] == "deepseek")
    assert ds2["hasKey"] is True
    assert ds2["keyHint"] == "sk-t...9999"
    assert client.get("/health").json()["model"] == "deepseek-v4-pro"

    # Reject insecure non-local http endpoint
    bad = client.put(
        "/api/v1/providers/custom",
        json={"baseUrl": "http://example.com/v1", "model": "m"},
    )
    assert bad.status_code == 422


@pytest.mark.asyncio
async def test_provider_probe_and_automatic_failover(tmp_path: Path) -> None:
    calls: list[str] = []

    def handler(request: httpx.Request) -> httpx.Response:
        url = str(request.url)
        calls.append(f"{request.method} {url}")
        if "api.deepseek.com" in url:
            if request.method == "POST":
                return httpx.Response(503, json={"error": "upstream down"})
            return httpx.Response(200, json={"data": [{"id": "deepseek-flash"}]})
        if "open.bigmodel.cn" in url:
            if request.method == "GET":
                return httpx.Response(200, json={"data": [{"id": "glm-4v-flash"}]})
            return httpx.Response(
                200,
                json={
                    "choices": [
                        {
                            "message": {
                                "content": json.dumps(
                                    {
                                        "tentativeText": "y_T = 1/2 - ln(P(H0)/P(H1))",
                                        "hint": "来自备选 GLM 的符号提示。",
                                        "reply": "",
                                        "notes": "glm-ok",
                                    },
                                    ensure_ascii=False,
                                )
                            }
                        }
                    ]
                },
            )
        return httpx.Response(404)

    async with httpx.AsyncClient(transport=httpx.MockTransport(handler)) as http_client:
        app = create_app(
            settings=Settings(
                provider="deepseek",
                base_url="https://api.deepseek.com/v1",
                api_key="sk-primary-12345",
                model="deepseek-flash",
                timeout_seconds=5.0,
                knowledge_dir=KNOWLEDGE_DIR,
                data_dir=tmp_path,
            ),
            http_client=http_client,
        )
        client = TestClient(app)

        # Configure GLM as fallback
        client.put(
            "/api/v1/providers/glm",
            json={
                "apiKey": "glm-backup-99999",
                "model": "glm-4v-flash",
                "activate": False,
                "fallbackOrder": ["glm"],
            },
        )
        client.put(
            "/api/v1/providers/active",
            json={"activeProvider": "deepseek", "fallbackOrder": ["glm"]},
        )

        # Probe GLM directly
        probe = client.post(
            "/api/v1/providers/test",
            json={"providerId": "glm"},
        )
        assert probe.status_code == 200
        p_data = probe.json()
        assert p_data["ok"] is True
        assert "glm-4v-flash" in p_data["availableModels"]

        # Margin-note fails over from DeepSeek 503 to GLM 200 seamlessly
        note = client.post(
            "/api/v1/tutor/margin-note",
            json={
                "notebookId": "nb-failover",
                "pageId": "p-1",
                "anchorId": "a-1",
                "strokeIds": [1],
                "anchorHash": "h-1",
                "requestVersion": 1,
                "ocrLines": [{"strokeIds": [1], "text": "a + b = c"}],
            },
        )
        assert note.status_code == 200
        n_data = note.json()
        assert n_data["degraded"] is False
        assert n_data["hint"] == "来自备选 GLM 的符号提示。"
        assert any("api.deepseek.com" in c for c in calls)
        assert any("open.bigmodel.cn" in c for c in calls)
