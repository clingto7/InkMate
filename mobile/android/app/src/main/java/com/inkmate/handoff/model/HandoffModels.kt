package com.inkmate.handoff.model

import org.json.JSONArray
import org.json.JSONObject

data class LectureRef(
    val pageIndex: Int,
    val label: String,
    val snippet: String,
)

data class DiscussionMessage(
    val id: String,
    val role: String,
    val text: String,
    val createdAt: String,
    val source: String,
)

data class VerificationInfo(
    val method: String = "vlm-only",
    val passed: Boolean = true,
    val notes: String = "",
)

data class AnchorState(
    val anchorId: String,
    val pageId: String,
    val strokeIds: List<Int>,
    val anchorHash: String,
    val requestVersion: Int,
    val status: String,
    val stale: Boolean,
    val tentativeText: String,
    val correctedText: String?,
    val hint: String,
    val lectureRefs: List<LectureRef>,
    val verification: VerificationInfo,
    val messages: List<DiscussionMessage>,
) {
    val effectiveExpression: String
        get() = correctedText?.takeIf { it.isNotBlank() } ?: tentativeText
}

data class HandoffSession(
    val pairCode: String,
    val sessionId: String,
    val revision: Int,
    val expiresAt: String,
    val notebookId: String,
    val title: String,
    val pdfSha256: String?,
    val sourcePdfPage: Int?,
    val cropImageBase64: String,
    val activeAnchor: AnchorState,
    val offlineReadOnly: Boolean = false,
)

object HandoffParser {

    fun parseSessionSnapshot(jsonText: String): HandoffSession {
        val root = JSONObject(jsonText)
        val anchorObj = root.getJSONObject("activeAnchor")
        return HandoffSession(
            pairCode = root.optString("pairCode", ""),
            sessionId = root.optString("sessionId", ""),
            revision = root.optInt("revision", 1),
            expiresAt = root.optString("expiresAt", ""),
            notebookId = root.optString("notebookId", ""),
            title = root.optString("title", "独立笔记"),
            pdfSha256 = root.optString("pdfSha256", "").takeIf { it.isNotBlank() },
            sourcePdfPage = if (root.isNull("sourcePdfPage")) null else root.optInt("sourcePdfPage", -1).takeIf { it >= 0 },
            cropImageBase64 = root.optString("cropImageBase64", ""),
            activeAnchor = parseAnchor(anchorObj),
            offlineReadOnly = false,
        )
    }

    /**
     * Offline read-only fallback: loads annotations from a local .inkmate v1/v2/v3 file.
     */
    fun parseOfflineNotebook(jsonText: String): List<AnchorState> {
        val root = JSONObject(jsonText)
        val format = root.optString("format", "")
        require(format == "inkmate-notebook") { "不支持的笔记文件格式：$format" }
        val version = root.optInt("version", 0)
        require(version in 1..3) { "不支持的笔记版本：$version" }
        val arr = root.optJSONArray("annotations") ?: return emptyList()
        return buildList {
            for (i in 0 until arr.length()) {
                add(parseAnchor(arr.getJSONObject(i)))
            }
        }
    }

    fun parseOfflineNotebookTitle(jsonText: String): String {
        val root = JSONObject(jsonText)
        return root.optString("title", "离线笔记").ifBlank { "离线笔记" }
    }

    private fun parseAnchor(obj: JSONObject): AnchorState {
        val strokeIds = buildList {
            val arr = obj.optJSONArray("strokeIds") ?: JSONArray()
            for (i in 0 until arr.length()) add(arr.getInt(i))
        }
        val refs = buildList {
            val arr = obj.optJSONArray("lectureRefs") ?: JSONArray()
            for (i in 0 until arr.length()) {
                val r = arr.getJSONObject(i)
                add(
                    LectureRef(
                        pageIndex = r.optInt("pageIndex", 0),
                        label = r.optString("label", "讲义"),
                        snippet = r.optString("snippet", ""),
                    )
                )
            }
        }
        val messages = buildList {
            val arr = obj.optJSONArray("messages") ?: JSONArray()
            for (i in 0 until arr.length()) {
                val m = arr.getJSONObject(i)
                add(
                    DiscussionMessage(
                        id = m.optString("id", ""),
                        role = m.optString("role", "learner"),
                        text = m.optString("text", ""),
                        createdAt = m.optString("createdAt", ""),
                        source = m.optString("source", "desktop"),
                    )
                )
            }
        }
        val verObj = obj.optJSONObject("verification")
        val verification = if (verObj != null) {
            VerificationInfo(
                method = verObj.optString("method", "vlm-only"),
                passed = verObj.optBoolean("passed", true),
                notes = verObj.optString("notes", ""),
            )
        } else {
            VerificationInfo()
        }
        val correctedRaw = if (obj.isNull("correctedText")) null else obj.optString("correctedText", "").takeIf { it.isNotBlank() }
        return AnchorState(
            anchorId = obj.getString("anchorId"),
            pageId = obj.getString("pageId"),
            strokeIds = strokeIds,
            anchorHash = obj.optString("anchorHash", ""),
            requestVersion = obj.optInt("requestVersion", 1),
            status = obj.optString("status", "open"),
            stale = obj.optBoolean("stale", false),
            tentativeText = obj.optString("tentativeText", ""),
            correctedText = correctedRaw,
            hint = obj.optString("hint", ""),
            lectureRefs = refs,
            verification = verification,
            messages = messages,
        )
    }
}
