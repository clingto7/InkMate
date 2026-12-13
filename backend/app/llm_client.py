"""OpenAI-compatible multimodal client (DeepSeek / GLM) + deterministic mock tutor."""

from __future__ import annotations

import json
import re
import time
from dataclasses import dataclass
from typing import Any, Protocol

import httpx

from .config import Settings
from .providers import (
    ProviderStore,
    ResolvedProvider,
    clean_key,
    lookup_preset,
    validate_base_url,
)
from .schemas import (
    LectureRef,
    ProviderTestResponse,
    TutorDiscussRequest,
    TutorMarginNoteRequest,
    VerificationInfo,
)
from .verifier import VerificationOutcome, verify_derivation_step

_SYSTEM_PROMPT = (
    "你是「墨伴」大学理工科手写推导学习伙伴。"
    "规则：1) 严格依据学生笔迹原图、转录/纠错文本与提供的讲义出处回答，不得编造讲义页码；"
    "2) 若学生已提供 correctedText，必须将其视为唯一可信表达式，不得退回旧误读；"
    "3) 只给出不剧透最终答案的 L1 方向性提示，引导学习者自己写出下一步；"
    "4) 仅输出严格 JSON：{\"tentativeText\": str, \"hint\": str, \"reply\": str, \"notes\": str}。"
)


@dataclass
class TutorModelOutput:
    tentative_text: str
    hint: str
    reply: str
    method: str
    passed: bool
    notes: str
    degraded: bool


class TutorClient(Protocol):
    async def generate_margin_note(
        self,
        req: TutorMarginNoteRequest,
        refs: list[LectureRef],
        knowledge_card: dict[str, Any] | None,
    ) -> TutorModelOutput: ...

    async def generate_discussion(
        self,
        req: TutorDiscussRequest,
        refs: list[LectureRef],
        knowledge_card: dict[str, Any] | None,
    ) -> TutorModelOutput: ...


def _effective_text(req: TutorMarginNoteRequest) -> str:
    if req.correctedText and req.correctedText.strip():
        return req.correctedText.strip()
    joined = " ; ".join(line.text.strip() for line in req.ocrLines if line.text.strip())
    if joined:
        return joined
    if not req.strokeIds:
        return "（已圈选 PDF 讲义区域，请直接查看裁剪图中的讲义内容）"
    return "（未提供行级转写，请结合笔迹图像识别）"


def _select_card_context(
    knowledge_card: dict[str, Any] | None, query_text: str, current_page: int | None
) -> dict[str, Any] | None:
    if not knowledge_card:
        return None
    frameworks = knowledge_card.get("frameworks", [])
    pitfalls = knowledge_card.get("pitfalls", [])
    formulas = knowledge_card.get("formulas", [])
    matched_pitfalls = [
        p
        for p in pitfalls
        if any(tok in query_text.lower() for tok in ("y_t", "ln", "p(h", "erfc", "2ask", "-"))
        or (current_page is not None and p.get("pageIndex") == current_page)
    ]
    return {
        "course": knowledge_card.get("course"),
        "chapter": knowledge_card.get("chapter"),
        "formulas": formulas[:5],
        "pitfalls": (matched_pitfalls or pitfalls)[:3],
        "frameworks": frameworks[:3],
    }


