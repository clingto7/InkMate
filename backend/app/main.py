"""FastAPI entry point for InkMate Phase 3 tutor backend."""

from __future__ import annotations

import uuid

import httpx
from fastapi import FastAPI, HTTPException

from .config import Settings
from .lecture_store import LectureStore
from .llm_client import DynamicTutorClient, TutorClient, test_provider_connection, to_verification
from .providers import ProviderStore
from .session_store import SessionStore, utc_now_iso
from .verifier import verify_derivation_step
from .schemas import (
    ActiveProviderRequest,
    DiscussionMessageInput,
    HealthResponse,
    LectureIndexRequest,
    LectureRef,
    LectureStatusResponse,
    ProvidersSnapshot,
    ProviderTestRequest,
    ProviderTestResponse,
    ProviderUpdateRequest,
    SessionActionRequest,
    SessionPairRequest,
    SessionPairResponse,
    SessionSnapshot,
    TutorDiscussRequest,
    TutorDiscussResponse,
    TutorMarginNoteRequest,
    TutorMarginNoteResponse,
)


def _merge_verifier_ref(refs: list[LectureRef], verifier_ref: LectureRef | None) -> list[LectureRef]:
    if verifier_ref is None:
        return refs
    if any(r.pageIndex == verifier_ref.pageIndex for r in refs):
        return refs
    return [verifier_ref, *refs][:3]


def _build_query_text(req: TutorMarginNoteRequest, extra_question: str = "") -> str:
    parts: list[str] = []
    if req.correctedText:
        parts.append(req.correctedText)
    parts.extend(line.text for line in req.ocrLines if line.text.strip())
    if extra_question:
        parts.append(extra_question)
    return " ".join(parts).strip() or "似然比 最佳接收 误码率"


