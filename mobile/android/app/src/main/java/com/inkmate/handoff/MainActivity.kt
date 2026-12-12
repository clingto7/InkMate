package com.inkmate.handoff

import android.net.Uri
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.material3.MaterialTheme
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import com.inkmate.handoff.model.HandoffParser
import com.inkmate.handoff.model.HandoffSession
import com.inkmate.handoff.network.HandoffApiClient
import com.inkmate.handoff.ui.HandoffScreen
import kotlinx.coroutines.launch

class MainActivity : ComponentActivity() {
    private val apiClient = HandoffApiClient()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContent {
            MaterialTheme {
                val scope = rememberCoroutineScope()
                var serverUrl by remember { mutableStateOf("http://10.0.2.2:8787") }
                var pairCode by remember { mutableStateOf("") }
                var session by remember { mutableStateOf<HandoffSession?>(null) }
                var loading by remember { mutableStateOf(false) }
                var errorMessage by remember { mutableStateOf<String?>(null) }

                val openFileLauncher = rememberLauncherForActivityResult(
                    contract = ActivityResultContracts.OpenDocument()
                ) { uri: Uri? ->
                    if (uri == null) return@rememberLauncherForActivityResult
                    runCatching {
                        val raw = contentResolver.openInputStream(uri)?.bufferedReader(Charsets.UTF_8)?.use { it.readText() }
                            ?: error("无法读取笔记文件")
                        val anchors = HandoffParser.parseOfflineNotebook(raw)
                        val title = HandoffParser.parseOfflineNotebookTitle(raw)
                        val first = anchors.firstOrNull() ?: error("这份离线笔记尚无批注锚点")
                        HandoffSession(
                            pairCode = "",
                            sessionId = "offline",
                            revision = first.requestVersion,
                            expiresAt = "",
                            notebookId = "offline",
                            title = "$title（离线只读）",
                            pdfSha256 = null,
                            sourcePdfPage = null,
                            cropImageBase64 = "",
                            activeAnchor = first,
                            offlineReadOnly = true,
                        )
                    }.onSuccess {
                        session = it
                        errorMessage = null
                    }.onFailure {
                        errorMessage = it.message ?: "读取离线 .inkmate 失败"
                    }
                }

                fun runSync(block: suspend () -> HandoffSession) {
                    scope.launch {
                        loading = true
                        errorMessage = null
                        runCatching { block() }
                            .onSuccess { session = it }
                            .onFailure { errorMessage = it.message ?: "网络请求失败" }
                        loading = false
                    }
                }

                HandoffScreen(
                    serverUrl = serverUrl,
                    onServerUrlChange = { serverUrl = it },
                    pairCode = pairCode,
                    onPairCodeChange = { pairCode = it },
                    session = session,
                    loading = loading,
                    errorMessage = errorMessage,
                    onConnect = { runSync { apiClient.fetchSession(serverUrl, pairCode) } },
                    onRefresh = {
                        val code = session?.pairCode ?: pairCode
                        runSync { apiClient.fetchSession(serverUrl, code) }
                    },
                    onOpenOfflineFile = { openFileLauncher.launch(arrayOf("*/*")) },
                    onSubmitCorrection = { corrected ->
                        val active = session ?: return@HandoffScreen
                        runSync {
                            apiClient.correctTranscription(
                                serverUrl,
                                active.pairCode,
                                active.revision,
                                corrected,
                            )
                        }
                    },
                    onSubmitFollowup = { question ->
                        val active = session ?: return@HandoffScreen
                        runSync {
                            apiClient.askFollowup(
                                serverUrl,
                                active.pairCode,
                                active.revision,
                                question,
                            )
                        }
                    },
                    onMarkUnderstood = {
                        val active = session ?: return@HandoffScreen
                        runSync {
                            apiClient.markUnderstood(
                                serverUrl,
                                active.pairCode,
                                active.revision,
                            )
                        }
                    },
                )
            }
        }
    }
}
