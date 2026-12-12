# 墨伴（InkMate）

InkMate explores handwriting-first AI learning support for university students. Read [the current product decision](docs/adr/0001-product-direction.md) before changing product scope or device assumptions.

## 试用交付

遵守[本机试用版本规则](docs/adr/0004-self-contained-desktop-packages.md#本机试用版本)。每轮交付更新同一安装位置，在试用 Mac 上执行 `tools/check-trial-macos.command <本轮标签>` 并从系统入口重开后，再请用户试写。

## Agent skills

### Issue tracker

Issues and specs live in GitHub Issues for `clingto7/InkMate`. Use `gh`; see `docs/agents/issue-tracker.md`.

### Domain docs

Single-context project. Read the root `GLOSSARY.md` if present and relevant decisions in `docs/adr/`; see `docs/agents/domain.md`.