def build_openai_messages(
    req: TutorMarginNoteRequest,
    refs: list[LectureRef],
    knowledge_card: dict[str, Any] | None,
    question: str | None = None,
    verification: VerificationOutcome | None = None,
) -> list[dict[str, Any]]:
    """Build an OpenAI-compatible multimodal chat payload for DeepSeek or GLM."""
    effective = _effective_text(req)
    card_slice = _select_card_context(knowledge_card, effective, req.sourcePdfPage)

    pdf_region_mode = (not req.strokeIds) and (not req.correctedText) and (not req.ocrLines)
    context_sections = [
        f"当前笔记页 ID: {req.pageId}，讲义页码(0-based): {req.sourcePdfPage}",
        (
            "圈选对象: PDF 讲义原文区域（无手写笔画，请重点查看第一张局部裁剪图）"
            if pdf_region_mode
            else f"圈选笔画 ID: {req.strokeIds}"
        ),
        f"当前有效表达式（{'已由学生纠正' if req.correctedText else '讲义选区' if pdf_region_mode else '本地暂定转写'}）: {effective}",
    ]
    if verification and verification.applied:
        context_sections.append(
            f"SymPy 符号核验结果：passed={verification.passed}，"
            f"pitfall={verification.pitfall_id or 'none'}，notes={verification.notes}"
        )
    if refs:
        formatted_refs = "\n".join(f"- [{r.label}]: {r.snippet}" for r in refs)
        context_sections.append(f"检索到的讲义出处：\n{formatted_refs}")
    if card_slice:
        context_sections.append(
            "讲义知识卡摘要：\n" + json.dumps(card_slice, ensure_ascii=False)
        )
    if req.messages:
        history = "\n".join(f"{m.role}({m.source}): {m.text}" for m in req.messages[-6:])
        context_sections.append(f"该锚点近期讨论：\n{history}")
    if question:
        context_sections.append(f"学生本次追问：{question}")
    elif pdf_region_mode:
        context_sections.append(
            "学生直接圈选了 PDF 讲义的这一区域（暂无手写笔画）。请先识别裁剪图中的公式/概念并用简短一句话写入 tentativeText，"
            "再结合讲义出处在 hint 中给出精炼点拨、关键推导前提或可追问切入点。"
        )
    else:
        context_sections.append("请基于圈选内容给出暂定转写（如已有纠错则保留）与一句不剧透答案的页边提示。")

    content: list[dict[str, Any]] = [{"type": "text", "text": "\n\n".join(context_sections)}]
    if req.cropImageBase64.strip():
        content.append(
            {
                "type": "image_url",
                "image_url": {"url": f"data:image/png;base64,{req.cropImageBase64.strip()}"},
            }
        )
    if req.contextImageBase64.strip():
        content.append(
            {
                "type": "image_url",
                "image_url": {"url": f"data:image/png;base64,{req.contextImageBase64.strip()}"},
            }
        )

    return [
        {"role": "system", "content": _SYSTEM_PROMPT},
        {"role": "user", "content": content},
    ]


def _parse_model_json(raw_text: str, fallback_text: str) -> tuple[str, str, str, str, bool]:
    cleaned = raw_text.strip()
    fence_match = re.search(r"```(?:json)?\s*(\{.*?\})\s*```", cleaned, re.DOTALL)
    if fence_match:
        cleaned = fence_match.group(1)
    try:
        data = json.loads(cleaned)
        tentative = str(data.get("tentativeText") or fallback_text).strip()
        hint = str(data.get("hint") or "").strip()
        reply = str(data.get("reply") or hint).strip()
        notes = str(data.get("notes") or "").strip()
        return tentative, hint or reply, reply or hint, notes, False
    except (json.JSONDecodeError, TypeError, ValueError):
        snippet = cleaned[:300] if cleaned else "模型返回格式异常，已保留原始提示文本。"
        return fallback_text, snippet, snippet, "non-json-fallback", True


class MockTutorClient:
    """Deterministic offline tutor for tests and zero-key smoke checks."""

    def _hint_from_context(
        self, effective: str, refs: list[LectureRef], knowledge_card: dict[str, Any] | None
    ) -> str:
        lower = effective.lower()
        if knowledge_card:
            pitfalls = knowledge_card.get("pitfalls", [])
            if "p(h1)/p(h0)" in lower or "h1)/p(h0" in lower:
                for p in pitfalls:
                    if p.get("id") == "prior_ratio_inverted":
                        return str(p["socraticHint"])
            if "1/2 - ln" in lower or "-ln" in lower or "- ln" in lower:
                for p in pitfalls:
                    if p.get("id") == "log_sign_flip":
                        return str(p["socraticHint"])
            if "erfc" in lower and "1/2" not in lower and "0.5" not in lower:
                for p in pitfalls:
                    if p.get("id") == "missing_half_in_erfc":
                        return str(p["socraticHint"])
        if refs:
            return f"对照{refs[0].label}中的推导条件，检查这一步变换前后的系数与符号是否一致。"
        return "先核对这一步所依赖的准则或条件，试着在下一行写出化简前的等价式。"

    async def generate_margin_note(
        self,
        req: TutorMarginNoteRequest,
        refs: list[LectureRef],
        knowledge_card: dict[str, Any] | None,
    ) -> TutorModelOutput:
        if not req.strokeIds and not req.correctedText and not req.ocrLines:
            ref_hint = (
                f"已定位讲义区域（可结合{refs[0].label}继续追问具体推导细节）。"
                if refs
                else "已框选讲义区域，可点击「问墨伴」针对这段原文继续追问。"
            )
            return TutorModelOutput(
                tentative_text="PDF 讲义选区",
                hint=ref_hint,
                reply=ref_hint,
                method="mock",
                passed=True,
                notes="mock-pdf-region",
                degraded=False,
            )
        effective = _effective_text(req)
        verification = verify_derivation_step(effective, knowledge_card)
        if verification.applied:
            if not verification.passed and verification.hint_override:
                hint = verification.hint_override
            elif verification.passed:
                hint = "当前这一步经符号核验等价成立，可顺着讲义继续写出下一步或验证边界条件。"
            else:
                hint = self._hint_from_context(effective, refs, knowledge_card)
            return TutorModelOutput(
                tentative_text=effective,
                hint=hint,
                reply=hint,
                method="sympy",
                passed=verification.passed,
                notes=verification.notes,
                degraded=False,
            )

        hint = self._hint_from_context(effective, refs, knowledge_card)
        return TutorModelOutput(
            tentative_text=effective,
            hint=hint,
            reply=hint,
            method="mock",
            passed=True,
            notes="mock-deterministic",
            degraded=False,
        )

    async def generate_discussion(
        self,
        req: TutorDiscussRequest,
        refs: list[LectureRef],
        knowledge_card: dict[str, Any] | None,
    ) -> TutorModelOutput:
        effective = _effective_text(req)
        verification = verify_derivation_step(effective, knowledge_card)
        ref_tag = f"（参考{refs[0].label}）" if refs else ""
        if verification.applied and not verification.passed and verification.hint_override:
            reply = f"{verification.hint_override}（针对追问「{req.question}」{ref_tag}）"
        else:
            reply = (
                f"针对你对「{effective}」的追问“{req.question}”{ref_tag}："
                "把准则或似然比原始不等式写回上一行，再两边同时化简或移项核对每一步条件。"
            )
        return TutorModelOutput(
            tentative_text=effective,
            hint=reply,
            reply=reply,
            method=verification.method if verification.applied else "mock",
            passed=verification.passed if verification.applied else True,
            notes=verification.notes if verification.applied else "mock-deterministic",
            degraded=False,
        )


