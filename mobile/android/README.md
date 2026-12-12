# 墨伴 Android 单屏接力端 (`#28` T7)

原生 Kotlin + Jetpack Compose 单屏应用，用于与桌面端通过 6 位配对码同步同一批注锚点（看圈选原图、讲义出处与提示、纠正误读、提交一步文字追问、点击 `✓ 已理解`），并支持本地打开 `.inkmate` 离线只读兜底。按 [ADR-0006](../../docs/adr/0006-notebook-v3-anchors-and-android-handoff.md)，初赛版不包含全功能触屏手写引擎。

## 在 Apple Silicon Mac 上用模拟器验证

> 本机尚未安装 JDK 17 与 Android Studio / Android SDK（需用户确认安装后才能编译 APK 与启动模拟器）。

1. 安装 **Android Studio**（内置 JDK 17 与 Android SDK Platform 35），并在 SDK Manager 中安装 **Android Emulator** 与 **ARM64 系统镜像**。
2. 先启动本机后端（Mock 或真实 DeepSeek / GLM Key）：
   ```sh
   cd backend
   INKMATE_LLM_PROVIDER=mock uv run uvicorn app.main:app --host 127.0.0.1 --port 8787
   ```
3. 用 Android Studio 打开 `mobile/android/`，运行单元测试与模拟器构建：
   ```sh
   ./gradlew testDebugUnitTest assembleDebug
   ```
4. 在模拟器中保持默认后端地址 `http://10.0.2.2:8787`，输入桌面端生成的 6 位配对码连接；公网演示时改为实际 HTTPS 服务地址。
