package com.inkmate.handoff.trial

import com.inkmate.handoff.storage.newTempDirectory
import com.inkmate.handoff.trial.TrialLogger.Event
import com.inkmate.handoff.trial.TrialLogger.Region
import org.json.JSONObject
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import java.io.File
import java.util.UUID

class TrialLoggerTest {

    private lateinit var trialsDir: File
    private lateinit var exportDir: File
    private lateinit var logger: TrialLogger

    private var clockMs = 1_000_000L

    @Before
    fun setUp() {
        trialsDir = newTempDirectory()
        exportDir = newTempDirectory()
        clockMs = 1_000_000L
        logger = TrialLogger { clockMs }
    }

    @After
    fun tearDown() {
        trialsDir.deleteRecursively()
        exportDir.deleteRecursively()
    }

    @Test
    fun disabledLoggerCreatesNoFileAndRecordsNothing() {
        logger.observe(Event.Undo)
        assertFalse(logger.isEnabled)
        assertNull(logger.path)
        assertTrue(trialsDir.listFiles().isNullOrEmpty())
    }

    @Test
    fun sameAreaRewriteAndPauseClassification() {
        assertTrue(logger.start(trialsDir))
        assertTrue(logger.isEnabled)
        assertNotNull(logger.path)

        logger.observe(Event.Erase, Region(0.1, 0.2, 0.1, 0.1))
        clockMs += 1_000
        logger.observe(Event.PenUp, Region(0.8, 0.8, 0.1, 0.1)) // disjoint: no rewrite
        clockMs += 1_500
        logger.observe(Event.PenDown) // pause of 1500 ms
        clockMs += 500
        logger.observe(Event.PenUp, Region(0.15, 0.22, 0.02, 0.02)) // inside padded erase: rewrite
        logger.stop()
        logger.observe(Event.Correction) // stop is immediate

        assertFalse(logger.isEnabled)
        val rows = readRows(logger.path!!)
        assertEquals(listOf("erase", "pause", "rewrite"), rows.map { it.getString("event") })
        rows.forEach { row ->
            assertTrue(
                "timestamp must be UTC ISO with milliseconds: " + row.getString("timestamp"),
                TIMESTAMP_REGEX.matches(row.getString("timestamp")),
            )
            val expectedKeys = if (row.getString("event") == "pause") {
                setOf("event", "timestamp", "durationMs")
            } else {
                setOf("event", "timestamp")
            }
            assertEquals(expectedKeys, row.keySet().toSet())
        }
        assertEquals(1_500L, rows[1].getLong("durationMs"))
    }

    @Test
    fun rewriteRequiresSameAreaAndFreshErase() {
        assertTrue(logger.start(trialsDir))

        // Outside the 30-second window the rewrite is not classified.
        logger.observe(Event.Erase, Region(0.1, 0.2, 0.1, 0.1))
        clockMs += TrialLogger.REWRITE_WINDOW_MS + 1
        logger.observe(Event.PenUp, Region(0.12, 0.22, 0.02, 0.02))
        assertEquals(listOf("erase"), readRows(logger.path!!).map { it.getString("event") })

        // Undo forgets the erase memory: no rewrite afterwards.
        clockMs += 100
        logger.observe(Event.Erase, Region(0.1, 0.2, 0.1, 0.1))
        logger.observe(Event.Undo)
        logger.observe(Event.PenUp, Region(0.12, 0.22, 0.02, 0.02))
        assertEquals(listOf("erase", "erase", "undo"), readRows(logger.path!!).map { it.getString("event") })

        // A disjoint pen lift inside the window is plain ink, not a rewrite.
        clockMs += 100
        logger.observe(Event.Erase, Region(0.1, 0.2, 0.1, 0.1))
        logger.observe(Event.PenUp, Region(0.9, 0.9, 0.02, 0.02))
        assertEquals(listOf("erase", "erase", "undo", "erase"), readRows(logger.path!!).map { it.getString("event") })
    }