class OpenAICompatibleTutorClient:
    """Calls DeepSeek / GLM / custom OpenAI-compatible multimodal chat endpoints."""

    def __init__(
        self,
        settings: Settings,
        http_client: httpx.AsyncClient | None = None,
        extra_body: dict[str, Any] | None = None,
    ) -> None:
        self._settings = settings
        self._http_client = http_client
        self._extra_body = dict(extra_body) if extra_body else {}

    async def _call(
        self,
        req: TutorMarginNoteRequest,
        refs: list[LectureRef],
        knowledge_card: dict[str, Any] | None,
        question: str | None = None,
    ) -> TutorModelOutput:
        effective = _effective_text(req)
        pre_verification = verify_derivation_step(effective, knowledge_card)
        if (not self._settings.api_key and self._settings.provider not in {"ollama", "custom", "mock"}) or not self._settings.base_url:
            return TutorModelOutput(
                tentative_text=effective,
                hint="后端未配置有效模型密钥，已保留本地暂定转写，请补充配置或稍后重试。",
                reply="后端未配置有效模型密钥，暂无法在线追问。",
                method=pre_verification.method if pre_verification.applied else "vlm-only",
                passed=pre_verification.passed if pre_verification.applied else False,
                notes="missing-api-key",
                degraded=True,
            )

        messages = build_openai_messages(
            req,
            refs,
            knowledge_card,
            question=question,
            verification=pre_verification,
        )
        payload: dict[str, Any] = {
            "model": self._settings.model,
            "messages": messages,
            "temperature": 0.2,
        }
        for key, value in self._extra_body.items():
            if key not in {"model", "messages"}:
                payload[key] = value
        headers = {"Content-Type": "application/json"}
        if self._settings.api_key:
            headers["Authorization"] = f"Bearer {self._settings.api_key}"
        url = f"{self._settings.base_url}/chat/completions"

        try:
            if self._http_client is not None:
                resp = await self._http_client.post(url, json=payload, headers=headers)
            else:
                async with httpx.AsyncClient(timeout=self._settings.timeout_seconds) as client:
                    resp = await client.post(url, json=payload, headers=headers)
            resp.raise_for_status()
            body = resp.json()
            raw_text = body["choices"][0]["message"]["content"]
            if isinstance(raw_text, list):
                raw_text = "\n".join(
                    str(part.get("text", "")) for part in raw_text if isinstance(part, dict)
                )
        except Exception as exc:  # noqa: BLE001 - graceful tutor fallback required by ADR-0005
            fallback = (
                f"暂未能连接外部模型（{type(exc).__name__}）；"
                f"可先对照{refs[0].label if refs else '当前讲义'}检查这一步的条件与符号。"
            )
            if pre_verification.applied and not pre_verification.passed and pre_verification.hint_override:
                fallback = pre_verification.hint_override
            return TutorModelOutput(
                tentative_text=effective,
                hint=fallback,
                reply=fallback,
                method=pre_verification.method if pre_verification.applied else "vlm-only",
                passed=pre_verification.passed if pre_verification.applied else False,
                notes=f"upstream-error:{type(exc).__name__}",
                degraded=True,
            )

        tentative, hint, reply, notes, degraded = _parse_model_json(str(raw_text), effective)
        if req.correctedText and req.correctedText.strip():
            tentative = req.correctedText.strip()
        final_verification = (
            pre_verification
            if pre_verification.applied
            else verify_derivation_step(tentative, knowledge_card)
        )
        if final_verification.applied:
            return TutorModelOutput(
                tentative_text=tentative,
                hint=hint,
                reply=reply,
                method="sympy",
                passed=final_verification.passed,
                notes=final_verification.notes,
                degraded=degraded,
            )
        return TutorModelOutput(
            tentative_text=tentative,
            hint=hint,
            reply=reply,
            method="vlm-only",
            passed=not degraded,
            notes=notes,
            degraded=degraded,
        )

    async def generate_margin_note(
        self,
        req: TutorMarginNoteRequest,
        refs: list[LectureRef],
        knowledge_card: dict[str, Any] | None,
    ) -> TutorModelOutput:
        return await self._call(req, refs, knowledge_card, question=None)

    async def generate_discussion(
        self,
        req: TutorDiscussRequest,
        refs: list[LectureRef],
        knowledge_card: dict[str, Any] | None,
    ) -> TutorModelOutput:
        return await self._call(req, refs, knowledge_card, question=req.question)


