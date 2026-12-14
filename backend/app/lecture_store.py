"""Per-lecture SHA-256 BM25 index and knowledge card store."""

from __future__ import annotations

import json
import re
from dataclasses import dataclass
from pathlib import Path
from typing import Any

from rank_bm25 import BM25Okapi

from .schemas import LecturePageInput, LectureRef

_ASCII_MATH_TOKEN = re.compile(r"[A-Za-z0-9_]+(?:[+-]|\^[A-Za-z0-9]+)?")
_CJK_RUN = re.compile(r"[\u4e00-\u9fff]+")


def tokenize_mixed(text: str) -> list[str]:
    """Tokenize Chinese prose + ASCII/math symbols for BM25 lecture search."""
    tokens: list[str] = []
    for m in _ASCII_MATH_TOKEN.finditer(text):
        tokens.append(m.group(0).lower())
    for m in _CJK_RUN.finditer(text):
        run = m.group(0)
        tokens.extend(list(run))
        if len(run) >= 2:
            tokens.extend(run[i : i + 2] for i in range(len(run) - 1))
    return tokens


def _make_snippet(text: str, max_chars: int = 220) -> str:
    compact = " ".join(line.strip() for line in text.splitlines() if line.strip())
    if len(compact) <= max_chars:
        return compact
    return compact[: max_chars - 1].rstrip() + "…"


@dataclass
class IndexedLecture:
    pdf_sha256: str
    title: str
    pages: list[LecturePageInput]
    bm25: BM25Okapi | None


class LectureStore:
    """In-memory + optional disk-persisted lecture index and knowledge cards."""

    def __init__(self, knowledge_dir: Path, data_dir: Path | None = None) -> None:
        self._knowledge_dir = knowledge_dir
        self._data_dir = data_dir
        self._cards: dict[str, dict[str, Any]] = {}
        self._lectures: dict[str, IndexedLecture] = {}
        self._load_knowledge_cards()
        self._load_cached_lectures()

    def _load_knowledge_cards(self) -> None:
        if not self._knowledge_dir.is_dir():
            return
        for path in sorted(self._knowledge_dir.glob("*.json")):
            try:
                card = json.loads(path.read_text(encoding="utf-8"))
            except (OSError, json.JSONDecodeError):
                continue
            sha = str(card.get("pdfSha256", "")).strip().lower()
            if sha:
                self._cards[sha] = card

    def _cache_path(self, pdf_sha256: str) -> Path | None:
        if self._data_dir is None:
            return None
        safe = re.sub(r"[^a-f0-9]", "", pdf_sha256.lower())
        if not safe:
            return None
        return self._data_dir / "lectures" / f"{safe}.json"

    def _load_cached_lectures(self) -> None:
        if self._data_dir is None:
            return
        lecture_dir = self._data_dir / "lectures"
        if not lecture_dir.is_dir():
            return
        for path in sorted(lecture_dir.glob("*.json")):
            try:
                payload = json.loads(path.read_text(encoding="utf-8"))
                sha = str(payload["pdfSha256"]).lower()
                title = str(payload.get("title", ""))
                pages = [LecturePageInput(**item) for item in payload.get("pages", [])]
                self._lectures[sha] = self._build_index(sha, title, pages)
            except (OSError, KeyError, ValueError, json.JSONDecodeError):
                continue

    @staticmethod
    def _build_index(
        pdf_sha256: str, title: str, pages: list[LecturePageInput]
    ) -> IndexedLecture:
        ordered = sorted(pages, key=lambda p: p.pageIndex)
        corpus = [tokenize_mixed(p.text) or ["_empty_"] for p in ordered]
        bm25 = BM25Okapi(corpus) if corpus else None
        return IndexedLecture(
            pdf_sha256=pdf_sha256, title=title, pages=ordered, bm25=bm25
        )

    def has_knowledge_card(self, pdf_sha256: str | None) -> bool:
        if not pdf_sha256:
            return False
        return pdf_sha256.strip().lower() in self._cards

    def get_knowledge_card(self, pdf_sha256: str | None) -> dict[str, Any] | None:
        if not pdf_sha256:
            return None
        return self._cards.get(pdf_sha256.strip().lower())

    def status(self, pdf_sha256: str) -> tuple[bool, int, bool]:
        key = pdf_sha256.strip().lower()
        indexed = self._lectures.get(key)
        page_count = len(indexed.pages) if indexed else 0
        if not page_count and key in self._cards:
            page_count = int(self._cards[key].get("pageCount", 0))
        return indexed is not None, page_count, key in self._cards

    def upsert_index(
        self,
        pdf_sha256: str,
        title: str,
        pages: list[LecturePageInput],
        *,
        merge: bool = False,
    ) -> tuple[int, bool]:
        key = pdf_sha256.strip().lower()
        merged_pages = pages
        resolved_title = title
        if merge and key in self._lectures:
            existing = self._lectures[key]
            by_idx: dict[int, LecturePageInput] = {p.pageIndex: p for p in existing.pages}
            for p in pages:
                by_idx[p.pageIndex] = p
            merged_pages = [by_idx[idx] for idx in sorted(by_idx)]
            if not resolved_title:
                resolved_title = existing.title
        entry = self._build_index(key, resolved_title, merged_pages)
        self._lectures[key] = entry
        cache_file = self._cache_path(key)
        if cache_file is not None:
            cache_file.parent.mkdir(parents=True, exist_ok=True)
            cache_file.write_text(
                json.dumps(
                    {
                        "pdfSha256": key,
                        "title": resolved_title,
                        "pages": [p.model_dump() for p in entry.pages],
                    },
                    ensure_ascii=False,
                ),
                encoding="utf-8",
            )
        return len(entry.pages), key in self._cards

    def search(
        self,
        pdf_sha256: str | None,
        query: str,
        current_page: int | None = None,
        top_k: int = 3,
    ) -> list[LectureRef]:
        if not pdf_sha256:
            return []
        key = pdf_sha256.strip().lower()
        lecture = self._lectures.get(key)
        if lecture is None or not lecture.pages:
            return []

        tokens = tokenize_mixed(query)
        scores = (
            list(lecture.bm25.get_scores(tokens))
            if lecture.bm25 is not None and tokens
            else [0.0] * len(lecture.pages)
        )

        ranked: list[tuple[float, LecturePageInput]] = []
        for idx, page in enumerate(lecture.pages):
            score = float(scores[idx])
            if not page.text.strip():
                score -= 10.0
            if current_page is not None:
                distance = abs(page.pageIndex - current_page)
                if distance == 0:
                    score += 1.5
                elif distance <= 2:
                    score += 0.6
            ranked.append((score, page))

        ranked.sort(key=lambda item: (item[0], -item[1].pageIndex), reverse=True)
        refs: list[LectureRef] = []
        for _, page in ranked[:top_k]:
            if not page.text.strip():
                continue
            refs.append(
                LectureRef(
                    pageIndex=page.pageIndex,
                    label=f"讲义第 {page.pageIndex + 1} 页",
                    snippet=_make_snippet(page.text),
                )
            )
        return refs
