# Ubuntu 桌面预览包

用 `dpkg --print-architecture` 查看本机架构。选择对应的包，在具备下表桌面运行库的 Ubuntu 桌面上执行安装命令，然后在应用菜单打开「墨伴」。终端也可以用 `inkmate` 启动，或用 `inkmate --build-info` 核对版本和提交。

| 架构 | 已实测的最低系统 | 安装命令 |
| --- | --- | --- |
| amd64 | Ubuntu 22.04，glibc 2.35 | `sudo dpkg -i ./inkmate-ubuntu-x64.deb` |
| arm64 | Ubuntu 24.04，glibc 2.39 | `sudo dpkg -i ./inkmate-ubuntu-arm64.deb` |

| 组件 | 包内版本和位置 |
| --- | --- |
| Qt 6.8.3 | 两种架构分别使用 Qt 官方 linux_gcc_64 和 linux_gcc_arm64 构建，应用及平台插件位于 /usr/lib/inkmate |
| CPython 3.11.14 | uv 0.9.15 提供的对应架构可迁移解释器，位于应用的 lib/inkmate/ocr-runtime |
| RapidOCR 3.10.1、ONNX Runtime CPU 1.32.0 | 工作进程使用私有解释器，ONNX 模型放在 rapidocr/models，打包时预加载 |
| 原生依赖 | OpenCV headless 5.1.0.95、NumPy 2.4.6、Shapely 2.2.0、pyclipper 1.4.0、pypdfium2 5.15.2。每种架构的完整版本与散列见 [Ubuntu 依赖锁](../../packaging/ubuntu/) |
| 系统桌面库 | glibc、libstdc++、GLib、OpenGL、X11、XCB、字体及会话运行库由 Ubuntu 提供。Qt 使用的 libxcb-cursor.so.0 与 libxcb-xinerama.so.0 随包提供，离线测试环境没有预装这两个库。可用 `dpkg-deb -f 包文件名 Depends` 查看该包的确切依赖 |

构建使用各架构的原生 runner、CMake、Ninja 和 dpkg-deb。首次安装验证在仅挂载成品 deb 的 Ubuntu 容器内运行。容器从安装前就以 `--network=none` 启动。新建的普通用户第一次打开应用时使用空缓存，以 XCB 桌面插件在 Xvfb 中打开窗口，通过笔迹事件写入，并从应用现有的本地订阅读取未抬笔时的识别结果。[构建与安装工作流](../../.github/workflows/ubuntu-packages.yml)

| 系统 | 实际安装版本与提交 | 应用订阅结果 |
| --- | --- | --- |
| Ubuntu 22.04 amd64 | 0.1.0-preview.9，4654c40468d8 | 第 6 笔尚未抬起，画布和 OCR 修订均为 20，文本为 `y = ×`。[安装记录](https://github.com/clingto7/InkMate/actions/runs/48762770373/job/149906816586) |
| Ubuntu 24.04 arm64 | 0.1.0-preview.9，4654c40468d8 | 第 6 笔尚未抬起，画布和 OCR 修订均为 20，文本为 `y = ×`。[安装记录](https://github.com/clingto7/InkMate/actions/runs/48762770373/job/149906817214) |
