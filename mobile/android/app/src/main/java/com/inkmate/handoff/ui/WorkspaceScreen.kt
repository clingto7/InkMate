package com.inkmate.handoff.ui

import android.content.ContentResolver
import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectTransformGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.MoreVert
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Slider
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.inkmate.handoff.canvas.InkCanvas
import com.inkmate.handoff.canvas.InkCanvasState
import com.inkmate.handoff.canvas.PaperStyle
import com.inkmate.handoff.canvas.ViewportState
import com.inkmate.handoff.model.BrushAppearance
import com.inkmate.handoff.model.Tool
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

private val InkGreen = Color(0xFF275B4D)
private val PaperBg = Color(0xFFE9ECE5)
private val ToolBg = Color(0xFFE5E9DF)
private val Body = Color(0xFF233D36)
private val Muted = Color(0xFF727D73)

/** Pen color presets (ARGB hex in the model's `#AARRGGBB` format). */
private val PEN_COLORS = listOf(
    "#ff243e3c", "#ff1f2937", "#ff1d4ed8", "#ffdc2626",
    "#ff0f766e", "#ff7c3aed", "#ffb45309", "#ffbe123c",
)

/** Marker color presets (highlighter tones). */
private val MARKER_COLORS = listOf(
    "#fff6c03e", "#ff86efac", "#ff93c5fd", "#fff9a8d4", "#fffdba74", "#ffc4b5fd",
)

/**
 * 学习 workspace: the handwriting canvas with tools, notebook document
 * actions, page navigation, the margin-note card, auto-recovery offers and
 * the trial-log controls — the Android port of the desktop `MainWindow`.
 */