    @Test
    fun allEventCategoriesAppendWhileEnabled() {
        assertTrue(logger.start(trialsDir))
        logger.observe(Event.Lasso)
        logger.observe(Event.Correction)
        logger.observe(Event.Understood)
        val rows = readRows(logger.path!!)
        assertEquals(listOf("lasso", "correction", "understood"), rows.map { it.getString("event") })
        rows.forEach { row ->
            // No notebook data may ever be logged.
            assertEquals(setOf("event", "timestamp"), row.keySet().toSet())
        }
    }

    @Test
    fun restartCreatesDistinctExclusiveFiles() {
        assertTrue(logger.start(trialsDir))
        val first = logger.path!!
        assertTrue(UUID_NAME_REGEX.matches(first.name))
        logger.stop()
        assertTrue(first.exists())

        assertTrue(logger.start(trialsDir))
        val second = logger.path!!
        assertTrue(UUID_NAME_REGEX.matches(second.name))
        assertFalse(first == second)
        assertTrue(second.exists())
        logger.stop()
    }

    @Test
    fun latestLogPathPrefersActiveRecordingThenNewestFile() {
        assertNull(logger.latestLogPath(trialsDir))

        assertTrue(logger.start(trialsDir))
        val active = logger.path!!
        assertEquals(active, logger.latestLogPath(trialsDir))
        logger.stop()
        // The just-stopped recording stays exportable (desktop parity).
        assertEquals(active, logger.latestLogPath(trialsDir))

        val newer = File(trialsDir, UUID.randomUUID().toString() + ".jsonl").apply {
            writeText("{}\n")
            setLastModified(active.lastModified() + 5_000L)
        }
        // A logger that never opened a file performs the cross-restart lookup
        // and picks the newest JSONL in the directory.
        assertEquals(newer, TrialLogger { clockMs }.latestLogPath(trialsDir))

        // A fresh logger facing a missing directory yields null cleanly.
        assertNull(TrialLogger { clockMs }.latestLogPath(File(trialsDir, "missing")))
    }

    @Test
    fun exportCopiesAtomicallyAndReportsFailures() {
        assertTrue(logger.start(trialsDir))
        logger.observe(Event.Erase, Region(0.1, 0.2, 0.1, 0.1))
        logger.observe(Event.Undo)
        logger.stop()
        val source = logger.path!!

        val destination = File(exportDir, "trial.jsonl")
        assertNull(logger.export(source, destination))
        assertEquals(source.readText(), destination.readText())

        // Overwriting an existing export keeps a single clean copy.
        clockMs += 1_000
        logger.start(trialsDir)
        logger.observe(Event.Lasso)
        logger.stop()
        assertNull(logger.export(logger.path!!, destination))
        assertEquals(logger.path!!.readText(), destination.readText())
        assertFalse(File(exportDir, "trial.jsonl.tmp").exists())

        assertNotNull(logger.export(File(exportDir, "missing.jsonl"), destination))
    }

    @Test
    fun writeFailureStopsRecordingAndNotifies() {
        assertTrue(logger.start(trialsDir))
        var notified = false
        logger.onFailure = { notified = true }
        // Force the next append to fail by closing the underlying stream.
        closeUnderlyingStream(logger)
        logger.observe(Event.Undo)
        assertFalse(logger.isEnabled)
        assertTrue(notified)
    }

    /** White-box helper: closes the logger's open stream to simulate I/O failure. */
    private fun closeUnderlyingStream(logger: TrialLogger) {
        val streamField = TrialLogger::class.java.getDeclaredField("stream")
        streamField.isAccessible = true
        (streamField.get(logger) as? java.io.OutputStream)?.close()
    }

    private fun readRows(file: File): List<JSONObject> =
        file.readLines().filter { it.isNotBlank() }.map { JSONObject(it) }

    private companion object {
        val TIMESTAMP_REGEX = Regex("""^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}\.\d{3}Z$""")
        val UUID_NAME_REGEX = Regex(
            """^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\.jsonl$""",
        )
    }
}
