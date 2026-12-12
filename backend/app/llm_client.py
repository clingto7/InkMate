"""OpenAI-compatible multimodal client (DeepSeek / GLM) + deterministic mock tutor."""

from __future__ import annotations

import json
import re
from dataclasses import dataclass
from typing import Any, Protocol

import httpx

from .config import Settings
from .schemas import LectureRef, TutorDiscussRequest, TutorMarginNoteRequest, VerificationInfo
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
    return joined or "（未提供行级转写，请结合笔迹图像识别）"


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

    context_sections = [
        f"当前笔记页 ID: {req.pageId}，讲义页码(0-based): {req.sourcePdfPage}",
        f"圈选笔画 ID: {req.strokeIds}",
        f"当前有效表达式（{'已由学生纠正' if req.correctedText else '本地暂定转写'}）: {effective}",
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
    ) -> None:
        self._settings = settings
        self._http_client = http_client

    async def _call(
        self,
        req: TutorMarginNoteRequest,
        refs: list[LectureRef],
        knowledge_card: dict[str, Any] | None,
        question: str | None = None,
    ) -> TutorModelOutput:
        effective = _effective_text(req)
        pre_verification = verify_derivation_step(effective, knowledge_card)
        if not self._settings.api_key or not self._settings.base_url:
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
        payload = {
            "model": self._settings.model,
            "messages": messages,
            "temperature": 0.2,
        }
        headers = {
            "Authorization": f"Bearer {self._settings.api_key}",
            "Content-Type": "application/json",
        }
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


def create_tutor_client(
    settings: Settings, http_client: httpx.AsyncClient | None = None
) -> TutorClient:
    if settings.provider == "mock":
        return MockTutorClient()
    return OpenAICompatibleTutorClient(settings=settings, http_client=http_client)


def to_verification(output: TutorModelOutput) -> VerificationInfo:
    method = output.method if output.method in {"sympy", "vlm-only", "mock"} else "vlm-only"
    return VerificationInfo(method=method, passed=output.passed, notes=output.notes)
