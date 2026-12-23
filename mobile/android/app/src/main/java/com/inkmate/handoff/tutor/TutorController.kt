package com.inkmate.handoff.tutor

import com.inkmate.handoff.model.Annotation
import com.inkmate.handoff.model.DiscussionMessage
import com.inkmate.handoff.model.LectureRef
import com.inkmate.handoff.model.Notebook
import com.inkmate.handoff.model.NotebookPage
import com.inkmate.handoff.model.Stroke
import com.inkmate.handoff.model.sha256Hex
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.TimeoutCancellationException
import kotlinx.coroutines.launch
import kotlinx.coroutines.withTimeout
import java.time.Instant
import java.util.UUID
import java.util.concurrent.atomic.AtomicLong

/** Updates emitted to the UI through [TutorController.Listener]; no Compose dependency. */
sealed class TutorUpdate {
    /** An annotation of the attached notebook mutated (request started, reply applied, stale marked). */
    data class AnnotationChanged(val annotation: Annotation) : TutorUpdate()

    /** Transient per-anchor status message; [degraded] flags a degraded backend response. */
    data class AnchorStatus(val anchorId: String, val message: String, val degraded: Boolean = false) : TutorUpdate()

    /** The pending request failed (offline, timeout or backend error); the draft is retained for retry. */
    data class RequestFailed(val anchorId: String, val message: String) : TutorUpdate()
}

/** Simple observer interface; implementers must not block the calling thread. */
fun interface TutorListener {
    fun onUpdate(update: TutorUpdate)
}

/**
 * Paper context of the visible page, assembled by the caller (canvas + live OCR).
 * Mirrors the desktop `payload()` inputs in `prototype/desktop/tutor.cpp`:
 * rendered page/crop images come from the canvas layer; OCR lines are gated by
 * page identity and recognition status exactly like the desktop snapshot.
 */
data class PageContext(
    val currentPageId: String,
    val pageStrokes: List<Stroke> = emptyList(),
    val sourcePdfPage: Int = -1,
    val ocrPageId: String = "",
    val ocrStatus: String = "current",
    val ocrLines: List<OcrLine> = emptyList(),
    val contextImageBase64: String = "",
    val cropImageBase64: String = "",
)

/**
 * Per-anchor async request scheduler, ported from `prototype/desktop/tutor.{h,cpp}`.
 *
 * Desktop parity contract:
 * - Monotonic `requestVersion` per anchor; replies for superseded versions are
 *   discarded (late-reply guard).
 * - One in-flight request per anchor; a new request supersedes the previous one.
 * - Page switches never cancel an in-flight request; the reply is applied to its
 *   anchor wherever that anchor lives (off-page anchor preservation).
 * - Changed ink under an anchor marks it stale immediately (stale-on-erase); an
 *   in-flight reply is still applied but keeps the stale flag (old-ink annotation).
 * - Failures (offline, timeout, backend error) retain the draft and keep
 *   `retryPending` true; `retryQuestion` records that a discuss question was
 *   pending. Explicit retry re-issues from the retained draft.
 * - Degraded backend responses are surfaced through [TutorListener].
 */
