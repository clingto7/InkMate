package com.inkmate.handoff

import android.net.Uri
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.padding
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Edit
import androidx.compose.material.icons.filled.Send
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.unit.sp
import com.inkmate.handoff.model.HandoffParser
import com.inkmate.handoff.model.HandoffSession
import com.inkmate.handoff.network.HandoffApiClient
import com.inkmate.handoff.storage.NotebookStore
import com.inkmate.handoff.storage.RecoveryStore
import com.inkmate.handoff.trial.TrialLogger
import com.inkmate.handoff.tutor.TutorApi
import com.inkmate.handoff.tutor.TutorController
import com.inkmate.handoff.ui.HandoffScreen
import com.inkmate.handoff.ui.ProvidersScreen
import com.inkmate.handoff.ui.SettingsStore
import com.inkmate.handoff.ui.SharedPreferencesStore
import com.inkmate.handoff.ui.WorkspaceScreen
import com.inkmate.handoff.ui.WorkspaceState
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.launch
import java.io.File

/** Top-level destinations: 学习 workspace, 跨端接力 handoff, 设置 providers. */
private enum class Destination(val label: String) {
    Workspace("学习"),
    Handoff("接力"),
    Settings("设置"),
}

class MainActivity : ComponentActivity() {

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContent {
            MaterialTheme {
                InkMateApp()
            }
        }
    }
}

/**
 * App shell: one Activity, three destinations. The workspace state holder
 * outlives destination switches through its own supervisor scope; the
 * manifest pins orientation config changes to the Activity so the canvas
 * state survives rotation.
 */
@Composable
private fun InkMateApp() {
    val activity = androidx.compose.ui.platform.LocalContext.current as ComponentActivity
    val filesDir = activity.filesDir
    val cacheDir = activity.cacheDir
    val settings = remember {
        SettingsStore(
            SharedPreferencesStore(
                activity.getSharedPreferences("inkmate", android.content.Context.MODE_PRIVATE),
            ),
        )
    }
    val notebookStore = remember { NotebookStore(File(filesDir, "notebooks")) }
    val recoveryStore = remember { RecoveryStore(File(filesDir, "recovery")) }
    val trialLogger = remember { TrialLogger() }
    val tutorApi = remember { TutorApi() }
    val tutor = remember { TutorController(api = tutorApi, backendProvider = { settings.backendUrl }) }
    val workspaceScope = remember { CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate) }
    val workspace = remember {
        WorkspaceState(
            scope = workspaceScope,
            tutor = tutor,
            tutorApi = tutorApi,
            notebookStore = notebookStore,
            recoveryStore = recoveryStore,
            trialLogger = trialLogger,
            settings = settings,
            filesDir = filesDir,
            cacheDir = cacheDir,
        )
    }
    var destinationName by rememberSaveable { mutableStateOf(Destination.Workspace.name) }
    val currentDestination = Destination.valueOf(destinationName)

    Scaffold(bottomBar = {
        NavigationBar {
            Destination.entries.forEach { entry ->
                NavigationBarItem(
                    selected = currentDestination == entry,
                    onClick = { destinationName = entry.name },
                    icon = { Icon(entry.icon(), contentDescription = entry.label) },
                    label = { Text(entry.label, fontSize = 12.sp) },
                )
            }
        }
    }) { padding ->
        when (currentDestination) {
            Destination.Workspace -> WorkspaceScreen(
                state = workspace,
                contentResolver = activity.contentResolver,
                modifier = Modifier.padding(padding),
            )
            Destination.Handoff -> HandoffDestination(settings = settings)
            Destination.Settings -> ProvidersScreen(
                settings = settings,
                api = tutorApi,
                modifier = Modifier.padding(padding),
            )
        }
    }
}

private fun Destination.icon(): ImageVector = when (this) {
    Destination.Workspace -> Icons.Filled.Edit
    Destination.Handoff -> Icons.Filled.Send
    Destination.Settings -> Icons.Filled.Settings
}

/** 跨端接力 destination: the existing pairing screen with persisted backend URL. */
@Composable
private fun HandoffDestination(settings: SettingsStore) {
    val activity = androidx.compose.ui.platform.LocalContext.current as ComponentActivity
    val scope = rememberCoroutineScope()
    val apiClient = remember { HandoffApiClient() }
    var serverUrl by rememberSaveable { mutableStateOf(settings.backendUrl) }
    var pairCode by rememberSaveable { mutableStateOf("") }
    var session by remember { mutableStateOf<HandoffSession?>(null) }
    var loading by remember { mutableStateOf(false) }
    var errorMessage by remember { mutableStateOf<String?>(null) }

    val openFileLauncher = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri == null) return@rememberLauncherForActivityResult
        scope.launch {
            loading = true
            runCatching {
                val raw = activity.contentResolver.openInputStream(uri)
                    ?.bufferedReader(Charsets.UTF_8)?.use { it.readText() }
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
            loading = false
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
                apiClient.correctTranscription(serverUrl, active.pairCode, active.revision, corrected)
            }
        },
        onSubmitFollowup = { question ->
            val active = session ?: return@HandoffScreen
            runSync {
                apiClient.askFollowup(serverUrl, active.pairCode, active.revision, question)
            }
        },
        onMarkUnderstood = {
            val active = session ?: return@HandoffScreen
            runSync { apiClient.markUnderstood(serverUrl, active.pairCode, active.revision) }
        },
    )
}
