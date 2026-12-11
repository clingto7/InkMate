# Tagged desktop preview release

Pushing a `v*` tag runs [the desktop release workflow](../../.github/workflows/desktop-release.yml). It calls the macOS, Windows, and Ubuntu package workflows at the tagged commit. A release is created only after all five package builds and their installed-app offline OCR checks pass. The final job checks each package's accompanying `build-info.txt` against the tag version, full tagged commit, and `preview` channel, then publishes exactly five target-specific packages in one GitHub Release. SHA-256 checksums are included in the release notes. The workflow creates a draft prerelease only after validation; upload failure leaves it unpublished. A retry may replace assets on that same draft, while an existing published release is left untouched.

## Target packages and installation

| Target | Package | Install |
| --- | --- | --- |
| macOS Apple Silicon | `inkmate-macos-arm64-v<TAG>.dmg` | Open the DMG, drag `InkMatePrototype.app` to Applications, eject, and open. If Gatekeeper blocks this trusted preview, use Privacy & Security → Open Anyway. |
| Windows x64 | `inkmate-windows-x64-v<TAG>.zip` | Extract; in PowerShell run `powershell -NoProfile -ExecutionPolicy Bypass -File .\Install-InkMate.ps1` from the extracted `InkMate` directory. Launch from Start Menu. |
| Windows ARM64 | `inkmate-windows-arm64-v<TAG>.zip` | Same per-user offline installer as Windows x64. |
| Ubuntu x64 | `inkmate-ubuntu-x64-v<TAG>.deb` | Run `sudo dpkg -i ./inkmate-ubuntu-x64-v<TAG>.deb`; launch InkMate from the app menu or with `inkmate`. |
| Ubuntu ARM64 | `inkmate-ubuntu-arm64-v<TAG>.deb` | Run `sudo dpkg -i ./inkmate-ubuntu-arm64-v<TAG>.deb`; launch InkMate from the app menu or with `inkmate`. |

The macOS DMG is an ad-hoc signed preview, not Developer ID signed or notarized. Windows installs per user without administrator access. Ubuntu packages include the OCR runtime and models; the target system supplies the declared desktop libraries. Detailed runtime and system requirements are in the [macOS](macos-arm64.md), [Windows](../windows-packages.md), and [Ubuntu](ubuntu.md) package notes.

## Recorded installed-package checks

The following are observed hosted-runner install checks, not physical-device tests. Each check installs or copies the built package in a clean profile/runtime, blocks external network access, opens the normal application window, writes simulated input, and observes a nonempty local transcription while a stroke is still active.

| Target | Observed system | Installed version / commit | Observed result |
| --- | --- | --- | --- |
| macOS arm64 | macOS 15.8.2, Apple Silicon | `0.1.0-preview.9` / `4654c40468d8` | Subscriber saw `y = ×` during stroke 6; OCR and canvas revision 20. [Run](https://github.com/clingto7/InkMate/actions/runs/48764203788/job/149913266424) |
| Windows x64 | Windows Server 2022 Datacenter 10.0.20348.0 | `0.1.0-preview.7` / `7cb02647bfbd` | Subscriber saw `y = ×` during stroke 6; OCR and canvas revision 20. [Run](https://github.com/clingto7/InkMate/actions/runs/48764069002/job/149914401402) |
| Windows ARM64 | Windows 11 Enterprise 10.0.26200.0 | `0.1.0-preview.7` / `7cb02647bfbd` | Subscriber saw `y = ×` during stroke 6; OCR and canvas revision 20. [Run](https://github.com/clingto7/InkMate/actions/runs/48764069002/job/149914401233) |
| Ubuntu x64 | Ubuntu 22.04, amd64, glibc 2.35 | `0.1.0-preview.9` / `4654c40468d8` | Subscriber saw `y = ×` during stroke 6; OCR and canvas revision 20. [Run](https://github.com/clingto7/InkMate/actions/runs/48762770373/job/149906816586) |
| Ubuntu ARM64 | Ubuntu 24.04, arm64, glibc 2.39 | `0.1.0-preview.9` / `4654c40468d8` | Subscriber saw `y = ×` during stroke 6; OCR and canvas revision 20. [Run](https://github.com/clingto7/InkMate/actions/runs/48762770373/job/149906817214) |

These records establish package installation and simulated application input on hosted systems. They do not establish physical stylus compatibility, pressure or tilt fidelity, eraser behavior, mapping, or board-button behavior.

## Observed device input records

The project records prototype-era observed handwriting with the XPPen Deco 01 V3 on Mac in [ADR-0002](../adr/0002-desktop-input.md). That establishes the earlier handwriting interaction, but it does not identify a tag-specific package, OS build, driver version, or per-capability results for pressure, tilt, eraser, mapping, and buttons. It must not be presented as validation of this tagged release. Hosted macOS and Windows validation above uses simulated strokes and is not a physical-device test.

For a release-specific device record, test the installed tagged package and note the exact OS/build, computer architecture, tablet model, driver and version, mapping, pen position, pressure, tilt, eraser, and buttons actually observed. Until such a record is added, those tag-specific hardware capabilities remain unverified for all five targets.
