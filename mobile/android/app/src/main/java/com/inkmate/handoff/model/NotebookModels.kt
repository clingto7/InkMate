package com.inkmate.handoff.model

import org.json.JSONArray
import org.json.JSONObject
import java.security.MessageDigest
import java.util.UUID
import kotlin.math.floor

/**
 * Portable port of the desktop `.inkmate` v3 notebook model
 * (`prototype/desktop/{paper,annotation,brush}.{h,cpp}`).
 *
 * Field names and validation semantics deliberately mirror the desktop
 * implementation so v1/v2/v3 files round-trip across both platforms. Keep
 * this file framework-free (no android.* imports) so JVM unit tests run
 * against the plain `org.json` dependency.
 */

enum class Tool(val jsonName: String) {
    PEN("pen"),
    MARKER("marker"),
    ERASER("eraser"),
    LASSO("lasso");

    companion object {
        /** Strokes persisted in `.inkmate` files only ever carry pen or marker. */
        fun fromJsonName(name: String): Tool? =
            entries.firstOrNull { it.jsonName == name && (it == PEN || it == MARKER) }
    }
}

/** One handwriting sample, position normalized to the writable page area in [0,1]. */
data class Sample(
    val x: Double,
    val y: Double,
    val timeMs: Long,
    val pressure: Double?,
    val tiltX: Double,
    val tiltY: Double,
    val buttons: Int,
)

data class BrushAppearance(
    val color: String = "#ff243e3c",
    val width: Double = 2.5,
    val pressureSensitive: Boolean = true,
) {
    fun toJson(): JSONObject = JSONObject()
        .put("color", color)
        .put("width", width)
        .put("pressureSensitive", pressureSensitive)

    companion object {
        const val FULL_PAPER_WIDTH: Double = 0.0

        fun fromJson(o: JSONObject?, tool: Tool): BrushAppearance {
            var result = if (tool == Tool.MARKER) {
                BrushAppearance(color = "#fff6c03e", width = 12.0, pressureSensitive = false)
            } else {
                BrushAppearance()
            }
            if (o == null) return result
            val color = o.optString("color", "")
            if (color.isNotEmpty() && isValidArgbHex(color)) result = result.copy(color = color)
            val width = o.optDouble("width", result.width)
            if (!width.isNaN() && width >= 0.5 && width <= 64) result = result.copy(width = width)
            result = result.copy(pressureSensitive = o.optBoolean("pressureSensitive", result.pressureSensitive))
            return result
        }

        private fun isValidArgbHex(value: String): Boolean =
            Regex("^#[0-9a-fA-F]{8}$").matches(value)
    }
}

/** Normalized annotation region in page coordinates; valid when width/height > 0. */
data class AnnotationRegion(
    val x: Double,
    val y: Double,
    val width: Double,
    val height: Double,
) {
    val isValid: Boolean get() = width > 0 && height > 0
}

