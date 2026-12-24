# <img src="src/assets/cangaroo.png" width="48" height="48"> CANgaroo-jl

**SJTU RoboMaster 交龙战队基于 [`Schildkroet/CANgaroo`](https://github.com/Schildkroet/CANgaroo) 维护的 Windows CAN / CAN-FD 上位机，面向 candleLight（`gs_usb`）适配器，没有 DBC 也能直接画波形、抓触发和看电机反馈。**

> 📘 **完整手册**：见 [**《CANgaroo-jl 使用指南》**](docs/user_guide.md)，软件内按 `F1`（**帮助 → 使用指南...**）也可随时查看。

## 🚀 快速开始（3 步上手）

1. 到 [Releases 页面](https://github.com/SJTU-RoboMaster-Team/CANgaroo-jl/releases) 下载 `CANgaroo-<version>-windows-x64.zip`，解压后直接运行 `cangaroo.exe`。
2. 插上刷好 candleLight / `gs_usb` 固件的 USB-CAN 适配器；如果在 **测量 → 硬件设备...** 中未识别，用 [Zadig](https://zadig.akeo.ie/) 将设备驱动替换为 **WinUSB**（常见 VID/PID 为 `1d50:606f`）后重插。
3. 按 `F5` 启动测量，勾选通道并设置波特率（RoboMaster 常用 `1000000 bit/s`）即可开始抓包。软件默认英文，可在 **File → Settings... → Language** 切到简体中文（即时生效）。

![CANgaroo-jl 主界面](docs/view.png)

## 🔩 支持的硬件

| 硬件类型 | 系统 | 说明 |
| :--- | :---: | :--- |
| **candleLight / CANable / CANnectivity** | Windows x64 | 基于 WinUSB 的 `gs_usb` 适配器（STM32 candleLight、CANable、MKS CANable、CANtact、CANnectivity 等），支持多通道、CAN-FD 与固件版本读取 |

当前仅支持 Windows + WinUSB `gs_usb` 设备（不包含 SocketCAN、SLCAN、Vector、PEAK、Kvaser 驱动及 Linux 构建）。

## ⚙️ 主要功能

* **实时抓包与过滤（Trace 视图）**：支持经典 CAN 与 CAN-FD（最高 64 字节），可在「聚合视图」与「滚动日志」间切换；支持绝对 / UTC / 相对 / 增量时间戳，按 ID、名称、正则、方向与通道过滤，右键任意帧可直接建立触发规则。
* **无 DBC 波形与信号监控（Graph 视图）**：支持时序波形、散点图、文本与仪表盘视图，带双游标测 `Δt`、`1/|Δt|` 与 `Δy`；右侧 **表达式** 面板可直接按 CAN ID 写单帧公式（如 `f32(0)`、`i16be(2) * 0.1`、`u16be(0) * 360.0 / 8192.0`、`bit(7, 0)`），提供自动补全、快捷按钮与 `?` 模板菜单；**信号** 面板汇总总线负载、电机内置信号与已加载的 `.dbc` 信号。
* **触发捕获**：在 **Trace → 触发捕获...** 中设置规则（表达式阈值、帧/字节掩码、看门狗丢帧超时、硬件总线错误帧或 DBC 信号阈值），命中后自动保存触发前 N 秒 + 触发后 M 秒的报文片段，并在 Graph 时间轴上标出触发线。
* **单帧发送与多任务生成器**：**报文视图**默认停靠在 Trace 页签右下角，选好通道即可单发或按周期（1–100000 ms）发送，编辑字节立即生效；**生成器视图**支持免 DBC 手工添加多路周期任务，带数据预览、双击编辑与右键单发/启停/复制/删除，选中任务会同步载入同页签的报文视图。
* **电机状态监控（电机视图）**：按 `Ctrl+Shift+M` 打开，内置解码 DJI M3508 / M2006 / GM6020 与达妙 DM（MIT 模式，Pmax/Vmax/Tmax 可配）反馈帧，一屏显示角度、转速、电流/转矩、温度与在线状态；启用后自动生成内置 DBC 供 Trace 展开与 Graph 画曲线，也可点 **导出 DBC...** 保存为文件。详见 [docs/motor_protocols.md](docs/motor_protocols.md)。
* **连续录制、导出与离线回放**：**Trace** 菜单提供内存缓冲导出（**导出当前缓冲...**）与无内存上限分卷录制（**实时录制到文件** `Ctrl+R`）；**回放视图**支持导入 CSV、Vector ASC 与 Linux `candump` 日志，可倍速播放、单步、通道映射，或点 **载入 Trace** 离线写表达式画历史曲线；超大日志支持分段保存。
* **USB 掉线恢复与硬件诊断**：测量中 USB 线松动时顶部会弹出提示条，保留已有 Trace 与 Graph 数据；重插后点 **重新绑定并恢复** 即可继续采集。**测量 → 硬件设备...** 可查看所有通道状态、固件版本与波特率，并一键复制文本报告。
* **多标签工作区、主题与更新检测**：支持多标签页布局（`Ctrl+Shift+T` 新建、`Ctrl+W` 关闭）与 `.cangaroo` 工作区保存；默认浅色主题，可在设置中切换浅色 / 深色 / 跟随系统；内置 IBM Plex 字体（OFL 许可，见 `src/assets/fonts/OFL.txt`）与 **帮助 → 检查更新...**（GitHub API 限流时自动改用 Releases Atom 源）。

## 🌐 界面语言

* 🇺🇸 English（默认）
* 🇨🇳 简体中文

## 🛠️ 从源码构建

### 依赖

**Windows + MSYS2 UCRT64**（与 CI 一致）：

```bash
pacman -S --needed \
  mingw-w64-ucrt-x86_64-toolchain \
  mingw-w64-ucrt-x86_64-qt6 \
  mingw-w64-ucrt-x86_64-qt6-tools \
  mingw-w64-ucrt-x86_64-make \
  mingw-w64-ucrt-x86_64-ntldd
```

Qt 模块：`core gui widgets xml charts svg network`。驱动额外链接 `-lSetupApi -lOle32 -lwinusb`，无需第三方 SDK，也不依赖 Python。

### 编译

```bash
cd src
qmake6 CONFIG+=release
mingw32-make -j$(nproc)
```

产物为 `bin/cangaroo.exe`。

### 独立运行库部署

若要从资源管理器直接双击（不经过 MSYS2 终端）：

```bash
windeployqt6 --release --no-system-d3d-compiler bin/cangaroo.exe
ntldd -R bin/cangaroo.exe   # 复制未覆盖的 UCRT64 运行库到 bin/
```

CI 的 `build-windows` 作业执行同样的步骤，可参考 [`.github/workflows/cmake.yml`](.github/workflows/cmake.yml)。

### 设备驱动（WinUSB）

candleLight 设备在 Windows 上使用 WinUSB 驱动。烧录固件后如未被识别，可用 [Zadig](https://zadig.akeo.ie/) 将设备的驱动替换为 WinUSB（设备 VID/PID 为 `1d50:606f` 等 `gs_usb` 标识）。

### 运行单元测试

```bash
cd tests
qmake6
mingw32-make -j$(nproc)
```

然后逐个运行 `build/tests/*_test.exe`（`make check` 依赖 qmake 生成的 `target_wrapper.sh`，在 Windows `cmd` 下不可用）。

## 🔁 CI

* `build-windows`：MSYS2 UCRT64 上编译主程序与单元测试、跑完所有测试，并打包 `CANgaroo-<version>-windows-x64.zip`。
* `release`：仅在打 `V*` / `v*` 标签时运行，校验标签与 `src/app_common.pri` 的 `VERSION` 一致后发布草稿 Release。

## 📥 下载

发布包见当前仓库的 [Releases 页面](https://github.com/SJTU-RoboMaster-Team/CANgaroo-jl/releases)。

## 📜 致谢与许可

本软件遵循 **GNU General Public License v2.0 or later（GPLv2+）** 开源协议（见 [`LICENSE`](LICENSE)）。

* 原始作者：Hubert Denkmair `<hubert@denkmair.de>`
* 上游与历史贡献者：
  * Schildkroet（[https://github.com/Schildkroet/CANgaroo](https://github.com/Schildkroet/CANgaroo)）
  * Ethan Zonca `<e@ethanzonca.com>`
  * WeAct Studio
  * Wikilift（[https://github.com/wikilift/CANgaroo](https://github.com/wikilift/CANgaroo)）
  * Jayachandran Dharuman（[https://github.com/OpenAutoDiagLabs/cangaroo](https://github.com/OpenAutoDiagLabs/cangaroo)）
* 二次开发维护：SJTU RoboMaster 交龙战队（[https://github.com/SJTU-RoboMaster-Team/CANgaroo-jl](https://github.com/SJTU-RoboMaster-Team/CANgaroo-jl)）

## 免责声明

本软件按“现状”（AS IS）提供，不附带任何明示或暗示的担保（包括但不限于适销性、特定用途适用性及非侵权担保）。使用本软件调试硬件设备及实车总线所产生的任何风险、数据丢失或设备损坏由使用者自行承担。