class DynamicTutorClient:
    """Resolves active provider setup per request with Voxt-style failover."""

    def __init__(
        self,
        provider_store: ProviderStore,
        http_client: httpx.AsyncClient | None = None,
    ) -> None:
        self._store = provider_store
        self._http_client = http_client
        self._mock = MockTutorClient()

    def _build_client(self, resolved: ResolvedProvider) -> TutorClient:
        if resolved.provider_id == "mock":
            return self._mock
        temp_settings = Settings(
            provider=resolved.provider_id,  # type: ignore[arg-type]
            base_url=resolved.base_url,
            api_key=resolved.api_key,
            model=resolved.model,
            timeout_seconds=resolved.timeout_seconds,
            knowledge_dir=self._store._data_dir,
            data_dir=self._store._data_dir,
        )
        return OpenAICompatibleTutorClient(
            settings=temp_settings,
            http_client=self._http_client,
            extra_body=resolved.extra_body,
        )

    async def _run_with_failover(self, call_fn_name: str, *args: Any, **kwargs: Any) -> TutorModelOutput:
        candidates = self._store.candidate_ids()
        first_resolved = self._store.resolve_runtime(candidates[0] if candidates else None)
        if not first_resolved.missing:
            first_client = self._build_client(first_resolved)
            first_out = await getattr(first_client, call_fn_name)(*args, **kwargs)
            if not first_out.degraded:
                return first_out
        else:
            first_out = await self._build_client(first_resolved).__getattribute__(call_fn_name)(*args, **kwargs)

        for backup_id in candidates[1:]:
            resolved = self._store.resolve_runtime(backup_id)
            if resolved.missing:
                continue
            backup_client = self._build_client(resolved)
            backup_out = await getattr(backup_client, call_fn_name)(*args, **kwargs)
            if not backup_out.degraded:
                note = f"{backup_out.notes};failover:{first_resolved.provider_id}->{backup_id}".strip(";")
                backup_out.notes = note
                return backup_out
        return first_out

    async def generate_margin_note(
        self,
        req: TutorMarginNoteRequest,
        refs: list[LectureRef],
        knowledge_card: dict[str, Any] | None,
    ) -> TutorModelOutput:
        return await self._run_with_failover("generate_margin_note", req, refs=refs, knowledge_card=knowledge_card)

    async def generate_discussion(
        self,
        req: TutorDiscussRequest,
        refs: list[LectureRef],
        knowledge_card: dict[str, Any] | None,
    ) -> TutorModelOutput:
        return await self._run_with_failover("generate_discussion", req, refs=refs, knowledge_card=knowledge_card)


