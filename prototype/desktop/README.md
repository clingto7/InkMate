# 墨伴桌面原型

试写时双击 `run.command` 打开[已安装的试用版](../../README.md#打开当前试用版)。开发时用 `./run.command --dev` 从当前检出构建并运行。OCR 进程使用 RapidOCR 和 ONNX Runtime；PDF 导入与渲染使用随桌面私有 Python 运行时提供的 `pypdfium2==5.15.2`。可用 `uv venv --python 3.11 .venv` 和 `uv pip install --python .venv rapidocr==3.10.1 onnxruntime==1.32.0 pypdfium2==5.15.2` 准备独立环境。配置 CMake 时传入 `-DINKMATE_OCR_PYTHON=/absolute/path/to/python`，或启动应用时设置同名环境变量。

## 图标候选资源

`classroom-trial.html` 中的三个 SVG 是未定稿候选。用作者 Mac 上已有的 `rsvg-convert` 对每个候选实际生成一套平台资源到临时目录；此预览不改变仓库中的图标资产：

```sh
python3 tools/prepare_icons.py --source prototype/desktop/classroom-trial.html --output /tmp/inkmate-icon-trial
```

每个候选目录含可编辑的 `InkMate.svg`、macOS `InkMate.icns`、Windows `InkMate.ico`、Ubuntu hicolor SVG/PNG（16、32、48、64、128、256、512、1024 px）。ICNS 含 16–1024 px 表示；ICO 含 16–256 px 表示。只有测试者选定方向后，才在作者 Mac 上把该候选生成到 `prototype/desktop/icons/` 并将整套 SVG/PNG/ICO/ICNS 资产检入仓库，例如：

```sh
python3 tools/prepare_icons.py --source prototype/desktop/classroom-trial.html --candidate "$SELECTED_ICON_CANDIDATE" --output prototype/desktop/icons
```

此目录出现完整资产后，CMake 和现有平台包流程会自动消费它：ICNS 进入 macOS app bundle，ICO 嵌入 Windows EXE，hicolor 随 Ubuntu DEB 安装，PNG 设置 Qt 窗口图标。目标平台构建只读取预生成资产，不需要 SVG 栅格工具。目录不存在时不选择候选，现有打包流程继续使用原有资源或系统默认窗口图标。

这条生成链不记录选择，也不改变课堂试用页；Dock、Windows 任务栏和 Ubuntu 应用列表的实际小尺寸观感仍需在目标桌面检查。

从「笔记」菜单导入 PDF 后，每页按 PDFium 提供的有效裁切框和旋转方向建立笔记页。`.inkmate` v2 文件内含完整 PDF 字节、SHA-256 校验、逐页来源索引及可编辑归一化笔迹；v1 独立笔记仍可打开并在保存时升级到 v2。页面底图由工作进程压成 PNG，最长边不超过 2048 像素，画布按需解码并用 96 MiB 像素缓存。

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
- 圈选会显示页边批注，点击「问墨伴」才展开讨论。讨论回复仍使用本地预置内容。
