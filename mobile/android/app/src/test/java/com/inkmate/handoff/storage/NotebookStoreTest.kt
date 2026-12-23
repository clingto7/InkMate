package com.inkmate.handoff.storage

import com.inkmate.handoff.model.Annotation
import com.inkmate.handoff.model.AnnotationRegion
import com.inkmate.handoff.model.Notebook
import com.inkmate.handoff.model.NotebookPage
import com.inkmate.handoff.model.Tool
import com.inkmate.handoff.model.formatCanonicalNumber
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test
import java.io.File

class NotebookStoreTest {

    private lateinit var root: File
    private lateinit var store: NotebookStore

    @Before
    fun setUp() {
        root = newTempDirectory()
        store = NotebookStore(root)
    }

    @After
    fun tearDown() {
        root.deleteRecursively()
    }

    @Test
    fun v3RoundTripPreservesAnnotationsAndNormalizedInk() {
        val strokes = listOf(
            testStroke(1, Tool.PEN, 0.25 to 0.75, 0.3 to 0.7),
            testStroke(2, Tool.MARKER, 0.6 to 0.7),
        )
        val page = testPage("page-a", strokes)
        val anchorHash = Annotation.geometryHash(strokes, listOf(1, 2))
        val notebook = testNotebook(
            id = "nb-roundtrip",
            title = "例7-1 复盘",
            pages = listOf(page),
            annotations = listOf(
                testAnnotation(TEST_ANCHOR_A, page.id, listOf(1, 2), anchorHash, status = "understood"),
                testAnnotation(TEST_ANCHOR_B, page.id, listOf(1), Annotation.geometryHash(strokes, listOf(1)), status = "open")
                    .copy(draft = "", retryPending = false, retryQuestion = false, correctedText = null,
                        lectureRefs = emptyList(), messages = emptyList(), region = null),
            ),
        )
        val target = File(root, "roundtrip.inkmate")
        assertNull(store.save(notebook, target))

        val (loaded, error) = store.load(target)
        assertNull(error)
        assertNotNull(loaded)
        assertJsonEquals(notebook.toJson(), loaded!!.toJson())
        assertFalse(loaded.annotations[0].stale)
        assertEquals("understood", loaded.annotations[0].status)
        assertNull(loaded.annotations[1].correctedText)
        assertEquals(0, loaded.annotations[1].messages.size)
    }

    @Test
    fun legacyV1NotebookOpensWithDefaultBrushAndUpgradesToV3() {
        val v1 = """
            {
              "format": "inkmate-notebook",
              "version": 1,
              "id": "legacy-v1",
              "title": "旧笔记",
              "pages": [
                {
                  "id": "page-a",
                  "widthMm": 297,
                  "heightMm": 210,
                  "paper": "ruled",
                  "gridSpacingMm": 8,
                  "ruledSpacingMm": 9,
                  "ruledLineWidthMm": 0.35,
                  "strokes": [
                    {"id": 9, "tool": "pen", "samples": [{"x": 0.2, "y": 0.3}]}
                  ]
                }
              ]
            }
        """.trimIndent()
        val file = File(root, "legacy-v1.inkmate")
        file.writeText(v1)

        val (loaded, error) = store.load(file)
        assertNull(error)
        assertNotNull(loaded)
        loaded!!
        assertEquals(0, loaded.annotations.size)
        assertNull(loaded.embeddedPdf)
        val legacyStroke = loaded.pages[0].strokes.single()
        assertEquals("#ff243e3c", legacyStroke.brush.color)
        assertEquals(2.5, legacyStroke.brush.width, 0.0)
        assertTrue(legacyStroke.brush.pressureSensitive)
        assertEquals(9.0, loaded.pages[0].ruledSpacingMm, 0.0)
        assertEquals(0.35, loaded.pages[0].ruledLineWidthMm, 0.0)
        assertEquals(NotebookPage.FULL_PAPER_WIDTH, loaded.pages[0].ruledLengthMm, 0.0)
        assertEquals(-1, loaded.pages[0].sourcePdfPage)
        assertEquals(0.2, legacyStroke.samples[0].x, 0.0)
        assertNull(legacyStroke.samples[0].pressure)

        val upgraded = File(root, "upgraded.inkmate")
        assertNull(store.save(loaded, upgraded))
        val (reopened, reopenError) = store.load(upgraded)
        assertNull(reopenError)
        assertNotNull(reopened)
        assertJsonEquals(loaded.toJson(), reopened!!.toJson())
        assertEquals(3, reopened.toJson().getInt("version"))
    }

