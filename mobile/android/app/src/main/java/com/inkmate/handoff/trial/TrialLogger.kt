package com.inkmate.handoff.trial

import org.json.JSONObject
import java.io.File
import java.io.FileOutputStream
import java.time.Instant
import java.time.ZoneOffset
import java.time.format.DateTimeFormatter
import java.util.UUID

/**
 * Opt-in local writing-process log, ported from the desktop
 * `prototype/desktop/triallog.{h,cpp}` implementation.
 *
 * When explicitly enabled by the learner, the logger appends one JSON object
 * per line to a fresh `<uuid>.jsonl` file inside the trials directory. Rows
 * carry only `event`, `timestamp` (UTC, millisecond precision) and, for pause
 * rows, `durationMs`. No notebook content — strokes, text or page ids — is
 * ever written, and nothing is uploaded.
 *
 * The desktop classification ported verbatim: a pen lift that lands inside
 * the erased area (padded by 0.015 on each edge) within 30 seconds of the
 * erase is recorded as a `rewrite`; the pause between pen lift and the next
 * pen down is recorded as `pause` with its duration; undo forgets pending
 * ink memory entirely.
 */
class TrialLogger(private val nowMs: () -> Long = System::currentTimeMillis) {

    /** Writing-process events, named after the desktop TrialLog::Event. */
    enum class Event { PenDown, PenUp, Erase, Undo, Lasso, Correction, Understood }

    /** Open rectangle in normalized page coordinates, mirroring QRectF usage. */
    data class Region(val left: Double, val top: Double, val width: Double, val height: Double) {
        val right: Double get() = left + width
        val bottom: Double get() = top + height
        val isEmpty: Boolean get() = width <= 0.0 || height <= 0.0

        fun adjusted(dxLeft: Double, dyTop: Double, dxRight: Double, dyBottom: Double): Region =
            Region(left - dxLeft, top - dyTop, width + dxLeft + dxRight, height + dyTop + dyBottom)

        fun intersects(other: Region): Boolean {
            if (isEmpty || other.isEmpty) return false
            return left <= other.right && other.left <= right &&
                top <= other.bottom && other.top <= bottom
        }
    }

    /** Invoked when a write fails; the logger has already stopped itself. */
    var onFailure: (() -> Unit)? = null

    private var file: File? = null
    private var stream: FileOutputStream? = null
    private var pauseStartedMs: Long? = null
    private var sinceEraseMs: Long? = null
    private var erasedRegion: Region? = null

    /** True while a recording stream is open. */
    val isEnabled: Boolean get() = stream != null

    /** Path of the active recording file, or the last one that was opened. */
    val path: File? get() = file

    /**
     * Starts recording into a brand-new JSONL file inside [directory].
     * Returns false when the directory cannot be created or the file cannot
     * be created exclusively (desktop NewOnly semantics).
     */
    fun start(directory: File): Boolean {
        stop()
        if (!directory.isDirectory && !directory.mkdirs()) return false
        val target = File(directory, UUID.randomUUID().toString() + LOG_SUFFIX)
        val created = try {
            target.createNewFile()
            FileOutputStream(target).also { stream = it }
            true
        } catch (_: Exception) {
            false
        }
        if (!created) return false
        file = target
        resetInk()
        return true
    }

    /** Closes the stream and forgets in-memory ink state. Immediate. */
    fun stop() {
        stream?.let { runCatching { it.flush() } }
        runCatching { stream?.close() }
        stream = null
        resetInk()
    }

    /** Forgets pending pause/erase classification state (desktop resetInk). */
    fun resetInk() {
        pauseStartedMs = null
        sinceEraseMs = null
        erasedRegion = null
    }

