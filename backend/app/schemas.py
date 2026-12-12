"""Pydantic schemas aligned with docs/contracts/phase3-sync-api.md."""

from __future__ import annotations

from typing import Literal
from pydantic import BaseModel, Field


class HealthResponse(BaseModel):
    status: Literal["ok"] = "ok"
    provider: str
    model: str


class LecturePageInput(BaseModel):
    pageIndex: int = Field(ge=0)
    text: str


class LectureIndexRequest(BaseModel):
    title: str = ""
    pages: list[LecturePageInput] = Field(default_factory=list)


class LectureStatusResponse(BaseModel):
    pdfSha256: str
    indexed: bool
    pageCount: int = Field(ge=0)
    hasKnowledgeCard: bool


class LectureRef(BaseModel):
    pageIndex: int = Field(ge=0)
    label: str
    snippet: str


class OcrLineInput(BaseModel):
    strokeIds: list[int] = Field(default_factory=list)
    text: str = ""
    score: float | None = None


class DiscussionMessageInput(BaseModel):
    id: str = ""
    role: Literal["learner", "tutor"]
    text: str
    createdAt: str = ""
    source: Literal["desktop", "android"] = "desktop"


class TutorMarginNoteRequest(BaseModel):
    notebookId: str
    pageId: str
    anchorId: str
    strokeIds: list[int] = Field(min_length=1)
    anchorHash: str
    requestVersion: int = Field(ge=1)
    pdfSha256: str | None = None
    sourcePdfPage: int | None = Field(default=None, ge=0)
    contextImageBase64: str = ""
    cropImageBase64: str = ""
    ocrLines: list[OcrLineInput] = Field(default_factory=list)
    correctedText: str | None = None
    messages: list[DiscussionMessageInput] = Field(default_factory=list)


class TutorDiscussRequest(TutorMarginNoteRequest):
    question: str = Field(min_length=1)


class VerificationInfo(BaseModel):
    method: Literal["sympy", "vlm-only", "mock"] = "vlm-only"
    passed: bool = True
    notes: str = ""


class TutorMarginNoteResponse(BaseModel):
    anchorId: str
    anchorHash: str
    requestVersion: int = Field(ge=1)
    tentativeText: str
    hint: str
    lectureRefs: list[LectureRef] = Field(default_factory=list)
    verification: VerificationInfo = Field(default_factory=VerificationInfo)
    degraded: bool = False


class TutorDiscussResponse(BaseModel):
    anchorId: str
    anchorHash: str
    requestVersion: int = Field(ge=1)
    reply: str
    lectureRefs: list[LectureRef] = Field(default_factory=list)
    verification: VerificationInfo = Field(default_factory=VerificationInfo)
    degraded: bool = False


class ActiveAnchorSnapshot(BaseModel):
    anchorId: str
    pageId: str
    strokeIds: list[int] = Field(min_length=1)
    anchorHash: str
    requestVersion: int = Field(default=1, ge=1)
    status: Literal["open", "understood"] = "open"
    stale: bool = False
    tentativeText: str = ""
    correctedText: str | None = None
    hint: str = ""
    lectureRefs: list[LectureRef] = Field(default_factory=list)
    verification: VerificationInfo = Field(default_factory=VerificationInfo)
    messages: list[DiscussionMessageInput] = Field(default_factory=list)


class SessionPairRequest(BaseModel):
    notebookId: str
    title: str = "独立笔记"
    pdfSha256: str | None = None
    sourcePdfPage: int | None = Field(default=None, ge=0)
    cropImageBase64: str = ""
    contextImageBase64: str = ""
    ocrLines: list[OcrLineInput] = Field(default_factory=list)
    activeAnchor: ActiveAnchorSnapshot


class SessionSnapshot(BaseModel):
    pairCode: str = ""
    sessionId: str
    revision: int = Field(default=1, ge=1)
    expiresAt: str = ""
    notebookId: str
    title: str = "独立笔记"
    pdfSha256: str | None = None
    sourcePdfPage: int | None = Field(default=None, ge=0)
    cropImageBase64: str = ""
    contextImageBase64: str = ""
    ocrLines: list[OcrLineInput] = Field(default_factory=list)
    activeAnchor: ActiveAnchorSnapshot


class SessionPairResponse(BaseModel):
    pairCode: str
    sessionId: str
    revision: int
    expiresAt: str


class SessionActionRequest(BaseModel):
    actionType: Literal["correct_transcription", "ask_followup", "mark_understood"]
    baseRevision: int | None = Field(default=None, ge=1)
    source: Literal["desktop", "android"] = "android"
    correctedText: str | None = None
    question: str | None = None