    @Test
    fun v2NotebookVerifiesChecksumAndAcceptsExternalPdfOverride() {
        val pdfBytes = "PDFDATA".toByteArray(Charsets.US_ASCII)
        val v2 = """
            {
              "format": "inkmate-notebook",
              "version": 2,
              "id": "legacy-v2",
              "title": "讲义",
              "sourcePdfBase64": "UERGREFUQQ==",
              "sourcePdfSha256": "1ad9615552126eb88b27e3f5c20c9932a9efafe7a58a790bf8d0d92d0fdc5661",
              "pages": [
                {
                  "id": "page-b",
                  "widthMm": 210,
                  "heightMm": 297,
                  "paper": "grid",
                  "gridSpacingMm": 5,
                  "sourcePdfPage": 3,
                  "strokes": []
                }
              ]
            }
        """.trimIndent()
        val file = File(root, "legacy-v2.inkmate")
        file.writeText(v2)

        val (loaded, error) = store.load(file)
        assertNull(error)
        assertNotNull(loaded)
        assertEquals(pdfBytes.toList(), loaded!!.embeddedPdf!!.toList())
        assertEquals(3, loaded.pages[0].sourcePdfPage)

        // External PDF override: correct bytes open, wrong bytes are rejected
        // by the same checksum check as the embedded payload.
        val (override, overrideError) = store.load(file, pdfBytes)
        assertNull(overrideError)
        assertEquals(pdfBytes.toList(), override!!.embeddedPdf!!.toList())
        val (wrongOverride, wrongError) = store.load(file, "OTHER".toByteArray(Charsets.US_ASCII))
        assertNull(wrongOverride)
        assertEquals("Embedded PDF checksum does not match", wrongError)

        // Tampered checksum inside the file is rejected as well.
        val tampered = File(root, "tampered.inkmate")
        tampered.writeText(v2.replace("1ad96155", "2ad96155"))
        val (bad, badError) = store.load(tampered)
        assertNull(bad)
        assertEquals("Embedded PDF checksum does not match", badError)
    }

    @Test
    fun unsupportedNotebookVersionsAreRejected() {
        val notebook = testNotebook(id = "nb-future")
        val json = notebook.toJson().put("version", 99)
        val file = File(root, "future.inkmate")
        file.writeText(json.toString())
        val (loaded, error) = store.load(file)
        assertNull(loaded)
        assertEquals("Unsupported notebook format or version", error)
    }

    @Test
    fun staleMarkedWhenAnchoredStrokesAreErased() {
        val strokes = listOf(
            testStroke(1, Tool.PEN, 0.3 to 0.4),
            testStroke(2, Tool.MARKER, 0.6 to 0.7),
        )
        val page = testPage("page-a", strokes)
        val notebook = testNotebook(
            id = "nb-stale",
            pages = listOf(page),
            annotations = listOf(
                testAnnotation(TEST_ANCHOR_A, page.id, listOf(1, 2), Annotation.geometryHash(strokes, listOf(1, 2))),
                testAnnotation(TEST_ANCHOR_B, page.id, listOf(1), Annotation.geometryHash(strokes, listOf(1)), status = "open")
                    .copy(draft = "", retryPending = false, retryQuestion = false, correctedText = null,
                        lectureRefs = emptyList(), messages = emptyList(), region = null),
            ),
        )
        // Erase stroke 2, keep stroke 1, then persist and reopen.
        val erased = notebook.copy(
            pages = listOf(page.copy(strokes = strokes.filter { it.id == 1 })),
        )
        val target = File(root, "erased.inkmate")
        assertNull(store.save(erased, target))
        val (loaded, error) = store.load(target)
        assertNull(error)
        assertNotNull(loaded)
        loaded!!
        assertTrue(loaded.annotations[0].stale)
        assertFalse(loaded.annotations[1].stale)
        // Erasure must not make a valid discussion unreadable.
        assertEquals(2, loaded.annotations[0].messages.size)
    }

