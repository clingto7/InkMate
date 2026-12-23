package com.inkmate.handoff.ui

import android.graphics.Bitmap
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import com.inkmate.handoff.canvas.InkCanvasState
import com.inkmate.handoff.canvas.LassoResult
import com.inkmate.handoff.model.Annotation
import com.inkmate.handoff.model.AnnotationRegion
import com.inkmate.handoff.model.BrushAppearance
import com.inkmate.handoff.model.Notebook
import com.inkmate.handoff.model.NotebookPage
import com.inkmate.handoff.model.Stroke
import com.inkmate.handoff.model.Tool
import com.inkmate.handoff.model.newId
import com.inkmate.handoff.model.sha256Hex
import com.inkmate.handoff.pdf.LazyPdfRenderer
import com.inkmate.handoff.storage.NotebookStore
import com.inkmate.handoff.storage.RecoveryStore
import com.inkmate.handoff.trial.TrialLogger
import com.inkmate.handoff.tutor.PageContext
import com.inkmate.handoff.tutor.TutorApi
import com.inkmate.handoff.tutor.TutorController
import com.inkmate.handoff.tutor.TutorListener
import com.inkmate.handoff.tutor.TutorUpdate
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import java.io.File

/**
 * Top-level state holder for the notebook workspace, porting the desktop
 * `MainWindow` document flow (`prototype/desktop/main.cpp`): document open/
 * new/save/import, per-page canvas states, the visible margin-note anchor,
 * stale-on-erase wiring, 700 ms auto-recovery checkpoints and the opt-in
 * trial log.
 *
 * Compose exposure uses plain `mutableStateOf` fields (no architecture
 * libraries). Mutations run on the main thread; disk and network work is
 * dispatched through the injected [scope].
 */
