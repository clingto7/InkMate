# 墨伴（InkMate）

**墨伴** is a handwriting-first AI learning application concept for university students. It explores how an AI tutor can understand a learner's written problem-solving process, offer a targeted hint or visual annotation, and adapt as the learner continues.

## 打开当前试用版

| 系统 | 每次试写从这里打开 |
| --- | --- |
| macOS | Finder 的「应用程序」→ **InkMatePrototype**（`/Applications/InkMatePrototype.app`） |
| Windows | 开始菜单 → **InkMate** |
| Ubuntu | 应用列表 → **墨伴**，或执行 `/usr/bin/inkmate` |

每轮试用选定一个已通过发行验收的预览标签。首次安装时从 [GitHub Releases](https://github.com/clingto7/InkMate/releases) 下载该标签下适用的包。换版前保存笔记并退出应用，再更新同一安装位置；Mac 拖入「应用程序」时选择「替换」，随后推出磁盘映像。启动后可在窗口底部核对版本和提交号，反馈问题时附上这行即可。

仓库里的 `prototype/desktop/run.command` 默认打开这份已安装的应用。开发者需要运行源码时显式执行 `prototype/desktop/run.command --dev`。普通推送继续产生按提交号区分的 CI 构建，日常试写入口只在选定新的试用版本时更新。

## 桌面试写操作

- 工具栏固定在顶部。在画布上按映射为右键的笔下侧键，笔旁会展开「笔记」菜单，可用笔尖点选；上侧键映射为中键或 Escape 时可收起。键盘用 F4 打开、Esc 收起。板键和 P / H / E / S 仍用于换工具。「工具 → 设置快捷键…」可调整笔记菜单及其中操作的键位。
- 用笔尖点窗口底部的「上一页」「下一页」翻阅已有页面，也可以在笔侧键菜单里选同名操作。选「拖动纸面」后用笔尖按住拖动，点钢笔、荧光笔等写画工具即可继续批注。
- 浏览多页笔记或讲义时，底部页码跟随滚动。在两页之间以视口中心附近的页为当前页。「在当前页后插入空白页」以这个页码为准，「添加下一页」继续加在文末。
- 在 macOS 上点一下墨伴窗口后，可从屏幕顶端的「工具」菜单打开「设置快捷键…」和「默认文件夹…」。在各平台也可以点窗口里的「笔记」或按笔下侧键，在同一菜单底部找到这两项。
- 「工具 → 默认文件夹…」设置首次保存、打开笔记、导入讲义、导出 PDF 时使用的目录，初始为系统文稿目录下的 InkMate 文件夹。已有笔记直接保存到原文件。

## Initial direction

- Start with one focused learning scenario: handwritten problem solving and step-by-step tutoring.
- Prototype on macOS with an off-the-shelf, screenless pen tablet; display the canvas and AI response on the Mac screen.
- Target macOS, Windows and Linux desktops, starting Linux validation on Ubuntu. Read pen events through the operating system. Mobile exploration starts with Android phones and tablets, followed by iPad.
- Do not design custom tablet hardware or require custom firmware for the first prototype.
- Validate with students using real coursework. Measure handwriting/formula capture, whether hints help learners continue independently, and whether the app supports a complete study loop.

See [ADR-0001: Product direction and prototype boundary](docs/adr/0001-product-direction.md).

## 项目规划

- [初版路线图与阶段验收](docs/roadmap.md)
- [桌面平台与输入边界](docs/adr/0002-desktop-input.md)
- [书写与讨论术语](GLOSSARY.md)