@Composable
fun WorkspaceScreen(
    state: WorkspaceState,
    contentResolver: ContentResolver,
    modifier: Modifier = Modifier,
) {
    val scope = rememberCoroutineScope()
    var brushPanelOpen by remember { mutableStateOf(false) }
    var openSheet by remember { mutableStateOf(false) }
    var trialConfirm by remember { mutableStateOf(false) }
    var dragPaper by remember { mutableStateOf(false) }

    val page = state.activePage
    val canvasState = state.canvasState(page)
    // Reading the revision tick subscribes the screen to canvas mutations so
    // non-observable reads below (canUndo, selection summary) stay fresh.
    val canvasLive = state.canvasRevision >= 0
    val canUndo = canvasLive && canvasState.canUndo
    val canRedo = canvasLive && canvasState.canRedo
    val viewportState = remember(page.id, page.widthMm, page.heightMm) {
        ViewportState(page.widthMm, page.heightMm)
    }

    // 导入 PDF 讲义 via SAF; bytes are copied into app storage before import.
    val pdfLauncher = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri != null) {
            scope.launch {
                val bytes = readBytes(contentResolver, uri)
                val name = displayName(contentResolver, uri) ?: "讲义笔记"
                if (bytes.isEmpty()) {
                    state.showNotice("导入失败：无法读取 PDF 讲义。")
                } else {
                    state.importPdf(bytes, name.removeSuffix(".pdf"))
                }
            }
        }
    }

    // 导出试写记录 via SAF CreateDocument (desktop 保存 JSONL).
    val trialExportLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.CreateDocument("application/jsonl"),
    ) { uri: Uri? ->
        if (uri != null) {
            scope.launch {
                val ok = exportTrialLog(contentResolver, uri, state.latestTrialLog())
                state.showNotice(if (ok) "已导出试写记录" else "导出失败，请检查文件权限")
            }
        }
    }

    Column(
        modifier = modifier
            .fillMaxSize()
            .background(PaperBg)
            .padding(horizontal = 10.dp, vertical = 6.dp),
    ) {
        WorkspaceHeader(
            title = "墨伴 · ${state.notebook.title}",
            trialEnabled = state.trialEnabled,
            onUndo = state::undo,
            canUndo = canUndo,
            onRedo = state::redo,
            canRedo = canRedo,
            onNewNotebook = state::newNotebook,
            onOpen = { openSheet = true },
            onSave = state::saveNotebook,
            onImportPdf = { pdfLauncher.launch(arrayOf("application/pdf")) },
            onAddPage = state::addPage,
            onInsertPage = state::insertPageAfterActive,
            onToggleTrial = {
                if (!state.trialEnabled) trialConfirm = true else state.setTrialRecording(false)
            },
            onExportTrial = {
                if (state.latestTrialLog() == null) {
                    state.showNotice("暂无可导出的试写记录")
                } else {
                    trialExportLauncher.launch("trial.jsonl")
                }
            },
        )

        ToolRow(
            tool = state.tool,
            onToolChange = { state.tool = it },
            brushOpen = brushPanelOpen,
            onBrushToggle = { brushPanelOpen = !brushPanelOpen },
            penBrush = state.penBrush,
            markerBrush = state.markerBrush,
            onPenBrush = { state.penBrush = it },
            onMarkerBrush = { state.markerBrush = it },
        )

        Box(
            modifier = Modifier
                .weight(1f)
                .fillMaxWidth()
                .padding(vertical = 6.dp),
        ) {
            InkCanvas(
                state = canvasState,
                viewportState = viewportState,
                tool = state.tool,
                brushAppearance = state.activeBrush,
                modifier = Modifier.fillMaxSize(),
                paperStyle = PaperStyle(
                    paper = page.paper,
                    gridSpacingMm = page.gridSpacingMm,
                    ruledSpacingMm = page.ruledSpacingMm,
                    ruledLineWidthMm = page.ruledLineWidthMm,
                    ruledLengthMm = page.ruledLengthMm,
                ),
                backgroundBitmap = state.activePageBitmap,
                showPdfPlaceholder = state.pdfRenderingPlaceholder,
                pdfPlaceholderPageNumber = page.sourcePdfPage + 1,
                onSelectionChanged = state::onLassoResult,
                onInkChanged = state::onCanvasChanged,
            )
            if (dragPaper) {
                // Pan/zoom overlay: consumes multi-touch gestures so ink stays put.
                Box(
                    modifier = Modifier
                        .fillMaxSize()
                        .pointerInput(Unit) {
                            detectTransformGestures { _, pan, zoom, _ ->
                                if (zoom != 1f) {
                                    viewportState.zoomBy(
                                        zoom.toDouble(),
                                        size.width / 2.0,
                                        size.height / 2.0,
                                    )
                                }
                                if (pan != androidx.compose.ui.geometry.Offset.Zero) {
                                    viewportState.panBy(-pan.x.toDouble(), -pan.y.toDouble())
                                }
                            }
                        },
                )
            }
        }

        ZoomRow(
            onZoomIn = {
                viewportState.zoomBy(
                    1.25,
                    viewportState.viewport.viewWidth / 2,
                    viewportState.viewport.viewHeight / 2,
                )
            },
            onZoomOut = {
                viewportState.zoomBy(
                    0.8,
                    viewportState.viewport.viewWidth / 2,
                    viewportState.viewport.viewHeight / 2,
                )
            },
            onFit = viewportState::fitPage,
            dragging = dragPaper,
            onDraggingChange = { dragPaper = it },
        )

        PageNavRow(
            index = state.activePageIndex,
            count = state.notebook.pages.size,
            strokeCount = canvasState.strokes.size,
            selectionSummary = selectionSummary(canvasState),
            onPrevious = state::previousPage,
            onNext = state::nextPage,
        )

        if (state.notice != null) {
            Text(
                text = state.notice!!,
                color = InkGreen,
                fontSize = 13.sp,
                modifier = Modifier.padding(vertical = 2.dp),
            )
        }

        state.visibleAnchor?.let { anchor ->
            MarginNoteCard(
                annotation = anchor,
                waiting = state.tutor.busy(anchor.anchorId),
                statusMessage = state.anchorStatuses[anchor.anchorId],
                lecturePageFor = { pdfPage -> state.pageNumberForPdfPage(pdfPage) },
                collapsed = state.cardCollapsed,
                onToggleCollapsed = { state.cardCollapsed = !state.cardCollapsed },
                onCorrect = { state.submitCorrection(anchor.anchorId, it) },
                onAsk = { state.askQuestion(anchor.anchorId, it) },
                onUnderstood = { state.markUnderstood(anchor.anchorId, it) },
                onRetry = { state.retryAnchor(anchor.anchorId) },
                onRefreshStale = { state.refreshStaleAnchor(anchor.anchorId) },
                onJumpToLecturePage = { pdfPage -> state.jumpToPdfPage(pdfPage) },
                onDraftChange = { state.updateDraft(anchor.anchorId, it) },
                modifier = Modifier.padding(top = 6.dp),
            )
        }
    }

    if (openSheet) {
        NotebookOpenSheet(
            notebooks = state.listStoredNotebooks(),
            onOpen = { file ->
                openSheet = false
                state.openNotebook(file)
            },
            onNew = {
                openSheet = false
                state.newNotebook()
            },
            onDismiss = { openSheet = false },
        )
    }

    if (trialConfirm) {
        AlertDialog(
            onDismissRequest = { trialConfirm = false },
            title = { Text("试写记录") },
            text = {
                Text("仅在本机记录停顿、擦改、撤销、圈选、纠错和理解的时间。不记录笔迹或文字，不上传。开始记录？")
            },
            confirmButton = {
                TextButton(onClick = { trialConfirm = false; state.setTrialRecording(true) }) { Text("开始记录") }
            },
            dismissButton = {
                TextButton(onClick = { trialConfirm = false }) { Text("取消") }
            },
        )
    }

    state.pendingRecoveries.firstOrNull()?.let { candidate ->
        AlertDialog(
            onDismissRequest = { state.discardRecovery(candidate) },
            title = { Text("发现可恢复笔记") },
            text = { Text("是否恢复这份笔记的未保存进度？") },
            confirmButton = {
                Button(onClick = { state.restoreRecovery(candidate) }) { Text("一键恢复") }
            },
            dismissButton = {
                OutlinedButton(onClick = { state.discardRecovery(candidate) }) { Text("放弃") }
            },
        )
    }
}

