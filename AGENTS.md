# 墨伴（InkMate）

InkMate explores handwriting-first AI learning support for university students. Read [the current product decision](docs/adr/0001-product-direction.md) before changing product scope or device assumptions.

## 试用交付

邀请用户试写时使用 [README 中的固定安装入口](README.md#打开当前试用版)，说明本轮的 Release 标签和提交号。开发构建与临时验收副本留在开发流程中；每轮交付试写前，将本轮通过验收的标签安装到原位置，核对已安装程序的版本和提交号。在 Mac 上检查 Spotlight 的 InkMate 应用结果只有该安装副本；旧候选包归档到未索引目录，推出已用完的安装映像。

## Agent skills

### Issue tracker

Issues and specs live in GitHub Issues for `clingto7/InkMate`. Use `gh`; see `docs/agents/issue-tracker.md`.

### Domain docs

Single-context project. Read the root `GLOSSARY.md` if present and relevant decisions in `docs/adr/`; see `docs/agents/domain.md`.
