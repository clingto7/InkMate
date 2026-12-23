package com.inkmate.handoff.canvas

import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.DashPathEffect
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import androidx.compose.foundation.layout.Box
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.drawIntoCanvas
import androidx.compose.ui.graphics.nativeCanvas
import androidx.compose.ui.graphics.toArgb
import androidx.compose.ui.input.pointer.PointerButtons
import androidx.compose.ui.input.pointer.PointerEvent
import androidx.compose.ui.input.pointer.PointerInputChange
import androidx.compose.ui.input.pointer.PointerType
import androidx.compose.ui.input.pointer.changedToDown
import androidx.compose.ui.input.pointer.isBackPressed
import androidx.compose.ui.input.pointer.isForwardPressed
import androidx.compose.ui.input.pointer.isPrimaryPressed
import androidx.compose.ui.input.pointer.isSecondaryPressed
import androidx.compose.ui.input.pointer.isTertiaryPressed
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.text.TextMeasurer
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.drawText
import androidx.compose.ui.text.rememberTextMeasurer
import androidx.compose.ui.unit.sp
import com.inkmate.handoff.model.BrushAppearance
import com.inkmate.handoff.model.Stroke
import com.inkmate.handoff.model.Tool

/**
 * Compose wrapper around [InkCanvasState]: renders the letterboxed page with
 * marker strokes under pen strokes (translucent marker, desktop parity) and
 * captures gestures from BOTH finger touch and stylus (ADR-0006). The pure
 * state object stays framework-free; this file only adapts pointer events,
 * invalidation and Android drawing.
 *
 * Deliberately not wired into `MainActivity`/`ui/`; an integration worker
 * owns that step.
 */

/** Paper style parameters mirrored from `NotebookPage` for screen rendering. */
data class PaperStyle(
    val paper: String = "blank",
    val gridSpacingMm: Double = 8.0,
    val ruledSpacingMm: Double = 8.0,
    val ruledLineWidthMm: Double = 0.3,
    /** `NotebookPage.FULL_PAPER_WIDTH` (0) means the full page width. */
    val ruledLengthMm: Double = 0.0,
)

/**
 * Compose-aware viewport holder delegating all math to the pure
 * [PageViewport]. Parent UI (toolbars, pinch handlers) calls [zoomBy],
 * [panBy] and [fitPage]; drawing observes [revision] in the draw phase only.
 */
class ViewportState(
    val pageWidthMm: Double,
    val pageHeightMm: Double,
) {
    var revision by mutableIntStateOf(0)
        private set

    private var viewWidth = 0.0
    private var viewHeight = 0.0
    private var zoom = PageViewport.DEFAULT_ZOOM
    private var panX = 0.0
    private var panY = 0.0

    val viewport: PageViewport
        get() = PageViewport(viewWidth, viewHeight, pageWidthMm, pageHeightMm, zoom, panX, panY)

    fun layout(widthPx: Int, heightPx: Int) {
        val w = widthPx.toDouble()
        val h = heightPx.toDouble()
        if (viewWidth == w && viewHeight == h) return
        viewWidth = w
        viewHeight = h
        revision++
    }

    fun zoomBy(factor: Double, focusViewX: Double, focusViewY: Double) {
        val next = viewport.zoomBy(factor, PointD(focusViewX, focusViewY))
        zoom = next.zoom
        panX = next.panX
        panY = next.panY
        revision++
    }

    fun panBy(dx: Double, dy: Double) {
        viewport.panBy(dx, dy).let {
            panX = it.panX
            panY = it.panY
        }
        revision++
    }

    fun fitPage() {
        viewport.fitPage().let {
            zoom = it.zoom
            panX = it.panX
            panY = it.panY
        }
        revision++
    }
}

/**
 * The handwriting canvas. Redraws are draw-phase-only: pointer handlers and
 * external callers bump snapshot ticks that the draw lambda reads, so active
 * strokes stream at display rate without recomposing the tree.
 */