async def test_provider_connection(
    provider_store: ProviderStore,
    provider_id: str,
    *,
    base_url: str | None = None,
    model: str | None = None,
    api_key: str | None = None,
    thinking: str | None = None,
    http_client: httpx.AsyncClient | None = None,
) -> ProviderTestResponse:
    """Run a quick Voxt-style connection test against a provider without touching persisted state."""
    pid = provider_id.strip().lower()
    preset = lookup_preset(pid)
    if preset is None:
        return ProviderTestResponse(ok=False, providerId=pid, model="", message=f"未知供应商: {provider_id}")

    if pid == "mock":
        return ProviderTestResponse(
            ok=True,
            providerId="mock",
            model=model or "mock-tutor-v1",
            latencyMs=1,
            message="本地 Mock 通道就绪",
            availableModels=["mock-tutor-v1"],
        )

    saved = provider_store.resolve_runtime(pid)
    resolved_url = (base_url.strip().rstrip("/") if base_url is not None and base_url.strip() else saved.base_url)
    resolved_model = (model.strip() if model is not None and model.strip() else saved.model)
    cleaned_chars = 0
    if api_key is not None and api_key.strip() != "":
        resolved_key, cleaned_chars = clean_key(api_key)
    else:
        resolved_key = saved.api_key

    if not resolved_url:
        return ProviderTestResponse(ok=False, providerId=pid, model=resolved_model, message="请填写接口地址")
    if not validate_base_url(resolved_url):
        return ProviderTestResponse(ok=False, providerId=pid, model=resolved_model, message="地址无效：远端必须使用 HTTPS")
    if not resolved_model:
        return ProviderTestResponse(ok=False, providerId=pid, model="", message="请填写或选择一个模型")
    if not resolved_key and not preset.key_optional:
        return ProviderTestResponse(ok=False, providerId=pid, model=resolved_model, message="请先粘贴该服务的 API Key")

    extra_body: dict[str, Any] = {}
    chosen_thinking = (thinking or "off").strip().lower()
    if chosen_thinking == "off" and preset.thinking_off_body:
        extra_body.update(preset.thinking_off_body)

    headers = {"Content-Type": "application/json"}
    if resolved_key:
        headers["Authorization"] = f"Bearer {resolved_key}"

    payload: dict[str, Any] = {
        "model": resolved_model,
        "max_tokens": 16,
        "messages": [{"role": "user", "content": "Reply OK only."}],
    }
    payload.update(extra_body)

    t0 = time.monotonic()
    available_models: list[str] = []
    try:
        async def _execute(client: httpx.AsyncClient) -> httpx.Response:
            nonlocal available_models
            chat_resp = await client.post(f"{resolved_url}/chat/completions", json=payload, headers=headers)
            try:
                models_resp = await client.get(f"{resolved_url}/models", headers=headers)
                if models_resp.status_code == 200:
                    data = models_resp.json().get("data", [])
                    if isinstance(data, list):
                        available_models = [
                            str(item.get("id")) for item in data if isinstance(item, dict) and item.get("id")
                        ][:20]
            except Exception:  # noqa: BLE001
                pass
            return chat_resp

        if http_client is not None:
            resp = await _execute(http_client)
        else:
            async with httpx.AsyncClient(timeout=15.0) as client:
                resp = await _execute(client)

        latency_ms = max(1, int((time.monotonic() - t0) * 1000))
        if resp.status_code >= 400:
            detail = resp.text[:160].strip()
            return ProviderTestResponse(
                ok=False,
                providerId=pid,
                model=resolved_model,
                latencyMs=latency_ms,
                message=f"HTTP {resp.status_code}: {detail}",
                availableModels=available_models,
                cleanedKeyChars=cleaned_chars,
            )
        return ProviderTestResponse(
            ok=True,
            providerId=pid,
            model=resolved_model,
            latencyMs=latency_ms,
            message=f"连接正常 · {latency_ms} ms",
            availableModels=available_models,
            cleanedKeyChars=cleaned_chars,
        )
    except Exception as exc:  # noqa: BLE001
        latency_ms = max(1, int((time.monotonic() - t0) * 1000))
        return ProviderTestResponse(
            ok=False,
            providerId=pid,
            model=resolved_model,
            latencyMs=latency_ms,
            message=f"连接失败 ({type(exc).__name__}): {exc}",
            cleanedKeyChars=cleaned_chars,
        )


def create_tutor_client(
    settings: Settings, http_client: httpx.AsyncClient | None = None
) -> TutorClient:
    if settings.provider == "mock":
        return MockTutorClient()
    return OpenAICompatibleTutorClient(settings=settings, http_client=http_client)


def to_verification(output: TutorModelOutput) -> VerificationInfo:
    method = output.method if output.method in {"sympy", "vlm-only", "mock"} else "vlm-only"
    return VerificationInfo(method=method, passed=output.passed, notes=output.notes)
