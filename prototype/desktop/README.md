# 墨伴桌面原型

在本机用 Qt 6 构建并运行 `./run.command`。OCR 进程使用 RapidOCR 和 ONNX Runtime。可用 `uv venv --python 3.11 .venv` 和 `uv pip install --python .venv rapidocr==3.10.1 onnxruntime==1.32.0` 准备独立环境。配置 CMake 时传入 `-DINKMATE_OCR_PYTHON=/absolute/path/to/python`，或启动应用时设置同名环境变量。

## Agent 读取画布

打开原型后，把指针停在窗口底部的笔迹状态上即可看到会话 PID。用同一个可执行文件读取或订阅该会话。在 macOS 上，可执行文件位于应用包的 `Contents/MacOS/InkMatePrototype`。

```sh
InkMatePrototype --read-context PID
InkMatePrototype --watch-context PID
```

订阅通过本地 IPC 立即返回一份完整快照，此后以 JSON Lines 推送变化。慢读者可以跳过中间状态。会话关闭后流结束。

- `revision` 是画布笔迹版本。`strokes` 包含当前所有笔画、笔画 ID、归一化坐标和采样。`activeStrokeId` 指向仍在写的笔画，0 表示此时没有正在落笔的笔画。
- `ocr.revision` 是最近一次完成识别的画布版本。`pending` 期间可以读取最新笔迹，并把上一版转录当作暂定内容。`current` 表示版本已追平。`error` 附有本机识别失败的原因。
- `ocr.lines` 按页面从上到下排列，每条含原始 `strokeIds`、归一化 `bounds`（左、上、宽、高）、模型返回的 `text` 和 `score`。擦掉笔画后，关联旧行会从后续快照中移除。钢笔参与分行识别，荧光笔作为笔迹保留。
- 圈选会显示页边批注，点击「问墨伴」才展开讨论。讨论回复仍使用本地预置内容。
