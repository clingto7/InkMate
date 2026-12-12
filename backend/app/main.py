"""FastAPI entry point for InkMate Phase 3 tutor backend."""

from __future__ import annotations

import httpx
from fastapi import FastAPI

from .config import Settings
from .lecture_store import LectureStore
from .llm_client import TutorClient, create_tutor_client, to_verification
from .schemas import (
    HealthResponse,
    LectureIndexRequest,
    LectureStatusResponse,
    TutorDiscussRequest,
    TutorDiscussResponse,
    TutorMarginNoteRequest,
    TutorMarginNoteResponse,
)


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
    store = LectureStore(
        knowledge_dir=resolved_settings.knowledge_dir,
        data_dir=resolved_settings.data_dir,
    )
    client = tutor_client or create_tutor_client(resolved_settings, http_client=http_client)

    app = FastAPI(title="InkMate Phase 3 Backend", version="0.1.0")
    app.state.settings = resolved_settings
    app.state.lecture_store = store
    app.state.tutor_client = client

    @app.get("/health", response_model=HealthResponse)
    async def health() -> HealthResponse:
        return HealthResponse(
            provider=resolved_settings.provider,
            model=resolved_settings.model,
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
        page_count, has_card = store.upsert_index(pdf_sha256, body.title, body.pages)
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
        return TutorDiscussResponse(
            anchorId=req.anchorId,
            anchorHash=req.anchorHash,
            requestVersion=req.requestVersion,
            reply=output.reply,
            lectureRefs=refs,
            verification=to_verification(output),
            degraded=output.degraded,
        )

    return app


app = create_app()
