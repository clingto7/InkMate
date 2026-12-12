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
