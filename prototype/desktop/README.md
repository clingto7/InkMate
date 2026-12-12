# 墨伴桌面原型

试写时双击 `run.command` 打开[已安装的试用版](../../README.md#打开当前试用版)。开发时用 `./run.command --dev` 从当前检出构建并运行。OCR 进程使用 RapidOCR 和 ONNX Runtime；PDF 导入与渲染使用随桌面私有 Python 运行时提供的 `pypdfium2==5.15.2`。可用 `uv venv --python 3.11 .venv` 和 `uv pip install --python .venv rapidocr==3.10.1 onnxruntime==1.32.0 pypdfium2==5.15.2` 准备独立环境。配置 CMake 时传入 `-DINKMATE_OCR_PYTHON=/absolute/path/to/python`，或启动应用时设置同名环境变量。

## 应用图标

墨伴使用[墨尾 PNG 母版](../../docs/design/ink-sprite/brush-tail.png)。在作者机上用 ImageMagick 生成平台资源：

```sh
python3 tools/prepare_icons.py --png docs/design/ink-sprite/brush-tail.png --output prototype/desktop/icons
```

生成的 ICNS、ICO 和 hicolor PNG 随源码提交，分别供 macOS 应用包、Windows 可执行文件和 Ubuntu 应用列表使用。Windows 与 Ubuntu 的 Qt 窗口使用同套 PNG。

从「笔记」菜单导入 PDF 后，每页按 PDFium 提供的有效裁切框和旋转方向建立笔记页。`.inkmate` v2 文件内含完整 PDF 字节、SHA-256 校验、逐页来源索引及可编辑归一化笔迹；v1 和 v2 笔记在保存时升级到 v3，保留批注、讨论、纠正、待重试状态和草稿。页面底图由工作进程压成 PNG，最长边不超过 2048 像素，画布按需解码并用 96 MiB 像素缓存。

## 回归基线

在已安装 Qt 6、CMake 和本地 RapidOCR/ONNX Runtime 的检出中运行：

```sh
./tools/test-desktop.command
```

脚本在 `build/desktop-regression` 中构建并运行独立的无窗口回归会话，不会连接或修改其他 InkMate 会话。测试通过 UI 输入及应用公开的本地 JSONL 订阅检查侧键菜单、落笔与擦改、撤销重做、圈选讨论和真实 OCR 更新。OCR 会调用本机解释器；如不在 `PATH` 中，可这样指定：

```sh
INKMATE_OCR_PYTHON=/path/to/python ./tools/test-desktop.command
```

需要时可用 `INKMATE_BUILD_DIR` 指定独立构建目录。首次运行须准备 `rapidocr==3.10.1`、`onnxruntime==1.32.0`、`pypdfium2==5.15.2` 及 Pillow；该回归命令不会下载模型或安装依赖。设置 `INKMATE_PDF_FIXTURE=/path/to/lecture.pdf` 会额外运行给定讲义的真实渲染和 UI 导入、删除原文件、重开与续写流程；`INKMATE_PDF_NOTEBOOK_OUT=/path/to/candidate.inkmate` 会将 Mac UI 保存的同一文件复制到候选交接路径。另一台电脑可设置 `INKMATE_PDF_NOTEBOOK_IN=/path/to/candidate.inkmate`，测试通过正常菜单打开无原 PDF 的笔记，核对每页来源与笔迹位置，再验证擦除、撤销和续写。

## 已安装应用讲义续写验收

在已安装的墨伴应用上以 `--verify-classroom-lecture /path/to/lecture.inkmate /path/to/scratch` 启动，运行独立于 notebook smoke 的讲义续写流程。它先把输入笔记复制到 scratch，再通过正常打开、保存和 PDF 导出菜单操作副本；原文件不会被写入。书写第一笔后，scratch 中的 `classroom-verification.json` 会记录 `awaiting_network_cut`，应用等待最多 15 分钟。此时可用系统防火墙切断网络，再创建 scratch 下的 `continue` 文件让流程继续。结束后 JSON 会记录页面顺序、阅读器实际读到的 PDF 页数和尺寸、原讲义背景与输出页的顺序匹配、局部批注像素检查，以及可继续编辑的墨伴源笔记；输出 PDF 保存在 scratch 下的 `lecture-annotated.pdf`。验证模式使用 scratch 内的 INI 设置和恢复目录，并禁用原生文件对话框以便自动化；正常启动仍使用系统对话框。
PDF UI 回归会在讲义第 3、4 页间插入两张笔记页、各写入一段推导并保存重开。设置 `INKMATE_INSERTED_NOTEBOOK_OUT=/path/to/six-page-candidate.inkmate` 会复制这份精确的六页保存文件，供后续导出与课堂验收复用。

## 已安装应用的独立笔记课堂冒烟验收

把已安装的 macOS `.app` 路径传给可选入口。它在临时 HOME、设置、缓存和恢复目录中启动该应用，使用正常窗口动作创建两页、换笔、撤销、用 `P` 快捷键、保存重开并检查纸面、笔迹和当前页 OCR。该入口要求包内 OCR Python 运行时存在，成功时 stdout 输出一行 JSON；Qt 和 OCR 诊断写到 stderr。

```sh
./tools/test-classroom-installed.command "/Applications/InkMatePrototype.app"
```

自动化使用鼠标事件和 Qt offscreen 窗口。它不启用网络封锁，也不验证 PDF 讲义流程、物理笔或数位板输入；这些结果须由对应的独立验收记录。

## 在 macOS 切换 Deco 01 V3 驱动

在 Finder 中双击 [tablet-driver.command](../../tools/tablet-driver.command)，输入 `1` 切到 XPPen，输入 `2` 切到 OpenTabletDriver。在仓库根目录也可以运行以下命令。

```sh
./tools/tablet-driver.command status
./tools/tablet-driver.command otd
./tools/tablet-driver.command official
```

工具在当前登录会话中先退出另一套驱动及其后台程序。启动 OpenTabletDriver 时，它会核对当次驱动日志中的设备型号。首次使用需要在 macOS 授予 OpenTabletDriver 输入监控和辅助功能权限。切换失败时，工具会尝试恢复原驱动。`status` 显示两套驱动各自运行的进程。两套按键配置独立保存。这是本机开发测试的切换方式，上游处理多驱动冲突时建议卸载其他驱动。[OpenTabletDriver FAQ](https://opentabletdriver.net/Wiki/FAQ/General)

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
- 圈选会显示页边批注，点击「问墨伴」才展开讨论。未配置后端时可以写画、保存及使用本地 OCR，追问草稿随锚点保留。

## 第三阶段开发验证

- 在「笔记 → 后端地址」填写受信任的服务根地址，如 `http://127.0.0.1:8787`，留空即可离线。非空环境变量 `INKMATE_BACKEND_URL` 优先。远端须使用 HTTPS。新圈选、纠错、追问或显式重试时会发送当前页图、局部裁剪、当前 OCR、关联讨论和锚点信息。切页不取消请求。可在「工具 → 本页批注」找回原卡片，断网恢复后手动重试。
- 笔记 v3 可选本地字段 `region` 保存归一化选区范围，`draft`、`retryPending`、`retryQuestion` 区分草稿、未完成请求和待重试追问。提示请求不发送未提交的草稿。重审取原选区四周各扩展纸宽或纸高 1.5% 后相交的笔迹。
- 「笔记 → 试写记录」每次启动默认关闭。知情确认后，状态栏显示录制标识。每次开启在应用本地数据目录的 `trials/` 创建独立 JSONL。每行只含 UTC 时间、事件名和可选的停顿毫秒数。改写按同页最近一次擦除后 30 秒内与擦除区域相交的落笔估计。停录后可确认导出本次记录。日志不会写入笔记或发往后端。
- 设置 `INKMATE_EST3306_PDF` 为本地第 7 章 PDF 的绝对路径再运行桌面测试，可检查 61 页的顺序、文本非空和重复提取一致性。默认用无文本层的合成 PDF 测试。首次联机求助按 SHA-256 查询后端。索引缺失时由 `PdfDocument::extractText` 异步抽取并上传逐页文本，纯扫描件沿用图片求助。点击「讲义出处」按原讲义页码跳转。

- 「✓ 已理解」把批注收为纸边小勾，再点小勾可查看。点击「跨端接力」会把当前锚点、上下文图、裁剪图和讨论快照发到配置的服务。只向自己的设备提供六位配对码。移动端操作后，在原卡片点「刷新同步」获取更新。配对码仅在当前桌面会话保留，桌面修改后请重新配对。
- 本地 HTTP 联调需先启动 [mock 后端](../../backend/README.md)，并将 `INKMATE_TEST_BACKEND` 设为其回环地址（如 `http://127.0.0.1:8787`）。设置 `INKMATE_EST3306_PDF` 后用构建目录的 `InkMateRegression --verify-card-http` 验证讲义索引、纠错、追问、接力与保存。普通回归使用合成 PDF 和受控回包。