    /**
     * Records one writing-process event. Disabled or stopped loggers record
     * nothing, mirroring the desktop `if (!enabled()) return`.
     */
    fun observe(event: Event, region: Region = EMPTY_REGION) {
        if (stream == null) return
        when (event) {
            Event.PenDown -> {
                pauseStartedMs?.let { write(PAUSE, durationMs = nowMs() - it) }
                pauseStartedMs = null
            }
            Event.PenUp -> {
                pauseStartedMs = nowMs()
                val eraseAt = sinceEraseMs
                val erased = erasedRegion
                // Compare only in memory, on the same page, within 30 seconds.
                if (eraseAt != null && erased != null &&
                    nowMs() - eraseAt <= REWRITE_WINDOW_MS && erased.intersects(region)
                ) {
                    sinceEraseMs = null
                    write(REWRITE)
                }
            }
            Event.Erase -> {
                erasedRegion = region.adjusted(-ERASE_PAD, -ERASE_PAD, ERASE_PAD, ERASE_PAD)
                sinceEraseMs = nowMs()
                write(ERASE)
            }
            Event.Undo -> {
                resetInk()
                write(UNDO)
            }
            Event.Lasso -> write(LASSO)
            Event.Correction -> write(CORRECTION)
            Event.Understood -> write(UNDERSTOOD)
        }
    }

    private fun write(event: String, durationMs: Long = -1) {
        val out = stream ?: return
        val row = JSONObject()
            .put(EVENT, event)
            .put(TIMESTAMP, TIMESTAMP_FORMAT.format(Instant.ofEpochMilli(nowMs())))
        if (durationMs >= 0) row.put(DURATION_MS, durationMs)
        val bytes = (row.toString() + "\n").toByteArray(Charsets.UTF_8)
        val ok = try {
            out.write(bytes)
            out.flush()
            true
        } catch (_: Exception) {
            false
        }
        if (!ok) {
            stop()
            onFailure?.invoke()
        }
    }

    /**
     * Cross-restart lookup for export (desktop latestTrialPath): the active
     * recording wins while it still exists, otherwise the newest JSONL file
     * in [trialsDirectory]. Null when there is nothing to export.
     */
    fun latestLogPath(trialsDirectory: File): File? {
        file?.takeIf { it.isFile }?.let { return it }
        if (!trialsDirectory.isDirectory) return null
        return trialsDirectory.listFiles { candidate -> candidate.isFile && candidate.name.endsWith(LOG_SUFFIX) }
            ?.maxByOrNull { it.lastModified() }
    }

    /**
     * Copies [source] to [destination] atomically (temp file + rename),
     * mirroring the desktop export path. Returns null on success, otherwise
     * an error message. The recording itself is left in place.
     */
    fun export(source: File, destination: File): String? {
        val bytes = try {
            source.readBytes()
        } catch (e: Exception) {
            return "Cannot read the trial log: ${e.message}"
        }
        destination.parentFile?.takeIf { !it.isDirectory }?.run { if (!mkdirs()) return "Cannot create the export directory" }
        val temp = File(destination.parentFile ?: File("."), destination.name + TEMP_SUFFIX)
        return try {
            FileOutputStream(temp).use { out ->
                out.write(bytes)
                out.fd.sync()
            }
            if (destination.isFile && !destination.delete()) {
                return "Cannot replace the existing export file"
            }
            if (!temp.renameTo(destination)) {
                return "Cannot finalize the export"
            }
            null
        } catch (e: Exception) {
            temp.delete()
            "Cannot write the export: ${e.message}"
        }
    }

    companion object {
        const val LOG_SUFFIX = ".jsonl"
        const val TEMP_SUFFIX = ".tmp"

        /** Same-area rewriting counts only within 30 seconds of the erase. */
        const val REWRITE_WINDOW_MS: Long = 30_000

        private const val ERASE_PAD = 0.015

        private const val EVENT = "event"
        private const val TIMESTAMP = "timestamp"
        private const val DURATION_MS = "durationMs"

        private const val PAUSE = "pause"
        private const val REWRITE = "rewrite"
        private const val ERASE = "erase"
        private const val UNDO = "undo"
        private const val LASSO = "lasso"
        private const val CORRECTION = "correction"
        private const val UNDERSTOOD = "understood"

        private val EMPTY_REGION = Region(0.0, 0.0, 0.0, 0.0)

        /** UTC ISO-8601 with milliseconds, mirroring Qt::ISODateWithMs. */
        private val TIMESTAMP_FORMAT: DateTimeFormatter =
            DateTimeFormatter.ofPattern("yyyy-MM-dd'T'HH:mm:ss.SSS'Z'").withZone(ZoneOffset.UTC)
    }
}