private fun selectionSummary(state: InkCanvasState): String = when {
    state.selection.isEmpty() && state.selectedRegion?.isValid == true -> "已框选讲义区域"
    state.selection.isEmpty() -> ""
    else -> "圈中 ${state.selection.size} 笔"
}

private suspend fun readBytes(contentResolver: ContentResolver, uri: Uri): ByteArray =
    withContext(Dispatchers.IO) {
        runCatching {
            contentResolver.openInputStream(uri)?.use { it.readBytes() }
        }.getOrNull() ?: ByteArray(0)
    }

private suspend fun displayName(contentResolver: ContentResolver, uri: Uri): String? =
    withContext(Dispatchers.IO) {
        runCatching {
            contentResolver.query(
                uri,
                arrayOf(android.provider.OpenableColumns.DISPLAY_NAME),
                null,
                null,
                null,
            )?.use { cursor ->
                val column = cursor.getColumnIndex(android.provider.OpenableColumns.DISPLAY_NAME)
                if (column >= 0 && cursor.moveToFirst()) cursor.getString(column) else null
            }
        }.getOrNull()
    }

private suspend fun exportTrialLog(
    contentResolver: ContentResolver,
    uri: Uri,
    source: File?,
): Boolean = withContext(Dispatchers.IO) {
    if (source == null) return@withContext false
    runCatching {
        contentResolver.openOutputStream(uri)?.use { output ->
            source.inputStream().use { input -> input.copyTo(output) }
            true
        } ?: false
    }.getOrDefault(false)
}