class WorkspaceState(
    val scope: CoroutineScope,
    val tutor: TutorController,
    private val tutorApi: TutorApi,
    val notebookStore: NotebookStore,
    val recoveryStore: RecoveryStore,
    val trialLogger: TrialLogger,
    val settings: SettingsStore,
    /** Application files directory holding `notebooks/` and `trials/`. */
    private val filesDir: File,
    private val cacheDir: File,
) {

    // ------------------------------------------------------------- document

    var notebook by mutableStateOf(Notebook.create())
        private set

    /** Persisted store path of the notebook, null until the first save. */
    var currentFile: File? = null
        private set

    var activePageIndex by mutableStateOf(0)
        private set

    val activePage: NotebookPage
        get() = notebook.pages[activePageIndex.coerceIn(0, notebook.pages.size - 1)]

    // --------------------------------------------------------------- tools

    var tool by mutableStateOf(Tool.PEN)

    var penBrush by mutableStateOf(BrushAppearance())
    var markerBrush by mutableStateOf(
        BrushAppearance(color = "#fff6c03e", width = 12.0, pressureSensitive = false),
    )

    val activeBrush: BrushAppearance
        get() = if (tool == Tool.MARKER) markerBrush else penBrush

    // -------------------------------------------------------------- canvas

    /** Per-page canvas states; created on first activation, strokes kept in sync. */
    private val canvasStates = LinkedHashMap<String, InkCanvasState>()

    /** Revision tick bumped whenever the workspace view should re-read state. */
    var canvasRevision by mutableStateOf(0)
        private set

    /** True while an ink/erase gesture is in flight (transition bookkeeping). */
    private var gestureWasActive = false

    /** Tool of the gesture in flight, for trial-event classification. */
    private var gestureToolForTrial: Tool? = null

    /** Stroke ids present when an eraser gesture started, for trial regions. */
    private var erasedBeforeGesture: Map<Int, Stroke> = emptyMap()

    // --------------------------------------------------------- annotations

    var annotations by mutableStateOf<List<Annotation>>(emptyList())
        private set

    /** Anchor shown in the margin-note card, per page (desktop visibleAnchors). */
    var visibleAnchorIds by mutableStateOf<Map<String, String>>(emptyMap())
        private set

    val visibleAnchor: Annotation?
        get() = visibleAnchorIds[activePage.id]?.let { id ->
            annotations.firstOrNull { it.anchorId == id }
        }

    /** Collapsed card state (desktop expandedCheck / foldedQuestion). */
    var cardCollapsed by mutableStateOf(false)

    /** Transient status notice (desktop delivery label), auto-cleared. */
    var notice by mutableStateOf<String?>(null)
        private set

    /** Live per-anchor status/error messages from the tutor. */
    var anchorStatuses by mutableStateOf<Map<String, String>>(emptyMap())
        private set

    // ------------------------------------------------------------------ pdf

    /** Decoded background bitmap of the active page, null on paper pages. */
    var activePageBitmap by mutableStateOf<Bitmap?>(null)
        private set

    var pdfRenderingPlaceholder by mutableStateOf(false)
        private set

    private var pdfRenderer: LazyPdfRenderer? = null

    // ------------------------------------------------------------- recovery

    private val recoveryScheduler = RecoveryScheduler(
        scope,
        checkpoint = {
            val claim = recoveryCheckpoint
            if (claim == null) {
                null
            } else {
                { claim.checkpoint(captureForRecovery()) }
            }
        },
    )

    private var recoveryCheckpoint: RecoveryStore.Checkpoint? = null

    /** Pending checkpoints found at launch, offered for one-tap restore. */
    var pendingRecoveries by mutableStateOf<List<File>>(emptyList())
        private set

    // ---------------------------------------------------------------- trial

    var trialEnabled by mutableStateOf(false)
        private set

    init {
        tutor.listener = TutorListener { update ->
            scope.launch(Dispatchers.Main) { onTutorUpdate(update) }
        }
        // Route the initial blank notebook through installNotebook so the tutor
        // controller attaches to it (raw `Notebook.create()` at the property
        // declaration never registers, and every margin-note request would
        // silently abort with a detached controller).
        installNotebook(Notebook.create(), null)
        listPendingRecoveries()
        restoreTrialOptIn()
    }

    // ============================================================= document

    private fun startRecoverySession() {
        recoveryCheckpoint?.claim?.release()
        val path = recoveryStore.checkpointPath(notebook.id, androidSessionId())
        recoveryCheckpoint = recoveryStore.openCheckpoint(path, currentFile?.absolutePath)
    }

    private fun listPendingRecoveries() {
        scope.launch(Dispatchers.IO) {
            val candidates = recoveryStore.pending().filter { candidate ->
                candidate.absolutePath != recoveryCheckpoint?.path?.absolutePath
            }
            launch(Dispatchers.Main) { pendingRecoveries = candidates }
        }
    }

    /** Discards one offered checkpoint (desktop offerRecovery "No" branch). */
    fun discardRecovery(candidate: File) {
        pendingRecoveries = pendingRecoveries - candidate
        scope.launch(Dispatchers.IO) {
            val claim = recoveryStore.acquire(candidate) ?: return@launch
            recoveryStore.remove(candidate, claim)
            claim.release()
        }
    }

    /** Restores one checkpoint into the workspace (desktop offerRecovery "Yes"). */
    fun restoreRecovery(candidate: File) {
        pendingRecoveries = emptyList()
        scope.launch(Dispatchers.IO) {
            val claim = recoveryStore.acquire(candidate)
            val read = recoveryStore.read(candidate)
            launch(Dispatchers.Main) {
                val sourcePath = read.sourcePath?.takeIf { it.isNotBlank() }?.let(::File)
                if (claim == null || read.notebook == null || !installNotebook(read.notebook, sourcePath)) {
                    claim?.release()
                    showNotice(read.error ?: "恢复失败")
                    return@launch
                }
                // Adopt the claimed checkpoint as this session's own, so continued
                // work keeps updating the same file (desktop recoveryLock = claim).
                recoveryCheckpoint?.claim?.release()
                recoveryCheckpoint = RecoveryStore.Checkpoint(
                    recoveryStore,
                    candidate,
                    claim,
                ).also { it.sourcePath = sourcePath?.absolutePath }
                showNotice("已恢复「${read.notebook.title}」的未保存进度")
                scheduleCheckpoint()
            }
        }
    }

    /** Desktop `newNotebook`: blank A4 landscape scratch notebook. */
    fun newNotebook() {
        installNotebook(Notebook.create(), null)
        showNotice("已新建独立笔记")
    }

    /** Desktop `openNotebook`: load a stored `.inkmate` file. */
    fun openNotebook(file: File) {
        scope.launch(Dispatchers.IO) {
            val (loaded, error) = notebookStore.load(file)
            launch(Dispatchers.Main) {
                when {
                    loaded == null -> showNotice(error ?: "无法读取笔记文件。")
                    installNotebook(loaded, file) -> showNotice("已打开 ${file.name}")
                }
            }
        }
    }

    /** Lists store notebooks for the open sheet; newest first. */
    fun listStoredNotebooks(): List<File> = notebookStore.listNotebooks()

    /** Desktop `saveNotebook`: persist into the app notebook store. */
    fun saveNotebook() {
        val target = currentFile ?: File(
            notebookDirectory(),
            notebook.title.ifBlank { "独立笔记" } + NotebookStore.NOTEBOOK_SUFFIX,
        )
        val snapshot = captureForRecovery()
        scope.launch(Dispatchers.IO) {
            val error = notebookStore.save(snapshot, target)
            launch(Dispatchers.Main) {
                if (error == null) {
                    currentFile = target
                    recoveryCheckpoint?.sourcePath = target.absolutePath
                    clearCheckpoint()
                    showNotice("已保存 · ${target.name}")
                } else {
                    showNotice("保存失败：无法保存这份笔记。")
                }
            }
        }
    }

    /**
     * Desktop `importPdfNotebook`: embed the PDF, one notebook page per PDF
     * page sized from the renderer geometry, then check the lecture index.
     */
    fun importPdf(bytes: ByteArray, title: String) {
        if (bytes.isEmpty()) {
            showNotice("导入失败：无法读取 PDF 讲义。")
            return
        }
        scope.launch(Dispatchers.IO) {
            val imported = buildPdfNotebook(bytes, title)
            if (imported == null) {
                launch(Dispatchers.Main) { showNotice("导入失败：这份 PDF 无法打开。") }
                return@launch
            }
            launch(Dispatchers.Main) {
                if (installNotebook(imported, null, renderer = pdfRenderer)) {
                    showNotice("已导入讲义 · ${imported.pages.size} 页")
                }
            }
            imported.embeddedPdf?.let { ensureLectureIndexed(sha256Hex(it)) }
        }
    }

    /** Builds the PDF-backed notebook, adopting a fresh renderer; IO thread. */
    private fun buildPdfNotebook(bytes: ByteArray, title: String): Notebook? {
        val renderer = try {
            LazyPdfRenderer(bytes, scope, cacheDir)
        } catch (_: Exception) {
            return null
        }
        return try {
            val pages = (0 until renderer.pageCount).map { index ->
                val (widthMm, heightMm) = renderer.pageMillimeters(index)
                NotebookPage(id = newId(), widthMm = widthMm, heightMm = heightMm, sourcePdfPage = index)
            }
            if (pages.isEmpty()) {
                renderer.close()
                pdfRenderer = null
                null
            } else {
                pdfRenderer?.close()
                pdfRenderer = renderer
                Notebook(id = newId(), title = title, embeddedPdf = bytes, pages = pages)
            }
        } catch (_: Exception) {
            renderer.close()
            null
        }
    }

    /**
     * Lecture indexing guard (desktop `ensureLecture`): report when this PDF
     * still needs its lecture index / knowledge cards and continue. Android
     * cannot extract a PDF text layer, and the desktop deliberately refuses
     * to create an empty index ("No text layer: preserve image-based
     * tutoring"), so no empty index upload is attempted here. Nothing is
     * persisted; the notice re-fires on every import while the cards are
     * missing.
     */
    private fun ensureLectureIndexed(pdfSha256: String) {
        scope.launch {
            try {
                val status = tutorApi.lectureStatus(settings.backendUrl, pdfSha256)
                if (!status.hasKnowledgeCard) {
                    launch(Dispatchers.Main) {
                        showNotice("此讲义需先在桌面端完成索引与知识卡建立，批注出处引用方可生效")
                    }
                }
            } catch (_: Exception) {
                // Offline import stays usable; tutoring degrades per request.
            }
        }
    }

    // =============================================================== pages

    /** Desktop `addNotebookPage`: append a page inheriting the last page's paper. */
    fun addPage() {
        captureActivePage()
        val previous = notebook.pages.lastOrNull()
        val page = NotebookPage(
            id = newId(),
            widthMm = previous?.widthMm ?: 297.0,
            heightMm = previous?.heightMm ?: 210.0,
            paper = previous?.paper ?: "blank",
            gridSpacingMm = previous?.gridSpacingMm ?: 8.0,
            ruledSpacingMm = previous?.ruledSpacingMm ?: 8.0,
            ruledLineWidthMm = previous?.ruledLineWidthMm ?: 0.3,
            ruledLengthMm = previous?.ruledLengthMm ?: NotebookPage.FULL_PAPER_WIDTH,
        )
        notebook = notebook.copy(pages = notebook.pages + page)
        activatePage(notebook.pages.size - 1)
        scheduleCheckpoint()
    }

    /** Desktop `insertNotebookPageAfterActive`: blank page after the current one. */
    fun insertPageAfterActive() {
        captureActivePage()
        val current = activePage
        val page = NotebookPage(id = newId(), widthMm = current.widthMm, heightMm = current.heightMm)
        notebook = notebook.copy(
            pages = notebook.pages.toMutableList().apply { add(activePageIndex + 1, page) },
        )
        activatePage(activePageIndex + 1)
        scheduleCheckpoint()
    }

    /** Desktop `activatePage`: persist the outgoing page, switch, restore anchor. */
    fun activatePage(index: Int) {
        if (index < 0 || index >= notebook.pages.size || index == activePageIndex) return
        captureActivePage()
        activePageIndex = index
        trialLogger.resetInk()
        cardCollapsed = false
        canvasState(activePage)
        updatePdfWindow()
        restoreAnchor()
        canvasRevision++
    }

    fun previousPage() = activatePage(activePageIndex - 1)

    fun nextPage() = activatePage(activePageIndex + 1)

    /** 1-based notebook page showing the given PDF page, null when absent. */
    fun pageNumberForPdfPage(pdfPage: Int): Int? =
        notebook.pages.indexOfFirst { it.sourcePdfPage == pdfPage }.takeIf { it >= 0 }?.plus(1)

    /** 讲义出处 jump (desktop lectureRef click): switch to the PDF page. */
    fun jumpToPdfPage(pdfPage: Int) {
        val index = notebook.pages.indexOfFirst { it.sourcePdfPage == pdfPage }
        if (index >= 0) {
            activatePage(index)
            showNotice("讲义第 ${pdfPage + 1} 页")
        } else {
            showNotice("本笔记中没有该讲义页")
        }
    }

    // ============================================================== canvas

    /** Canvas state for the given page, creating it from stored strokes on demand. */
    fun canvasState(page: NotebookPage): InkCanvasState = canvasStates.getOrPut(page.id) {
        InkCanvasState(
            initialStrokes = page.strokes,
            sourcePdfPage = page.sourcePdfPage,
            hasPdfBackground = page.sourcePdfPage >= 0,
        )
    }

    /**
     * Cheap per-bump hook from the canvas. Gesture transitions drive the
     * expensive work: stale-on-erase marking, trial events and checkpoint
     * scheduling all fire once per finished gesture, matching the desktop
     * `inkChanged` hook.
     */
    fun onCanvasChanged() {
        val state = canvasState(activePage)
        val active = state.isGestureActive
        if (!gestureWasActive && active) {
            onGestureStarted(state)
        } else if (gestureWasActive && !active) {
            onGestureEnded(state)
        }
        gestureWasActive = active
        canvasRevision++
    }

    private fun onGestureStarted(state: InkCanvasState) {
        val gestureTool = state.gestureTool ?: return
        gestureToolForTrial = gestureTool
        when (gestureTool) {
            Tool.PEN, Tool.MARKER -> trialLogger.observe(TrialLogger.Event.PenDown)
            Tool.ERASER -> erasedBeforeGesture = state.strokes.associateBy { it.id }
            Tool.LASSO -> Unit
        }
    }

    private fun onGestureEnded(state: InkCanvasState) {
        val gestureTool = gestureToolForTrial
        gestureToolForTrial = null
        when (gestureTool) {
            Tool.PEN, Tool.MARKER -> {
                state.strokes.lastOrNull()?.let { stroke ->
                    trialLogger.observe(TrialLogger.Event.PenUp, regionOf(stroke))
                }
                markInkChanged()
                scheduleCheckpoint()
            }
            Tool.ERASER -> {
                val snapshot = erasedBeforeGesture
                erasedBeforeGesture = emptyMap()
                val removed = snapshot.values.filter { removed ->
                    state.strokes.none { it.id == removed.id }
                }
                if (removed.isNotEmpty()) {
                    AnnotationFactory.samplesRegion(removed.flatMap { it.samples })?.let {
                        trialLogger.observe(TrialLogger.Event.Erase, trialRegionOf(it))
                    }
                    markInkChanged()
                    scheduleCheckpoint()
                }
            }
            else -> Unit
        }
    }

    private fun regionOf(stroke: Stroke): TrialLogger.Region {
        val region = AnnotationFactory.strokeRegion(stroke)
        return trialRegionOf(region ?: AnnotationRegion(0.0, 0.0, 0.0, 0.0))
    }

    private fun trialRegionOf(region: AnnotationRegion): TrialLogger.Region =
        TrialLogger.Region(region.x, region.y, region.width, region.height)

    /**
     * Desktop `refreshStaleAnchors`: any ink-based anchor on the active page
     * whose strokes no longer hash to its anchorHash goes stale immediately.
     */
    fun markInkChanged() {
        captureActivePage()
        val page = activePage
        tutor.markInkChanged(page.id, page.strokes)
    }

    /** Desktop undo action, with trial + stale + checkpoint wiring. */
    fun undo() {
        val state = canvasState(activePage)
        state.undo()
        trialLogger.observe(TrialLogger.Event.Undo)
        markInkChanged()
        scheduleCheckpoint()
    }

    /** Desktop redo action. */
    fun redo() {
        canvasState(activePage).redo()
        markInkChanged()
        scheduleCheckpoint()
    }

    // ============================================================= lasso

    /**
     * Lasso release (desktop `selectionChanged`): resolve or create the
     * anchor, show its card, and fire the initial margin-note request.
     */
    fun onLassoResult(result: LassoResult) {
        trialLogger.observe(TrialLogger.Event.Lasso)
        captureActivePage()
        val page = activePage
        val existing = if (result.selectedStrokeIds.isNotEmpty()) {
            AnnotationFactory.findStrokeAnchor(
                annotations,
                page.id,
                result.selectedStrokeIds,
                Annotation.geometryHash(page.strokes, result.selectedStrokeIds),
            )
        } else {
            AnnotationFactory.findRegionAnchor(annotations, page.id, result.regionHash)
        }
        if (existing != null) {
            showAnchor(existing)
            return
        }
        val created = if (result.selectedStrokeIds.isNotEmpty()) {
            AnnotationFactory.createForStrokes(page.id, page.strokes, result.selectedStrokeIds)
        } else {
            result.region?.let { AnnotationFactory.createForRegion(page.id, it, result.regionHash) }
        }
        if (created == null) {
            showNotice("未能创建批注锚点")
            return
        }
        annotations = annotations + created
        tutor.upsertAnnotation(created)
        showAnchor(created)
        requestMarginNote(created, initial = true)
    }

    /** Desktop `restoreAnchor`: a page reveals its stored anchor on activation. */
    private fun restoreAnchor() {
        val page = activePage
        if (visibleAnchorIds[page.id] == null) {
            annotations.firstOrNull { it.pageId == page.id }?.let { showAnchor(it) }
        } else {
            cardCollapsed = visibleAnchor?.status == "understood"
        }
    }

    fun showAnchor(annotation: Annotation) {
        visibleAnchorIds = visibleAnchorIds + (annotation.pageId to annotation.anchorId)
        cardCollapsed = false
        canvasRevision++
    }

    // ============================================================ tutoring

    /**
     * Desktop `tutor.request`: assembles the PageContext off the main thread
     * (fixed-resolution page/crop images) and fires the request. OCR lines
     * stay empty this round — there is no on-device OCR; PDF region crops
     * come from the `pdf/` renderer, stroke crops from [PageImageRenderer].
     */
    fun requestMarginNote(anchor: Annotation, initial: Boolean) {
        scope.launch(Dispatchers.IO) {
            val context = buildPageContext(anchor)
            tutor.request(anchor.anchorId, context, question = "", initial = initial)
        }
    }

    /** 「纠正误读」: resend with corrected text and a new request version. */
    fun submitCorrection(anchorId: String, correctedText: String) {
        val text = correctedText.trim()
        val anchor = annotations.firstOrNull { it.anchorId == anchorId }
        if (anchor == null || anchor.stale || text.isEmpty()) return
        annotations = annotations.map {
            if (it.anchorId == anchorId) it.copy(correctedText = text, status = "open") else it
        }
        tutor.upsertAnnotation(annotations.first { it.anchorId == anchorId })
        trialLogger.observe(TrialLogger.Event.Correction)
        requestMarginNote(annotations.first { it.anchorId == anchorId }, initial = false)
        scheduleCheckpoint()
    }

    /** 「问墨伴」discuss turn on the anchor thread. */
    fun askQuestion(anchorId: String, question: String) {
        val text = question.trim()
        val anchor = annotations.firstOrNull { it.anchorId == anchorId }
        if (anchor == null || anchor.stale || text.isEmpty() || tutor.busy(anchorId)) return
        scope.launch(Dispatchers.IO) {
            val context = buildPageContext(anchor)
            tutor.request(anchorId, context, question = text)
        }
        scheduleCheckpoint()
    }

    /** Offline retry of a pending request (desktop retry button). */
    fun retryAnchor(anchorId: String) {
        val anchor = annotations.firstOrNull { it.anchorId == anchorId } ?: return
        scope.launch(Dispatchers.IO) {
            tutor.retry(anchorId, buildPageContext(anchor))
        }
    }

    /**
     * 「基于旧笔迹」refresh (desktop retry button stale branch): retarget the
     * anchor to the ink now inside its padded region and re-request with a
     * new version.
     */
    fun refreshStaleAnchor(anchorId: String) {
        val anchor = annotations.firstOrNull { it.anchorId == anchorId } ?: return
        if (!anchor.stale) return
        captureActivePage()
        val page = pageFor(anchor)
        val region = anchor.region?.takeIf { it.isValid } ?: run {
            showNotice("请先在原位置改写笔迹")
            return
        }
        val search = region.expandedBy(REGION_SEARCH_PAD)
        val strokes = canvasStates[page.id]?.strokes ?: page.strokes
        val ids = strokes.filter { stroke ->
            AnnotationFactory.strokeRegion(stroke)?.let { regionsIntersect(it, search) } ?: false
        }.map { it.id }.sorted()
        if (ids.isEmpty()) {
            showNotice("请先在原位置改写笔迹")
            return
        }
        val retargeted = anchor.copy(
            strokeIds = ids,
            region = AnnotationFactory.unionStrokeRegion(strokes, ids),
            anchorHash = Annotation.geometryHash(strokes, ids),
            correctedText = null,
            tentativeText = "",
            hint = "",
            lectureRefs = emptyList(),
            stale = false,
            status = "open",
        )
        replaceAnnotation(retargeted)
        tutor.upsertAnnotation(retargeted)
        showAnchor(retargeted)
        requestMarginNote(retargeted, initial = false)
        scheduleCheckpoint()
    }

    /** 「✓ 已理解」collapse toggle (desktop understood button). */
    fun markUnderstood(anchorId: String, understood: Boolean) {
        val anchor = annotations.firstOrNull { it.anchorId == anchorId } ?: return
        annotations = annotations.map {
            if (it.anchorId == anchorId) {
                it.copy(status = if (understood) "understood" else "open")
            } else {
                it
            }
        }
        if (understood) trialLogger.observe(TrialLogger.Event.Understood)
        cardCollapsed = understood
        scheduleCheckpoint()
    }

    /** Learner draft editing (desktop question textEdited semantics). */
    fun updateDraft(anchorId: String, draft: String) {
        annotations = annotations.map {
            if (it.anchorId != anchorId) {
                it
            } else if (it.retryQuestion && !tutor.busy(anchorId)) {
                it.copy(draft = draft, retryPending = false, retryQuestion = false)
            } else {
                it.copy(draft = draft)
            }
        }
        scheduleCheckpoint()
    }

    private fun onTutorUpdate(update: TutorUpdate) {
        when (update) {
            is TutorUpdate.AnnotationChanged -> {
                replaceAnnotation(update.annotation)
                // An applied update supersedes any earlier status line (offline
                // notice, degraded warning) for this anchor.
                anchorStatuses = anchorStatuses - update.annotation.anchorId
                if (visibleAnchorIds[update.annotation.pageId] == update.annotation.anchorId) {
                    canvasRevision++
                } else if (!tutor.busy(update.annotation.anchorId)) {
                    val index = notebook.pages.indexOfFirst { it.id == update.annotation.pageId }
                    if (index >= 0) {
                        showNotice(
                            "第 ${index + 1} 页 · " +
                                if (update.annotation.retryPending) "待重试" else "墨伴已回复",
                        )
                    }
                }
                scheduleCheckpoint()
            }
            is TutorUpdate.AnchorStatus -> {
                anchorStatuses = anchorStatuses + (update.anchorId to update.message)
                if (update.degraded) showNotice(update.message)
            }
            is TutorUpdate.RequestFailed -> {
                anchorStatuses = anchorStatuses + (update.anchorId to update.message)
                showNotice(update.message)
            }
        }
    }

    private fun replaceAnnotation(annotation: Annotation) {
        annotations = annotations.map { if (it.anchorId == annotation.anchorId) annotation else it }
    }

    /**
     * Page context for one anchor request: empty OCR lines (no on-device OCR
     * this round), a fixed-resolution context render, and the selected-region
     * crop — from the PDF renderer for lecture regions, otherwise from the
     * stroke render (desktop `payload()`). Runs on [Dispatchers.IO].
     */
    private suspend fun buildPageContext(anchor: Annotation): PageContext {
        val page = notebook.pages.firstOrNull { it.id == anchor.pageId } ?: activePage
        val strokes = canvasStates[page.id]?.strokes ?: page.strokes
        val isPdfRegion = anchor.strokeIds.isEmpty() && anchor.region?.isValid == true
        val region = when {
            anchor.region?.isValid == true -> anchor.region!!
            anchor.strokeIds.isNotEmpty() -> AnnotationFactory.unionStrokeRegion(strokes, anchor.strokeIds)
            else -> null
        }
        val background = backgroundFor(page)
        val cropBase64 = if (isPdfRegion && page.sourcePdfPage >= 0) {
            pdfRenderer?.cropRegion(page.sourcePdfPage, anchor.region!!)
                ?.let { PageImageRenderer.reencodePngBase64(it) }
                ?: ""
        } else {
            region?.let {
                PageImageRenderer.cropImageBase64(
                    pageWidthMm = page.widthMm,
                    pageHeightMm = page.heightMm,
                    strokes = strokes,
                    region = it,
                    background = background,
                )
            } ?: ""
        }
        val contextBase64 = PageImageRenderer.contextImageBase64(
            pageWidthMm = page.widthMm,
            pageHeightMm = page.heightMm,
            strokes = strokes,
            background = background,
        )
        return PageContext(
            currentPageId = page.id,
            pageStrokes = strokes,
            sourcePdfPage = page.sourcePdfPage,
            ocrPageId = "",
            ocrStatus = "unavailable",
            ocrLines = emptyList(),
            contextImageBase64 = contextBase64,
            cropImageBase64 = cropBase64,
        )
    }

    /** Background bitmap for a PDF-backed page, rendered on demand. */
    private suspend fun backgroundFor(page: NotebookPage): Bitmap? {
        if (page.sourcePdfPage < 0) return null
        return runCatching { pdfRenderer?.awaitPage(page.sourcePdfPage) }.getOrNull()
    }

    /** Warm the lazy render window around the active page (desktop ensurePdfPageWindow). */
    private fun updatePdfWindow() {
        val renderer = pdfRenderer
        val page = activePage
        if (renderer == null || page.sourcePdfPage < 0) {
            activePageBitmap = null
            pdfRenderingPlaceholder = false
            return
        }
        pdfRenderingPlaceholder = true
        renderer.onCenterPageChanged(page.sourcePdfPage)
        scope.launch(Dispatchers.IO) {
            val bitmap = runCatching { renderer.awaitPage(page.sourcePdfPage) }.getOrNull()
            launch(Dispatchers.Main) {
                if (activePage.sourcePdfPage == page.sourcePdfPage) {
                    activePageBitmap = bitmap
                    pdfRenderingPlaceholder = bitmap == null
                    canvasRevision++
                }
            }
        }
    }

    // ================================================================ trial

    /** Restores a persisted opt-in so recording resumes without re-asking. */
    private fun restoreTrialOptIn() {
        if (settings.trialLogEnabled && trialLogger.start(trialsDirectory())) {
            trialEnabled = true
        } else if (settings.trialLogEnabled) {
            settings.trialLogEnabled = false
        }
    }

    /** Opt-in toggle (desktop 试写记录 action); the opt-in persists across launches. */
    fun setTrialRecording(enabled: Boolean) {
        if (enabled) {
            if (trialLogger.start(trialsDirectory())) {
                trialEnabled = true
                settings.trialLogEnabled = true
            } else {
                showNotice("无法保存试写记录")
            }
        } else {
            trialLogger.stop()
            trialEnabled = false
            settings.trialLogEnabled = false
        }
    }

    /** Latest JSONL for export (desktop latestTrialPath). */
    fun latestTrialLog(): File? = trialLogger.latestLogPath(trialsDirectory())

    fun trialsDirectory(): File = File(filesDir, "trials")

    private fun notebookDirectory(): File = File(filesDir, "notebooks").apply { mkdirs() }

    // ========================================================== checkpoints

    /** Marks the recovery checkpoint dirty with the 700 ms single-shot debounce. */
    fun scheduleCheckpoint() {
        recoveryScheduler.schedule()
    }

    private fun clearCheckpoint() {
        recoveryScheduler.clear()
        val checkpoint = recoveryCheckpoint
        scope.launch(Dispatchers.IO) { checkpoint?.clear() }
        startRecoverySession()
    }

    /** Snapshot of the whole notebook including every page's live strokes. */
    private fun captureForRecovery(): Notebook {
        captureActivePage()
        return notebook.copy(annotations = annotations)
    }

    /** Writes the active canvas state back into the notebook model. */
    fun captureActivePage() {
        val state = canvasStates[activePage.id] ?: return
        if (state.isGestureActive) return
        val page = activePage
        if (page.strokes != state.strokes) {
            notebook = notebook.copy(
                pages = notebook.pages.map {
                    if (it.id == page.id) it.copy(strokes = state.strokes) else it
                },
            )
        }
    }

    // ============================================================== notices

    fun showNotice(message: String) {
        notice = message
        scope.launch(Dispatchers.Main) {
            delay(NOTICE_DURATION_MS)
            if (notice == message) notice = null
        }
    }

    // ============================================================ internals

    private fun pageFor(anchor: Annotation): NotebookPage =
        notebook.pages.firstOrNull { it.id == anchor.pageId } ?: activePage

    private fun installNotebook(
        candidate: Notebook,
        path: File?,
        renderer: LazyPdfRenderer? = null,
    ): Boolean {
        if (candidate.pages.isEmpty()) return false
        clearCheckpoint()
        val pdf = candidate.embeddedPdf
        val next = when {
            renderer != null -> renderer
            pdf != null && pdf.isNotEmpty() -> try {
                LazyPdfRenderer(pdf, scope, cacheDir)
            } catch (_: Exception) {
                null
            }
            else -> null
        }
        pdfRenderer?.takeIf { it !== next }?.close()
        pdfRenderer = next
        tutor.attach(candidate)
        annotations = candidate.annotations
        notebook = candidate
        currentFile = path
        activePageIndex = 0
        cardCollapsed = false
        visibleAnchorIds = emptyMap()
        canvasStates.clear()
        trialLogger.resetInk()
        canvasState(activePage)
        updatePdfWindow()
        restoreAnchor()
        startRecoverySession()
        canvasRevision++
        return true
    }

    companion object {
        const val NOTICE_DURATION_MS = 4500L

        /** Paper-region search padding for stale retargeting (desktop 1.5 %). */
        private const val REGION_SEARCH_PAD = 0.015

        private fun AnnotationRegion.expandedBy(pad: Double): AnnotationRegion =
            AnnotationRegion(x - pad, y - pad, width + 2 * pad, height + 2 * pad)

        private fun regionsIntersect(a: AnnotationRegion, b: AnnotationRegion): Boolean =
            a.isValid && b.isValid && a.x <= b.x + b.width && b.x <= a.x + a.width &&
                a.y <= b.y + b.height && b.y <= a.y + a.height

        /** Stable per-process session id for checkpoint file names. */
        private var cachedSessionId: String? = null

        fun androidSessionId(): String {
            cachedSessionId?.let { return it }
            return java.util.UUID.randomUUID().toString().also { cachedSessionId = it }
        }
    }
}
