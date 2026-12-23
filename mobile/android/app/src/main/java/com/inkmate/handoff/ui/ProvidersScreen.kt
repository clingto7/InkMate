package com.inkmate.handoff.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AssistChip
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.input.VisualTransformation
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.inkmate.handoff.tutor.ProviderTestResponse
import com.inkmate.handoff.tutor.ProviderUpdateRequest
import com.inkmate.handoff.tutor.ProviderView
import com.inkmate.handoff.tutor.ProvidersSnapshot
import com.inkmate.handoff.tutor.TutorApi
import kotlinx.coroutines.launch

private val InkGreen = Color(0xFF275B4D)
private val PaperBg = Color(0xFFF4F4EC)
private val CardBg = Color(0xFFFFFDF8)
private val Body = Color(0xFF233D36)
private val ErrorRed = Color(0xFF9E2A2B)
private val Muted = Color(0xFF5C6B63)

/**
 * 设置 screen: the backend URL plus the Voxt-style provider manager ported
 * from `prototype/desktop/providerdialog.cpp` — provider list with readiness
 * badges, masked API key editing, model id, endpoint, 「测试」 with latency,
 * and the fallback order display.
 */
@OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)
@Composable
fun ProvidersScreen(
    settings: SettingsStore,
    api: TutorApi,
    modifier: Modifier = Modifier,
) {
    val scope = rememberCoroutineScope()
    var backendUrl by rememberSaveable { mutableStateOf(settings.backendUrl) }
    var snapshot by remember { mutableStateOf<ProvidersSnapshot?>(null) }
    var selectedId by remember { mutableStateOf<String?>(null) }
    var loading by remember { mutableStateOf(false) }
    var status by remember { mutableStateOf<String?>(null) }
    var statusError by remember { mutableStateOf(false) }
    var keyVisible by remember { mutableStateOf(false) }
    var apiKeyDraft by remember(selectedId) { mutableStateOf("") }
    var modelDraft by remember(selectedId) { mutableStateOf("") }
    var endpointDraft by remember(selectedId) { mutableStateOf("") }
    var lastTest by remember { mutableStateOf<ProviderTestResponse?>(null) }

    fun showStatus(message: String, isError: Boolean = false) {
        status = message
        statusError = isError
    }

    fun fetchProviders(url: String) {
        scope.launch {
            loading = true
            showStatus("正在读取配置…")
            runCatching { api.providersSnapshot(url.trim().trimEnd('/')) }
                .onSuccess { result ->
                    snapshot = result
                    selectedId = selectedId?.takeIf { id -> result.providers.any { it.id == id } }
                        ?: result.activeProvider
                    loading = false
                    showStatus("")
                }
                .onFailure { error ->
                    loading = false
                    showStatus("连接后端失败：${error.message ?: "网络错误"}", isError = true)
                }
        }
    }

    val selected: ProviderView? = snapshot?.providers?.firstOrNull { it.id == selectedId }

    Column(
        modifier = modifier
            .fillMaxSize()
            .background(PaperBg)
            .verticalScroll(rememberScrollState())
            .padding(horizontal = 16.dp, vertical = 12.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
    ) {
        Text(
            text = "墨伴 · 设置",
            style = MaterialTheme.typography.headlineSmall.copy(
                color = InkGreen,
                fontWeight = FontWeight.Bold,
            ),
        )

        // 后端地址
        Card(colors = CardDefaults.cardColors(containerColor = CardBg), shape = RoundedCornerShape(10.dp)) {
            Column(modifier = Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedTextField(
                    value = backendUrl,
                    onValueChange = { backendUrl = it },
                    label = { Text("后端地址") },
                    supportingText = { Text("默认 $DEFAULT_BACKEND_URL_PLACEHOLDER（模拟器访问本机）") },
                    singleLine = true,
                    modifier = Modifier.fillMaxWidth(),
                )
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    Button(
                        onClick = {
                            val clean = backendUrl.trim().trimEnd('/')
                            if (!api.isValidBackend(clean)) {
                                showStatus("地址无效：请输入 HTTPS 地址或 http://10.0.2.2:8787 这样的本机地址。", isError = true)
                                return@Button
                            }
                            settings.backendUrl = clean
                            backendUrl = clean
                            showStatus("后端地址已保存")
                            fetchProviders(clean)
                        },
                        colors = ButtonDefaults.buttonColors(containerColor = InkGreen),
                    ) { Text("保存并连接") }
                    OutlinedButton(onClick = { fetchProviders(backendUrl) }, enabled = !loading) {
                        Text("刷新")
                    }
                }
            }
        }

        if (loading) {
            Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                CircularProgressIndicator(modifier = Modifier.padding(4.dp), color = InkGreen)
                Text("正在同步…", color = InkGreen)
            }
        }
        if (!status.isNullOrBlank()) {
            Surface(
                color = if (statusError) Color(0xFFFDECEC) else Color(0xFFE5EFE3),
                shape = RoundedCornerShape(8.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                Text(
                    text = status!!,
                    color = if (statusError) ErrorRed else InkGreen,
                    modifier = Modifier.padding(10.dp),
                )
            }
        }

        val current = snapshot
        if (current != null) {
            // 供应商列表 + 故障备选顺序
            Card(colors = CardDefaults.cardColors(containerColor = CardBg), shape = RoundedCornerShape(10.dp)) {
                Column(modifier = Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    Text(
                        "供应商",
                        style = MaterialTheme.typography.titleMedium,
                        color = InkGreen,
                        fontWeight = FontWeight.SemiBold,
                    )
                    current.providers.forEach { provider ->
                        Row(
                            verticalAlignment = Alignment.CenterVertically,
                            modifier = Modifier
                                .fillMaxWidth()
                                .clickable { selectedId = provider.id },
                        ) {
                            RadioButton(
                                selected = provider.id == current.activeProvider,
                                onClick = {
                                    scope.launch {
                                        loading = true
                                        runCatching {
                                            api.setActiveProvider(
                                                settings.backendUrl,
                                                com.inkmate.handoff.tutor.ActiveProviderRequest(provider.id),
                                            )
                                        }.onSuccess { result ->
                                            snapshot = result
                                            loading = false
                                            showStatus("已设为当前模型：${provider.name}")
                                        }.onFailure { error ->
                                            loading = false
                                            showStatus("切换失败：${error.message}", isError = true)
                                        }
                                    }
                                },
                            )
                            Column(modifier = Modifier.weight(1f)) {
                                Text(provider.name.ifBlank { provider.id }, color = Body)
                                Text(
                                    text = when {
                                        provider.isActive -> "[当前]"
                                        provider.ready -> "[就绪]"
                                        provider.missing == "key" -> "[缺密钥]"
                                        else -> "[未配]"
                                    },
                                    fontSize = 12.sp,
                                    color = if (provider.ready || provider.isActive) InkGreen else ErrorRed,
                                )
                            }
                        }
                    }
                    if (current.fallbackOrder.isNotEmpty()) {
                        Text("故障备选顺序", fontSize = 13.sp, color = Muted)
                        androidx.compose.foundation.layout.FlowRow(
                            horizontalArrangement = Arrangement.spacedBy(6.dp),
                        ) {
                            current.fallbackOrder.forEachIndexed { index, id ->
                                val name = current.providers.firstOrNull { it.id == id }?.name ?: id
                                AssistChip(onClick = {}, label = { Text("${index + 1}. $name") })
                            }
                        }
                    }
                }
            }

            // 选中供应商的配置表单
            selected?.let { provider ->
                Card(colors = CardDefaults.cardColors(containerColor = CardBg), shape = RoundedCornerShape(10.dp)) {
                    Column(modifier = Modifier.padding(12.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                        Row(
                            modifier = Modifier.fillMaxWidth(),
                            horizontalArrangement = Arrangement.SpaceBetween,
                            verticalAlignment = Alignment.CenterVertically,
                        ) {
                            Text(provider.name.ifBlank { provider.id }, style = MaterialTheme.typography.titleMedium, color = InkGreen)
                            Text(
                                text = if (provider.ready) "· 就绪" else "· 未配",
                                color = if (provider.ready) InkGreen else ErrorRed,
                                fontSize = 13.sp,
                            )
                        }
                        OutlinedTextField(
                            value = apiKeyDraft,
                            onValueChange = { apiKeyDraft = it },
                            label = { Text("API Key") },
                            placeholder = {
                                Text(
                                    when {
                                        provider.id == "mock" -> "离线确定性 Mock 通道无需密钥"
                                        provider.hasKey -> "已保存 ${provider.keyHint}（留空保持不变）"
                                        provider.keyOptional -> "可选；本机服务通常可留空"
                                        else -> "粘贴 API Key（保存时自动清理空格）"
                                    },
                                )
                            },
                            visualTransformation = if (keyVisible) VisualTransformation.None else PasswordVisualTransformation(),
                            trailingIcon = {
                                TextButton(onClick = { keyVisible = !keyVisible }) {
                                    Text(if (keyVisible) "隐藏" else "显示")
                                }
                            },
                            singleLine = true,
                            modifier = Modifier.fillMaxWidth(),
                        )
                        if (provider.hasKey && provider.id != "mock") {
                            TextButton(onClick = {
                                scope.launch {
                                    loading = true
                                    runCatching {
                                        api.updateProvider(
                                            settings.backendUrl,
                                            provider.id,
                                            ProviderUpdateRequest(clearKey = true),
                                        )
                                    }.onSuccess { result ->
                                        snapshot = result
                                        loading = false
                                        showStatus("已清除已保存密钥")
                                    }.onFailure { error ->
                                        loading = false
                                        showStatus("清除失败：${error.message}", isError = true)
                                    }
                                }
                            }) { Text("清除已保存密钥", color = ErrorRed) }
                        }
                        OutlinedTextField(
                            value = modelDraft,
                            onValueChange = { modelDraft = it },
                            label = { Text("模型 ID") },
                            placeholder = { Text(provider.defaultModel.ifBlank { "默认模型" }) },
                            supportingText = {
                                if (provider.models.isNotEmpty()) {
                                    Text("可选：${provider.models.take(6).joinToString("、")}")
                                }
                            },
                            singleLine = true,
                            modifier = Modifier.fillMaxWidth(),
                        )
                        OutlinedTextField(
                            value = endpointDraft,
                            onValueChange = { endpointDraft = it },
                            label = { Text("接口地址") },
                            placeholder = { Text(provider.defaultBaseUrl.ifBlank { "服务默认地址" }) },
                            singleLine = true,
                            modifier = Modifier.fillMaxWidth(),
                        )
                        lastTest?.let { test ->
                            Surface(
                                color = if (test.ok) Color(0xFFE5EFE3) else Color(0xFFFDECEC),
                                shape = RoundedCornerShape(8.dp),
                                modifier = Modifier.fillMaxWidth(),
                            ) {
                                Text(
                                    text = if (test.ok) {
                                        "测试通过 · ${test.model} · ${test.latencyMs} ms · ${test.message}"
                                    } else {
                                        "测试失败 · ${test.message}"
                                    },
                                    color = if (test.ok) InkGreen else ErrorRed,
                                    modifier = Modifier.padding(8.dp),
                                )
                            }
                        }
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            Button(
                                onClick = {
                                    scope.launch {
                                        loading = true
                                        showStatus("正在测试连接…")
                                        runCatching {
                                            api.testProvider(
                                                settings.backendUrl,
                                                com.inkmate.handoff.tutor.ProviderTestRequest(
                                                    providerId = provider.id,
                                                    baseUrl = endpointDraft.trim().takeIf { it.isNotBlank() },
                                                    model = modelDraft.trim().takeIf { it.isNotBlank() },
                                                    apiKey = apiKeyDraft.trim().takeIf { it.isNotBlank() },
                                                ),
                                            )
                                        }.onSuccess { test ->
                                            lastTest = test
                                            loading = false
                                            showStatus("")
                                        }.onFailure { error ->
                                            loading = false
                                            showStatus("测试失败：${error.message}", isError = true)
                                        }
                                    }
                                },
                                enabled = !loading,
                                colors = ButtonDefaults.buttonColors(containerColor = InkGreen),
                            ) { Text("测试") }
                            Spacer(modifier = Modifier.weight(1f))
                            OutlinedButton(
                                onClick = {
                                    scope.launch {
                                        loading = true
                                        runCatching {
                                            api.updateProvider(
                                                settings.backendUrl,
                                                provider.id,
                                                ProviderUpdateRequest(
                                                    baseUrl = endpointDraft.trim().takeIf { it.isNotBlank() },
                                                    model = modelDraft.trim().takeIf { it.isNotBlank() },
                                                    apiKey = apiKeyDraft.trim().takeIf { it.isNotBlank() },
                                                ),
                                            )
                                        }.onSuccess { result ->
                                            snapshot = result
                                            loading = false
                                            showStatus("已保存 ${provider.name} 配置")
                                        }.onFailure { error ->
                                            loading = false
                                            showStatus("保存失败：${error.message}", isError = true)
                                        }
                                    }
                                },
                                enabled = !loading,
                            ) { Text("保存配置") }
                            Button(
                                onClick = {
                                    scope.launch {
                                        loading = true
                                        runCatching {
                                            api.updateProvider(
                                                settings.backendUrl,
                                                provider.id,
                                                ProviderUpdateRequest(
                                                    baseUrl = endpointDraft.trim().takeIf { it.isNotBlank() },
                                                    model = modelDraft.trim().takeIf { it.isNotBlank() },
                                                    apiKey = apiKeyDraft.trim().takeIf { it.isNotBlank() },
                                                    activate = true,
                                                ),
                                            )
                                        }.onSuccess { result ->
                                            snapshot = result
                                            loading = false
                                            showStatus("已设为当前模型：${provider.name}")
                                        }.onFailure { error ->
                                            loading = false
                                            showStatus("保存失败：${error.message}", isError = true)
                                        }
                                    }
                                },
                                enabled = !loading,
                                colors = ButtonDefaults.buttonColors(containerColor = InkGreen),
                            ) { Text("设为当前模型") }
                        }
                    }
                }
            }
        } else if (!loading) {
            Card(colors = CardDefaults.cardColors(containerColor = CardBg), shape = RoundedCornerShape(10.dp)) {
                Text(
                    text = "保存后端地址后，即可在此管理页边批注使用的模型与供应商。",
                    color = Body,
                    modifier = Modifier.padding(14.dp),
                )
            }
        }
    }
}

private const val DEFAULT_BACKEND_URL_PLACEHOLDER = "http://10.0.2.2:8787"