/** Header row: title, undo/redo, and the 笔记 document menu. */
@Composable
private fun WorkspaceHeader(
    title: String,
    trialEnabled: Boolean,
    canUndo: Boolean,
    onUndo: () -> Unit,
    canRedo: Boolean,
    onRedo: () -> Unit,
    onNewNotebook: () -> Unit,
    onOpen: () -> Unit,
    onSave: () -> Unit,
    onImportPdf: () -> Unit,
    onAddPage: () -> Unit,
    onInsertPage: () -> Unit,
    onToggleTrial: () -> Unit,
    onExportTrial: () -> Unit,
) {
    var menuOpen by remember { mutableStateOf(false) }
    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(4.dp),
    ) {
        Text(
            text = title,
            style = MaterialTheme.typography.titleLarge.copy(color = InkGreen),
            modifier = Modifier.weight(1f),
            maxLines = 1,
        )
        TextButton(onClick = onUndo, enabled = canUndo) { Text("撤销") }
        TextButton(onClick = onRedo, enabled = canRedo) { Text("重做") }
        Box {
            IconButton(onClick = { menuOpen = true }) {
                Icon(Icons.Filled.MoreVert, contentDescription = "笔记菜单")
            }
            DropdownMenu(expanded = menuOpen, onDismissRequest = { menuOpen = false }) {
                DropdownMenuItem(text = { Text("新建笔记") }, onClick = { menuOpen = false; onNewNotebook() })
                DropdownMenuItem(text = { Text("打开笔记…") }, onClick = { menuOpen = false; onOpen() })
                DropdownMenuItem(text = { Text("保存笔记") }, onClick = { menuOpen = false; onSave() })
                DropdownMenuItem(text = { Text("导入 PDF 讲义…") }, onClick = { menuOpen = false; onImportPdf() })
                DropdownMenuItem(text = { Text("添加下一页") }, onClick = { menuOpen = false; onAddPage() })
                DropdownMenuItem(
                    text = { Text("在当前页后插入空白页") },
                    onClick = { menuOpen = false; onInsertPage() },
                )
                DropdownMenuItem(
                    text = { Text(if (trialEnabled) "✓ 试写记录（关闭）" else "试写记录") },
                    onClick = { menuOpen = false; onToggleTrial() },
                )
                DropdownMenuItem(text = { Text("导出试写记录…") }, onClick = { menuOpen = false; onExportTrial() })
            }
        }
    }
}

/** Tool chips (钢笔/荧光笔/整笔擦/圈选) plus the brush appearance panel. */
@Composable
private fun ToolRow(
    tool: Tool,
    onToolChange: (Tool) -> Unit,
    brushOpen: Boolean,
    onBrushToggle: () -> Unit,
    penBrush: BrushAppearance,
    markerBrush: BrushAppearance,
    onPenBrush: (BrushAppearance) -> Unit,
    onMarkerBrush: (BrushAppearance) -> Unit,
) {
    Column {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            ToolChip("钢笔", tool == Tool.PEN) { onToolChange(Tool.PEN) }
            ToolChip("荧光笔", tool == Tool.MARKER) { onToolChange(Tool.MARKER) }
            ToolChip("整笔擦", tool == Tool.ERASER) { onToolChange(Tool.ERASER) }
            ToolChip("圈选", tool == Tool.LASSO) { onToolChange(Tool.LASSO) }
            Spacer(modifier = Modifier.weight(1f))
            ToolChip(if (brushOpen) "收起笔触" else "笔触设置", brushOpen) { onBrushToggle() }
        }
        if (brushOpen && (tool == Tool.PEN || tool == Tool.MARKER)) {
            val brush = if (tool == Tool.MARKER) markerBrush else penBrush
            val onChange = if (tool == Tool.MARKER) onMarkerBrush else onPenBrush
            val palette = if (tool == Tool.MARKER) MARKER_COLORS else PEN_COLORS
            Surface(
                color = ToolBg,
                shape = RoundedCornerShape(8.dp),
                modifier = Modifier
                    .fillMaxWidth()
                    .padding(top = 6.dp),
            ) {
                Column(
                    modifier = Modifier.padding(10.dp),
                    verticalArrangement = Arrangement.spacedBy(6.dp),
                ) {
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        palette.forEach { colorHex ->
                            val color = parseArgb(colorHex) ?: return@forEach
                            Box(
                                modifier = Modifier
                                    .size(26.dp)
                                    .background(color, CircleShape)
                                    .border(
                                        width = if (brush.color == colorHex) 2.dp else 1.dp,
                                        color = if (brush.color == colorHex) InkGreen else Color(0xFFB9C2B6),
                                        shape = CircleShape,
                                    )
                                    .clickable { onChange(brush.copy(color = colorHex)) },
                            )
                        }
                    }
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                    ) {
                        Text("宽度 ${brush.width.toInt()}px", color = Body, fontSize = 13.sp)
                        Slider(
                            value = brush.width.toFloat(),
                            onValueChange = { onChange(brush.copy(width = it.toDouble().coerceIn(0.5, 64.0))) },
                            valueRange = 0.5f..64f,
                            steps = 0,
                            modifier = Modifier.weight(1f),
                        )
                    }
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                    ) {
                        Text("压感", color = Body, fontSize = 13.sp)
                        Switch(
                            checked = brush.pressureSensitive,
                            onCheckedChange = { onChange(brush.copy(pressureSensitive = it)) },
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun ToolChip(label: String, selected: Boolean, onClick: () -> Unit) {
    FilterChip(selected = selected, onClick = onClick, label = { Text(label) })
}

@Composable
private fun ZoomRow(
    onZoomIn: () -> Unit,
    onZoomOut: () -> Unit,
    onFit: () -> Unit,
    dragging: Boolean,
    onDraggingChange: (Boolean) -> Unit,
) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        TextButton(onClick = onZoomOut) { Text("缩小") }
        TextButton(onClick = onZoomIn) { Text("放大") }
        TextButton(onClick = onFit) { Text("适合页面") }
        Spacer(modifier = Modifier.weight(1f))
        Switch(checked = dragging, onCheckedChange = onDraggingChange)
        Text("拖动纸面", fontSize = 13.sp, color = Body)
    }
}

/** Desktop status line: page index, stroke count, selection summary. */
@Composable
private fun PageNavRow(
    index: Int,
    count: Int,
    strokeCount: Int,
    selectionSummary: String,
    onPrevious: () -> Unit,
    onNext: () -> Unit,
) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        TextButton(onClick = onPrevious, enabled = index > 0) { Text("上一页") }
        TextButton(onClick = onNext, enabled = index < count - 1) { Text("下一页") }
        Text(
            text = "第 ${index + 1} 页 / $count 页 · $strokeCount 笔" +
                (if (selectionSummary.isEmpty()) "" else " · $selectionSummary"),
            fontSize = 13.sp,
            color = Body,
            modifier = Modifier.weight(1f),
        )
    }
}