@androidx.compose.runtime.Composable
fun InkCanvas(
    state: InkCanvasState,
    viewportState: ViewportState,
    tool: Tool,
    brushAppearance: BrushAppearance,
    modifier: Modifier = Modifier,
    paperStyle: PaperStyle = PaperStyle(),
    backgroundBitmap: Bitmap? = null,
    /** True while a lazy-rendered PDF page has not arrived yet. */
    showPdfPlaceholder: Boolean = false,
    /** 1-based page number for the placeholder text (desktop parity). */
    pdfPlaceholderPageNumber: Int = 0,
    onSelectionChanged: (LassoResult) -> Unit = {},
    onInkChanged: () -> Unit = {},
) {
    val drawTick = remember { mutableIntStateOf(0) }
    val currentOnInkChanged by rememberUpdatedState(onInkChanged)
    val currentOnSelectionChanged by rememberUpdatedState(onSelectionChanged)
    val textMeasurer = rememberTextMeasurer()

    DisposableEffect(state) {
        state.onChanged = {
            drawTick.intValue++
            currentOnInkChanged()
        }
        onDispose { state.onChanged = null }
    }

    Box(
        modifier
            .onSizeChanged { viewportState.layout(it.width, it.height) }
            .drawBehind {
                // Reading the tick registers a draw-phase dependency: pointer
                // input invalidates drawing without recomposition.
                @Suppress("UNUSED_VARIABLE") val observed =
                    drawTick.intValue + viewportState.revision
                PageRenderer(
                    state = state,
                    viewport = viewportState.viewport,
                    style = paperStyle,
                    backgroundBitmap = backgroundBitmap,
                    showPdfPlaceholder = showPdfPlaceholder,
                    pdfPlaceholderPageNumber = pdfPlaceholderPageNumber,
                    textMeasurer = textMeasurer,
                ).render(this)
            }
            .pointerInput(state, tool, brushAppearance) {
                awaitPointerEventScope {
                    while (true) {
                        val (downEvent, down) = awaitPress() ?: continue
                        runGestureLoop(
                            state = state,
                            viewportState = viewportState,
                            tool = tool,
                            brush = brushAppearance,
                            downEvent = downEvent,
                            down = down,
                            onSelectionChanged = { currentOnSelectionChanged(it) },
                        )
                    }
                }
            },
    )
}

/** Pointer types accepted for ink (ADR-0006: finger AND stylus). */
private val ACCEPTED_POINTER_TYPES = setOf(PointerType.Touch, PointerType.Stylus)

/**
 * Stylus eraser-button mapping: on Android the eraser end reports
 * `BUTTON_STYLUS_SECONDARY` (bit 0x40), which Compose folds into
 * `isSecondaryPressed` alongside plain button 2; finger-only gestures never
 * set those bits. Needs on-device verification.
 */
private val stylusEraserButtonDown: (PointerButtons) -> Boolean = { buttons ->
    buttons.isSecondaryPressed
}

/** Approximate `Qt::MouseButtons`-style int mask from public button flags. */
private fun buttonMask(buttons: PointerButtons): Int {
    var mask = 0
    if (buttons.isPrimaryPressed) mask = mask or 1
    if (buttons.isSecondaryPressed) mask = mask or 2
    if (buttons.isTertiaryPressed) mask = mask or 4
    if (buttons.isBackPressed) mask = mask or 8
    if (buttons.isForwardPressed) mask = mask or 16
    return mask
}

/**
 * Wait for the next event frame containing an accepted press; prefers a
 * stylus when finger and stylus land in the same frame.
 */
private suspend fun androidx.compose.ui.input.pointer.AwaitPointerEventScope.awaitPress(): Pair<PointerEvent, PointerInputChange>? {
    while (true) {
        val event = awaitPointerEvent()
        val press = event.changes
            .filter { it.changedToDown() && it.type in ACCEPTED_POINTER_TYPES }
            .maxByOrNull { if (it.type == PointerType.Stylus) 1 else 0 }
            ?: continue
        return event to press
    }
}

