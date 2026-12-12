package com.inkmate.handoff.network

import com.inkmate.handoff.model.HandoffParser
import com.inkmate.handoff.model.HandoffSession
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.json.JSONObject
import java.io.BufferedReader
import java.io.InputStreamReader
import java.io.OutputStreamWriter
import java.net.HttpURLConnection
import java.net.URL

class HandoffApiException(
    val statusCode: Int,
    override val message: String,
) : Exception(message)

class HandoffApiClient {

    suspend fun fetchSession(baseUrl: String, pairCode: String): HandoffSession =
        withContext(Dispatchers.IO) {
            val cleanBase = baseUrl.trim().trimEnd('/')
            val code = pairCode.trim()
            val body = request("GET", "$cleanBase/api/v1/sessions/$code", payload = null)
            HandoffParser.parseSessionSnapshot(body)
        }

    suspend fun correctTranscription(
        baseUrl: String,
        pairCode: String,
        baseRevision: Int,
        correctedText: String,
    ): HandoffSession = withContext(Dispatchers.IO) {
        val json = JSONObject().apply {
            put("actionType", "correct_transcription")
            put("baseRevision", baseRevision)
            put("source", "android")
            put("correctedText", correctedText.trim())
        }
        val cleanBase = baseUrl.trim().trimEnd('/')
        val body = request("POST", "$cleanBase/api/v1/sessions/${pairCode.trim()}/actions", json.toString())
        HandoffParser.parseSessionSnapshot(body)
    }

    suspend fun askFollowup(
        baseUrl: String,
        pairCode: String,
        baseRevision: Int,
        question: String,
    ): HandoffSession = withContext(Dispatchers.IO) {
        val json = JSONObject().apply {
            put("actionType", "ask_followup")
            put("baseRevision", baseRevision)
            put("source", "android")
            put("question", question.trim())
        }
        val cleanBase = baseUrl.trim().trimEnd('/')
        val body = request("POST", "$cleanBase/api/v1/sessions/${pairCode.trim()}/actions", json.toString())
        HandoffParser.parseSessionSnapshot(body)
    }

    suspend fun markUnderstood(
        baseUrl: String,
        pairCode: String,
        baseRevision: Int,
    ): HandoffSession = withContext(Dispatchers.IO) {
        val json = JSONObject().apply {
            put("actionType", "mark_understood")
            put("baseRevision", baseRevision)
            put("source", "android")
        }
        val cleanBase = baseUrl.trim().trimEnd('/')
        val body = request("POST", "$cleanBase/api/v1/sessions/${pairCode.trim()}/actions", json.toString())
        HandoffParser.parseSessionSnapshot(body)
    }

    private fun request(method: String, targetUrl: String, payload: String?): String {
        val conn = (URL(targetUrl).openConnection() as HttpURLConnection).apply {
            requestMethod = method
            connectTimeout = 10_000
            readTimeout = 30_000
            setRequestProperty("Accept", "application/json")
            if (payload != null) {
                doOutput = true
                setRequestProperty("Content-Type", "application/json; charset=utf-8")
            }
        }
        try {
            if (payload != null) {
                OutputStreamWriter(conn.outputStream, Charsets.UTF_8).use { writer ->
                    writer.write(payload)
                    writer.flush()
                }
            }
            val code = conn.responseCode
            val stream = if (code in 200..299) conn.inputStream else (conn.errorStream ?: conn.inputStream)
            val text = BufferedReader(InputStreamReader(stream, Charsets.UTF_8)).use { it.readText() }
            if (code !in 200..299) {
                val msg = when (code) {
                    404 -> "配对码不存在或已过期"
                    409 -> "桌面端已更新，请先刷新会话"
                    else -> "服务返回错误 ($code)"
                }
                throw HandoffApiException(code, msg)
            }
            return text
        } finally {
            conn.disconnect()
        }
    }
}