def create_app(
    settings: Settings | None = None,
    tutor_client: TutorClient | None = None,
    http_client: httpx.AsyncClient | None = None,
) -> FastAPI:
    resolved_settings = settings or Settings.from_env()
    respect_persisted = settings is None and not resolved_settings.explicit_provider
    provider_store = ProviderStore(
        data_dir=resolved_settings.data_dir,
        initial_settings=resolved_settings,
        respect_persisted=respect_persisted,
    )
    store = LectureStore(
        knowledge_dir=resolved_settings.knowledge_dir,
        data_dir=resolved_settings.data_dir,
    )
    sessions = SessionStore(data_dir=resolved_settings.data_dir)
    client: TutorClient = tutor_client or DynamicTutorClient(provider_store, http_client=http_client)

    app = FastAPI(title="InkMate Phase 3 Backend", version="0.1.0")
    app.state.settings = resolved_settings
    app.state.provider_store = provider_store
    app.state.lecture_store = store
    app.state.session_store = sessions
    app.state.tutor_client = client

    @app.get("/health", response_model=HealthResponse)
    async def health() -> HealthResponse:
        active = provider_store.resolve_runtime()
        return HealthResponse(
            provider=active.provider_id,
            model=active.model,
        )

    @app.get("/api/v1/providers", response_model=ProvidersSnapshot)
    async def list_providers() -> ProvidersSnapshot:
        return ProvidersSnapshot(**provider_store.snapshot_dict())

    @app.put("/api/v1/providers/active", response_model=ProvidersSnapshot)
    async def set_active_provider(body: ActiveProviderRequest) -> ProvidersSnapshot:
        try:
            snap = provider_store.set_active(body.activeProvider, fallback_order=body.fallbackOrder)
        except KeyError as exc:
            raise HTTPException(status_code=404, detail=str(exc)) from exc
        return ProvidersSnapshot(**snap)

    @app.put("/api/v1/providers/{provider_id}", response_model=ProvidersSnapshot)
    async def update_provider(provider_id: str, body: ProviderUpdateRequest) -> ProvidersSnapshot:
        try:
            snap = provider_store.upsert_setup(
                provider_id,
                base_url=body.baseUrl,
                model=body.model,
                api_key=body.apiKey,
                clear_key=body.clearKey,
                thinking=body.thinking,
                extra_body=body.extraBody,
                activate=body.activate,
                fallback_order=body.fallbackOrder,
            )
        except KeyError as exc:
            raise HTTPException(status_code=404, detail=str(exc)) from exc
        except ValueError as exc:
            raise HTTPException(status_code=422, detail=str(exc)) from exc
        return ProvidersSnapshot(**snap)

    @app.post("/api/v1/providers/test", response_model=ProviderTestResponse)
    async def probe_provider(body: ProviderTestRequest) -> ProviderTestResponse:
        return await test_provider_connection(
            provider_store,
            body.providerId,
            base_url=body.baseUrl,
            model=body.model,
            api_key=body.apiKey,
            thinking=body.thinking,
            http_client=http_client,
        )

    @app.get("/api/v1/lectures/{pdf_sha256}", response_model=LectureStatusResponse)
    async def get_lecture_status(pdf_sha256: str) -> LectureStatusResponse:
        indexed, page_count, has_card = store.status(pdf_sha256)
        return LectureStatusResponse(
            pdfSha256=pdf_sha256.lower(),
            indexed=indexed,
            pageCount=page_count,
            hasKnowledgeCard=has_card,
        )

    @app.post("/api/v1/lectures/{pdf_sha256}/index", response_model=LectureStatusResponse)
    async def index_lecture(
        pdf_sha256: str, body: LectureIndexRequest
    ) -> LectureStatusResponse:
        page_count, has_card = store.upsert_index(
            pdf_sha256, body.title, body.pages, merge=body.merge
        )
        return LectureStatusResponse(
            pdfSha256=pdf_sha256.lower(),
            indexed=True,
            pageCount=page_count,
            hasKnowledgeCard=has_card,
        )

    @app.post("/api/v1/tutor/margin-note", response_model=TutorMarginNoteResponse)
    async def margin_note(req: TutorMarginNoteRequest) -> TutorMarginNoteResponse:
        query = _build_query_text(req)
        refs = store.search(req.pdfSha256, query=query, current_page=req.sourcePdfPage, top_k=3)
        card = store.get_knowledge_card(req.pdfSha256)
        output = await client.generate_margin_note(req, refs=refs, knowledge_card=card)
        outcome = verify_derivation_step(output.tentative_text, card)
        refs = _merge_verifier_ref(refs, outcome.ref)
        return TutorMarginNoteResponse(
            anchorId=req.anchorId,
            anchorHash=req.anchorHash,
            requestVersion=req.requestVersion,
            tentativeText=output.tentative_text,
            hint=output.hint,
            lectureRefs=refs,
            verification=to_verification(output),
            degraded=output.degraded,
        )

    @app.post("/api/v1/tutor/discuss", response_model=TutorDiscussResponse)
    async def discuss(req: TutorDiscussRequest) -> TutorDiscussResponse:
        query = _build_query_text(req, extra_question=req.question)
        refs = store.search(req.pdfSha256, query=query, current_page=req.sourcePdfPage, top_k=3)
        card = store.get_knowledge_card(req.pdfSha256)
        output = await client.generate_discussion(req, refs=refs, knowledge_card=card)
        outcome = verify_derivation_step(output.tentative_text, card)
        refs = _merge_verifier_ref(refs, outcome.ref)
        return TutorDiscussResponse(
            anchorId=req.anchorId,
            anchorHash=req.anchorHash,
            requestVersion=req.requestVersion,
            reply=output.reply,
            lectureRefs=refs,
            verification=to_verification(output),
            degraded=output.degraded,
        )

    @app.post("/api/v1/sessions/pair", response_model=SessionPairResponse)
    async def pair_session(req: SessionPairRequest) -> SessionPairResponse:
        session_id = str(uuid.uuid4())
        snapshot = SessionSnapshot(
            sessionId=session_id,
            notebookId=req.notebookId,
            title=req.title,
            pdfSha256=req.pdfSha256,
            sourcePdfPage=req.sourcePdfPage,
            cropImageBase64=req.cropImageBase64,
            contextImageBase64=req.contextImageBase64,
            ocrLines=req.ocrLines,
            activeAnchor=req.activeAnchor,
        )
        created = sessions.create(snapshot)
        return SessionPairResponse(
            pairCode=created.pairCode,
            sessionId=created.sessionId,
            revision=created.revision,
            expiresAt=created.expiresAt,
        )

    @app.get("/api/v1/sessions/{pair_code}", response_model=SessionSnapshot)
    async def get_session(pair_code: str) -> SessionSnapshot:
        snap = sessions.get(pair_code)
        if snap is None:
            raise HTTPException(status_code=404, detail="Pairing session not found or expired")
        return snap

    @app.put("/api/v1/sessions/{pair_code}", response_model=SessionSnapshot)
    async def update_session(pair_code: str, req: SessionPairRequest) -> SessionSnapshot:
        existing = sessions.get(pair_code)
        if existing is None:
            raise HTTPException(status_code=404, detail="Pairing session not found or expired")
        updated = existing.model_copy(
            update={
                "revision": existing.revision + 1,
                "notebookId": req.notebookId,
                "title": req.title,
                "pdfSha256": req.pdfSha256,
                "sourcePdfPage": req.sourcePdfPage,
                "cropImageBase64": req.cropImageBase64,
                "contextImageBase64": req.contextImageBase64,
                "ocrLines": req.ocrLines,
                "activeAnchor": req.activeAnchor,
            }
        )
        return sessions.save(updated)

    @app.post("/api/v1/sessions/{pair_code}/actions", response_model=SessionSnapshot)
    async def session_action(pair_code: str, action: SessionActionRequest) -> SessionSnapshot:
        snap = sessions.get(pair_code)
        if snap is None:
            raise HTTPException(status_code=404, detail="Pairing session not found or expired")
        if action.baseRevision is not None and action.baseRevision != snap.revision:
            raise HTTPException(
                status_code=409,
                detail={"message": "stale revision", "currentRevision": snap.revision},
            )

        anchor = snap.activeAnchor
        next_req_ver = anchor.requestVersion + 1

        if action.actionType == "mark_understood":
            updated_anchor = anchor.model_copy(update={"status": "understood"})
            return sessions.save(
                snap.model_copy(
                    update={"revision": snap.revision + 1, "activeAnchor": updated_anchor}
                )
            )

        if action.actionType == "correct_transcription":
            corrected = (action.correctedText or "").strip()
            if not corrected:
                raise HTTPException(status_code=422, detail="correctedText is required")
            margin_req = TutorMarginNoteRequest(
                notebookId=snap.notebookId,
                pageId=anchor.pageId,
                anchorId=anchor.anchorId,
                strokeIds=anchor.strokeIds,
                anchorHash=anchor.anchorHash,
                requestVersion=next_req_ver,
                pdfSha256=snap.pdfSha256,
                sourcePdfPage=snap.sourcePdfPage,
                contextImageBase64=snap.contextImageBase64,
                cropImageBase64=snap.cropImageBase64,
                ocrLines=snap.ocrLines,
                correctedText=corrected,
                messages=anchor.messages,
            )
            refs = store.search(
                snap.pdfSha256,
                query=_build_query_text(margin_req),
                current_page=snap.sourcePdfPage,
                top_k=3,
            )
            card = store.get_knowledge_card(snap.pdfSha256)
            output = await client.generate_margin_note(margin_req, refs=refs, knowledge_card=card)
            outcome = verify_derivation_step(output.tentative_text, card)
            refs = _merge_verifier_ref(refs, outcome.ref)
            updated_anchor = anchor.model_copy(
                update={
                    "requestVersion": next_req_ver,
                    "correctedText": corrected,
                    "tentativeText": output.tentative_text,
                    "hint": output.hint,
                    "lectureRefs": refs,
                    "verification": to_verification(output),
                    "status": "open",
                }
            )
            return sessions.save(
                snap.model_copy(
                    update={"revision": snap.revision + 1, "activeAnchor": updated_anchor}
                )
            )

        # actionType == "ask_followup"
        question = (action.question or "").strip()
        if not question:
            raise HTTPException(status_code=422, detail="question is required")
        learner_msg = DiscussionMessageInput(
            id=str(uuid.uuid4()),
            role="learner",
            text=question,
            createdAt=utc_now_iso(),
            source=action.source,
        )
        new_history = [*anchor.messages, learner_msg]
        discuss_req = TutorDiscussRequest(
            notebookId=snap.notebookId,
            pageId=anchor.pageId,
            anchorId=anchor.anchorId,
            strokeIds=anchor.strokeIds,
            anchorHash=anchor.anchorHash,
            requestVersion=next_req_ver,
            pdfSha256=snap.pdfSha256,
            sourcePdfPage=snap.sourcePdfPage,
            contextImageBase64=snap.contextImageBase64,
            cropImageBase64=snap.cropImageBase64,
            ocrLines=snap.ocrLines,
            correctedText=anchor.correctedText,
            messages=new_history,
            question=question,
        )
        refs = store.search(
            snap.pdfSha256,
            query=_build_query_text(discuss_req, extra_question=question),
            current_page=snap.sourcePdfPage,
            top_k=3,
        )
        card = store.get_knowledge_card(snap.pdfSha256)
        output = await client.generate_discussion(discuss_req, refs=refs, knowledge_card=card)
        outcome = verify_derivation_step(output.tentative_text, card)
        refs = _merge_verifier_ref(refs, outcome.ref)
        tutor_msg = DiscussionMessageInput(
            id=str(uuid.uuid4()),
            role="tutor",
            text=output.reply,
            createdAt=utc_now_iso(),
            source=action.source,
        )
        updated_anchor = anchor.model_copy(
            update={
                "requestVersion": next_req_ver,
                "lectureRefs": refs or anchor.lectureRefs,
                "verification": to_verification(output),
                "messages": [*new_history, tutor_msg],
                "status": "open",
            }
        )
        return sessions.save(
            snap.model_copy(
                update={"revision": snap.revision + 1, "activeAnchor": updated_anchor}
            )
        )

    return app


app = create_app()
