package com.inkmate.handoff.storage

import com.inkmate.handoff.model.Notebook
import com.inkmate.handoff.model.Tool
import com.inkmate.handoff.model.sha256Hex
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

class RecoveryStoreTest {

    private lateinit var root: File
    private lateinit var store: RecoveryStore

    /** Fake liveness registry standing in for the /proc defaults. */
    private val sessionPid = 90_000L
    private val liveForeignPids = mutableSetOf<Long>()

    @Before
    fun setUp() {
        root = newTempDirectory()
        liveForeignPids.clear()
        // Tests inject deterministic PID providers; production uses the /proc
        // defaults that compile on the Android SDK.
        store = RecoveryStore(
            root,
            pidProvider = { sessionPid },
            processAlive = { pid -> pid == sessionPid || pid in liveForeignPids },
        )
    }

    @After
    fun tearDown() {
        root.deleteRecursively()
    }

    @Test
    fun checkpointRoundTripAndClaimOwnership() {
        val blank = testNotebook(id = "nb-1")
        val checkpoint = store.checkpointPath(blank.id, "session-a")
        val activeSession = store.acquire(checkpoint)
        assertNotNull(activeSession)
        assertNull(store.write(checkpoint, blank, activeSession!!, "/tmp/saved.inkmate"))

        val secondCheckpoint = store.checkpointPath(blank.id, "session-b")
        val secondSession = store.acquire(secondCheckpoint)
        assertNotNull(secondSession)
        assertNull(store.write(secondCheckpoint, blank, secondSession!!, "/tmp/other.inkmate"))

        // A different live session cannot overwrite an existing checkpoint.
        assertNotNull(store.write(checkpoint, blank, secondSession, "/tmp/overwrite.inkmate"))

        // Checkpoints owned by live sessions are hidden from recovery.
        assertTrue(store.pending().isEmpty())

        activeSession.release()
        assertEquals(listOf(checkpoint), store.pending())

        // Only one claim at a time; the released claim cannot write anymore.
        val claim = store.acquire(checkpoint)
        assertNotNull(claim)
        assertNull(store.acquire(checkpoint))
        assertNotNull(store.write(checkpoint, blank, activeSession, "/tmp/stale.inkmate"))
        assertFalse(store.remove(secondCheckpoint, claim!!))

        val result = store.read(checkpoint)
        assertNull(result.error)
        assertEquals("nb-1", result.notebook!!.id)
        assertEquals("/tmp/saved.inkmate", result.sourcePath)

        assertTrue(store.remove(checkpoint, claim))
        assertFalse(checkpoint.exists())
        assertTrue(secondCheckpoint.exists())
    }

    @Test
    fun largePdfRecoveryUsesSidecarBlob() {
        val pdfBytes = ByteArray(1200 * 1024) { 'P'.code.toByte() }
        val large = Notebook(
            id = "nb-large",
            title = "Large Textbook",
            embeddedPdf = pdfBytes,
            pages = listOf(
                testPage("page-large", listOf(testStroke(1, Tool.PEN, 0.2 to 0.3)))
                    .copy(sourcePdfPage = 0),
            ),
        )
        val checkpoint = store.checkpointPath(large.id, "big")
        val claim = store.acquire(checkpoint)
        assertNotNull(claim)
        assertNull(store.write(checkpoint, large, claim!!))

        assertTrue(checkpoint.exists())
        assertTrue(checkpoint.length() < 8192)

        val sha = sha256Hex(pdfBytes)
        val blobPath = File(File(root, "blobs"), "$sha.pdf")
        assertTrue(blobPath.exists())
        assertEquals(pdfBytes.size.toLong(), blobPath.length())

        // The envelope references the blob; the notebook object stays small.
        val envelope = JSONObject(checkpoint.readText())
        assertEquals("inkmate-recovery", envelope.getString("format"))
        assertEquals(2, envelope.getInt("version"))
        assertEquals(sha, envelope.getString("pdfBlobSha256"))
        assertEquals("", envelope.getJSONObject("notebook").optString("sourcePdfBase64"))

        // Rewriting an unchanged blob must not touch the existing file.
        assertTrue(blobPath.setLastModified(1_000L))
        val updated = large.copy(
            pages = listOf(
                testPage(
                    "page-large",
                    listOf(
                        testStroke(1, Tool.PEN, 0.2 to 0.3),
                        testStroke(2, Tool.PEN, 0.4 to 0.5),
                    ),
                ).copy(sourcePdfPage = 0),
            ),
        )
        assertNull(store.write(checkpoint, updated, claim, null))
        assertEquals(1_000L, blobPath.lastModified())

        val result = store.read(checkpoint)
        assertNull(result.error)
        assertEquals(pdfBytes.toList(), result.notebook!!.embeddedPdf!!.toList())
        assertEquals(2, result.notebook.pages[0].strokes.size)

        // Discarding the checkpoint garbage-collects its now-unreferenced blob.
        assertTrue(store.remove(checkpoint, claim))
        assertFalse(checkpoint.exists())
        assertFalse(blobPath.exists())
    }

