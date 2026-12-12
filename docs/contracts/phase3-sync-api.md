# 第三阶段前后端与跨端共享契约（v1）

- **状态**：已锁定基线（供 Track A `#23/#24/#28/#29` 与 Track B `#25/#27/#28` 并行开发）
- **关联决策**：[ADR-0005](../adr/0005-phase3-context-and-hybrid-tutor.md)、[ADR-0006](../adr/0006-notebook-v3-anchors-and-android-handoff.md)

---

## 1. `.inkmate` v3 持久化扩展（向后兼容 v1 / v2）

在保留现有 v2 顶层字段（`format: "inkmate-notebook"`, `id`, `title`, `sourcePdfBase64`, `sourcePdfSha256`, `pages`）的基础上，升级 `version: 3`，并增加顶层可选数组 `annotations`：

```json
{
  "format": "inkmate-notebook",
  "version": 3,
  "id": "notebook-uuid",
  "title": "EST3306 第7章",
  "sourcePdfBase64": "...",
  "sourcePdfSha256": "<64-hex>",
  "pages": [],
  "annotations": [
    {
      "anchorId": "anchor-uuid",
      "pageId": "page-uuid",
      "strokeIds": [12, 13, 14],
      "anchorHash": "<64-hex>",
      "requestVersion": 2,
      "status": "open",
      "stale": false,
      "tentativeText": "y_T = 1/2 + sigma^2 ln(P(H1)/P(H0))",
      "correctedText": "y_T = 1/2 + sigma^2 ln(P(H0)/P(H1))",
      "hint": "先核对对数项里的先验概率比方向：哪个假设对应分子？",
      "lectureRefs": [
        {
          "pageIndex": 10,
          "label": "讲义第 11 页",
          "snippet": "似然比检验阈值 λ0 = P(H0)/P(H1)..."
        }
      ],
      "messages": [
        {
          "id": "msg-uuid",
          "role": "learner",
          "text": "这里为什么分子是 P(H0)？",
          "createdAt": "2026-12-12T21:20:00Z",
          "source": "desktop"
        },
        {
          "id": "msg-uuid-2",
          "role": "tutor",
          "text": "从 Bayes 公式写出后验比，把含观测 y 的项移到左侧试试。",
          "createdAt": "2026-12-12T21:20:03Z",
          "source": "desktop"
        }
      ]
    }
  ]
}
```

### 字段规范

- `anchorId`：UUID 字符串，全局唯一标识一条页边批注及选区讨论。
- `pageId`：所属 `NotebookPage.id`。
- `strokeIds`：非空整数数组，引用该页上的笔画 `id`；允许按升序规范化。
- `anchorHash`：对 `strokeIds` 升序排列后各笔画规范几何采样（归一化 `(x, y)` 与工具类型）计算的 SHA-256 十六进制摘要。
- `requestVersion`：该锚点的单调递增整数版本，从 `1` 起算；每次重新请求提示、纠正转录或按新笔迹重审前递增 `1`。
- `status`：`"open"`（对应纸边 `?`）或 `"understood"`（对应纸边 `✓`）。
- `stale`：布尔值；若原笔画已擦除/重写，且旧回复仍保留展示，则为 `true`。
- `tentativeText`：模型或本地 OCR 给出的暂定转写。
- `correctedText`：学习者手动纠正后的可信表达式；未纠正时为 `null`（或缺失）。
- `hint`：最新一句页边启发式提示。
- `lectureRefs`：`LectureRef` 数组，其中 `pageIndex` 为 **0-based**（与 `NotebookPage.sourcePdfPage` 一致），`label` 为面向学习者的展示页码（如 `"讲义第 11 页"`），`snippet` 为不超过 ~240 字的原文片段。
- `messages`：`DiscussionMessage` 数组；`role` 取 `"learner"` 或 `"tutor"`，`source` 取 `"desktop"` 或 `"android"`，`createdAt` 为 ISO-8601 UTC 字符串。

### 兼容性与容错

- 读取 `version: 1` 或 `version: 2` 时，默认 `annotations = []`，不得报错；保存时统一写为 `version: 3`。
- 若单条 `annotation` 缺少可选字段（如 `correctedText`、`lectureRefs`、`messages`），按 `null` / `[]` 容错；若 `status` 非 `"open"`/`"understood"` 或 `requestVersion < 1`，则拒绝加载并报错。

---

## 2. 异步版本隔离与四大反例规则

