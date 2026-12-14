"""Tests for SHA-256 lecture knowledge cards and BM25 page retrieval."""

from __future__ import annotations

from pathlib import Path

from app.lecture_store import LectureStore
from app.schemas import LecturePageInput

EST3306_SHA256 = "c3e560b5af032d3d9c37935ea0a64973885a3ce458c7cb7055dedf2ac045f117"
KNOWLEDGE_DIR = Path(__file__).resolve().parent.parent / "knowledge"


def _sample_est3306_pages() -> list[LecturePageInput]:
    return [
        LecturePageInput(pageIndex=0, text="EST3306 通信原理 第7章 最佳接收"),
        LecturePageInput(
            pageIndex=9,
            text="根据最大后验概率准则 P(H1|y)/P(H0|y) 导出似然比检验 λ(y)=p(y|H1)/p(y|H0) 门限 λ0=P(H0)/P(H1)",
        ),
        LecturePageInput(
            pageIndex=13,
            text="例7-1 根据似然比检验 exp(y-1/2) >< P(H0)/P(H1) 两边取自然对数 得最佳判决门限 y_T = 1/2 + ln(P(H0)/P(H1))",
        ),
        LecturePageInput(
            pageIndex=38,
            text="误差函数 erf(x) 与余补误差函数 erfc(x) Q函数 Q(x) = 1/2 erfc(x/sqrt(2))",
        ),
        LecturePageInput(
            pageIndex=44,
            text="例7-4 2ASK 信号的差错率性能 s0(t)=0 s1(t)=A cos(w0 t + theta) Pe = 1/2 erfc(sqrt(E(1-rho)/(2N0))) = 1/2 erfc(sqrt(A^2 T / (8N0)))",
        ),
    ]


def test_loads_est3306_knowledge_card_by_sha256(tmp_path: Path) -> None:
    store = LectureStore(knowledge_dir=KNOWLEDGE_DIR, data_dir=tmp_path)
    indexed, page_count, has_card = store.status(EST3306_SHA256)
    assert indexed is False
    assert page_count == 61
    assert has_card is True

    card = store.get_knowledge_card(EST3306_SHA256)
    assert card is not None
    assert card["course"] == "EST3306 通信原理"
    assert len(card["workedExamples"]) == 2


def test_bm25_index_persists_and_retrieves_matching_pages(tmp_path: Path) -> None:
    store = LectureStore(knowledge_dir=KNOWLEDGE_DIR, data_dir=tmp_path)
    page_count, has_card = store.upsert_index(
        EST3306_SHA256,
        "EST3306 Communication-ch7-Optimal Receiver",
        _sample_est3306_pages(),
    )
    assert page_count == 5
    assert has_card is True

    # Reload from disk cache to verify persistence across restarts
    reloaded = LectureStore(knowledge_dir=KNOWLEDGE_DIR, data_dir=tmp_path)
    indexed, reloaded_count, _ = reloaded.status(EST3306_SHA256)
    assert indexed is True
    assert reloaded_count == 5

    lrt_refs = reloaded.search(
        EST3306_SHA256, query="y_T 似然比 最佳判决门限 ln P(H0)/P(H1)", current_page=13
    )
    assert lrt_refs
    assert lrt_refs[0].pageIndex == 13
    assert lrt_refs[0].label == "讲义第 14 页"

    ask_refs = reloaded.search(
        EST3306_SHA256, query="2ASK 差错率 Pe erfc A^2 T 8N0", current_page=44
    )
    assert ask_refs
    assert ask_refs[0].pageIndex == 44
    assert ask_refs[0].label == "讲义第 45 页"


def test_lecture_index_merge_mode(tmp_path: Path) -> None:
    store = LectureStore(knowledge_dir=KNOWLEDGE_DIR, data_dir=tmp_path)
    store.upsert_index(
        EST3306_SHA256,
        "Big Book",
        [LecturePageInput(pageIndex=10, text="Fourier transform and convolution")],
        merge=True,
    )
    count, _ = store.upsert_index(
        EST3306_SHA256,
        "",
        [LecturePageInput(pageIndex=200, text="FIR filter windowing Hamming")],
        merge=True,
    )
    assert count == 2
    refs_early = store.search(EST3306_SHA256, query="Fourier convolution", current_page=10)
    assert refs_early and refs_early[0].pageIndex == 10
    refs_late = store.search(EST3306_SHA256, query="Hamming FIR", current_page=200)
    assert refs_late and refs_late[0].pageIndex == 200