    @Test
    fun removeGarbageCollectsOnlyUnreferencedBlobs() {
        val pdfShared = ByteArray(1100 * 1024) { 'A'.code.toByte() }
        val pdfPrivate = ByteArray(1100 * 1024) { 'B'.code.toByte() }

        val shared = store.checkpointPath("nb-shared", "s")
        val sharedClaim = store.acquire(shared)!!
        assertNull(store.write(shared, testNotebook("nb-shared").copy(embeddedPdf = pdfShared), sharedClaim))

        val private = store.checkpointPath("nb-private", "s")
        val privateClaim = store.acquire(private)!!
        assertNull(store.write(private, testNotebook("nb-private").copy(embeddedPdf = pdfPrivate), privateClaim))

        val duplicate = store.checkpointPath("nb-duplicate", "s")
        val duplicateClaim = store.acquire(duplicate)!!
        assertNull(store.write(duplicate, testNotebook("nb-duplicate").copy(embeddedPdf = pdfShared), duplicateClaim))

        val sharedBlob = File(File(root, "blobs"), sha256Hex(pdfShared) + ".pdf")
        val privateBlob = File(File(root, "blobs"), sha256Hex(pdfPrivate) + ".pdf")

        // The shared blob is still referenced by the duplicate checkpoint.
        assertTrue(store.remove(shared, sharedClaim))
        assertTrue(sharedBlob.exists())
        assertTrue(privateBlob.exists())

        // Locked checkpoints still protect their blobs.
        assertTrue(store.remove(private, privateClaim))
        assertTrue(sharedBlob.exists())
        assertFalse(privateBlob.exists())

        assertTrue(store.remove(duplicate, duplicateClaim))
        assertFalse(sharedBlob.exists())
    }

    @Test
    fun unsupportedAndMalformedEnvelopesAreRejected() {
        val v1Envelope = """
            {"format":"inkmate-recovery","version":1,"sourcePath":"","notebook":{"format":"inkmate-notebook","version":1,"id":"nb-legacy","pages":[{"id":"page-a","widthMm":297,"heightMm":210,"paper":"blank"}]}}
        """.trimIndent()
        val v1File = envelopeFile("legacy", v1Envelope)
        val v1Result = store.read(v1File)
        assertNull(v1Result.error)
        assertEquals("nb-legacy", v1Result.notebook!!.id)

        val versionFile = envelopeFile("future", """{"format":"inkmate-recovery","version":3,"notebook":{}}""")
        assertEquals("Unsupported recovery format", store.read(versionFile).error)

        val formatFile = envelopeFile("wrong", """{"format":"other","version":1,"notebook":{}}""")
        assertEquals("Unsupported recovery format", store.read(formatFile).error)

        val badShaFile = envelopeFile("badsha", """{"format":"inkmate-recovery","version":2,"pdfBlobSha256":"zz","notebook":{}}""")
        assertEquals("Invalid recovery PDF blob checksum", store.read(badShaFile).error)

        val missingBlobFile = envelopeFile(
            "missing",
            """{"format":"inkmate-recovery","version":2,"pdfBlobSha256":"${"a".repeat(64)}","notebook":{}}""",
        )
        assertNotNull(store.read(missingBlobFile).error)

        val corruptFile = File(root, "corrupt.recovery.json")
        corruptFile.writeText("{not json")
        assertNotNull(store.read(corruptFile).error)

        val noNotebookFile = envelopeFile("empty", """{"format":"inkmate-recovery","version":1}""")
        assertNotNull(store.read(noNotebookFile).error)
    }

    @Test
    fun foreignLocksBehaveByProcessLiveness() {
        val notebook = testNotebook(id = "nb-lock")
        val path = store.checkpointPath(notebook.id, "session-x")
        val lockFile = File(path.absolutePath + RecoveryStore.LOCK_SUFFIX)
        lockFile.writeText("91001")
        liveForeignPids.add(91001)

        // A live foreign session holds the checkpoint; this store cannot claim it.
        assertNull(store.acquire(path))
        liveForeignPids.remove(91001)

        // Once the owner process is gone the orphaned lock is reclaimable.
        val claim = store.acquire(path)
        assertNotNull(claim)
        assertEquals("91001 was replaced by the new owner PID", "$sessionPid", lockFile.readText())
        assertNull(store.write(path, notebook, claim!!, "/tmp/recovered.inkmate"))
        assertTrue(store.remove(path, claim))
        assertFalse(path.exists())
        // The lock belongs to the claim, not the checkpoint (desktop parity).
        assertTrue(lockFile.exists())
        claim.release()
        assertFalse(lockFile.exists())
    }

    @Test
    fun checkpointPathSanitizesUnsafeCharacters() {
        val path = store.checkpointPath("nb/1 2", "sess.x")
        assertEquals("nb_1_2-sess_x.recovery.json", path.name)
        assertEquals(File(root, "nb_1_2-sess_x.recovery.json"), path)
    }

    @Test
    fun checkpointSchedulerWritesOnlyWhenDirtyAndClears() {
        val blank = testNotebook(id = "nb-schedule")
        val path = store.checkpointPath(blank.id, "timer")
        val checkpoint = store.openCheckpoint(path, null)
        assertNotNull(checkpoint)

        // Not dirty yet: the timer may fire without writing anything.
        assertNull(checkpoint!!.checkpoint(blank))
        assertFalse(path.exists())

        checkpoint.schedule()
        assertNull(checkpoint.checkpoint(blank))
        assertTrue(path.exists())
        assertEquals("nb-schedule", store.read(path).notebook!!.id)

        // Clean close: the checkpoint disappears; blobs are swept along.
        assertTrue(checkpoint.clear())
        assertFalse(path.exists())
    }

    private fun envelopeFile(stem: String, json: String): File =
        File(root, "$stem${RecoveryStore.CHECKPOINT_SUFFIX}").apply { writeText(json) }
}
