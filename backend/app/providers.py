"""Voxt-inspired remote LLM provider presets, setup persistence, and validation."""

from __future__ import annotations

import ipaddress
import json
import os
import tempfile
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any
from urllib.parse import urlparse

from .config import Settings


@dataclass(frozen=True)
class ProviderPreset:
    """Built-in provider catalog entry modeled after Voxt's LLM presets."""

    id: str
    name: str
    base_url: str
    default_model: str
    models: tuple[str, ...]
    supports_vision: bool = True
    key_optional: bool = False
    thinking_off_body: dict[str, Any] = field(default_factory=dict)
    key_url: str = ""


PROVIDER_PRESETS: tuple[ProviderPreset, ...] = (
    ProviderPreset(
        id="deepseek",
        name="DeepSeek",
        base_url="https://api.deepseek.com/v1",
        default_model="deepseek-flash",
        models=("deepseek-flash", "deepseek-v4-pro"),
        supports_vision=True,
        key_optional=False,
        thinking_off_body={"thinking": {"type": "disabled"}},
        key_url="https://platform.deepseek.com/api_keys",
    ),
    ProviderPreset(
        id="glm",
        name="Zhipu GLM",
        base_url="https://open.bigmodel.cn/api/paas/v4",
        default_model="glm-4v-flash",
        models=("glm-4v-flash", "glm-4.5v", "glm-4.6v", "glm-5.3-flash", "glm-5.4"),
        supports_vision=True,
        key_optional=False,
        thinking_off_body={"thinking": {"type": "disabled"}},
        key_url="https://bigmodel.cn/usercenter/proj-mgmt/apikeys",
    ),
    ProviderPreset(
        id="openai",
        name="OpenAI",
        base_url="https://api.openai.com/v1",
        default_model="gpt-4.1-mini",
        models=("gpt-4.1-mini", "gpt-4.1", "gpt-4o-mini"),
        supports_vision=True,
        key_optional=False,
        key_url="https://platform.openai.com/api-keys",
    ),
    ProviderPreset(
        id="gemini",
        name="Google Gemini",
        base_url="https://generativelanguage.googleapis.com/v1beta/openai",
        default_model="gemini-2.5-flash",
        models=("gemini-2.5-flash", "gemini-2.5-pro"),
        supports_vision=True,
        key_optional=False,
        thinking_off_body={"reasoning_effort": "none"},
        key_url="https://aistudio.google.com/apikey",
    ),
    ProviderPreset(
        id="openrouter",
        name="OpenRouter",
        base_url="https://openrouter.ai/api/v1",
        default_model="openai/gpt-4.1-mini",
        models=("openai/gpt-4.1-mini", "google/gemini-2.5-flash", "deepseek/deepseek-chat-v3.1"),
        supports_vision=True,
        key_optional=False,
        key_url="https://openrouter.ai/keys",
    ),
    ProviderPreset(
        id="dashscope",
        name="Qwen (Model Studio)",
        base_url="https://dashscope.aliyuncs.com/compatible-mode/v1",
        default_model="qwen-vl-plus",
        models=("qwen-vl-plus", "qwen-vl-max", "qwen-plus"),
        supports_vision=True,
        key_optional=False,
        thinking_off_body={"enable_thinking": False},
        key_url="https://bailian.console.aliyun.com/?tab=model#/api-key",
    ),
    ProviderPreset(
        id="ollama",
        name="Ollama Local",
        base_url="http://localhost:11434/v1",
        default_model="qwen2.5vl",
        models=("qwen2.5vl", "qwen3", "gemma3"),
        supports_vision=True,
        key_optional=True,
    ),
    ProviderPreset(
        id="custom",
        name="Custom (OpenAI-compatible)",
        base_url="",
        default_model="",
        models=(),
        supports_vision=True,
        key_optional=True,
    ),
    ProviderPreset(
        id="mock",
        name="Mock Deterministic (Offline)",
        base_url="",
        default_model="mock-tutor-v1",
        models=("mock-tutor-v1",),
        supports_vision=True,
        key_optional=True,
    ),
)

_PRESETS_BY_ID: dict[str, ProviderPreset] = {p.id: p for p in PROVIDER_PRESETS}