/** Bottom sheet listing stored notebooks (desktop 打开笔记…). */
@OptIn(androidx.compose.material3.ExperimentalMaterial3Api::class)
@Composable
private fun NotebookOpenSheet(
    notebooks: List<File>,
    onOpen: (File) -> Unit,
    onNew: () -> Unit,
    onDismiss: () -> Unit,
) {
    ModalBottomSheet(onDismissRequest = onDismiss) {
        Column(
            modifier = Modifier.padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            Text("打开笔记", style = MaterialTheme.typography.titleMedium, color = InkGreen)
            if (notebooks.isEmpty()) {
                Text("笔记本库还没有文件。", color = Body)
            } else {
                LazyColumn(modifier = Modifier.height(280.dp)) {
                    items(notebooks) { file ->
                        Row(
                            modifier = Modifier
                                .fillMaxWidth()
                                .clickable { onOpen(file) }
                                .padding(vertical = 10.dp),
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Column(modifier = Modifier.weight(1f)) {
                                Text(file.nameWithoutExtension, color = Body)
                                Text(
                                    text = SimpleDateFormat("yyyy-MM-dd HH:mm", Locale.getDefault())
                                        .format(Date(file.lastModified())),
                                    fontSize = 12.sp,
                                    color = Muted,
                                )
                            }
                        }
                    }
                }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Button(
                    onClick = onNew,
                    colors = ButtonDefaults.buttonColors(containerColor = InkGreen),
                ) { Text("新建笔记") }
                OutlinedButton(onClick = onDismiss) { Text("取消") }
            }
            Spacer(modifier = Modifier.height(12.dp))
        }
    }
}

/** Parses `#AARRGGBB` model colors into Compose colors. */
private fun parseArgb(value: String): Color? = try {
    Color(android.graphics.Color.parseColor(value))
} catch (_: IllegalArgumentException) {
    null
}
