<h1 align="center">Wallpaper Engine UKUI</h1>

<p align="center">
  <strong>让 Wallpaper Engine 动态壁纸在 UKUI / 麒麟桌面上真正动起来。</strong><br>
  面向麒麟 V10 SP1 / UKUI · 动态壁纸铺满桌面 · 保留图标与右键菜单 · 退出自动恢复
</p>

<p align="center">
  <a href="https://github.com/aniuzhong/wallpaper-engine-ukui/releases/latest">
    <img src="https://img.shields.io/github/v/release/aniuzhong/wallpaper-engine-ukui?label=release" alt="最新版本">
  </a>
  <img src="https://img.shields.io/badge/platform-UKUI%20%7C%20Kylin%20V10-2f6f4e" alt="支持平台">
  <img src="https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&amp;logoColor=white" alt="C++20">
  <a href="LICENSE">
    <img src="https://img.shields.io/badge/license-GPL--3.0-blue" alt="GPL-3.0">
  </a>
</p>

<p align="center">
  <a href="docs/sceenshot_fantasticcar.jpg">
    <img src="docs/sceenshot_fantasticcar.jpg" alt="UKUI 桌面上的动态星空壁纸，桌面图标和右键菜单正常显示" width="860">
  </a><br>
  <sub>UKUI + linux-wallpaperengine 实际运行效果：动态壁纸、桌面图标、右键菜单共存。</sub>
</p>

## 这是什么？