class TutorController(
    private val api: TutorApi = TutorApi(),
    private val scope: CoroutineScope = CoroutineScope(SupervisorJob() + Dispatchers.IO),
    private val backendProvider: () -> String = { DEFAULT_BACKEND_URL },
    private val timeoutMs: Long = DEFAULT_REQUEST_TIMEOUT_MS,
) {

    private data class Ticket(
        val epoch: Long,
        val notebookId: String,
        val pageId: String,
        val anchorId: String,
        val anchorHash: String,
        val version: Int,
        val question: String,
    )

    /** Unified view of margin-note and discuss replies for [finish]. */
    private data class TutorReply(
        val anchorId: String,
        val anchorHash: String,
        val requestVersion: Int,
        val text: String,
        val tentativeText: String,
        val lectureRefs: List<LectureRef>,
        val degraded: Boolean,
    )

    private data class Outcome(val reply: TutorReply?, val error: String?)

    private val lock = Any()
    private var notebookId: String? = null
    private val annotations = mutableListOf<Annotation>()
    private var pages: List<NotebookPage> = emptyList()
    private val liveStrokesByPage = HashMap<String, List<Stroke>>()
    private var pdfSha256: String? = null
    private val pending = HashMap<String, Int>()
    private val epoch = AtomicLong(0)

    var listener: TutorListener? = null

    /**
     * Attach a notebook and reset all in-flight state (desktop `reset()` bumping the
     * epoch). Safe to call again whenever the document is reloaded.
     */
    fun attach(notebook: Notebook) {
        synchronized(lock) {
            this.notebookId = notebook.id
            annotations.clear()
            annotations.addAll(notebook.annotations)
            pages = notebook.pages
            liveStrokesByPage.clear()
            pdfSha256 = notebook.embeddedPdf?.takeIf { it.isNotEmpty() }?.let { sha256Hex(it) }
            pending.clear()
            epoch.incrementAndGet()
        }
    }

    fun annotation(anchorId: String): Annotation? = synchronized(lock) {
        annotations.firstOrNull { it.anchorId == anchorId }
    }

    /**
     * Integration fix (worker D): registers or replaces one annotation in the
     * controller's copy so a freshly created lasso anchor can open requests.
     * Desktop parity relies on `TutorScheduler` holding a live reference to
     * the notebook, so `request` sees anchors appended after construction;
     * this controller copies at [attach], which would make every new anchor
     * a silent no-op (`request` returns when the id is unknown). Unlike
     * [attach], the epoch and pending tickets are untouched, so in-flight
     * replies for other anchors keep applying.
     */
    fun upsertAnnotation(annotation: Annotation) {
        synchronized(lock) {
            val index = annotations.indexOfFirst { it.anchorId == annotation.anchorId }
            if (index >= 0) annotations[index] = annotation else annotations.add(annotation)
        }
    }

    fun annotationsSnapshot(): List<Annotation> = synchronized(lock) { annotations.toList() }

    fun busy(anchorId: String): Boolean = synchronized(lock) { pending.containsKey(anchorId) }

    /**
     * Request a margin note (`question` empty) or a discuss turn (`question` set).
     * `initial` keeps the stored `requestVersion` for the first request of a freshly
     * created anchor; every later request increments it.
     */
    fun request(anchorId: String, context: PageContext, question: String = "", initial: Boolean = false) {
        val base = backendProvider().trim().trimEnd('/')
        synchronized(lock) {
            val bookId = notebookId ?: return
            val index = annotations.indexOfFirst { it.anchorId == anchorId }
            if (index < 0) return
            val anchor = annotations[index]
            // Desktop parity: only in-page, non-stale anchors open new requests.
            if (anchor.pageId != context.currentPageId || anchor.stale) return
            if (!isPdfRegionAnchor(anchor) &&
                Annotation.geometryHash(context.pageStrokes, anchor.strokeIds) != anchor.anchorHash
            ) {
                annotations[index] = anchor.copy(stale = true)
                listener?.onUpdate(TutorUpdate.AnnotationChanged(annotations[index]))
                return
            }
            if (anchor.requestVersion == Int.MAX_VALUE) return
            val version = if (initial) anchor.requestVersion else anchor.requestVersion + 1
            val retryQuestion = question.isNotEmpty()
            annotations[index] = anchor.copy(
                requestVersion = version,
                retryQuestion = retryQuestion,
                draft = if (retryQuestion) question else anchor.draft,
                retryPending = true, // Persist as retryable even if interrupted mid-request.
            )
            val current = annotations[index]
            pending[anchorId] = version
            val ticket = Ticket(epoch.get(), bookId, current.pageId, anchorId, current.anchorHash, version, question)
            listener?.onUpdate(TutorUpdate.AnnotationChanged(current))
            val body = buildRequest(current, context)

            scope.launch {
                // Desktop parity: settings changed mid-flight, abort like `http()`.
                val outcome = if (!api.isValidBackend(base) || backendProvider().trim().trimEnd('/') != base) {
                    Outcome(null, "离线 · 请先设置有效的后端地址")
                } else {
                    try {
                        val reply = withTimeout(timeoutMs) {
                            if (question.isEmpty()) {
                                api.marginNote(base, body).toReply()
                            } else {
                                api.discuss(base, TutorDiscussRequest(note = body, question = question)).toReply()
                            }
                        }
                        Outcome(reply, null)
                    } catch (e: TimeoutCancellationException) {
                        Outcome(null, "离线 · 请求超时，已保留待重试")
                    } catch (e: CancellationException) {
                        throw e
                    } catch (e: Exception) {
                        Outcome(null, "离线 · ${e.message ?: e.javaClass.simpleName}")
                    }
                }
                finish(ticket, outcome)
            }
        }
    }

    /**
     * Explicit retry after an offline failure: re-issues the pending request from the
     * retained draft (discuss when `retryQuestion` is set, margin note otherwise).
     */
    fun retry(anchorId: String, context: PageContext) {
        val anchor = annotation(anchorId) ?: return
        if (!anchor.retryPending || anchor.stale) return
        request(anchorId, context, question = if (anchor.retryQuestion) anchor.draft else "")
    }

    /**
     * Immediate stale marking on stroke erasure or rewrite: every ink-based anchor on
     * the page whose strokes no longer hash to its `anchorHash` becomes stale at once.
     * In-flight replies are not cancelled; they re-check and keep the stale flag.
     */
    fun markInkChanged(pageId: String, pageStrokes: List<Stroke>) {
        synchronized(lock) {
            // The caller's live strokes are the truth for later reply-time stale
            // re-checks: the attach-time page snapshot goes stale the moment the
            // user draws on the canvas, and recomputing against it would wrongly
            // flag fresh anchors as old-ink (desktop recomputes against its live
            // notebook reference instead).
            liveStrokesByPage[pageId] = pageStrokes
            annotations.forEachIndexed { index, anchor ->
                if (anchor.pageId != pageId || anchor.stale || isPdfRegionAnchor(anchor)) return@forEachIndexed
                if (Annotation.geometryHash(pageStrokes, anchor.strokeIds) != anchor.anchorHash) {
                    annotations[index] = anchor.copy(stale = true)
                    listener?.onUpdate(TutorUpdate.AnnotationChanged(annotations[index]))
                }
            }
        }
    }

    private fun buildRequest(anchor: Annotation, context: PageContext): TutorMarginNoteRequest {
        // Desktop parity: OCR lines travel only when recognized for the anchor's page.
        val ocrLines = if (context.ocrPageId == anchor.pageId && context.ocrStatus == "current") {
            context.ocrLines
        } else {
            emptyList()
        }
        val hash = pdfSha256
        return TutorMarginNoteRequest(
            notebookId = notebookId.orEmpty(),
            pageId = anchor.pageId,
            anchorId = anchor.anchorId,
            strokeIds = anchor.strokeIds,
            anchorHash = anchor.anchorHash,
            requestVersion = anchor.requestVersion,
            pdfSha256 = hash,
            sourcePdfPage = context.sourcePdfPage.takeIf { it >= 0 && hash != null },
            contextImageBase64 = context.contextImageBase64,
            cropImageBase64 = context.cropImageBase64,
            ocrLines = ocrLines,
            correctedText = anchor.correctedText,
            messages = anchor.messages,
        )
    }

    private fun finish(ticket: Ticket, outcome: Outcome) {
        synchronized(lock) {
            val bookId = notebookId ?: return
            if (ticket.epoch != epoch.get() || bookId != ticket.notebookId) return
            // Late-reply guard: superseded, reset or already-replaced versions are dropped.
            if (pending[ticket.anchorId] != ticket.version) return
            pending.remove(ticket.anchorId)
            val index = annotations.indexOfFirst {
                it.pageId == ticket.pageId && it.anchorId == ticket.anchorId &&
                    it.requestVersion == ticket.version && it.anchorHash == ticket.anchorHash
            }
            if (index < 0) return
            val anchor = annotations[index]
            var updated = anchor
            if (!isPdfRegionAnchor(anchor)) {
                // Keep the reply but preserve the old-ink flag: an erase during the wait
                // marks the anchor stale immediately, and the re-check must never clear
                // it (desktop recomputes against its live notebook). Recompute against
                // the caller's latest reported strokes when available, falling back to
                // the attach-time page snapshot for pages the caller has not touched.
                val liveStrokes = liveStrokesByPage[ticket.pageId]
                val snapshotStrokes = pages.firstOrNullFor(ticket.pageId)?.strokes
                val truth = liveStrokes ?: snapshotStrokes
                val staleBySnapshot = truth != null &&
                    Annotation.geometryHash(truth, updated.strokeIds) != ticket.anchorHash
                updated = updated.copy(stale = updated.stale || staleBySnapshot)
            }
            val discuss = ticket.question.isNotEmpty()
            val reply = outcome.reply
            var applied = false
            if (reply != null &&
                reply.anchorId == ticket.anchorId &&
                reply.anchorHash == ticket.anchorHash &&
                reply.requestVersion == ticket.version &&
                reply.text.isNotBlank()
            ) {
                applied = true
                updated = updated.copy(lectureRefs = reply.lectureRefs)
                if (discuss) {
                    val now = Instant.now().toString()
                    updated = updated.copy(
                        messages = updated.messages +
                            DiscussionMessage(UUID.randomUUID().toString(), "learner", ticket.question, now, "android") +
                            DiscussionMessage(UUID.randomUUID().toString(), "tutor", reply.text, now, "android")
                    )
                    if (updated.draft == ticket.question) updated = updated.copy(draft = "")
                } else {
                    updated = updated.copy(hint = reply.text, tentativeText = reply.tentativeText)
                }
                updated = updated.copy(retryPending = false, retryQuestion = false)
            }
            annotations[index] = updated
            listener?.onUpdate(TutorUpdate.AnnotationChanged(updated))
            if (reply?.degraded == true) {
                listener?.onUpdate(
                    TutorUpdate.AnchorStatus(ticket.anchorId, "后端降级响应，结果可能不完整", degraded = true)
                )
            } else if (!applied && outcome.error != null) {
                listener?.onUpdate(TutorUpdate.RequestFailed(ticket.anchorId, outcome.error))
            }
        }
    }

    // The attached notebook's pages feed stale re-checks on reply arrival; the caller
    // passes current stroke data per request through [PageContext].
    private fun List<NotebookPage>.firstOrNullFor(pageId: String): NotebookPage? =
        firstOrNull { it.id == pageId }

    private fun isPdfRegionAnchor(anchor: Annotation): Boolean =
        anchor.strokeIds.isEmpty() && anchor.region != null && anchor.region.isValid

    private fun TutorMarginNoteResponse.toReply() = TutorReply(
        anchorId = anchorId,
        anchorHash = anchorHash,
        requestVersion = requestVersion,
        text = hint,
        tentativeText = tentativeText,
        lectureRefs = lectureRefs,
        degraded = degraded,
    )

    private fun TutorDiscussResponse.toReply() = TutorReply(
        anchorId = anchorId,
        anchorHash = anchorHash,
        requestVersion = requestVersion,
        text = reply,
        tentativeText = "",
        lectureRefs = lectureRefs,
        degraded = degraded,
    )

    companion object {
        /** Desktop parity: 45 s transfer timeout on tutor requests. */
        const val DEFAULT_REQUEST_TIMEOUT_MS = 45_000L
    }
}