def lookup_preset(provider_id: str) -> ProviderPreset | None:
    return _PRESETS_BY_ID.get(provider_id.strip().lower())


def mask_key(key: str) -> str:
    cleaned = key.strip()
    if not cleaned:
        return ""
    if len(cleaned) >= 10:
        return f"{cleaned[:4]}...{cleaned[-4:]}"
    return "****"


def clean_key(raw: str) -> tuple[str, int]:
    """Strip whitespace/newlines (Voxt key-paste guard) and report removed chars."""
    removed = sum(1 for ch in raw if ch.isspace())
    cleaned = "".join(ch for ch in raw if not ch.isspace())
    return cleaned, removed


def validate_base_url(url: str) -> bool:
    """Allow https:// anywhere, or http:// strictly to loopback / RFC1918 local hosts."""
    trimmed = url.strip()
    if not trimmed:
        return True
    try:
        parsed = urlparse(trimmed)
    except ValueError:
        return False
    scheme = (parsed.scheme or "").lower()
    host = (parsed.hostname or "").lower().rstrip(".")
    if not host:
        return False
    if scheme == "https":
        return True
    if scheme != "http":
        return False
    if host in {"localhost", "127.0.0.1", "::1"} or host.endswith(".local"):
        return True
    try:
        ip = ipaddress.ip_address(host)
        return ip.is_loopback or ip.is_private
    except ValueError:
        return False


@dataclass
class ProviderSetup:
    id: str
    base_url: str = ""
    model: str = ""
    api_key: str = ""
    thinking: str = "off"  # "off" | "default" | "on"
    extra_body: dict[str, Any] = field(default_factory=dict)

    def to_dict(self) -> dict[str, Any]:
        return {
            "id": self.id,
            "baseUrl": self.base_url,
            "model": self.model,
            "apiKey": self.api_key,
            "thinking": self.thinking,
            "extraBody": self.extra_body,
        }

    @classmethod
    def from_dict(cls, data: dict[str, Any]) -> "ProviderSetup":
        pid = str(data.get("id", "")).strip().lower()
        thinking = str(data.get("thinking", "off") or "off").strip().lower()
        if thinking not in {"off", "default", "on"}:
            thinking = "off"
        extra = data.get("extraBody")
        return cls(
            id=pid,
            base_url=str(data.get("baseUrl", "") or "").strip().rstrip("/"),
            model=str(data.get("model", "") or "").strip(),
            api_key=clean_key(str(data.get("apiKey", "") or ""))[0],
            thinking=thinking,
            extra_body=dict(extra) if isinstance(extra, dict) else {},
        )


@dataclass(frozen=True)
class ResolvedProvider:
    provider_id: str
    base_url: str
    api_key: str
    model: str
    extra_body: dict[str, Any]
    timeout_seconds: float
    missing: str  # "" | "endpoint" | "model" | "key" | "address"
    key_optional: bool


