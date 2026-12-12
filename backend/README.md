# InkMate Phase 3 后端服务

独立于桌面离线安装包的轻量 FastAPI 服务，负责：
- 接收桌面端按 `SHA-256` 抽取上传的 PDF 讲义逐页文本并建按页 BM25 索引；
- 按 `pdfSha256` 自动加载 `knowledge/` 下的结构化「讲义知识卡」；
- 通过标准 OpenAI 兼容多模态接口调用外部模型（支持 DeepSeek、智谱 GLM 或本地/自定义网关），提供页边批注诊断与「问墨伴」追问服务。

## 运行测试

```sh
cd backend
uv sync
uv run pytest -v
```

## 启动服务

### 1. Mock 模式（无需外部 API Key，联调与冒烟测试）

```sh
cd backend
INKMATE_LLM_PROVIDER=mock uv run uvicorn app.main:app --host 127.0.0.1 --port 8787
```

### 2. DeepSeek 多模态模式

```sh
cd backend
INKMATE_LLM_PROVIDER=deepseek \
INKMATE_LLM_MODEL=deepseek-flash \
INKMATE_LLM_API_KEY="your-deepseek-key" \
uv run uvicorn app.main:app --host 127.0.0.1 --port 8787
```

### 3. 智谱 GLM 多模态模式

```sh
cd backend
INKMATE_LLM_PROVIDER=glm \
INKMATE_LLM_MODEL=glm-4.5v \
INKMATE_LLM_API_KEY="your-glm-key" \
uv run uvicorn app.main:app --host 127.0.0.1 --port 8787
```