data class Annotation(
    val anchorId: String,
    val pageId: String,
    val strokeIds: List<Int>,
    val anchorHash: String,
    val requestVersion: Int = 1,
    val status: String = "open",
    val stale: Boolean = false,
    // Offline client state; persisted but never sent to the tutor backend.
    val draft: String = "",
    val retryPending: Boolean = false,
    val retryQuestion: Boolean = false,
    val region: AnnotationRegion? = null,
    val tentativeText: String = "",
    val correctedText: String? = null,
    val hint: String = "",
    val lectureRefs: List<LectureRef> = emptyList(),
    val messages: List<DiscussionMessage> = emptyList(),
) {
    fun toJson(): JSONObject {
        val ids = JSONArray()
        strokeIds.forEach { ids.put(it) }
        val refs = JSONArray()
        lectureRefs.forEach {
            refs.put(
                JSONObject()
                    .put("pageIndex", it.pageIndex)
                    .put("label", it.label)
                    .put("snippet", it.snippet)
            )
        }
        val history = JSONArray()
        messages.forEach {
            history.put(
                JSONObject()
                    .put("id", it.id)
                    .put("role", it.role)
                    .put("text", it.text)
                    .put("createdAt", it.createdAt)
                    .put("source", it.source)
            )
        }
        val result = JSONObject()
            .put("anchorId", anchorId)
            .put("pageId", pageId)
            .put("strokeIds", ids)
            .put("anchorHash", anchorHash)
            .put("requestVersion", requestVersion)
            .put("status", status)
            .put("stale", stale)
            .put("tentativeText", tentativeText)
            .put("correctedText", correctedText ?: JSONObject.NULL)
            .put("hint", hint)
            .put("lectureRefs", refs)
            .put("messages", history)
        if (draft.isNotEmpty()) result.put("draft", draft)
        if (retryPending) result.put("retryPending", true)
        if (retryQuestion) result.put("retryQuestion", true)
        region?.takeIf { it.isValid }?.let {
            result.put(
                "region",
                JSONArray().put(it.x).put(it.y).put(it.width).put(it.height)
            )
        }
        return result
    }

    companion object {
        fun fromJson(o: JSONObject): Annotation? {
            val anchorId = o.optString("anchorId")
            val pageId = o.optString("pageId")
            val anchorHash = o.optString("anchorHash")
            val requestVersion = o.optInt("requestVersion", 0)
            val status = o.optString("status")
            if (!isValidUuid(anchorId) || pageId.isEmpty() ||
                !Regex("^[0-9a-fA-F]{64}$").matches(anchorHash) ||
                requestVersion < 1 ||
                (status != "open" && status != "understood") ||
                !o.has("stale") || o.get("stale") !is Boolean ||
                o.opt("tentativeText") !is String ||
                o.opt("hint") !is String ||
                (o.has("lectureRefs") && o.get("lectureRefs") !is JSONArray) ||
                (o.has("messages") && o.get("messages") !is JSONArray)
            ) return null

            val region: AnnotationRegion? = o.optJSONArray("region")?.let { box ->
                if (box.length() == 4) {
                    AnnotationRegion(box.getDouble(0), box.getDouble(1), box.getDouble(2), box.getDouble(3))
                } else null
            }

            val strokeIds = mutableListOf<Int>()
            o.optJSONArray("strokeIds")?.let { array ->
                for (i in 0 until array.length()) {
                    val value = array.opt(i) ?: return null
                    val id = when (value) {
                        is Int, is Long -> (value as Number).toInt()
                        is Double ->
                            // Fractional JSON numbers are invalid stroke IDs.
                            if (value == floor(value) && value >= Int.MIN_VALUE && value <= Int.MAX_VALUE) {
                                value.toInt()
                            } else return null
                        else -> return null
                    }
                    strokeIds.add(id)
                }
            }
            val sorted = strokeIds.sorted()
            if (sorted.zipWithNext().any { (a, b) -> a == b }) return null
            if (sorted.isEmpty() && (region == null || !region.isValid)) return null

            val corrected = o.opt("correctedText")
            val correctedText: String? = when {
                corrected is String -> corrected
                corrected == null || corrected == JSONObject.NULL -> null
                else -> return null
            }

            val refs = mutableListOf<LectureRef>()
            o.optJSONArray("lectureRefs")?.let { array ->
                for (i in 0 until array.length()) {
                    val ref = array.getJSONObject(i)
                    val pageIndex = ref.optInt("pageIndex", -1)
                    if (pageIndex < 0 || ref.opt("label") !is String || ref.opt("snippet") !is String) return null
                    refs.add(LectureRef(pageIndex, ref.getString("label"), ref.getString("snippet")))
                }
            }

            val messages = mutableListOf<DiscussionMessage>()
            val seenIds = mutableSetOf<String>()
            o.optJSONArray("messages")?.let { array ->
                for (i in 0 until array.length()) {
                    val m = array.getJSONObject(i)
                    val id = m.optString("id")
                    val role = m.optString("role")
                    val source = m.optString("source")
                    val createdAt = m.optString("createdAt")
                    if (id.isEmpty() || id in seenIds || m.opt("text") !is String ||
                        !isValidIsoUtcTimestamp(createdAt) ||
                        (role != "learner" && role != "tutor") ||
                        (source != "desktop" && source != "android")
                    ) return null
                    seenIds.add(id)
                    messages.add(DiscussionMessage(id, role, m.getString("text"), createdAt, source))
                }
            }

            return Annotation(
                anchorId = anchorId,
                pageId = pageId,
                strokeIds = sorted,
                anchorHash = anchorHash,
                requestVersion = requestVersion,
                status = status,
                stale = o.optBoolean("stale", false),
                draft = o.optString("draft", ""),
                retryPending = o.optBoolean("retryPending", false),
                retryQuestion = o.optBoolean("retryPending", false) && o.optBoolean("retryQuestion", false),
                region = region,
                tentativeText = o.optString("tentativeText", ""),
                correctedText = correctedText,
                hint = o.optString("hint", ""),
                lectureRefs = refs,
                messages = messages,
            )
        }

        /**
         * Canonical bytes: compact JSON of [tool, [[x,y],...]] entries in stroke ID
         * order. Only geometry participates; time, pressure and viewport are
         * irrelevant. Must stay byte-identical with the desktop implementation.
         */
        fun geometryHash(strokes: List<Stroke>, ids: List<Int>): String {
            val wanted = ids.toSet()
            val ordered = strokes.filter { it.id in wanted }.sortedBy { it.id }
            if (ordered.isEmpty() || ordered.size != ids.size) return ""
            val sb = StringBuilder("[")
            ordered.forEachIndexed { index, stroke ->
                if (index > 0) sb.append(',')
                sb.append("[\"").append(stroke.tool.jsonName).append("\",[")
                stroke.samples.forEachIndexed { si, sample ->
                    if (si > 0) sb.append(',')
                    sb.append('[')
                        .append(formatCanonicalNumber(sample.x))
                        .append(',')
                        .append(formatCanonicalNumber(sample.y))
                        .append(']')
                }
                sb.append("]]")
            }
            sb.append(']')
            return sha256Hex(sb.toString().toByteArray(Charsets.UTF_8))
        }

        fun regionHash(sourcePdfPage: Int, region: AnnotationRegion?): String {
            if (region == null || !region.isValid) return ""
            val spec = "[\"pdf-region\",${sourcePdfPage},${Math.round(region.x * 10000)}," +
                "${Math.round(region.y * 10000)},${Math.round(region.width * 10000)}," +
                "${Math.round(region.height * 10000)}]"
            return sha256Hex(spec.toByteArray(Charsets.UTF_8))
        }

        private fun isValidUuid(value: String): Boolean = try {
            UUID.fromString(value); true
        } catch (_: IllegalArgumentException) {
            false
        }

        private fun isValidIsoUtcTimestamp(value: String): Boolean {
            // Qt ISODate with UTC offset, e.g. 2026-12-21T09:30:00Z or +00:00.
            return Regex("^\\d{4}-\\d{2}-\\d{2}T\\d{2}:\\d{2}:\\d{2}(?:\\.\\d+)?(?:Z|[+-]00:00)$").matches(value)
        }
    }
}