class ProviderStore:
    """Persists remote LLM provider setups in `data_dir/providers.json`."""

    def __init__(
        self,
        data_dir: Path,
        initial_settings: Settings | None = None,
        respect_persisted: bool = True,
    ) -> None:
        self._data_dir = data_dir
        self._path = data_dir / "providers.json"
        self._timeout_seconds = initial_settings.timeout_seconds if initial_settings else 30.0
        self._active_provider = "mock"
        self._fallback_order: list[str] = []
        self._setups: dict[str, ProviderSetup] = {}

        if respect_persisted and self._path.exists():
            self._load_disk()

        if initial_settings is not None:
            self._apply_initial_settings(initial_settings, respect_persisted=respect_persisted)

    def _load_disk(self) -> None:
        try:
            raw = json.loads(self._path.read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError, TypeError):
            return
        if not isinstance(raw, dict):
            return
        active = str(raw.get("activeProvider", "") or "").strip().lower()
        if active and lookup_preset(active) is not None:
            self._active_provider = active
        raw_fallback = raw.get("fallbackOrder", [])
        if isinstance(raw_fallback, list):
            self._fallback_order = [
                str(item).strip().lower()
                for item in raw_fallback
                if isinstance(item, str) and lookup_preset(item) is not None
            ]
        raw_providers = raw.get("providers", {})
        if isinstance(raw_providers, dict):
            for pid, entry in raw_providers.items():
                if not isinstance(entry, dict):
                    continue
                setup = ProviderSetup.from_dict({"id": pid, **entry})
                if lookup_preset(setup.id) is not None:
                    self._setups[setup.id] = setup

    def _apply_initial_settings(self, settings: Settings, respect_persisted: bool) -> None:
        pid = settings.provider.strip().lower()
        if lookup_preset(pid) is None:
            pid = "custom"

        if respect_persisted and self._path.exists() and not settings.explicit_provider:
            # Persisted providers.json already took precedence; only ensure env key if missing on disk
            if settings.api_key:
                existing = self._setups.get(pid) or ProviderSetup(id=pid)
                if not existing.api_key:
                    existing.api_key = clean_key(settings.api_key)[0]
                    self._setups[pid] = existing
            return

        # Either explicit env override, non-persisted test settings, or no file on disk yet.
        # In explicit env mode, still inherit any saved API key for that provider from disk if env omitted it.
        if settings.explicit_provider and not settings.api_key and self._path.exists():
            self._load_disk()

        existing = self._setups.get(pid) or ProviderSetup(id=pid)
        cleaned_env_key = clean_key(settings.api_key)[0] if settings.api_key else existing.api_key
        preset = lookup_preset(pid)
        default_url = preset.base_url if preset else ""
        default_model = preset.default_model if preset else ""

        base_url = settings.base_url.strip().rstrip("/")
        if pid != "mock" and not base_url:
            base_url = existing.base_url or default_url

        model = settings.model.strip() or existing.model or default_model
        self._setups[pid] = ProviderSetup(
            id=pid,
            base_url=base_url if base_url != default_url else existing.base_url,
            model=model,
            api_key=cleaned_env_key,
            thinking=existing.thinking or "off",
            extra_body=existing.extra_body,
        )
        self._active_provider = pid

    def _save_disk(self) -> None:
        self._data_dir.mkdir(parents=True, exist_ok=True)
        payload = {
            "activeProvider": self._active_provider,
            "fallbackOrder": self._fallback_order,
            "providers": {pid: setup.to_dict() for pid, setup in sorted(self._setups.items())},
        }
        encoded = json.dumps(payload, ensure_ascii=False, indent=2)
        fd, tmp_name = tempfile.mkstemp(prefix=".providers-", suffix=".tmp", dir=self._data_dir)
        try:
            with os.fdopen(fd, "w", encoding="utf-8") as handle:
                handle.write(encoded)
            os.chmod(tmp_name, 0o600)
            os.replace(tmp_name, self._path)
        finally:
            if os.path.exists(tmp_name):
                try:
                    os.unlink(tmp_name)
                except OSError:
                    pass

    @property
    def active_provider(self) -> str:
        return self._active_provider

    @property
    def fallback_order(self) -> list[str]:
        return list(self._fallback_order)

    @property
    def timeout_seconds(self) -> float:
        return self._timeout_seconds

    def resolve_runtime(self, provider_id: str | None = None) -> ResolvedProvider:
        pid = (provider_id or self._active_provider).strip().lower()
        preset = lookup_preset(pid) or lookup_preset("custom")
        assert preset is not None
        setup = self._setups.get(pid) or ProviderSetup(id=pid)

        base_url = (setup.base_url or preset.base_url).strip().rstrip("/")
        model = (setup.model or preset.default_model).strip()
        api_key = setup.api_key

        extra_body: dict[str, Any] = {}
        if setup.thinking == "off" and preset.thinking_off_body:
            extra_body.update(preset.thinking_off_body)
        if setup.extra_body:
            extra_body.update(setup.extra_body)

        missing = ""
        if pid != "mock":
            if not base_url:
                missing = "endpoint"
            elif not validate_base_url(base_url):
                missing = "address"
            elif not model:
                missing = "model"
            elif not api_key and not preset.key_optional:
                missing = "key"

        return ResolvedProvider(
            provider_id=pid,
            base_url=base_url,
            api_key=api_key,
            model=model,
            extra_body=extra_body,
            timeout_seconds=self._timeout_seconds,
            missing=missing,
            key_optional=preset.key_optional,
        )

    def candidate_ids(self) -> list[str]:
        order: list[str] = [self._active_provider]
        for pid in self._fallback_order:
            if pid not in order and lookup_preset(pid) is not None:
                order.append(pid)
        return order

    def snapshot_dict(self) -> dict[str, Any]:
        providers_out: list[dict[str, Any]] = []
        for preset in PROVIDER_PRESETS:
            setup = self._setups.get(preset.id) or ProviderSetup(id=preset.id)
            resolved = self.resolve_runtime(preset.id)
            providers_out.append(
                {
                    "id": preset.id,
                    "name": preset.name,
                    "baseUrl": setup.base_url,
                    "defaultBaseUrl": preset.base_url,
                    "model": setup.model,
                    "defaultModel": preset.default_model,
                    "models": list(preset.models),
                    "supportsVision": preset.supports_vision,
                    "keyOptional": preset.key_optional,
                    "hasKey": bool(setup.api_key),
                    "keyHint": mask_key(setup.api_key),
                    "thinking": setup.thinking or "off",
                    "extraBody": setup.extra_body,
                    "keyUrl": preset.key_url,
                    "ready": resolved.missing == "",
                    "missing": resolved.missing,
                    "isActive": preset.id == self._active_provider,
                }
            )
        return {
            "activeProvider": self._active_provider,
            "fallbackOrder": list(self._fallback_order),
            "providers": providers_out,
        }

    def upsert_setup(
        self,
        provider_id: str,
        *,
        base_url: str | None = None,
        model: str | None = None,
        api_key: str | None = None,
        clear_key: bool = False,
        thinking: str | None = None,
        extra_body: dict[str, Any] | None = None,
        activate: bool = False,
        fallback_order: list[str] | None = None,
    ) -> dict[str, Any]:
        pid = provider_id.strip().lower()
        preset = lookup_preset(pid)
        if preset is None:
            raise KeyError(f"Unknown provider: {provider_id}")

        existing = self._setups.get(pid) or ProviderSetup(id=pid)

        new_url = existing.base_url
        if base_url is not None:
            trimmed_url = base_url.strip().rstrip("/")
            if trimmed_url and not validate_base_url(trimmed_url):
                raise ValueError("Invalid base URL: only https:// or local http:// endpoints are allowed")
            new_url = "" if trimmed_url == preset.base_url else trimmed_url

        new_model = existing.model if model is None else model.strip()
        if new_model == preset.default_model:
            new_model = ""

        if clear_key:
            new_key = ""
        elif api_key is not None and api_key.strip() != "":
            new_key, _ = clean_key(api_key)
        else:
            new_key = existing.api_key

        new_thinking = existing.thinking or "off"
        if thinking is not None and thinking.strip().lower() in {"off", "default", "on"}:
            new_thinking = thinking.strip().lower()

        new_extra = existing.extra_body if extra_body is None else dict(extra_body)

        self._setups[pid] = ProviderSetup(
            id=pid,
            base_url=new_url,
            model=new_model,
            api_key=new_key,
            thinking=new_thinking,
            extra_body=new_extra,
        )
        if activate:
            self._active_provider = pid
        if fallback_order is not None:
            self._fallback_order = [
                item.strip().lower()
                for item in fallback_order
                if isinstance(item, str)
                and item.strip().lower() != self._active_provider
                and lookup_preset(item.strip().lower()) is not None
            ]
        self._save_disk()
        return self.snapshot_dict()

    def set_active(
        self,
        active_provider: str,
        fallback_order: list[str] | None = None,
    ) -> dict[str, Any]:
        pid = active_provider.strip().lower()
        if lookup_preset(pid) is None:
            raise KeyError(f"Unknown provider: {active_provider}")
        self._active_provider = pid
        if fallback_order is not None:
            seen: set[str] = {pid}
            cleaned: list[str] = []
            for item in fallback_order:
                cand = item.strip().lower()
                if cand and cand not in seen and lookup_preset(cand) is not None:
                    seen.add(cand)
                    cleaned.append(cand)
            self._fallback_order = cleaned
        else:
            self._fallback_order = [p for p in self._fallback_order if p != pid]
        self._save_disk()
        return self.snapshot_dict()
