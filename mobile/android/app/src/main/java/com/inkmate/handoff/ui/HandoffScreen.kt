package com.inkmate.handoff.ui

import android.graphics.BitmapFactory
import android.util.Base64
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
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
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import com.inkmate.handoff.model.AnchorState
import com.inkmate.handoff.model.HandoffSession

private val InkGreen = Color(0xFF275B4D)
private val PaperBg = Color(0xFFF4F4EC)
private val CardBg = Color(0xFFFFFDF8)
private val NoteBg = Color(0xFFE5EFE3)

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun HandoffScreen(
    serverUrl: String,
    onServerUrlChange: (String) -> Unit,
    pairCode: String,
    onPairCodeChange: (String) -> Unit,
    session: HandoffSession?,
    loading: Boolean,
    errorMessage: String?,
    onConnect: () -> Unit,
    onRefresh: () -> Unit,
    onOpenOfflineFile: () -> Unit,
    onSubmitCorrection: (String) -> Unit,
    onSubmitFollowup: (String) -> Unit,
    onMarkUnderstood: () -> Unit,
) {
    var editingCorrection by remember(session?.activeAnchor?.anchorId, session?.revision) {
        mutableStateOf(false)
    }
    var correctionDraft by remember(session?.activeAnchor?.anchorId, session?.revision) {
        mutableStateOf(session?.activeAnchor?.effectiveExpression ?: "")
    }
    var followupDraft by remember { mutableStateOf("") }

    Scaffold(
        containerColor = PaperBg,
    ) { padding ->
        Column(
            modifier = Modifier
                .fillMaxSize()
                .padding(padding)
                .padding(horizontal = 16.dp, vertical = 12.dp)
                .verticalScroll(rememberScrollState()),
            verticalArrangement = Arrangement.spacedBy(12.dp),
        ) {
            Text(
                text = "墨伴 · 跨端接力",
                style = MaterialTheme.typography.headlineSmall.copy(
                    color = InkGreen,
                    fontWeight = FontWeight.Bold,
                ),
            )

            // 配对与离线入口区
            Card(
                colors = CardDefaults.cardColors(containerColor = CardBg),
                shape = RoundedCornerShape(10.dp),
            ) {
                Column(
                    modifier = Modifier.padding(12.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    OutlinedTextField(
                        value = serverUrl,
                        onValueChange = onServerUrlChange,
                        label = { Text("后端地址（模拟器默认 10.0.2.2，演示用 HTTPS）") },
                        singleLine = true,
                        modifier = Modifier.fillMaxWidth(),
                    )
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.spacedBy(8.dp),
                    ) {
                        OutlinedTextField(
                            value = pairCode,
                            onValueChange = { if (it.length <= 6) onPairCodeChange(it) },
                            label = { Text("6 位配对码") },
                            singleLine = true,
                            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number),
                            modifier = Modifier.weight(1f),
                        )
                        Button(
                            onClick = onConnect,
                            enabled = !loading && pairCode.trim().length == 6,
                            colors = ButtonDefaults.buttonColors(containerColor = InkGreen),
                        ) {
                            Text("连接")
                        }
                        OutlinedButton(onClick = onOpenOfflineFile, enabled = !loading) {
                            Text("离线笔记")
                        }
                    }
                }
            }

            if (loading) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    CircularProgressIndicator(modifier = Modifier.height(20.dp), color = InkGreen)
                    Text("正在同步会话…", color = InkGreen)
                }
            }

            if (!errorMessage.isNullOrBlank()) {
                Surface(
                    color = Color(0xFFFDECEC),
                    shape = RoundedCornerShape(8.dp),
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Text(
                        text = errorMessage,
                        color = Color(0xFF9E2A2B),
                        modifier = Modifier.padding(10.dp),
                    )
                }
            }

            if (session == null) {
                Card(
                    colors = CardDefaults.cardColors(containerColor = NoteBg),
                    shape = RoundedCornerShape(10.dp),
                    modifier = Modifier.fillMaxWidth(),
                ) {
                    Text(
                        text = "在桌面端圈选步骤并点击「跨端接力」生成 6 位配对码后，在此接入同一道题的原笔迹、讲义出处与提示；无网时也可打开本地 .inkmate 文件只读查看。",
                        modifier = Modifier.padding(14.dp),
                        color = Color(0xFF233D36),
                    )
                }
                return@Column
            }

            val anchor: AnchorState = session.activeAnchor

            // 会话状态栏
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(
                    text = "${session.title}  ·  v${session.revision}  ·  ${if (anchor.status == "understood") "✓ 已理解" else "? 进行中"}",
                    style = MaterialTheme.typography.bodyMedium.copy(fontWeight = FontWeight.SemiBold),
                    color = InkGreen,
                )
                if (!session.offlineReadOnly) {
                    TextButton(onClick = onRefresh, enabled = !loading) {
                        Text("刷新", color = InkGreen)
                    }
                }
            }

            // 圈选原图预览
            if (session.cropImageBase64.isNotBlank()) {
                val bitmap = remember(session.cropImageBase64) {
                    runCatching {
                        val bytes = Base64.decode(session.cropImageBase64, Base64.DEFAULT)
                        BitmapFactory.decodeByteArray(bytes, 0, bytes.size)?.asImageBitmap()
                    }.getOrNull()
                }
                if (bitmap != null) {
                    Box(
                        modifier = Modifier
                            .fillMaxWidth()
                            .background(Color.White, RoundedCornerShape(8.dp))
                            .border(1.dp, Color(0xFFCCD5C8), RoundedCornerShape(8.dp))
                            .padding(8.dp),
                    ) {
                        Image(
                            bitmap = bitmap,
                            contentDescription = "圈选笔迹原图",
                            contentScale = ContentScale.Fit,
                            modifier = Modifier
                                .fillMaxWidth()
                                .height(110.dp),
                        )
                    }
                }
            }

            // 转写与一键纠错卡片
            Card(
                colors = CardDefaults.cardColors(containerColor = CardBg),
                shape = RoundedCornerShape(10.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                Column(
                    modifier = Modifier.padding(12.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.SpaceBetween,
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Text(
                            text = if (anchor.correctedText != null) "我读到的是（已纠正）" else "我读到的是（暂定转写）",
                            fontWeight = FontWeight.SemiBold,
                            color = InkGreen,
                        )
                        if (!session.offlineReadOnly) {
                            TextButton(onClick = { editingCorrection = !editingCorrection }) {
                                Text(if (editingCorrection) "取消" else "纠正误读", color = InkGreen)
                            }
                        }
                    }

                    if (!editingCorrection) {
                        Text(
                            text = anchor.effectiveExpression.ifBlank { "（暂无转写）" },
                            color = Color(0xFF233D36),
                        )
                    } else {
                        OutlinedTextField(
                            value = correctionDraft,
                            onValueChange = { correctionDraft = it },
                            label = { Text("修正表达式") },
                            modifier = Modifier.fillMaxWidth(),
                        )
                        Button(
                            onClick = {
                                if (correctionDraft.isNotBlank()) {
                                    onSubmitCorrection(correctionDraft)
                                    editingCorrection = false
                                }
                            },
                            enabled = !loading && correctionDraft.isNotBlank(),
                            colors = ButtonDefaults.buttonColors(containerColor = InkGreen),
                        ) {
                            Text("提交纠正并重审")
                        }
                    }
                }
            }

            // 页边提示 + 讲义出处 + 已理解按钮
            Card(
                colors = CardDefaults.cardColors(containerColor = NoteBg),
                shape = RoundedCornerShape(10.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                Column(
                    modifier = Modifier.padding(12.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    val badge = when {
                        anchor.verification.method == "sympy" && anchor.verification.passed -> "SymPy 核验等价"
                        anchor.verification.method == "sympy" && !anchor.verification.passed -> "SymPy 检出疑点"
                        else -> "启发式提示"
                    }
                    Text("页边提示 · $badge", fontWeight = FontWeight.SemiBold, color = InkGreen)
                    if (anchor.stale) {
                        Text("注意：桌面端原笔迹已有修改，以下为旧笔迹批注。", color = Color(0xFF9E2A2B))
                    }
                    Text(anchor.hint.ifBlank { "暂未生成提示" }, color = Color(0xFF233D36))

                    if (anchor.lectureRefs.isNotEmpty()) {
                        FlowRow(
                            horizontalArrangement = Arrangement.spacedBy(6.dp),
                            verticalArrangement = Arrangement.spacedBy(6.dp),
                        ) {
                            anchor.lectureRefs.forEach { ref ->
                                AssistChip(
                                    onClick = {},
                                    label = { Text("${ref.label}：${ref.snippet.take(28)}") },
                                )
                            }
                        }
                    }

                    if (!session.offlineReadOnly && anchor.status != "understood") {
                        Button(
                            onClick = onMarkUnderstood,
                            enabled = !loading,
                            colors = ButtonDefaults.buttonColors(containerColor = InkGreen),
                        ) {
                            Text("✓ 已理解")
                        }
                    }
                }
            }

            // 选区讨论与单步追问
            Card(
                colors = CardDefaults.cardColors(containerColor = CardBg),
                shape = RoundedCornerShape(10.dp),
                modifier = Modifier.fillMaxWidth(),
            ) {
                Column(
                    modifier = Modifier.padding(12.dp),
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    Text("问墨伴 · 选区讨论", fontWeight = FontWeight.SemiBold, color = InkGreen)
                    if (anchor.messages.isEmpty()) {
                        Text("还没有追问记录，可以针对这一步继续发问。", color = Color(0xFF5C6B63))
                    } else {
                        anchor.messages.forEach { msg ->
                            val who = if (msg.role == "learner") "我（${msg.source}）" else "墨伴"
                            Column(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .background(
                                        if (msg.role == "learner") Color(0xFFEDF2EB) else Color(0xFFF9FAF6),
                                        RoundedCornerShape(6.dp),
                                    )
                                    .padding(8.dp),
                            ) {
                                Text(who, fontWeight = FontWeight.SemiBold, color = InkGreen)
                                Text(msg.text, color = Color(0xFF233D36))
                            }
                        }
                    }

                    if (!session.offlineReadOnly) {
                        Spacer(modifier = Modifier.height(4.dp))
                        Row(
                            verticalAlignment = Alignment.CenterVertically,
                            horizontalArrangement = Arrangement.spacedBy(8.dp),
                        ) {
                            OutlinedTextField(
                                value = followupDraft,
                                onValueChange = { followupDraft = it },
                                label = { Text("提交一步文字追问…") },
                                modifier = Modifier.weight(1f),
                            )
                            Button(
                                onClick = {
                                    val q = followupDraft.trim()
                                    if (q.isNotEmpty()) {
                                        onSubmitFollowup(q)
                                        followupDraft = ""
                                    }
                                },
                                enabled = !loading && followupDraft.isNotBlank(),
                                colors = ButtonDefaults.buttonColors(containerColor = InkGreen),
                            ) {
                                Text("发送")
                            }
                        }
                    }
                }
            }
        }
    }
}
