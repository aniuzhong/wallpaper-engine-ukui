# Wallpaper Engine UKUI

面向 UKUI/麒麟桌面的 [linux-wallpaperengine](https://github.com/aniuzhong/linux-wallpaperengine) 前台管理程序。它负责启动引擎、等待首帧或窗口就绪、通过 `LD_PRELOAD` 拦截层（shim）让 `peony-qt-desktop` 透明，并在退出时恢复干净的桌面。

程序不是守护进程，不写 PID 文件，也不在后台维护内部状态；生命周期由 systemd、shell 或桌面会话负责管理。

## 工作原理

UKUI 的 KWin 不会在透明桌面下显示引擎的 root pixmap，因此需要一个真正的 X11 桌面窗口：

- 引擎窗口：`_NET_WM_WINDOW_TYPE_DESKTOP` + `_NET_WM_STATE_BELOW`；
- `peony-qt-desktop`：类型改为 `NORMAL`、置于 `BELOW` 层，并由 shim 将壁纸 pixmap 替换为透明；
- 图标和普通窗口在引擎窗口之上合成。

当引擎支持 `desktop-window` X11 后端时，使用 `--screen-root` / `--screen-span` 会自动选用该后端。旧版 `--window` 引擎仍可使用：管理程序会把它的窗口提升到桌面层。在未显式指定 `--x11-presentation` 时，缺少 `desktop-window` 支持的引擎使用 `--screen-root` 会被拒绝，并提示改用 `--window`。

显式传入 `--x11-presentation` 时按原值透传；但如果引擎不支持该参数，程序会报错。调试时可以显式指定 presentation，不过在 UKUI 下显式使用 `root-pixmap` 通常看不到桌面。

## 环境要求

- CMake >= 3.16
- GCC >= 10（C++20）；实际编译仍需要可用的 C++20 标准库
- Qt 5.12 或更新版本的 Core、Gui、DBus、Widgets 模块
- X11 和 `libxcb-ewmh-dev`
- UKUI 会话和可用的 X11 合成器
- `peony-qt-desktop` 可执行文件
- X11 版本的 `linux-wallpaperengine`（运行时依赖，本仓库不负责构建）

请保持引擎发布包的目录结构完整：CEF 资源和引擎共享库都按可执行文件所在目录解析。

## 构建

```bash
cmake -B build -S . -DCMAKE_CXX_COMPILER=g++-10
cmake --build build
```

麒麟 V10 SP1 默认的 `g++` 是 9.3，不满足 C++20 要求。CMake 会检查 GCC 版本，低于 10 时直接报错；如果默认 `g++` 已是 GCC >= 10，可以省略 `-DCMAKE_CXX_COMPILER`。使用 Clang 等其他工具链时，请自行确认标准库提供 `<span>`、`<ranges>` 等 C++20 组件。

构建产物：

```text
build/wallpaper-engine-ukui
build/peony-alpha.so
```

默认安装前缀为 `/opt/wallpaper-engine-ukui`。发布包由 `scripts/release.sh` 生成。

可选：在编译时指定默认引擎路径。

```bash
cmake -B build -S . -DCMAKE_CXX_COMPILER=g++-10 \
  -DLWE_BIN=/path/to/linux-wallpaperengine
```

## 用法

```bash
export LWE_BIN=/path/to/linux-wallpaperengine

# 推荐：引擎支持 desktop-window 时，由管理程序自动选择。
./build/wallpaper-engine-ukui --screen-root DP-0 --bg /path/to/wallpaper

# 旧版引擎：使用 --window，由管理程序提升窗口。
./build/wallpaper-engine-ukui --window 0x0x3840x2160 \
  --bg /path/to/wallpaper --scaling fill --fps 30 --silent
```

使用 `--screen-root` / `--screen-span` 时通常不需要手动传入 `--x11-presentation`。管理程序会探测引擎能力并自动选择 `desktop-window`。

单个 `--window` 可以横跨多个输出，例如两块 3840x2160 屏幕可写成 `0x0x7680x2160`。

```text
wallpaper-engine-ukui [选项] [--] [引擎参数...]

  --engine PATH        引擎可执行文件或发布包目录
  --no-attach          跳过 X11 预检和桌面挂接
  --restore            恢复干净的 peony 桌面后退出
  --ready-timeout SEC  首帧超时（默认 60 秒）
  -h, --help           显示帮助
  --version            显示版本
```

引擎查找顺序：`--engine` → `$LWE_BIN` → 编译时默认路径 → `PATH`。其余参数会传给引擎；与管理程序选项冲突的参数请放在 `--` 之后。

管理程序会读取一次引擎的 `--help` 输出探测能力。默认情况下（未显式指定 `--x11-presentation`），缺少 `desktop-window` 支持的引擎不能使用 `--screen-root`；请改用 `--window`，或升级引擎。

首帧就绪通常通过 `$XDG_RUNTIME_DIR/wallpaperengine.ready` 判断；如果未设置 `XDG_RUNTIME_DIR`，则使用系统临时目录。启动引擎前会删除旧标记。程序不会自行注入 `--screenshot`，调用方传入的截图参数会原样透传。没有就绪标记的旧版 `--window` 引擎会回退到观察已映射窗口。

退出码：引擎自身状态；引擎崩溃为 `128 + 信号编号`；首帧超时为 `124`；预检或挂接失败为 `1`；用法错误为 `2`。`SIGINT`、`SIGTERM`、`SIGHUP`、`SIGQUIT` 会转发到引擎进程组；再次收到信号会强制发送 `SIGKILL`。程序没有单实例锁，调用方需要自行保证串行运行。

## 挂接流程

1. 等待引擎可挂接。原生 `desktop-window` 引擎等待就绪标记；旧版 `--window` 引擎在窗口出现时先提升，窗口稳定后视为就绪。
2. 将引擎窗口提升到桌面层：`_NET_WM_WINDOW_TYPE_DESKTOP`、`_NET_WM_STATE_BELOW`、`SKIP_TASKBAR/SKIP_PAGER`，并设置 `InputHint=False`。
3. 准备并注入桌面壳：捕获当前会话环境、暂存 shim、读取壁纸路径；如果可用，调用 `org.gnome.SessionManager.stopModule("peony-desktop.desktop")`，停止现有 peony（SIGTERM，3 秒后仍未退出则 SIGKILL），并清理 `/tmp/qtsingleapp-peonyq*`。
4. 启动注入了 shim 的 `peony-qt-desktop`，等待 shim 出现在 `/proc/<pid>/maps`；如果已知壁纸路径，再等待日志中出现 `壁纸 pixmap 已替换为透明`。
5. 将引擎窗口和桌面壳设为所有桌面，并轮询 `_NET_SHOWING_DESKTOP`，在 show-desktop 模式下切换桌面壳的层级。
6. 退出时停止注入的桌面壳，启动并验证一个干净的 `peony-qt-desktop`。

启动桌面壳时使用捕获到的会话环境，并去掉 `LD_PRELOAD`；只有最终 exec 的 peony 会加载 shim。如果没有正在运行的干净 peony，则补上 UKUI 默认值：`QT_QPA_PLATFORMTHEME=ukui`、`QT_QPA_PLATFORM=xcb`、`XDG_CURRENT_DESKTOP=UKUI`、`XDG_SESSION_DESKTOP=ukui`、`DESKTOP_SESSION=ukui`。

## 鼠标与桌面状态

- 在桌面空白处按下左键时开始转发，松开事件也会被复制，二者都通过 `XSendEvent` 发给引擎。peony 仍会收到原始事件，因此图标点击、菜单、选择、拖放和框选不受影响。
- 只有空白桌面的左键事件会转发；右键、中键和滚轮不转发。点击位置不在引擎窗口覆盖的输出内时会被忽略；光标位置由 GLFW 通过 `XQueryPointer` 轮询。需要完全禁用鼠标交互时，可使用引擎的 `--disable-mouse`。
- 引擎窗口和桌面壳窗口都使用 `_NET_WM_DESKTOP=0xFFFFFFFF`（显示在所有桌面）。
- 程序每 100 毫秒轮询一次 `_NET_SHOWING_DESKTOP`。show-desktop 期间桌面壳设为 `ABOVE` 并移除 `BELOW`；退出后恢复 `BELOW`。每个轮询周期只做一次状态变更，避免 KWin 丢弃连续请求。
- 桌面壳窗口通过注入的 peony PID 定位，并要求面积至少为虚拟桌面的 1/8；菜单和对话框会被忽略。

## 日志

- shim 日志：`$XDG_DATA_HOME/wallpaper-engine-ukui/peony-alpha.log`（默认 `~/.local/share/wallpaper-engine-ukui/peony-alpha.log`）。
- peony 自身的 stdout/stderr 会追加写入同目录下的 `peony-desktop.log`，避免脱离管理程序后继续向终端输出。
- 暂存的 shim 通常与日志放在同一目录；如果该路径包含空白或 `:`，会改用临时目录，避免 `LD_PRELOAD` 被错误拆分。

## systemd（用户级）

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

请确保用户级 systemd 管理器能获取会话中的 `DISPLAY`、`XAUTHORITY` 和 `DBUS_SESSION_BUS_ADDRESS`。

## 测试

手动运行契约测试：

```bash
./tests/run.sh ./build/wallpaper-engine-ukui
```

契约测试使用模拟引擎并带上 `--no-attach`，不会接触 X11 或 peony。测试覆盖引擎能力探测、自动选择 `desktop-window`、显式 presentation、旧版 `--window` 回退、首帧超时、退出码传递、崩溃退出码和 SIGTERM 转发。

实机测试会临时停止真实桌面，需要显式启用：

```bash
LWE_TEST_ATTACH=1 ./tests/attach-live.sh \
  ./build/wallpaper-engine-ukui \
  /path/to/linux-wallpaperengine \
  /path/to/wallpaper \
  DP-0
```

该脚本固定使用 `--screen-root`，只适用于支持 `desktop-window` 的引擎；旧版 `--window` 引擎请手动运行管理程序验证。

## 已知限制

- peony 的纯色背景不会被透明化；shim 只替换壁纸 pixmap，请使用图片壁纸。
- 在 NVIDIA 显卡上，引擎的 `--screen-root` 视频路径可能遇到 `libmpv`/vdpau 的 GL 互操作问题；播放视频时请改用 `--window`。
- 不支持 `--x11-presentation` 的旧版引擎无法在 UKUI 上使用 `--screen-root`；请改用 `--window` 或升级引擎。
- 引擎窗口必须覆盖所有输出。shim 会让整个 peony 桌面透明，因此未被引擎覆盖的输出会露出根窗口背景，通常是一片黑色。
- 本程序不会把 `--screen-root` 拆成逐屏窗口。为每个屏幕设置不同壁纸时，请向引擎传入多组 `--screen-root ... --bg ...`（如果引擎支持），或为每个屏幕分别运行一个管理程序。
- 挂接完成后，会话管理器不再监管桌面壳（`stopModule` 已将其移除）。注销并重新登录即可恢复正常监管。
- 对管理程序执行 `SIGKILL` 后无法恢复 peony。请使用 systemd 配置中的 `ExecStopPost=... --restore`。
