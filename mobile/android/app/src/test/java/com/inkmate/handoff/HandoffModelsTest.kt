package com.inkmate.handoff

import com.inkmate.handoff.model.HandoffParser
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

class HandoffModelsTest {

    @Test
    fun parsesSessionSnapshotWithSymPyAndLectureRefs() {
        val raw = """
            {
              "pairCode": "482913",
              "sessionId": "sess-1",
              "revision": 2,
              "expiresAt": "2026-12-13T12:00:00Z",
              "notebookId": "nb-1",
              "title": "EST3306 第7章",
              "pdfSha256": "c3e560b5",
              "sourcePdfPage": 13,
              "cropImageBase64": "Q1JPUA==",
              "activeAnchor": {
                "anchorId": "a-1",
                "pageId": "p-14",
                "strokeIds": [1, 2],
                "anchorHash": "hash-1",
                "requestVersion": 2,
                "status": "open",
                "stale": false,
                "tentativeText": "y_T = 1/2 + ln(P(H0)/P(H1))",
                "correctedText": "y_T = 1/2 + ln(P(H0)/P(H1))",
                "hint": "当前这一步经符号核验等价成立。",
                "lectureRefs": [
                  {"pageIndex": 13, "label": "讲义第 14 页", "snippet": "例7-1 最佳判决门限"}
                ],
                "verification": {"method": "sympy", "passed": true, "notes": "sympy-verified"},
                "messages": [
                  {"id": "m1", "role": "learner", "text": "为什么是加号？", "createdAt": "2026-12-12T21:00:00Z", "source": "android"}
                ]
              }
            }
        """.trimIndent()

        val parsed = HandoffParser.parseSessionSnapshot(raw)
        assertEquals("482913", parsed.pairCode)
        assertEquals(2, parsed.revision)
        assertEquals("sympy", parsed.activeAnchor.verification.method)
        assertTrue(parsed.activeAnchor.verification.passed)
        assertEquals("讲义第 14 页", parsed.activeAnchor.lectureRefs.first().label)
        assertEquals("android", parsed.activeAnchor.messages.first().source)
    }

    @Test
    fun parsesOfflineV3NotebookFallback() {
        val v3 = """
            {
              "format": "inkmate-notebook",
              "version": 3,
              "id": "nb-offline",
              "title": "例7-1 复盘",
              "pages": [],
              "annotations": [
                {
                  "anchorId": "a-off",
                  "pageId": "p-1",
                  "strokeIds": [3, 4],
                  "anchorHash": "h-off",
                  "requestVersion": 1,
                  "status": "understood",
                  "stale": false,
                  "tentativeText": "y_T = 1/2 + ln(P(H0)/P(H1))",
                  "correctedText": null,
                  "hint": "已核对先验比",
                  "lectureRefs": [],
                  "messages": []
                }
              ]
            }
        """.trimIndent()

        val anchors = HandoffParser.parseOfflineNotebook(v3)
        assertEquals(1, anchors.size)
        assertEquals("understood", anchors.first().status)
        assertEquals("例7-1 复盘", HandoffParser.parseOfflineNotebookTitle(v3))
    }
}