private suspend fun androidx.compose.ui.input.pointer.AwaitPointerEventScope.runGestureLoop(
    state: InkCanvasState,
    viewportState: ViewportState,
    tool: Tool,
    brush: BrushAppearance,
    downEvent: PointerEvent,
    down: PointerInputChange,
    onSelectionChanged: (LassoResult) -> Unit,
) {
    val viewport = viewportState.viewport
    val pointerType = down.type
    val eraserButtonDown = stylusEraserButtonDown(downEvent.buttons)
    // Some pens signal their eraser tip with zero pressure while in contact.
    val tipEraser = pointerType == PointerType.Stylus && down.pressure <= 0f
    val gestureButtons = buttonMask(downEvent.buttons)
    val started = state.press(
        viewport = viewport,
        viewX = down.position.x.toDouble(),
        viewY = down.position.y.toDouble(),
        tool = tool,
        brush = brush,
        eraser = eraserButtonDown || tipEraser,
    )
    if (!started) return

    val pointerId = down.id
    while (true) {
        val event = awaitPointerEvent()
        val change = event.changes.firstOrNull { it.id == pointerId } ?: break
        if (!change.pressed) {
            val result = state.release(viewport)
            if (result != null) onSelectionChanged(result)
            break
        }
        // Palm rejection (first line of defense): a stylus arriving while we
        // track a finger cancels the accidental finger gesture.
        if (pointerType == PointerType.Touch &&
            event.changes.any { it.type == PointerType.Stylus && it.pressed && it.id != pointerId }
        ) {
            state.cancelGesture()
            break
        }
        val pressure = if (pointerType == PointerType.Stylus) {
            change.pressure.toDouble().coerceIn(0.0, 1.0)
        } else {
            null // Finger touch has no meaningful pressure; desktop mouse parity.
        }
        state.drag(
            viewport = viewport,
            viewX = change.position.x.toDouble(),
            viewY = change.position.y.toDouble(),
            timeMs = change.uptimeMillis,
            pressure = pressure,
            // Compose exposes no per-axis tilt on this API level; keep the
            // desktop sample shape with zero tilt (deferred on-device work).
            tiltX = 0.0,
            tiltY = 0.0,
            buttons = gestureButtons,
        )
        change.consume()
    }
}

// ------------------------------------------------------------------ drawing

private const val CANVAS_BACKGROUND = 0xFFE9ECE5.toInt()
private const val PAPER_COLOR = 0xFFFDFDF8.toInt()
private const val PAPER_LINE_COLOR = 0xFFE4E6DC.toInt()
private const val PAPER_PLACEHOLDER_COLOR = 0xFF8C968E.toInt()
private const val SELECTION_COLOR = 0xFF38816E.toInt()
private const val SELECTION_FILL_COLOR = 0x16469779 // Desktop brush alpha 22/255.