data class Stroke(
    val id: Int,
    val tool: Tool,
    val samples: List<Sample>,
    val brush: BrushAppearance,
)

data class NotebookPage(
    val id: String,
    val widthMm: Double = 297.0,
    val heightMm: Double = 210.0,
    val paper: String = "blank",
    val gridSpacingMm: Double = 8.0,
    val ruledSpacingMm: Double = 8.0,
    val ruledLineWidthMm: Double = 0.3,
    val ruledLengthMm: Double = FULL_PAPER_WIDTH,
    val sourcePdfPage: Int = -1,
    val sourcePagePng: ByteArray? = null,
    val sourcePageCacheKey: String = "",
    val strokes: List<Stroke> = emptyList(),
) {
    companion object {
        const val FULL_PAPER_WIDTH: Double = 0.0
    }
}

data class Notebook(
    val id: String,
    val title: String = "独立笔记",
    val embeddedPdf: ByteArray? = null,
    val pages: List<NotebookPage>,
    val annotations: List<Annotation> = emptyList(),
) {
    fun toJson(includeEmbeddedPdf: Boolean = true): JSONObject {
        val pageArray = JSONArray()
        pages.forEach { page ->
            val strokeArray = JSONArray()
            page.strokes.forEach { stroke ->
                val samples = JSONArray()
                stroke.samples.forEach { s ->
                    val sample = JSONObject()
                        .put("x", s.x)
                        .put("y", s.y)
                        .put("timeMs", s.timeMs)
                        .put("pressure", s.pressure ?: JSONObject.NULL)
                        .put("tiltX", s.tiltX)
                        .put("tiltY", s.tiltY)
                        .put("buttons", s.buttons)
                    samples.put(sample)
                }
                strokeArray.put(
                    JSONObject()
                        .put("id", stroke.id)
                        .put("tool", stroke.tool.jsonName)
                        .put("brush", stroke.brush.toJson())
                        .put("samples", samples)
                )
            }
            pageArray.put(
                JSONObject()
                    .put("id", page.id)
                    .put("widthMm", page.widthMm)
                    .put("heightMm", page.heightMm)
                    .put("paper", page.paper)
                    .put("gridSpacingMm", page.gridSpacingMm)
                    .put("ruledSpacingMm", page.ruledSpacingMm)
                    .put("ruledLineWidthMm", page.ruledLineWidthMm)
                    .put(
                        "ruledLengthMm",
                        if (page.ruledLengthMm == NotebookPage.FULL_PAPER_WIDTH) page.widthMm else page.ruledLengthMm
                    )
                    .put("ruledFullWidth", page.ruledLengthMm == NotebookPage.FULL_PAPER_WIDTH)
                    .put("sourcePdfPage", page.sourcePdfPage)
                    .put("strokes", strokeArray)
            )
        }
        val pdfHash = if (embeddedPdf == null || embeddedPdf.isEmpty()) "" else sha256Hex(embeddedPdf)
        val notes = JSONArray()
        annotations.forEach { notes.put(it.toJson()) }
        return JSONObject()
            .put("format", "inkmate-notebook")
            .put("version", 3)
            .put("annotations", notes)
            .put("id", id)
            .put("title", title)
            .put("sourcePdfBase64", if (includeEmbeddedPdf) encodeBase64(embeddedPdf) else "")
            .put("sourcePdfSha256", pdfHash)
            .put("pages", pageArray)
    }

    companion object {
        fun create(): Notebook = Notebook(
            id = newId(),
            pages = listOf(NotebookPage(id = newId())),
        )

        /**
         * Desktop-compatible reader: accepts v1/v2/v3, verifies the embedded PDF
         * checksum on v2+, and marks annotations stale when their strokes no
         * longer exist (erasure must not make a valid discussion unreadable).
         */
        fun fromJson(text: String, externalPdf: ByteArray? = null): Pair<Notebook?, String?> {
            val o = try {
                JSONObject(text)
            } catch (_: Exception) {
                return null to "Invalid notebook JSON"
            }
            val version = o.optInt("version", 0)
            if (o.optString("format") != "inkmate-notebook" || version < 1 || version > 3) {
                return null to "Unsupported notebook format or version"
            }
            val id = o.optString("id")
            val title = o.optString("title", "独立笔记")
            var embeddedPdf: ByteArray? = null
            if (version >= 2) {
                if (externalPdf != null && externalPdf.isNotEmpty()) {
                    embeddedPdf = externalPdf
                } else {
                    val encoded = o.optString("sourcePdfBase64", "")
                    embeddedPdf = try {
                        if (encoded.isEmpty()) ByteArray(0) else decodeBase64(encoded)
                    } catch (_: Exception) {
                        return null to "Invalid embedded PDF data"
                    }
                }
                val expectedHash = o.optString("sourcePdfSha256", "")
                val actualHash = if (embeddedPdf == null || embeddedPdf.isEmpty()) "" else sha256Hex(embeddedPdf)
                if (expectedHash != actualHash) return null to "Embedded PDF checksum does not match"
            }
            if (id.isEmpty()) return null to "Notebook has no pages or identity"
            val pagesJson = o.optJSONArray("pages") ?: return null to "Notebook has no pages or identity"
            if (pagesJson.length() == 0) return null to "Notebook has no pages or identity"

            val pageIds = mutableSetOf<String>()
            val pages = mutableListOf<NotebookPage>()
            for (pi in 0 until pagesJson.length()) {
                val p = pagesJson.getJSONObject(pi)
                val pageId = p.optString("id")
                val widthMm = p.optDouble("widthMm", Double.NaN)
                val heightMm = p.optDouble("heightMm", Double.NaN)
                val paper = p.optString("paper")
                val gridSpacing = p.optDouble("gridSpacingMm", 8.0)
                val ruledSpacing = p.optDouble("ruledSpacingMm", gridSpacing)
                val ruledWidth = p.optDouble("ruledLineWidthMm", 0.3)
                val ruledLength = p.optDouble("ruledLengthMm", widthMm)
                val sourcePdfPage = if (version >= 2) p.optInt("sourcePdfPage", -1) else -1
                if (pageId.isEmpty() || pageId in pageIds || widthMm.isNaN() || heightMm.isNaN() ||
                    widthMm <= 0 || heightMm <= 0 ||
                    (paper != "blank" && paper != "ruled" && paper != "grid") || sourcePdfPage < -1 ||
                    gridSpacing <= 0 || ruledSpacing <= 0 || ruledWidth <= 0 ||
                    ruledLength.isNaN() || ruledLength <= 0 ||
                    (sourcePdfPage >= 0 && (embeddedPdf == null || embeddedPdf.isEmpty()))
                ) return null to "Invalid page metadata"
                pageIds.add(pageId)
                val fullRuledWidth = p.optBoolean("ruledFullWidth", false) || !p.has("ruledLengthMm")
                val strokes = mutableListOf<Stroke>()
                val strokesJson = p.optJSONArray("strokes")
                if (strokesJson != null) {
                    for (si in 0 until strokesJson.length()) {
                        val so = strokesJson.getJSONObject(si)
                        val tool = Tool.fromJsonName(so.optString("tool")) ?: return null to "Invalid stroke"
                        val samplesJson = so.optJSONArray("samples") ?: return null to "Invalid stroke"
                        val samples = mutableListOf<Sample>()
                        for (k in 0 until samplesJson.length()) {
                            val s = samplesJson.getJSONObject(k)
                            val x = s.optDouble("x", Double.NaN)
                            val y = s.optDouble("y", Double.NaN)
                            if (x.isNaN() || y.isNaN() || x < 0 || x > 1 || y < 0 || y > 1) {
                                return null to "Stroke sample outside page"
                            }
                            val pressure: Double? = s.opt("pressure")?.let { v ->
                                if (v == JSONObject.NULL) null else (v as Number).toDouble()
                            }
                            samples.add(
                                Sample(
                                    x = x,
                                    y = y,
                                    timeMs = s.optLong("timeMs", 0L),
                                    pressure = pressure,
                                    tiltX = s.optDouble("tiltX", 0.0),
                                    tiltY = s.optDouble("tiltY", 0.0),
                                    buttons = s.optInt("buttons", 0),
                                )
                            )
                        }
                        strokes.add(
                            Stroke(
                                id = so.optInt("id", -1),
                                tool = tool,
                                samples = samples,
                                brush = BrushAppearance.fromJson(so.optJSONObject("brush"), tool),
                            )
                        )
                    }
                }
                pages.add(
                    NotebookPage(
                        id = pageId,
                        widthMm = widthMm,
                        heightMm = heightMm,
                        paper = paper,
                        gridSpacingMm = gridSpacing,
                        ruledSpacingMm = ruledSpacing,
                        ruledLineWidthMm = ruledWidth,
                        ruledLengthMm = if (fullRuledWidth) NotebookPage.FULL_PAPER_WIDTH else ruledLength,
                        sourcePdfPage = sourcePdfPage,
                        strokes = strokes.filter { it.samples.isNotEmpty() },
                    )
                )
            }

            val annotations = mutableListOf<Annotation>()
            if (version == 3 && o.has("annotations")) {
                val notesJson = o.optJSONArray("annotations") ?: return null to "Invalid notebook annotations"
                val anchors = mutableSetOf<String>()
                val inkByPage = pages.associate { page ->
                    page.id to page.strokes.map { it.id }.toSet()
                }
                for (ni in 0 until notesJson.length()) {
                    val parsed = Annotation.fromJson(notesJson.getJSONObject(ni))
                        ?: return null to "Invalid annotation at index $ni"
                    if (parsed.pageId !in pageIds || parsed.anchorId in anchors) {
                        return null to "Invalid annotation at index $ni"
                    }
                    anchors.add(parsed.anchorId)
                    val pageInk = inkByPage[parsed.pageId] ?: emptySet()
                    val resolved = if (parsed.strokeIds.any { it !in pageInk }) {
                        parsed.copy(stale = true)
                    } else parsed
                    annotations.add(resolved)
                }
            }
            return Notebook(
                id = id,
                title = title,
                embeddedPdf = embeddedPdf?.takeIf { it.isNotEmpty() },
                pages = pages,
                annotations = annotations,
            ) to null
        }
    }
}

fun newId(): String = UUID.randomUUID().toString()

/** Base64 helpers kept swappable so storage layers can stream large PDFs later. */
fun encodeBase64(bytes: ByteArray?): String {
    if (bytes == null || bytes.isEmpty()) return ""
    return java.util.Base64.getEncoder().encodeToString(bytes)
}

fun decodeBase64(text: String): ByteArray =
    java.util.Base64.getDecoder().decode(text)

fun sha256Hex(bytes: ByteArray): String =
    MessageDigest.getInstance("SHA-256").digest(bytes).joinToString("") { "%02x".format(it) }

/**
 * Numbers inside hash canonical bytes must render identically to the Qt JSON
 * writer: integral values without a decimal point, otherwise the shortest
 * round-trip decimal representation.
 */
internal fun formatCanonicalNumber(value: Double): String {
    if (value == floor(value) && !value.isInfinite() && kotlin.math.abs(value) < 1e15) {
        return value.toLong().toString()
    }
    return value.toString()
}