1. **转录纠错与迟到回包丢弃**：仅修改 `correctedText` 时笔画与 `anchorHash` 不变，但必须先递增 `local.requestVersion`。收到任意响应后，若 `response.requestVersion < local.requestVersion`，**必须丢弃**。
2. **等待回复期间翻页**：不得取消在途 HTTP 请求；响应到达时按 `(notebookId, pageId, anchorId)` 写回原页原锚点，若当前活动页不是 `pageId`，仅在状态栏给出轻提示。
3. **等待回复期间擦改原笔迹**：收到 `response.requestVersion == local.requestVersion` 的回复时，重新计算当前页对应 `strokeIds` 的几何摘要 `currentAnchorHash`。若 `response.anchorHash != currentAnchorHash`（或部分笔画已不存在），仍保留回复并置 `stale = true`（UI 标注「基于旧笔迹 · 按新笔迹重审」）。
4. **途中断网**：画布落笔、本地保存与离线 RapidOCR 保持可用；保留选区锚点与未发送的追问草稿，待网络恢复后显式重试。

---

## 3. HTTP API 契约（`/api/v1`）

### 3.1 健康检查

- `GET /health`
  - 响应 `200`：`{"status": "ok", "provider": "deepseek|glm|custom|mock", "model": "..."}`

### 3.2 讲义文本索引查询与上传

- `GET /api/v1/lectures/{pdfSha256}`
  - 响应 `200`：`{"pdfSha256": "...", "indexed": true, "pageCount": 61, "hasKnowledgeCard": true}`
- `POST /api/v1/lectures/{pdfSha256}/index`
  - 请求：
    ```json
    {
      "title": "EST3306 Communication-ch7-Optimal Receiver",
      "pages": [
        {"pageIndex": 0, "text": "..."}
      ]
    }
    ```
  - 响应 `200`：`{"pdfSha256": "...", "indexed": true, "pageCount": 61, "hasKnowledgeCard": true}`

### 3.3 页边批注诊断

- `POST /api/v1/tutor/margin-note`
  - 请求：
    ```json
    {
      "notebookId": "notebook-uuid",
      "pageId": "page-uuid",
      "anchorId": "anchor-uuid",
      "strokeIds": [12, 13, 14],
      "anchorHash": "<64-hex>",
      "requestVersion": 2,
      "pdfSha256": "<64-hex>",
      "sourcePdfPage": 12,
      "contextImageBase64": "...",
      "cropImageBase64": "...",
      "ocrLines": [
        {"strokeIds": [12, 13, 14], "text": "y_T = ...", "score": 0.88}
      ],
      "correctedText": null,
      "messages": []
    }
    ```
  - 响应 `200`：
    ```json
    {
      "anchorId": "anchor-uuid",
      "anchorHash": "<64-hex>",
      "requestVersion": 2,
      "tentativeText": "y_T = 1/2 + sigma^2 ln(P(H0)/P(H1))",
      "hint": "检查对数项内先验概率之比：由 λ(y) > P(H0)/P(H1) 取对数后会得到哪一侧？",
      "lectureRefs": [
        {"pageIndex": 10, "label": "讲义第 11 页", "snippet": "..."}
      ],
      "verification": {
        "method": "sympy|vlm-only|mock",
        "passed": true,
        "notes": "可选核验说明"
      },
      "degraded": false
    }
    ```

### 3.4 「问墨伴」选区追问

- `POST /api/v1/tutor/discuss`
  - 请求：同 `margin-note` 字段，另加 `"question": "为什么分子是 P(H0)？"`（`messages` 带该锚点已有对话历史）。
  - 响应 `200`：
    ```json
    {
      "anchorId": "anchor-uuid",
      "anchorHash": "<64-hex>",
      "requestVersion": 3,
      "reply": "把 MAP 条件写成 p(y|H1)P(H1) > p(y|H0)P(H0)，两边同除以 p(y|H0)P(H1) 就能看出比值方向。",
      "lectureRefs": [
        {"pageIndex": 9, "label": "讲义第 10 页", "snippet": "..."}
      ],
      "verification": {
        "method": "sympy|vlm-only|mock",
        "passed": true,
        "notes": ""
      },
      "degraded": false
    }
    ```

### 3.5 Android 单屏跨端接力同步（预留字段，T7 实现）

- `POST /api/v1/sessions/pair`：桌面提交当前活跃快照（含选定锚点、圈选原图 PNG Base64、当前页讲义引用与批注状态），返回 `{"pairCode": "482913", "sessionId": "...", "revision": 1, "expiresAt": "..."}`。
- `GET /api/v1/sessions/{pairCode}`：返回最新快照版本、选中锚点、提示、讲义出处及讨论记录。
- `POST /api/v1/sessions/{pairCode}/actions`：Android 提交单步动作（`actionType`: `"correct_transcription"` | `"ask_followup"` | `"mark_understood"`），递增版本并触发后端重算/写回，供桌面轮询同步。