    @Test
    fun geometryHashMatchesCanonicalFormatFixtures() {
        // Reference values computed from the Qt compact canonical bytes
        // [tool, [[x, y], ...]] with integral numbers written without a
        // decimal point.
        val strokes = listOf(
            testStroke(1, Tool.PEN, 0.25 to 0.75, 0.3 to 0.7),
            testStroke(2, Tool.MARKER, 0.6 to 0.7),
        )
        val expectedTwoStrokes = "b5325dd9492d339cdec5b791af91b046d4b5d3c5f3113ef2aaba5879f25e3139"
        assertEquals(expectedTwoStrokes, Annotation.geometryHash(strokes, listOf(1, 2)))
        // Stroke order and query order do not affect the hash.
        assertEquals(expectedTwoStrokes, Annotation.geometryHash(strokes.reversed(), listOf(2, 1)))

        val integral = listOf(testStroke(5, Tool.PEN, 1.0 to 0.0, 0.0 to 1.0))
        assertEquals("5ca3897d3206cc96fb7681abe7db22aa3747218151d959ef2f557874872c922f",
            Annotation.geometryHash(integral, listOf(5)))

        val fractional = listOf(testStroke(3, Tool.PEN, 0.1 to 0.2))
        assertEquals("af11c700bd5ceab640fc47997b3426b568bc7083a2bf26fdf88ea4f86664e223",
            Annotation.geometryHash(fractional, listOf(3)))

        // Missing strokes yield the empty sentinel hash.
        assertEquals("", Annotation.geometryHash(strokes, listOf(1, 3)))
        assertEquals("", Annotation.geometryHash(emptyList(), listOf(1)))
    }

    @Test
    fun regionHashMatchesCanonicalFormatFixture() {
        assertEquals(
            "a84f473484b5efa93c42e9ab0b9515cbea07c19b75244833e77f9ccc541c168c",
            Annotation.regionHash(3, AnnotationRegion(0.1, 0.2, 0.3, 0.4)),
        )
        assertEquals("", Annotation.regionHash(3, null))
        assertEquals("", Annotation.regionHash(3, AnnotationRegion(0.1, 0.2, 0.0, 0.4)))
    }

    @Test
    fun canonicalNumberFormattingMatchesQtCompactJson() {
        assertEquals("1", formatCanonicalNumber(1.0))
        assertEquals("0", formatCanonicalNumber(0.0))
        assertEquals("-3", formatCanonicalNumber(-3.0))
        assertEquals("0.25", formatCanonicalNumber(0.25))
        assertEquals("0.1", formatCanonicalNumber(0.1))
    }

    @Test
    fun saveIsAtomicLeavesNoTempFilesAndReplacesInPlace() {
        val nested = File(root, "nested/deeper")
        val target = File(nested, "nb.inkmate")
        assertNull(store.save(testNotebook(id = "nb-1", title = "第一版"), target))
        assertNull(store.save(testNotebook(id = "nb-1", title = "第二版"), target))

        assertEquals(listOf("nb.inkmate"), nested.list()!!.toList())
        val (loaded, error) = store.load(target)
        assertNull(error)
        assertEquals("第二版", loaded!!.title)
        assertEquals(3, loaded.toJson().getInt("version"))
    }

    @Test
    fun listNotebooksAndLoadLatest() {
        val newer = File(root, "newer.inkmate")
        val older = File(root, "older.inkmate")
        assertNull(store.save(testNotebook(id = "nb-new", title = "较新"), newer))
        assertNull(store.save(testNotebook(id = "nb-old", title = "较旧"), older))
        newer.setLastModified(2_000L)
        older.setLastModified(1_000L)
        File(root, "notes.txt").writeText("not a notebook")

        assertEquals(listOf("newer.inkmate", "older.inkmate"), store.listNotebooks().map { it.name })
        assertEquals("newer.inkmate", store.latestNotebookPath()!!.name)
        val (latest, error) = store.loadLatest()!!
        assertNull(error)
        assertEquals("nb-new", latest!!.id)

        // An empty store lists nothing and loads nothing.
        val emptyDir = File(root, "empty-store").apply { mkdirs() }
        val emptyStore = NotebookStore(emptyDir)
        assertTrue(emptyStore.listNotebooks().isEmpty())
        assertNull(emptyStore.latestNotebookPath())
        assertNull(emptyStore.loadLatest())
    }
}
