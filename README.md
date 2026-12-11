# 墨伴（InkMate）

**墨伴** is a handwriting-first AI learning application concept for university students. It explores how an AI tutor can understand a learner's written problem-solving process, offer a targeted hint or visual annotation, and adapt as the learner continues.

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
