package com.inkmate.handoff.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AssistChip
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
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
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import com.inkmate.handoff.model.Annotation
import androidx.compose.foundation.text.KeyboardOptions

private val CardInk = Color(0xFF275B4D)
private val CardBody = Color(0xFF233D36)
private val CardMuted = Color(0xFF5C6B63)
private val CardError = Color(0xFF9E2A2B)
private val CardNoteBg = Color(0xFFE5EFE3)
private val CardThreadBg = Color(0xFFF7F8F2)

/**
 * 四要素页边批注卡片, porting the desktop `displayAnchor` note widget
 * (`prototype/desktop/main.cpp`): 暂定转写 + 「纠正误读」, 提示 + 讲义出处,
 * 「问墨伴」讨论串, and the 「✓ 已理解」collapse — plus the stale badge with
 * 「基于旧笔迹」refresh and the offline retry affordances.
 */
@OptIn(ExperimentalLayoutApi::class)
@Composable
fun MarginNoteCard(
    annotation: Annotation,
    waiting: Boolean,
    statusMessage: String?,
    lecturePageFor: (Int) -> Int?,
    onCorrect: (String) -> Unit,
    onAsk: (String) -> Unit,
    onUnderstood: (Boolean) -> Unit,
    onRetry: () -> Unit,
    onRefreshStale: () -> Unit,
    onJumpToLecturePage: (Int) -> Unit,
    onDraftChange: (String) -> Unit,
    modifier: Modifier = Modifier,
    collapsed: Boolean,
    onToggleCollapsed: () -> Unit,
) {
    Card(
        modifier = modifier.fillMaxWidth(),
        colors = CardDefaults.cardColors(containerColor = CardNoteBg),
        shape = RoundedCornerShape(10.dp),
    ) {
        Column(modifier = Modifier.padding(10.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween,
                verticalAlignment = Alignment.CenterVertically,
            ) {
                val done = annotation.status == "understood"
                Text(
                    text = if (collapsed) {
                        if (done) "✓  已理解 · 展开" else "?  页边批注 · 展开"
                    } else {
                        if (done) "✓  已理解 · 收起" else "?  页边批注 · 收起"
                    },
                    style = MaterialTheme.typography.labelLarge.copy(
                        color = CardInk,
                        fontWeight = FontWeight.Bold,
                    ),
                )
                TextButton(onClick = onToggleCollapsed) {
                    Text(if (collapsed) "展开" else "收起", color = CardInk)
                }
            }

            if (collapsed) return@Column

            val transcript = annotation.correctedText ?: annotation.tentativeText
            val prefix = when {
                annotation.correctedText != null -> "已纠正  "
                annotation.strokeIds.isEmpty() && annotation.region?.isValid == true -> "讲义选区  "
                else -> "暂定转写  "
            }
            var editingCorrection by remember(annotation.anchorId) { mutableStateOf(false) }
            var correctionDraft by remember(annotation.anchorId) {
                mutableStateOf(annotation.correctedText ?: annotation.tentativeText)
            }

            // ① 暂定转写 / 转录纠正
            Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    Text(
                        text = prefix + transcript.ifBlank { "待确认" },
                        color = CardBody,
                        modifier = Modifier.weight(1f, fill = false),
                    )
                    TextButton(
                        onClick = { editingCorrection = !editingCorrection },
                        enabled = !annotation.stale && !waiting,
                    ) {
                        Text(if (editingCorrection) "取消" else "纠正误读", color = CardInk)
                    }
                }
                if (editingCorrection) {
                    OutlinedTextField(
                        value = correctionDraft,
                        onValueChange = { correctionDraft = it },
                        label = { Text("正确的转写") },
                        singleLine = true,
                        modifier = Modifier.fillMaxWidth(),
                    )
                    Button(
                        onClick = {
                            onCorrect(correctionDraft)
                            editingCorrection = false
                        },
                        enabled = !waiting && correctionDraft.isNotBlank(),
                        colors = ButtonDefaults.buttonColors(containerColor = CardInk),
                    ) {
                        Text("提交纠正并重审")
                    }
                }
            }

            // ② 提示 + 讲义出处
            Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                if (annotation.stale) {
                    StaleBadge(onRefresh = onRefreshStale)
                }
                if (waiting) {
                    Text("等待墨伴回复…", color = CardMuted)
                } else if (annotation.retryPending) {
                    Surface(
                        color = Color(0xFFFDECEC),
                        shape = RoundedCornerShape(6.dp),
                        modifier = Modifier.fillMaxWidth(),
                    ) {
                        Column(modifier = Modifier.padding(8.dp), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                            Text("离线或请求失败 · 待重试", color = CardError)
                            Button(
                                onClick = onRetry,
                                colors = ButtonDefaults.buttonColors(containerColor = CardInk),
                            ) {
                                Text(if (annotation.retryQuestion) "重试追问" else "重试提示")
                            }
                        }
                    }
                }
                if (!statusMessage.isNullOrBlank()) {
                    Text(statusMessage, color = CardError)
                }
                if (annotation.hint.isNotBlank()) {
                    Text(annotation.hint, color = CardBody)
                }
                if (annotation.lectureRefs.isNotEmpty()) {
                    Text("讲义出处", style = MaterialTheme.typography.labelMedium, color = CardMuted)
                    FlowRow(
                        horizontalArrangement = Arrangement.spacedBy(6.dp),
                        verticalArrangement = Arrangement.spacedBy(6.dp),
                    ) {
                        annotation.lectureRefs.forEach { ref ->
                            AssistChip(
                                onClick = { onJumpToLecturePage(ref.pageIndex) },
                                label = {
                                    val page = lecturePageFor(ref.pageIndex)
                                    Text(
                                        if (page != null) {
                                            "第${page}页 · ${ref.label.take(12)}"
                                        } else {
                                            "${ref.label}：${ref.snippet.take(16)}"
                                        },
                                    )
                                },
                            )
                        }
                    }
                }
            }

            // ③ 问墨伴 · 选区讨论
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .background(CardThreadBg, RoundedCornerShape(8.dp))
                    .padding(8.dp),
                verticalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                Text("问墨伴 · 选区讨论", fontWeight = FontWeight.SemiBold, color = CardInk)
                if (annotation.messages.isEmpty()) {
                    Text("还没有追问记录，可以针对这一步继续发问。", color = CardMuted)
                } else {
                    Column(
                        modifier = Modifier
                            .fillMaxWidth()
                            .height(160.dp)
                            .verticalScroll(rememberScrollState()),
                        verticalArrangement = Arrangement.spacedBy(6.dp),
                    ) {
                        if (annotation.hint.isNotBlank()) {
                            ThreadBubble(role = "墨伴", text = annotation.hint)
                        }
                        annotation.messages.forEach { message ->
                            ThreadBubble(
                                role = if (message.role == "learner") "我" else "墨伴",
                                text = message.text,
                            )
                        }
                    }
                }
                var draft by remember(annotation.anchorId, annotation.draft) {
                    mutableStateOf(annotation.draft)
                }
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                ) {
                    OutlinedTextField(
                        value = draft,
                        onValueChange = {
                            draft = it
                            onDraftChange(it)
                        },
                        label = { Text("对这处笔迹追问…") },
                        modifier = Modifier.weight(1f),
                        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Text),
                    )
                    Button(
                        onClick = {
                            onAsk(draft)
                            draft = ""
                        },
                        enabled = !waiting && !annotation.stale && draft.isNotBlank(),
                        colors = ButtonDefaults.buttonColors(containerColor = CardInk),
                    ) {
                        Text("发送")
                    }
                }
            }

            // ④ ✓ 已理解
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Button(
                    onClick = { onUnderstood(annotation.status != "understood") },
                    colors = ButtonDefaults.buttonColors(containerColor = CardInk),
                ) {
                    Text(if (annotation.status == "understood") "重新打开" else "✓ 已理解")
                }
                Spacer(modifier = Modifier.weight(1f))
            }
        }
    }
}

@Composable
private fun StaleBadge(onRefresh: () -> Unit) {
    Surface(
        color = Color(0xFFFDF3E3),
        shape = RoundedCornerShape(6.dp),
        modifier = Modifier.fillMaxWidth(),
    ) {
        Row(
            modifier = Modifier.padding(horizontal = 8.dp, vertical = 4.dp),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text("基于旧笔迹", color = Color(0xFF9A6A1F), fontWeight = FontWeight.SemiBold)
            TextButton(onClick = onRefresh) {
                Text("按新笔迹重审", color = CardInk)
            }
        }
    }
}

@Composable
private fun ThreadBubble(role: String, text: String) {
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .background(
                if (role == "我") Color(0xFFEDF2EB) else Color(0xFFFFFFFF),
                RoundedCornerShape(6.dp),
            )
            .padding(8.dp),
    ) {
        Text(role, fontWeight = FontWeight.SemiBold, color = CardInk)
        Text(text, color = CardBody)
    }
}