**wallpaper-engine-ukui 是 [linux-wallpaperengine](https://github.com/aniuzhong/linux-wallpaperengine) 的 UKUI / 麒麟桌面适配层。**

UKUI 的 KWin 不会在透明桌面下显示引擎的 root pixmap，所以直接运行引擎往往只能看到黑屏。本项目用一个前台管理器加 `LD_PRELOAD` shim 解决这个问题：

- 把引擎窗口固定到桌面层，让动态壁纸铺满桌面；
- 让 `peony-qt-desktop` 的壁纸 pixmap 透明，但保留图标、右键菜单、框选和拖放；
- 退出时重启干净的 peony，恢复原来的桌面。

> 它**不是守护进程**：不写 PID 文件，也不在后台维护状态。生命周期交给 systemd、shell 或桌面会话。

| 项目 | 说明 |
| --- | --- |
| **适合谁** | 麒麟 V10 SP1 / UKUI 用户；习惯命令行和 systemd；能自行准备引擎。 |
| **不需要它** | 其他桌面已经能正常显示 `linux-wallpaperengine` 画面时；本项目只处理 UKUI 的桌面层问题。 |
| **不包含** | 引擎本体、图形化壁纸浏览器和壁纸商店。 |
| **前置条件** | UKUI 会话（X11）、`peony-qt-desktop`、可用的 X11 版 `linux-wallpaperengine`。 |

> 开发和验证环境：麒麟 V10 SP1、peony 3.20.4.14、ukui-kwin 1.0.2.1。

## 快速开始

### 1. 安装管理器

Kylin V10 SP1 / amd64 可以直接安装 Release 中的 deb：

```bash
# 当前版本 v0.1.0；也可以到 Releases 页面下载最新包
wget https://github.com/aniuzhong/wallpaper-engine-ukui/releases/download/v0.1.0/wallpaper-engine-ukui_0.1.0-kylin10_amd64.deb
sudo apt install ./wallpaper-engine-ukui_0.1.0-kylin10_amd64.deb
```

安装后主要文件：

```text
/opt/wallpaper-engine-ukui/bin/wallpaper-engine-ukui
/opt/wallpaper-engine-ukui/libexec/wallpaper-engine-ukui/peony-alpha.so
```

shim 会随包安装，不需要单独处理。deb 没有把命令加入 `PATH`，下文使用完整路径；其他发行版或需要自行编译时，请见[从源码构建](#从源码构建)。

### 2. 准备引擎

本仓库**不包含** `linux-wallpaperengine`，需要先准备 X11 版可执行文件。如果已经有可用的引擎，可以直接跳到第 3 步。

- **带 `desktop-window` 后端的维护分支**：[aniuzhong/linux-wallpaperengine](https://github.com/aniuzhong/linux-wallpaperengine)
- **上游项目**：[Almamu/linux-wallpaperengine](https://github.com/Almamu/linux-wallpaperengine)

推荐使用支持 `desktop-window` 的版本；旧版引擎仍可通过 `--window` 使用。请保持引擎发布包目录结构完整：CEF 资源和引擎共享库都按可执行文件所在目录解析。

### 3. 运行

```bash
ENGINE=/path/to/linux-wallpaperengine      # 改成你的引擎路径
WEUKUI=/opt/wallpaper-engine-ukui/bin/wallpaper-engine-ukui

# 查看显示器名称，例如 DP-0 / HDMI-1
xrandr --query | grep ' connected'

# 启动：把壁纸路径换成你的
$WEUKUI --engine "$ENGINE" --screen-root DP-0 --bg /path/to/wallpaper
```

首次启动会探测引擎、停止并重启 `peony-qt-desktop`（桌面会短暂重建），通常需要几秒。启动成功后：

- 桌面显示动态壁纸，图标和右键菜单仍然可用；
- `Ctrl+C` 停止并恢复桌面；
- 如果管理器退出后桌面没有恢复，运行 `$WEUKUI --restore`。

<details>
<summary><strong>旧版引擎 / 没有 desktop-window 支持</strong></summary>

使用 `--window` 让管理器把普通窗口提升到桌面层：

```bash
$WEUKUI --engine "$ENGINE" --window 0x0x3840x2160 --bg /path/to/wallpaper
```

`--window` 的格式是 `XxYxWxH`，例如 `0x0x3840x2160`；单个窗口可以横跨多个输出。

</details>

## 从源码构建

### 依赖

| 依赖 | 要求 |
| --- | --- |
| CMake | ≥ 3.16 |
| 编译器 | GCC ≥ 10（C++20）；使用 Clang 时请确认标准库提供 `<span>`、`<ranges>` 等组件 |
| Qt | Qt 5.12 或更高的 Qt 5.x（Core、Gui、DBus、Widgets） |
| X11 | X11 开发库、`libxcb-ewmh-dev`、`pkg-config` |
| 桌面 | UKUI 会话、可用的 X11 合成器、`peony-qt-desktop` |
| 运行时 | X11 版 `linux-wallpaperengine`（本仓库不负责构建） |

在麒麟 / Debian 系发行版上安装构建依赖：

```bash
sudo apt install build-essential cmake pkg-config g++-10 \
  qtbase5-dev libx11-dev libxcb1-dev libxcb-ewmh-dev
```

### 编译与安装

```bash
cmake -B build -S . -DCMAKE_CXX_COMPILER=g++-10
cmake --build build -j"$(nproc)"
sudo cmake --install build
```

麒麟 V10 SP1 默认的 `g++` 是 9.3，不满足 C++20 要求；CMake 会检查 GCC 版本，低于 10 时直接报错。如果默认 `g++` 已是 GCC ≥ 10，可以省略 `-DCMAKE_CXX_COMPILER`。

构建产物：

```text
build/wallpaper-engine-ukui
build/peony-alpha.so
```

默认安装前缀是 `/opt/wallpaper-engine-ukui`。也可以在编译时指定默认引擎路径，省去每次传 `--engine`：

```bash
cmake -B build -S . -DCMAKE_CXX_COMPILER=g++-10 \
  -DLWE_BIN=/path/to/linux-wallpaperengine
```

需要生成发布包时，使用 `scripts/release.sh`（正式发布前需要干净的 Git 工作区和 `v<版本>` tag；本地测试可用 `ALLOW_DIRTY=1`）：

```bash
# 正式发布（需要 v<版本> tag）
./scripts/release.sh

# 本地测试
ALLOW_DIRTY=1 ./scripts/release.sh
```

## 常用用法

以下命令沿用「快速开始」中的 `$ENGINE` 和 `$WEUKUI` 变量。

### 多显示器

```bash
# 引擎支持时，为不同输出指定不同壁纸
$WEUKUI --engine "$ENGINE" \
  --screen-root DP-0 --bg /path/to/a \
  --screen-root DP-1 --bg /path/to/b

# 或者用一个窗口横跨所有输出（旧版引擎）
$WEUKUI --engine "$ENGINE" --window 0x0x7680x2160 --bg /path/to/wallpaper
```

> 引擎窗口必须覆盖所有输出。未被覆盖的屏幕会露出根窗口背景，通常是一片黑色。

### 恢复桌面

```bash
$WEUKUI --restore
```

### 只检查引擎参数

```bash
$WEUKUI --no-attach --engine "$ENGINE" -- --screen-root DP-0 --bg /path/to/wallpaper
```

`--no-attach` 只启动引擎，不接触 X11 / peony，适合检查引擎参数或做初步排障。

### 管理器选项

| 选项 | 说明 |
| --- | --- |
| `--engine PATH` | 引擎可执行文件或发布包目录；也可用 `$LWE_BIN` 或编译时默认路径。 |
| `--no-attach` | 跳过 X11 预检和桌面挂接（测试 / 调试用）。 |
| `--restore` | 恢复干净的 `peony-qt-desktop` 后退出。 |
| `--ready-timeout SEC` | 首帧超时，默认 60 秒，范围 1–3600。 |
| `-h`, `--help` | 显示帮助。 |
| `--version` | 显示版本。 |

引擎查找顺序：`--engine` → `$LWE_BIN` → 编译时 `-DLWE_BIN` → `PATH`。

管理器只解析自己的选项；遇到第一个未知参数后，其余参数原样传给引擎。因此管理器选项要放在引擎参数之前，与管理器选项重名的引擎参数请放在 `--` 之后：

```bash
$WEUKUI --engine "$ENGINE" -- --screen-root DP-0 --bg /path/to/wallpaper
```

## 自动启动（systemd 用户服务）

保存为 `~/.config/systemd/user/wallpaper-engine-ukui.service`：

```ini
[Unit]
Description=Wallpaper Engine UKUI 管理程序
PartOf=graphical-session.target
After=graphical-session.target

[Service]
Type=simple
Environment=LWE_BIN=/path/to/linux-wallpaperengine
ExecStart=/opt/wallpaper-engine-ukui/bin/wallpaper-engine-ukui --screen-root DP-0 \
  --bg /path/to/wallpaper --scaling fill --fps 30 --silent
ExecStopPost=/opt/wallpaper-engine-ukui/bin/wallpaper-engine-ukui --restore
Restart=on-failure
RestartSec=2
KillMode=mixed
TimeoutStopSec=15

[Install]
WantedBy=graphical-session.target
```

然后启用：

```bash
systemctl --user daemon-reload
systemctl --user enable --now wallpaper-engine-ukui.service
systemctl --user status wallpaper-engine-ukui.service
```

请确保用户级 systemd 管理器能获取会话中的 `DISPLAY`、`XAUTHORITY` 和 `DBUS_SESSION_BUS_ADDRESS`。

## 工作原理

UKUI 的 KWin 不会在透明桌面下显示引擎的 root pixmap，因此需要一个真正的 X11 桌面窗口：

```text
┌──────────────────────────────┐
│   图标 / 右键菜单 (peony)      │  ← 保持可交互
├──────────────────────────────┤
│   引擎窗口 (动态壁纸画面)       │  ← 桌面层 + BELOW
└──────────────────────────────┘
```

启动时，管理器会：

1. 启动 `linux-wallpaperengine`，等待首帧就绪标记或旧版窗口出现。
2. 把引擎窗口提升为桌面窗口（`DESKTOP` + `BELOW`）。
3. 停止原有 `peony-qt-desktop`，注入 shim 后重新启动它。
4. shim 把壁纸 pixmap 替换为透明，图标和菜单仍然正常工作。
5. 轮询 `_NET_SHOWING_DESKTOP`，在“显示桌面”时调整桌面壳层级。
6. 退出时停止注入的 peony，并启动一个干净的 `peony-qt-desktop`。

<details>
<summary><strong>技术细节：窗口属性、引擎探测与挂接流程</strong></summary>

**窗口层**

- 引擎窗口设置 `_NET_WM_WINDOW_TYPE_DESKTOP` 和 `_NET_WM_STATE_BELOW`。
- `peony-qt-desktop` 的类型改为 `NORMAL`，置于 `BELOW` 层；shim 把壁纸 pixmap 替换为透明。
- 图标和普通窗口在两者之上合成，因此桌面交互不受影响。

**引擎兼容**

- 引擎支持 `desktop-window` 时，使用 `--screen-root` / `--screen-span` 会自动选择该后端。
- 旧版引擎仍可用 `--window`，管理器会把它的普通窗口提升到桌面层。
- 未显式指定 `--x11-presentation` 时，缺少 `desktop-window` 支持的引擎使用 `--screen-root` 会被拒绝，并提示改用 `--window`。
- 显式传入 `--x11-presentation` 时按原值透传；如果引擎不支持该参数，程序会报错。调试时可以显式指定，不过在 UKUI 下显式使用 `root-pixmap` 通常看不到桌面。
- 管理器会读取一次引擎的 `--help` 输出探测能力。

**挂接流程**

1. 等待引擎可挂接：`desktop-window` 引擎等待就绪标记；旧版 `--window` 引擎在窗口出现时先提升，窗口稳定后视为就绪。
2. 将引擎窗口提升到桌面层：`_NET_WM_WINDOW_TYPE_DESKTOP`、`_NET_WM_STATE_BELOW`、`SKIP_TASKBAR/SKIP_PAGER`，并设置 `InputHint=False`。
3. 准备并注入桌面壳：捕获当前会话环境、暂存 shim、读取壁纸路径；如果可用，调用 `org.gnome.SessionManager.stopModule("peony-desktop.desktop")`，停止现有 peony（SIGTERM，3 秒后仍未退出则 SIGKILL），并清理 `/tmp/qtsingleapp-peonyq*`。
4. 启动注入了 shim 的 `peony-qt-desktop`，等待 shim 出现在 `/proc/<pid>/maps`；如果已知壁纸路径，再等待日志中出现“壁纸 pixmap 已替换为透明”。
5. 将引擎窗口和桌面壳设为所有桌面，并轮询 `_NET_SHOWING_DESKTOP`，在 show-desktop 模式下切换桌面壳的层级。
6. 退出时停止注入的桌面壳，启动并验证一个干净的 `peony-qt-desktop`。

启动桌面壳时使用捕获到的会话环境，并去掉 `LD_PRELOAD`；只有最终 exec 的 peony 会加载 shim。如果没有正在运行的干净 peony，则补上 UKUI 默认值：`QT_QPA_PLATFORMTHEME=ukui`、`QT_QPA_PLATFORM=xcb`、`XDG_CURRENT_DESKTOP=UKUI`、`XDG_SESSION_DESKTOP=ukui`、`DESKTOP_SESSION=ukui`。

</details>

<details>
<summary><strong>技术细节：鼠标、显示桌面、日志与退出码</strong></summary>

**鼠标与桌面状态**

- 在桌面空白处按下左键时开始转发，松开事件也会被复制，二者都通过 `XSendEvent` 发给引擎。peony 仍会收到原始事件，因此图标点击、菜单、选择、拖放和框选不受影响。
- 只有空白桌面的左键事件会转发；右键、中键和滚轮不转发。点击位置不在引擎窗口覆盖的输出内时会被忽略；光标位置由 GLFW 通过 `XQueryPointer` 轮询。需要完全禁用鼠标交互时，可使用引擎的 `--disable-mouse`。
- 引擎窗口和桌面壳窗口都使用 `_NET_WM_DESKTOP=0xFFFFFFFF`（显示在所有桌面）。
- 程序每 100 毫秒轮询一次 `_NET_SHOWING_DESKTOP`。show-desktop 期间桌面壳设为 `ABOVE` 并移除 `BELOW`；退出后恢复 `BELOW`。每个轮询周期只做一次状态变更，避免 KWin 丢弃连续请求。
- 桌面壳窗口通过注入的 peony PID 定位，并要求面积至少为虚拟桌面的 1/8；菜单和对话框会被忽略。

**就绪判断**

- 首帧就绪通常通过 `$XDG_RUNTIME_DIR/wallpaperengine.ready` 判断；如果未设置 `XDG_RUNTIME_DIR`，则使用系统临时目录。
- 启动引擎前会删除旧标记。程序不会自行注入 `--screenshot`，调用方传入的截图参数会原样透传。
- 没有就绪标记的旧版 `--window` 引擎会回退到观察已映射窗口。

**日志**

- shim 日志：`$XDG_DATA_HOME/wallpaper-engine-ukui/peony-alpha.log`（默认 `~/.local/share/wallpaper-engine-ukui/peony-alpha.log`）。
- peony 自身的 stdout/stderr 会追加写入同目录下的 `peony-desktop.log`，避免脱离管理程序后继续向终端输出。
- 暂存的 shim 通常与日志放在同一目录；如果该路径包含空白或 `:`，会改用临时目录，避免 `LD_PRELOAD` 被错误拆分。

**退出码与信号**

| 退出码 | 含义 |
| --- | --- |
| 引擎自身状态 | 引擎正常退出时的状态码 |
| `128 + 信号编号` | 引擎崩溃 |
| `124` | 首帧超时 |
| `1` | 预检或挂接失败 |
| `2` | 用法错误 |

`SIGINT`、`SIGTERM`、`SIGHUP`、`SIGQUIT` 会转发到引擎进程组；再次收到信号会强制发送 `SIGKILL`。程序没有单实例锁，调用方需要自行保证串行运行。

</details>

## 排障与已知限制

| 现象 | 原因 / 处理 |
| --- | --- |
| 启动后桌面全黑 | 先用 `--no-attach` 确认引擎能出画面；若引擎不支持 `desktop-window` 却使用了 `--screen-root`，改用 `--window`，或换用支持 `desktop-window` 的引擎。 |
| 启动即报错：找不到引擎 | 用 `--engine` 或 `$LWE_BIN` 指向可执行文件，或把它加入 `PATH`。 |
| 提示没有运行中的合成器 | 在 UKUI 设置中开启 KWin 桌面特效 / 合成。 |
| 有画面，但图标 / 右键菜单异常 | 查看 `~/.local/share/wallpaper-engine-ukui/peony-alpha.log` 和 `peony-desktop.log`，确认 peony 已正常启动。 |
| 停止后桌面没有恢复 | 运行 `/opt/wallpaper-engine-ukui/bin/wallpaper-engine-ukui --restore`。使用 systemd 时，`ExecStopPost` 会自动兜底。 |
| 纯色背景没有透明 | shim 只替换壁纸 pixmap；请改用图片壁纸。 |
| 注销后 peony 不再受会话管理器监管 | 挂接后 `stopModule` 已移除监管；注销并重新登录即可恢复。 |

其他已知限制：

- 本程序不会把 `--screen-root` 拆成逐屏窗口。为每个屏幕设置不同壁纸时，请向引擎传入多组 `--screen-root ... --bg ...`（如果引擎支持），或为每个屏幕分别运行一个管理程序。
- 不支持 `--x11-presentation` 的旧版引擎无法在 UKUI 上使用 `--screen-root`；请改用 `--window` 或升级引擎。
- 对管理程序执行 `SIGKILL` 后无法自动恢复 peony。请使用 systemd 配置中的 `ExecStopPost=... --restore`，或手动运行 `--restore`。
- 管理器没有单实例锁；调用方需要避免同时启动多个实例。

遇到其他问题时，欢迎带上 Kylin 版本、引擎版本、`xrandr --query` 输出和相关日志[提交 Issue](https://github.com/aniuzhong/wallpaper-engine-ukui/issues)。

## 许可证

本项目以 [GPL-3.0](LICENSE) 发布，与 linux-wallpaperengine 使用相同的许可证。

---

如果这个项目让你的桌面动了起来，欢迎 **[Star ⭐](https://github.com/aniuzhong/wallpaper-engine-ukui)**。这也能让更多麒麟 / UKUI 用户找到它。
