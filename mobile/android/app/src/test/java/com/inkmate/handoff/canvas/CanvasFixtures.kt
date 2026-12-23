package com.inkmate.handoff.canvas

import com.inkmate.handoff.model.Annotation
import com.inkmate.handoff.model.BrushAppearance
import com.inkmate.handoff.model.Sample
import com.inkmate.handoff.model.Stroke
import com.inkmate.handoff.model.Tool

/** Shared fixtures for the canvas state tests. */
internal object CanvasFixtures {

    /** 1000x1000 view, A4-landscape 297x210 mm page: ink is 1000x707.07 centered. */
    fun viewport(): PageViewport = PageViewport(1000.0, 1000.0, 297.0, 210.0)

    fun sample(x: Double, y: Double, pressure: Double? = null) = Sample(
        x = x,
        y = y,
        timeMs = 0L,
        pressure = pressure,
        tiltX = 0.0,
        tiltY = 0.0,
        buttons = 0,
    )

    fun stroke(
        id: Int,
        tool: Tool = Tool.PEN,
        width: Double = 2.5,
        pressureSensitive: Boolean = true,
        vararg points: Pair<Double, Double>,
    ): Stroke = Stroke(
        id = id,
        tool = tool,
        samples = points.map { sample(it.first, it.second) },
        brush = BrushAppearance(width = width, pressureSensitive = pressureSensitive),
    )

    fun annotation(strokeIds: List<Int>): Annotation = Annotation(
        anchorId = "00000000-0000-0000-0000-000000000001",
        pageId = "page-1",
        strokeIds = strokeIds,
        anchorHash = "0".repeat(64),
    )
}
