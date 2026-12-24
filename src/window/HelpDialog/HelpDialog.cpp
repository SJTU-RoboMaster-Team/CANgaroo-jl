/*
  Copyright (c) 2026 SJTU RoboMaster Team

  This file is part of cangaroo.

  cangaroo is free software: you can redistribute it and/or modify
  it under the terms of the GNU General Public License as published by
  the Free Software Foundation, either version 2 of the License, or
  (at your option) any later version.

  cangaroo is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with cangaroo.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "HelpDialog.h"

#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QEvent>
#include <QListWidget>
#include <QSplitter>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>

#include "core/ThemeManager.h"
#include "helpers/appfonts.h"
#include "helpers/translation.h"

namespace {

QVector<QPair<QString, QString>> buildChineseTopics();
QVector<QPair<QString, QString>> buildEnglishTopics();

} // namespace

HelpDialog::HelpDialog(QWidget *parent)
    : QDialog(parent)
{
    resize(860, 620);
    setMinimumSize(640, 440);

    auto *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(10, 10, 10, 10);
    mainLayout->setSpacing(8);

    auto *splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setChildrenCollapsible(false);

    _topicList = new QListWidget(splitter);
    _topicList->setMinimumWidth(185);
    _topicList->setMaximumWidth(250);

    _viewer = new QTextBrowser(splitter);
    _viewer->setOpenExternalLinks(false);
    _viewer->setFont(AppFonts::uiFont(10));

    splitter->addWidget(_topicList);
    splitter->addWidget(_viewer);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({210, 630});
    mainLayout->addWidget(splitter, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
    mainLayout->addWidget(buttons);

    connect(_topicList, &QListWidget::currentRowChanged, this, &HelpDialog::onTopicChanged);
    connect(_viewer, &QTextBrowser::anchorClicked, this, &HelpDialog::onAnchorClicked);
    connect(&ThemeManager::instance(), &ThemeManager::themeChanged, this, [this](ThemeManager::Theme) {
        applyDocumentStyle();
        onTopicChanged(_topicList->currentRow());
    });

    applyDocumentStyle();
    retranslateUi();
}

void HelpDialog::selectTopic(int index)
{
    if (_topicList && index >= 0 && index < _topicList->count())
        _topicList->setCurrentRow(index);
}

void HelpDialog::changeEvent(QEvent *event)
{
    if (event && event->type() == QEvent::LanguageChange)
        retranslateUi();
    QDialog::changeEvent(event);
}

void HelpDialog::retranslateUi()
{
    setWindowTitle(tr("CANgaroo-jl User Guide"));
    rebuildTopics();
}

void HelpDialog::applyDocumentStyle()
{
    if (!_viewer) return;
    const ThemeColors &c = ThemeManager::instance().colors();
    const QString css = QStringLiteral(
        "body { color: %1; line-height: 1.5; }"
        "h1, h2, h3 { color: %1; margin-top: 12px; margin-bottom: 6px; }"
        "code, pre { font-family: '%2'; background-color: %3; color: %1; }"
        "code { padding: 1px 4px; }"
        "pre { padding: 8px; border: 1px solid %4; }"
        "table { border-collapse: collapse; margin: 8px 0; }"
        "th, td { border: 1px solid %4; padding: 4px 8px; }"
        "th { background-color: %3; }"
        "a { color: %5; }")
        .arg(c.text.name(), AppFonts::monoFamily(), c.panel.name(), c.border.name(), c.link.name());
    _viewer->document()->setDefaultStyleSheet(css);
}

void HelpDialog::onTopicChanged(int row)
{
    if (!_viewer || row < 0 || row >= _topics.size()) return;
    _viewer->setMarkdown(_topics[row].markdown);
}

void HelpDialog::onAnchorClicked(const QUrl &url)
{
    const QString scheme = url.scheme().toLower();
    if (scheme == QLatin1String("http") || scheme == QLatin1String("https"))
        QDesktopServices::openUrl(url);
}

void HelpDialog::rebuildTopics()
{
    const int prevRow = _topicList ? qMax(0, _topicList->currentRow()) : 0;
    const bool isZh = Translation::currentLocale().startsWith(QLatin1String("zh"), Qt::CaseInsensitive);
    const auto raw = isZh ? buildChineseTopics() : buildEnglishTopics();

    _topics.clear();
    _topicList->blockSignals(true);
    _topicList->clear();
    for (const auto &entry : raw)
    {
        _topics.append(Topic{entry.first, entry.second});
        _topicList->addItem(entry.first);
    }
    _topicList->blockSignals(false);

    if (!_topics.isEmpty())
    {
        const int row = qBound(0, prevRow, static_cast<int>(_topics.size() - 1));
        _topicList->setCurrentRow(row);
        onTopicChanged(row);
    }
}

namespace {

QVector<QPair<QString, QString>> buildChineseTopics()
{
    QVector<QPair<QString, QString>> t;

    t.append({QStringLiteral("1. 连接硬件与抓包"), QStringLiteral(R"MD(
# 1. 插上硬件开始抓包

> **上手提示**：软件默认英文，可在 **File → Settings... → Language** 切到简体中文（无需重启）。没有 `.dbc` 文件也能直接用 **Graph 表达式**画曲线、用 **触发捕获**抓故障。

### 1.1 连接 candleLight 适配器（WinUSB 驱动）
1. 插上刷好 candleLight / `gs_usb` 固件的 USB-CAN 适配器（CANable、MKS CANable、CANnectivity 等）。
2. 打开 **测量 → 硬件设备...**，确认设备已出现在列表中。
3. 若列表为空，打开 [Zadig](https://zadig.akeo.ie/)，勾选 `Options → List All Devices`，选中设备（常见 VID/PID 为 `1d50:606f`），将驱动替换为 **WinUSB** 后重新拔插，再点 **测量 → 重新加载接口**。

### 1.2 配置波特率并启动测量
1. 点 **测量 → 启动测量**（`F5`）或工具栏 **启动** 按钮；首次会自动弹出配置窗口（平时可点 **测量 → 配置...** / `Ctrl+Alt+S` 打开）。
2. 勾选要用的 CAN 通道并设置波特率（RoboMaster 常用 **1000000 bit/s**；CAN-FD 需开启 FD 并设置数据波特率）。
   - 只旁听不发 ACK 时，勾选 **总线监听模式 (仅接收)**。
   - 有 `.dbc` 文件时可在此处添加，对应信号会自动出现在 Trace 和 Graph 的信号列表中。
3. 点 **确定** 开始抓包；按 `Shift+F5` 或点 **停止** 结束测量。

### 1.3 USB 意外掉线恢复
测量中若 USB 线松动，主窗口顶部会出现断开提示条。插稳后点 **重新绑定并恢复**（也可在 **测量 → 硬件设备...** 中操作），已有 Trace 记录与 Graph 波形都会保留并继续采集。
)MD")});

    t.append({QStringLiteral("2. 看包与过滤"), QStringLiteral(R"MD(
# 2. 看包与过滤（Trace 视图）

Trace 视图顶部可在两种模式间切换：
- **聚合视图**：同一 CAN ID 合并为一行，实时刷新最新字节与收发计数，适合盯住单个 ID 的字段变化。
- **滚动日志**：按时间顺序逐帧显示，适合查看事件先后、丢帧与异常帧。

### 常用操作
- **过滤**：输入 CAN ID（如 `201`）、名称或正则表达式过滤，也可按 RX/TX 方向和通道筛选。
- **时间戳**：可在绝对时间、相对时间和增量时间（相邻两帧间隔 `Δt`，如 1 kHz 对应约 `1 ms`）之间切换。
- **右键快捷建触发**：在任意帧上点右键，可直接创建：
  - **为 ID 0x... 创建表达式触发规则...**
  - **为 ID 0x... 创建帧匹配触发规则...**
  - **为 ID 0x... 创建看门狗触发（200 ms）...**
)MD")});

    t.append({QStringLiteral("3. 实时数值与画波形"), QStringLiteral(R"MD(
# 3. 实时数值与画波形（Graph 视图）

打开 **窗口 → 新建 → Graph 视图**（`Ctrl+Shift+G`）或 **窗口 → 独立 Graph 窗口**（`Ctrl+Shift+B`）。右侧默认停在 **表达式** 页，填好 CAN ID 和取值公式回车就能看实时数值、画波形；已添加的表达式会随 `.cangaroo` 工作区保存。

### 3.1 表达式语法速查
> **下标规则**：括号里填**起始字节位置（从 `0` 开始数）**，多字节类型自动往后顺延（例如 `u16(0)` 读 `data[0..1]`，`i16be(2)` 读 `data[2..3]`，`f32(4)` 读 `data[4..7]`）。字节不相邻时用 `b[]` 拼接（如 `(b[0] << 8) | b[3]`）。

| 类型 | 写法 | 说明 |
| :--- | :--- | :--- |
| 单字节 | `u8(off)` / `i8(off)` / `b[off]` | 读 `data[off]`（`0..63`） |
| 16 位整数 | `u16(off)` / `i16(off)` / `u16be(off)` / `i16be(off)` | 顺延 2 字节；`le` 小端、`be` 大端，省略默认小端 |
| 32 位整数 | `u32(off)` / `i32(off)` / `u32be(off)` / `i32be(off)` | 顺延 4 字节 |
| 浮点数 | `f32(off)` / `f32be(off)` / `f64(off)` / `f64be(off)` | IEEE-754 浮点（4 / 8 字节） |
| 位与位域 | `bit(byte, bit)` / `bits(start, len)` / `sbits(start, len)` | 单比特（0/1）、无符号/有符号小端位域 |
| 运算与函数 | `+ - * / % & | ^ << >> ~`, `abs`, `min`, `max`, `clamp`, `rad2deg`, `deg2rad`, `dlc`, `pi` | 支持括号、`0xFF`、`0b1010` |

### 3.2 大端（`be`）vs 小端（`le`）与常用公式
- **大端 `be`（高位在前）**：大疆电机以及固件手动移位打包（`buf[0]=v>>8; buf[1]=v&0xFF;`）。
- **小端 `le`（低位在前，默认）**：STM32 直接 `memcpy` 结构体或 `float` 发包。
- 若 **实时值** 跳变异常或出现 `1e-38`，切换 `le`/`be` 即可一秒辨别。
- 常用示例：大疆角度 `u16be(0) * 360.0 / 8192.0`、大疆转速 `i16be(2)`、STM32 浮点 `f32(0)` / `f32(4)`、标志位 `bit(7, 0)`。

### 3.3 双游标与「信号」页
- 点工具栏 **游标 (Δt/Δy)** 后，曲线区**左键**放游标 A，**右键或 Shift+左键**放游标 B，直接算 `Δt`、频率 `1/|Δt|` 与幅值差。
- 双击表达式行可编辑，按 `Delete` 移除，点击图例色块改颜色；**信号** 页汇总总线负载率（Bus Load）、电机视图内置信号与已加载的 `.dbc` 信号，点 **添加到 Graph** 可与表达式同图显示。
)MD")});

    t.append({QStringLiteral("4. 触发捕获"), QStringLiteral(R"MD(
# 4. 触发捕获（抓偶发故障）

打开 **Trace → 触发捕获...**（或工具栏 **触发** 按钮），软件会在内存环形缓冲中滚动保留最近几秒报文；条件命中时自动导出「触发前 N 秒 + 触发后 M 秒」切片文件，并在 Graph 时间轴上标出触发竖线。

### 4.1 触发规则类型
编辑弹窗按所选类型只显示对应字段：
- **表达式阈值（默认）**：与 Graph 共用同一套公式语法，例如 `0x201` 的 `abs(i16be(2)) > 6000`、`f32(0) > 25` 或 `bit(7, 0) == 1`。
- **帧 / 字节掩码匹配**：匹配 ID 范围，可选对单字节做 `(B[i] & mask) op value` 比较。
- **看门狗丢帧超时**：目标 ID 静默超过设定毫秒数（如 `200 ms`）时触发，专抓掉线或重启。
- **硬件总线错误帧**：控制器上报 Bus-Off / Ack / Overrun 等硬件错误时触发。
- **DBC 信号阈值（可选）**：当已加载 `.dbc` 时，可按信号名设置物理量阈值。

### 4.2 行为选项
- **单次触发（首次捕获后自动停止）**：抓到一次故障切片后自动停止，防止被后续报错刷屏。
- **冷却时间**：连续两次触发之间的最短间隔（ms），避免短时间内重复导出。
)MD")});

    t.append({QStringLiteral("5. 发包与周期任务"), QStringLiteral(R"MD(
# 5. 发包与周期任务

### 5.1 报文视图（单帧 / 周期发送）
默认位于 Trace 页签右下角（也可通过 **窗口 → 新建 → 报文视图** 打开）：
1. 选择目标 CAN 接口，填入十六进制 ID、DLC 和数据字节（空格分隔，如 `00 11 22 33`），按需勾选 `EFF`、`FD` / `BRS`。
2. 启动测量后，点 **发送** 发一帧；勾选 **周期发送** 并设置间隔（1~100000 ms）即可自动周期发送。
3. 发送过程中修改数据立即生效；停止测量、USB 掉线或关闭视图时自动停发。

### 5.2 生成器视图（多任务周期发送）
通过 **窗口 → 新建 → 生成器视图** 打开：
- 可直接手工填 ID、DLC、数据字节与周期添加多条周期发送任务，列表带 Data 预览；
- 双击某行可重新编辑，右键可单次发送、启停、复制、重命名或删除；
- 选中某条任务时会自动同步载入同页签的 **报文视图**。
)MD")});

    t.append({QStringLiteral("6. 电机状态监控"), QStringLiteral(R"MD(
# 6. 电机状态监控（电机视图）

点击 **窗口 → 新建 → 电机视图**（`Ctrl+Shift+M`）打开：
- 支持 **DJI M3508 / M2006 / GM6020** 与 **达妙 DM（MIT 模式）** 反馈帧实时解码，一屏显示角度、转速、电流/转矩、温度与在线状态（达妙按型号配置 Pmax / Vmax / Tmax）。
- 启用电机后，Trace 视图会自动展开对应信号子行，Graph 视图的 **信号 → Motor (built-in)** 可直接勾选画波形；也可点 **导出 DBC...** 保存为 `.dbc` 文件供其他工具使用。
)MD")});

    t.append({QStringLiteral("7. 录制与离线回放"), QStringLiteral(R"MD(
# 7. 长日志录制与离线回放

- **实时录制到文件（连续分卷）**：通过 **Trace → 实时录制设置...**（或工具栏 **录制** 下拉菜单）配好路径、格式（CSV / Vector ASC / Linux `candump`）和单卷大小后，按 `Ctrl+R` 或点 **Trace → 实时录制到文件** 开始持续写入文件，不受内存帧数上限限制。
- **导出当前缓冲（一次性快照）**：通过 **Trace → 导出当前缓冲...** 导出当前内存缓冲中的报文。
- **离线回放（回放视图）**：通过 **窗口 → 新建 → 回放视图** 导入 CSV / ASC / candump 后：
  - 支持播放 / 暂停 / 停止 / 单步 / 拖动进度条 / 倍速播放 / 方向过滤；
  - 点击 **载入 Trace** 可在不插硬件的情况下把历史日志送入 Trace 和 Graph，直接写表达式分析历史波形。
- **超大日志分段**：超过缓冲区上限时，软件会提示「分段保存 / 在回放窗口打开 / 仅加载前 N 帧」。
)MD")});

    t.append({QStringLiteral("8. 快捷键与常见排查"), QStringLiteral(R"MD(
# 8. 工作区、快捷键与常见报错排查

### 8.1 工作区与界面设置
- **保存工作区（`.cangaroo`）**：**文件 → 保存工作区**（`Ctrl+S`）会保存所有窗口布局、多标签页、接口配置和 Graph 表达式，下次打开直接恢复。
- **语言与主题**：点 **文件 → 设置...** 切换中/英文界面与「浅色 / 深色 / 跟随系统」主题，也可调整 **Trace 缓冲上限**。

### 8.2 常用快捷键

| 快捷键 | 功能 |
| :--- | :--- |
| `F1` | 打开本《使用指南》（**帮助 → 使用指南...**） |
| `F5` / `Shift+F5` | 启动测量 / 停止测量 |
| `Ctrl+Alt+S` | 打开测量配置（**测量 → 配置...**） |
| `Ctrl+R` | 开始 / 停止连续录制 |
| `Ctrl+Shift+T` | 新建 Trace 视图页签 |
| `Ctrl+Shift+G` / `Ctrl+Shift+B` | 新建 Graph 视图 / 打开独立 Graph 窗口 |
| `Ctrl+Shift+M` | 新建电机视图 |
| `Ctrl+W` | 关闭当前工作区标签页 |
| `Esc` | 清除 Trace 缓冲 |
| `Delete`（表达式列表内） | 移除选中的表达式 |
| Graph 游标模式 `左键` / `右键(或 Shift+左键)` | 放置游标 A / B 测 `Δt` 与 `Δy` |

### 8.3 常见报错排查
- **识别不到适配器**：确认 USB 线支持数据传输；用 Zadig 将设备驱动替换为 **WinUSB**；点 **测量 → 重新加载接口** 后到 **测量 → 硬件设备...** 检查。
- **点发送提示“接口未打开”**：需先按 `F5`（**测量 → 启动测量**），确认未勾选 **总线监听模式 (仅接收)**，并检查报文视图下拉框选中的通道是否正确。
- **表达式数值跳变异常 / 出现 `1e-38`**：优先切换大小端（`le`/`be`），再核对起始字节下标（从 `0` 开始）及有符号/无符号（`i16`/`u16`）。
- **表达式曲线一直没数据**：核对 CAN ID 与 Trace 一致（29 位 ID 需勾 **扩展帧**）、确认帧 DLC 足够长，以及复选框已勾选。
)MD")});

    return t;
}

QVector<QPair<QString, QString>> buildEnglishTopics()
{
    QVector<QPair<QString, QString>> t;

    t.append({QStringLiteral("1. Connect & Capture"), QStringLiteral(R"MD(
# 1. Connect Hardware & Start Capturing

> **Quick tip**: Switch UI language anytime in **File → Settings... → Language** (no restart required). You can plot live curves in **Graph → Expressions** and set **Trigger Capture** rules directly without a `.dbc` file.

### 1.1 Connect a candleLight Adapter (WinUSB)
1. Plug in your candleLight / `gs_usb` USB-CAN adapter (CANable, MKS CANable, CANnectivity, etc.).
2. Open **Measurement → Hardware...** to verify device detection.
3. If not listed, open [Zadig](https://zadig.akeo.ie/), enable `Options → List All Devices`, select the device (typically VID/PID `1d50:606f`), install **WinUSB**, replug, and click **Measurement → Reload Interfaces**.

### 1.2 Start Measurement
1. Click **Measurement → Start Measurement** (`F5`) or the toolbar **Start** button (or open **Measurement → Setup...** / `Ctrl+Alt+S` anytime).
2. Enable your CAN channel(s) and set the bitrate (typically **1000000 bit/s** for RoboMaster; enable FD + data bitrate for CAN-FD).
   - Enable **Bus Monitoring Mode (Listen Only)** to sniff passively without sending ACKs.
   - If your team uses a `.dbc` file, you can attach it to the network here so its signals appear in Trace and Graph.
3. Click **OK** to stream frames into Trace View. Press `Shift+F5` or **Stop** to end capture.

### 1.3 USB Disconnect Recovery
If a USB adapter unplugs during capture, a top banner appears. Reconnect the cable and click **Rebind & Resume** (also available in **Measurement → Hardware...**) to continue without losing existing Trace or Graph data.
)MD")});

    t.append({QStringLiteral("2. Trace View"), QStringLiteral(R"MD(
# 2. Inspect & Filter Frames (Trace View)

Switch between two modes from the view toolbar:
- **Aggregated**: One row per CAN ID, live-updating payload bytes and frame counters.
- **Rolling Log**: Chronological frame stream for inspecting timing, ordering, and transient errors.

### Tips
- Filter by CAN ID, message name, regex, RX/TX direction, or interface.
- Toggle timestamp display between absolute, relative, and delta (`Δt`) time.
- **Right-click any frame** to create an **Expression Trigger**, **Frame Match Trigger**, or **Watchdog Trigger** pre-filled with that CAN ID.
)MD")});

    t.append({QStringLiteral("3. Graph & Expressions"), QStringLiteral(R"MD(
# 3. Live Values & Plotting (Graph View)

Open **Window → New → Graph View** (`Ctrl+Shift+G`) or **Window → Standalone Graph** (`Ctrl+Shift+B`). The right panel opens on the **Expressions** tab: enter a CAN ID and formula, then press Enter to watch live values and plot curves. Expressions are saved with `.cangaroo` workspaces.

### 3.1 Expression Syntax
> **Byte indexing**: The argument is the **0-based starting byte offset**; multi-byte types automatically read consecutive bytes (`u16(0)` reads `data[0..1]`, `i16be(2)` reads `data[2..3]`, `f32(4)` reads `data[4..7]`). Combine non-adjacent bytes with `b[i]`, e.g. `(b[0] << 8) | b[3]`.

| Category | Syntax | Notes |
| :--- | :--- | :--- |
| Byte | `u8(off)` / `i8(off)` / `b[off]` | Byte at `data[off]` (`0..63`) |
| 16-bit int | `u16(off)` / `i16(off)` / `u16be(off)` / `i16be(off)` | 2 bytes; `le` little-endian (default), `be` big-endian |
| 32-bit int | `u32(off)` / `i32(off)` / `u32be(off)` / `i32be(off)` | 4 consecutive bytes |
| Float | `f32(off)` / `f32be(off)` / `f64(off)` / `f64be(off)` | IEEE-754 float (4 bytes) / double (8 bytes) |
| Bits | `bit(byte, bit)` / `bits(start, len)` / `sbits(start, len)` | Single bit or LE bitfield |
| Operators & math | `+ - * / % & | ^ << >> ~`, `abs`, `min`, `max`, `clamp`, `rad2deg`, `deg2rad`, `dlc`, `pi` | Supports `0xFF`, `0b1010` |

### 3.2 Endianness & Examples
- **Big-endian (`be`)**: DJI motors and manual shift packing (`buf[0]=v>>8`).
- **Little-endian (`le`, default)**: STM32 `memcpy` structs / floats. If values look nonsensical (`1e-38`), flip `le`/`be`.
- Examples: `u16be(0) * 360.0 / 8192.0` (DJI angle), `i16be(2)` (DJI RPM), `f32(0)` / `f32(4)` (STM32 floats), `bit(7, 0)` (fault flag).

### 3.3 Cursors & Signals Tab
- Enable **Cursors (Δt/Δy)**, then Left-click for Cursor A and Right/Shift-click for Cursor B.
- Double-click an expression to edit, press `Delete` to remove, click legend swatches to change colors. The **Signals** tab holds Bus Load, built-in Motor View signals, and any loaded `.dbc` signals; click **Add to Graph** to plot alongside Expressions.
)MD")});

    t.append({QStringLiteral("4. Trigger Capture"), QStringLiteral(R"MD(
# 4. Trigger Capture

Open **Trace → Trigger Capture...** (or toolbar **Trigger**) to keep the last N seconds in a RAM ring buffer and automatically save a pre+post-trigger slice when a rule fires (also marked on Graph View).

### 4.1 Rule Types
- **Expression Threshold (default)**: Uses the same formula syntax as Graph View (e.g. `0x201: abs(i16be(2)) > 6000`).
- **Frame / Byte Mask Match**: Matches ID range and optional `(B[i] & mask) op value`.
- **Watchdog Frame-Loss Timeout**: Fires when target IDs stay silent longer than the timeout.
- **HW Bus Error Frame**: Fires on controller error frames (Bus-Off, Ack, Overrun).
- **DBC Signal Threshold (optional)**: Available when a `.dbc` file is loaded.

### 4.2 Behavior Options
- **One-shot (disarm after first capture)**: Stops automatically after the first capture so repeated faults do not flood the folder.
- **Cooldown**: Minimum interval (ms) between consecutive captures.
)MD")});

    t.append({QStringLiteral("5. Transmit & Generator"), QStringLiteral(R"MD(
# 5. Message View & Generator View

- **Message View** (**Window → New → Message View**): Docked at the bottom-right of the Trace tab by default. Select interface, enter hex ID, DLC, and space-separated data bytes (`00 11 22 33`). Click **Send** or enable **Repeat** with an interval (1–100000 ms). Edits take effect immediately; sending stops automatically when measurement ends or the USB cable disconnects.
- **Generator View** (**Window → New → Generator View**): Create multiple periodic TX tasks directly from raw hex bytes without a `.dbc`. Double-click to edit; right-click to send once, start/stop, duplicate, rename, or delete. Selecting a row loads it into the **Message View** on the same tab.
)MD")});

    t.append({QStringLiteral("6. Motor View"), QStringLiteral(R"MD(
# 6. Motor View

Open **Window → New → Motor View** (`Ctrl+Shift+M`) to monitor **DJI M3508 / M2006 / GM6020** and **DAMIAO DM (MIT)** feedback frames directly (configure Damiao `Pmax` / `Vmax` / `Tmax` per motor model). Enabled motors automatically expose signals in Trace sub-rows and Graph **Signals → Motor (built-in)**, and can be saved via **Export DBC...**.
)MD")});

    t.append({QStringLiteral("7. Recording & Replay"), QStringLiteral(R"MD(
# 7. Recording, Export & Offline Replay

- **Record Live to File**: Configure path, format (CSV / Vector ASC / Linux `candump`), and split size in **Trace → Recording Settings...** (or the toolbar **Record** dropdown), then toggle **Trace → Record Live to File** (`Ctrl+R`) for lossless disk streaming without the in-memory limit.
- **Export Trace Buffer**: Use **Trace → Export Trace Buffer...** to save a one-time snapshot of the current in-memory buffer.
- **Replay View** (**Window → New → Replay View**): Import CSV / ASC / candump logs, play or step through frames, or click **Load to Trace** to inspect historical waveforms offline without hardware.
)MD")});

    t.append({QStringLiteral("8. Shortcuts & Troubleshooting"), QStringLiteral(R"MD(
# 8. Workspace, Shortcuts & Troubleshooting

Save your window layout, tabs, interface setup, and Graph expressions via **File → Save Workspace** (`Ctrl+S`). Switch language, theme (Light / Dark / System), and trace buffer limit in **File → Settings...**.

| Shortcut | Action |
| :--- | :--- |
| `F1` | Open this User Guide (**Help → User Guide...**) |
| `F5` / `Shift+F5` | Start / Stop Measurement |
| `Ctrl+Alt+S` | Measurement Setup (**Measurement → Setup...**) |
| `Ctrl+R` | Start / Stop continuous recording |
| `Ctrl+Shift+T` / `Ctrl+Shift+G` / `Ctrl+Shift+B` | New Trace / Graph View / Standalone Graph |
| `Ctrl+Shift+M` / `Ctrl+W` / `Esc` | New Motor View / Close tab / Clear Trace |
| `Delete` (in Expressions list) | Remove selected expression |
| Graph Cursors: `Left-click` / `Right or Shift+click` | Place Cursor A / B |

### Common Issues
- **Adapter not detected**: Verify data-capable USB cable, install **WinUSB** via Zadig, then click **Measurement → Reload Interfaces** and check **Measurement → Hardware...**.
- **"Interface not open" when sending**: Press `F5` (**Start Measurement**), ensure **Bus Monitoring Mode (Listen Only)** is off, and check the selected interface in Message View.
- **Jumping values / `1e-38`**: Flip endianness (`le`/`be`), verify 0-based byte offset, and check signed vs unsigned (`i16`/`u16`).
- **No points on expression curve**: Verify CAN ID (check **EFF** for 29-bit IDs), verify frame DLC covers the offset, and ensure the row is checked.
)MD")});

    return t;
}

} // namespace
