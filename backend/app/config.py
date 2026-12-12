"""Runtime configuration for the InkMate Phase 3 tutor backend."""

from __future__ import annotations

import os
from dataclasses import dataclass
from pathlib import Path
from typing import Literal

ProviderName = Literal["deepseek", "glm", "custom", "mock"]

_PROVIDER_DEFAULTS: dict[str, tuple[str, str]] = {
    "deepseek": ("https://api.deepseek.com/v1", "deepseek-flash"),
    "glm": ("https://open.bigmodel.cn/api/paas/v4", "glm-4.5v"),
    "custom": ("https://api.openai.com/v1", "gpt-4o-mini"),
    "mock": ("", "mock-tutor-v1"),
}

_BACKEND_ROOT = Path(__file__).resolve().parent.parent


@dataclass(frozen=True)
class Settings:
    """Resolved backend settings from environment or explicit test overrides."""

    provider: ProviderName
    base_url: str
    api_key: str
    model: str
    timeout_seconds: float
    knowledge_dir: Path
    data_dir: Path

    @classmethod
    def from_env(cls) -> "Settings":
        raw_provider = os.getenv("INKMATE_LLM_PROVIDER", "mock").strip().lower()
        provider: ProviderName = (
            raw_provider if raw_provider in _PROVIDER_DEFAULTS else "custom"
        )  # type: ignore[assignment]
        default_url, default_model = _PROVIDER_DEFAULTS[provider]
        base_url = os.getenv("INKMATE_LLM_BASE_URL", default_url).strip().rstrip("/")
        model = os.getenv("INKMATE_LLM_MODEL", default_model).strip() or default_model
        api_key = os.getenv("INKMATE_LLM_API_KEY", "").strip()
        timeout_seconds = float(os.getenv("INKMATE_LLM_TIMEOUT_SECONDS", "30"))
        knowledge_dir = Path(
            os.getenv("INKMATE_KNOWLEDGE_DIR", str(_BACKEND_ROOT / "knowledge"))
        ).expanduser()
        data_dir = Path(
            os.getenv("INKMATE_DATA_DIR", str(_BACKEND_ROOT / ".data"))
        ).expanduser()
        return cls(
            provider=provider,
            base_url=base_url,
            api_key=api_key,
            model=model,
            timeout_seconds=timeout_seconds,
            knowledge_dir=knowledge_dir,
            data_dir=data_dir,
        )