private class PageRenderer(
    private val state: InkCanvasState,
    private val viewport: PageViewport,
    private val style: PaperStyle,
    private val backgroundBitmap: Bitmap?,
    private val showPdfPlaceholder: Boolean,
    private val pdfPlaceholderPageNumber: Int,
    private val textMeasurer: TextMeasurer,
) {
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG)

    fun render(scope: DrawScope) {
        scope.drawRect(
            color = androidx.compose.ui.graphics.Color(CANVAS_BACKGROUND),
            size = Size(scope.size.width, scope.size.height),
        )
        val ink = viewport.inkArea
        if (ink.isEmpty) return
        val inkRect = RectF(
            ink.left.toFloat(),
            ink.top.toFloat(),
            ink.right.toFloat(),
            ink.bottom.toFloat(),
        )
        scope.drawIntoCanvas { canvas ->
            val native = canvas.nativeCanvas
            val saveCount = native.save()
            native.clipRect(inkRect)

            paint.reset()
            paint.flags = Paint.ANTI_ALIAS_FLAG
            paint.style = Paint.Style.FILL
            paint.color = PAPER_COLOR
            native.drawRect(inkRect, paint)

            if (backgroundBitmap != null) {
                paint.isFilterBitmap = true
                native.drawBitmap(backgroundBitmap, null, inkRect, paint)
                paint.isFilterBitmap = false
            } else {
                drawPaperLines(native, ink)
                if (showPdfPlaceholder) drawPlaceholder(scope, ink)
            }

            // Paint order: markers first so translucent highlights sit under
            // pen ink (desktop parity), insertion order inside each tool.
            for (stroke in state.orderedForRendering()) {
                drawStroke(native, stroke)
            }
            drawOverlays(native)
            native.restoreToCount(saveCount)
        }
    }

    /** Grid/ruled lines with the desktop screen-space visibility thresholds. */
    private fun drawPaperLines(native: Canvas, ink: RectD) {
        when (style.paper) {
            "grid" -> {
                val stepX = style.gridSpacingMm * ink.width / viewport.pageWidthMm
                val stepY = style.gridSpacingMm * ink.height / viewport.pageHeightMm
                if (!stepX.isFinite() || !stepY.isFinite() || stepX < 2.0 || stepY < 2.0) return
                configurePaperLine(1f)
                var y = ink.top + stepY
                while (y < ink.bottom) {
                    native.drawLine(
                        ink.left.toFloat(), y.toFloat(), ink.right.toFloat(), y.toFloat(), paint,
                    )
                    y += stepY
                }
                var x = ink.left + stepX
                while (x < ink.right) {
                    native.drawLine(
                        x.toFloat(), ink.top.toFloat(), x.toFloat(), ink.bottom.toFloat(), paint,
                    )
                    x += stepX
                }
            }
            "ruled" -> {
                val spacing = style.ruledSpacingMm * ink.height / viewport.pageHeightMm
                val length = if (style.ruledLengthMm == FULL_PAPER_WIDTH) {
                    ink.width
                } else {
                    style.ruledLengthMm * ink.width / viewport.pageWidthMm
                }
                val lineWidth = style.ruledLineWidthMm * ink.width / viewport.pageWidthMm
                if (!spacing.isFinite() || !length.isFinite() || !lineWidth.isFinite() ||
                    spacing < 2.0 || length <= 0.0 || lineWidth <= 0.0
                ) {
                    return
                }
                configurePaperLine(lineWidth.toFloat().coerceIn(1f, 100f))
                val drawnLength = length.coerceIn(1.0, ink.width).toFloat()
                var y = ink.top + spacing
                while (y < ink.bottom) {
                    native.drawLine(
                        ink.left.toFloat(), y.toFloat(), ink.left.toFloat() + drawnLength, y.toFloat(), paint,
                    )
                    y += spacing
                }
            }
            else -> Unit
        }
    }

    private fun configurePaperLine(widthPx: Float) {
        paint.reset()
        paint.flags = Paint.ANTI_ALIAS_FLAG
        paint.style = Paint.Style.STROKE
        paint.color = PAPER_LINE_COLOR
        paint.strokeWidth = widthPx
    }

    private fun drawPlaceholder(scope: DrawScope, ink: RectD) {
        if (pdfPlaceholderPageNumber <= 0) return
        val text = "正在渲染讲义第 $pdfPlaceholderPageNumber 页…"
        val layout = textMeasurer.measure(
            text = text,
            style = TextStyle(
                color = androidx.compose.ui.graphics.Color(PAPER_PLACEHOLDER_COLOR),
                fontSize = 14.sp,
            ),
        )
        scope.drawText(
            textLayoutResult = layout,
            topLeft = Offset(
                (ink.left + ink.width / 2 - layout.size.width / 2).toFloat(),
                (ink.top + ink.height / 2 - layout.size.height / 2).toFloat(),
            ),
        )
    }

    /**
     * Port of `Paper::paintStrokeInArea` at screen scale (widthScale = 1):
     * pressure-sensitive strokes are filled as the union of per-segment
     * quads and per-sample discs in one winding path, plain strokes as a
     * round-cap centerline, single samples as a disc.
     */
    private fun drawStroke(native: Canvas, stroke: Stroke) {
        if (stroke.samples.isEmpty()) return
        val brush = stroke.brush
        val base = parseArgb(brush.color) ?: return
        val opacity = if (stroke.tool == Tool.MARKER) InkCanvasState.MARKER_OPACITY else 1.0
        val argb = applyOpacity(base, opacity)

        val pressureSensitive = brush.pressureSensitive
        val centers = FloatArray(stroke.samples.size * 2)
        val radii = FloatArray(stroke.samples.size)
        for ((index, sample) in stroke.samples.withIndex()) {
            val p = viewport.pageToView(sample.x, sample.y)
            centers[index * 2] = p.x.toFloat()
            centers[index * 2 + 1] = p.y.toFloat()
            val pressure = (sample.pressure ?: InkCanvasState.DEFAULT_PRESSURE).coerceIn(0.0, 1.0)
            val widthFactor = if (pressureSensitive) 0.35 + 1.3 * pressure else 1.0
            radii[index] = (brush.width * widthFactor / 2).toFloat()
        }

        val path = Path()
        if (centers.size == 2) {
            path.addCircle(centers[0], centers[1], radii[0], Path.Direction.CW)
        } else if (!pressureSensitive) {
            path.moveTo(centers[0], centers[1])
            for (i in 1 until radii.size) {
                path.lineTo(centers[i * 2], centers[i * 2 + 1])
            }
        } else {
            // Same-direction contours make overlaps fill as a union.
            path.fillType = Path.FillType.WINDING
            for (i in 1 until radii.size) {
                val x1 = centers[(i - 1) * 2]
                val y1 = centers[(i - 1) * 2 + 1]
                val x2 = centers[i * 2]
                val y2 = centers[i * 2 + 1]
                val dx = x2 - x1
                val dy = y2 - y1
                val length = kotlin.math.hypot(dx.toDouble(), dy.toDouble())
                if (length == 0.0) continue
                val nx = (-dy / length).toFloat()
                val ny = (dx / length).toFloat()
                path.moveTo(x1 - nx * radii[i - 1], y1 - ny * radii[i - 1])
                path.lineTo(x2 - nx * radii[i], y2 - ny * radii[i])
                path.lineTo(x2 + nx * radii[i], y2 + ny * radii[i])
                path.lineTo(x1 + nx * radii[i - 1], y1 + ny * radii[i - 1])
                path.close()
            }
            for (i in radii.indices) {
                path.addCircle(centers[i * 2], centers[i * 2 + 1], radii[i], Path.Direction.CW)
            }
        }

        paint.reset()
        paint.flags = Paint.ANTI_ALIAS_FLAG
        paint.color = argb
        if (centers.size > 2 && !pressureSensitive) {
            paint.style = Paint.Style.STROKE
            paint.strokeWidth = brush.width.toFloat()
            paint.strokeCap = Paint.Cap.ROUND
            paint.strokeJoin = Paint.Join.ROUND
        } else {
            paint.style = Paint.Style.FILL
        }
        native.drawPath(path, paint)
    }

    private fun drawOverlays(native: Canvas) {
        configureSelectionPaint()
        val bounds = state.selectionBounds(viewport)
        if (bounds != null && !bounds.isEmpty) {
            val rect = RectF(
                bounds.left.toFloat(),
                bounds.top.toFloat(),
                bounds.right.toFloat(),
                bounds.bottom.toFloat(),
            )
            paint.style = Paint.Style.FILL
            paint.color = SELECTION_FILL_COLOR
            native.drawRoundRect(rect, 5f, 5f, paint)
            configureSelectionPaint()
            native.drawRoundRect(rect, 5f, 5f, paint)
        }
        val lasso = state.currentLasso()
        if (lasso.isNotEmpty()) {
            val path = Path()
            path.moveTo(lasso[0].x.toFloat(), lasso[0].y.toFloat())
            for (i in 1 until lasso.size) {
                path.lineTo(lasso[i].x.toFloat(), lasso[i].y.toFloat())
            }
            paint.style = Paint.Style.FILL
            paint.color = SELECTION_FILL_COLOR
            native.drawPath(path, paint)
            configureSelectionPaint()
            native.drawPath(path, paint)
        }
    }

    private fun configureSelectionPaint() {
        paint.reset()
        paint.flags = Paint.ANTI_ALIAS_FLAG
        paint.style = Paint.Style.STROKE
        paint.color = SELECTION_COLOR
        paint.strokeWidth = 1.4f
        paint.pathEffect = DashPathEffect(floatArrayOf(6f, 4f), 0f)
    }
}

private const val FULL_PAPER_WIDTH = 0.0

/** Parses `#RRGGBB` or `#AARRGGBB`; returns null for unsupported formats. */
private fun parseArgb(value: String): Int? = try {
    Color.parseColor(value)
} catch (_: IllegalArgumentException) {
    null
}

private fun applyOpacity(argb: Int, opacity: Double): Int {
    if (opacity >= 1.0) return argb
    val alpha = ((argb ushr 24) and 0xFF) * opacity
    return (alpha.toInt().coerceIn(0, 255) shl 24) or (argb and 0xFFFFFF)
}
