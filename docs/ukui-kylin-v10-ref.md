# 麒麟 V10 SP1 UKUI 开发参考

- [麒麟 V10 SP1 UKUI 开发参考](#麒麟-v10-sp1-ukui-开发参考)
  - [相关组件与源码参考](#相关组件与源码参考)
  - [源码中已核实的关键点](#源码中已核实的关键点)
    - [peony `upstream/3.20.4.14`](#peony-upstream320414)
    - [ukui-kwin `upstream/1.0.2kylin6`](#ukui-kwin-upstream102kylin6)
    - [ukui-session-manager `upstream/3.1.1.10`](#ukui-session-manager-upstream31110)
  - [复核命令](#复核命令)
  - [非 UKUI、但与本仓库运行相关的包](#非-ukui但与本仓库运行相关的包)

## 相关组件与源码参考

| 组件 | 本机版本 | 仓库 | 推荐 ref | 与本仓库的关系 / 置信度 |
|---|---|---|---|---|
| peony | 3.20.4.14-0k2.8 | `gitee.com/openkylin/peony` | `upstream/3.20.4.14` | 桌面壳、壁纸 pixmap、单实例；**高**（tag 与包版本同基，关键 ABI/行为已对照本机二进制） |
| ukui-kwin | 1.0.2.1-0k0.11 | `gitee.com/openkylin/ukui-kwin` | `upstream/1.0.2kylin6` | DESKTOP 窗口不透明合成、显示桌面；**中**（公开仓库唯一的 1.0.x upstream tag，版本不完全相同） |
| ukui-session-manager | 3.1.1.10-0k0.14 | `gitee.com/openkylin/ukui-session-manager` | `upstream/3.1.1.10` | `stopModule("peony-desktop.desktop")`；**高**（版本精确，语义已确认） |

`qt5-ukui-platformtheme` 只影响 peony 的 Qt 主题；本仓库只设置
`QT_QPA_PLATFORMTHEME=ukui`，不链接其内部。需要时可用 `upstream/3.22.0.0`
（本机 3.14.2.31，非精确对应，仅作行为参考）。

## 源码中已核实的关键点

### peony `upstream/3.20.4.14`

- **桌面窗口类型**：`peony-qt-desktop/desktopbackgroundwindow.cpp:25-29`
  设置 `WA_X11NetWmWindowTypeDesktop`、`WA_TranslucentBackground`、
  `NET::Desktop` 和 `SkipTaskbar|SkipPager|SkipSwitcher`。
- **壁纸加载**：`peony-qt-desktop/desktop-background-manager.cpp:89-104` 与
  `desktopbackground.cpp:139-151` 先读 `org.mate.background` 的
  `pictureFilename`（命令行键名是 `picture-filename`），失败再回退
  AccountsService 的 `BackgroundFile`，最终走 `QPixmap(path)`。
  这就是 shim 钩 `QPixmap(QString)` 和 `PEONY_ALPHA_WALLPAPER` 路径匹配的依据。
- **单实例**：`peony-qt-desktop/main.cpp:95-97` 的 id 是
  `"peony-qt-desktop" + $DISPLAY`；已有实例时直接返回 0。锁文件位于
  `/tmp/qtsingleapp-peonyq-*-lockfile`
  （`3rd-parties/qtsingleapplication/qtlocalpeer.cpp:86-107`），重启前必须清理。
- **自启动**：`data/peony-desktop.desktop` 的
  `Exec=/usr/bin/peony-qt-desktop -w -d`、`OnlyShowIn=UKUI`；本机安装在
  `/etc/xdg/autostart/peony-desktop.desktop`。
- `main.cpp:107-114` 启动完成后向 `org.gnome.SessionManager` 发送
  `startupfinished`。

注意：该 tag 内 `common.pri` 的 `VERSION = 3.2.2` 是历史遗留值，不能用来判断
tag 版本；以 tag 名/包版本为准。

### ukui-kwin `upstream/1.0.2kylin6`

- `x11client.cpp:413-416`：`isDesktop() && bit_depth == 32` 时强制
  `bit_depth = 24`，注释明确说桌面窗口按不透明处理。这是 shim 必须在 map 前把
  `_NET_WM_WINDOW_TYPE_DESKTOP` 改成 `NORMAL` 的根本原因。若 KWin 以后改掉这段，
  shim 的策略需要重新评估。
- `abstract_client.cpp:284`：显示桌面（`showingDesktop()`）时，desktop 窗口进入
  `AboveLayer`；`workspace.cpp:1437-1480` 负责切换状态并聚焦顶层 desktop。
  因此本仓库在 `_NET_SHOWING_DESKTOP` 期间把 peony 设为 `ABOVE`，退出后恢复
  `BELOW`。
- `netinfo.cpp:103-114, 230-233`：KWin 声明并维护 `_NET_SHOWING_DESKTOP`。
  本机 `xprop -root _NET_SUPPORTED` 也确认支持 `_NET_SHOWING_DESKTOP` 和
  `_NET_WM_STATE_BELOW`。

### ukui-session-manager `upstream/3.1.1.10`

- `sessionmanagercontext.cpp:185-188`：`stopModule(name)` 是 `Q_NOREPLY`，转发到
  `ModuleManager::stopProcess(name)`。
- `modulemanager.cpp:502-537`：`mNameMap` 的 key 是 desktop 文件名（含
  `.desktop`）；`stopProcess` 不做后缀补全。因此必须调用
  `stopModule("peony-desktop.desktop")`，不能传 `"peony-qt-desktop"` 或
  `"peony-desktop"`。
- 对比：`startProcess(QString name)` 会自己补 `.desktop`，`stopProcess` 不会。
  这个不对称是常见错误来源。
- 因为 `Q_NOREPLY`，调用后要等一小段时间再 SIGTERM，否则会话管理器可能还没处理完。

## 复核命令

```bash
# 本机版本
dpkg-query -W -f='${Package} ${Version}\n' \
  peony ukui-kwin ukui-session-manager qt5-ukui-platformtheme

# ref 是否存在
git ls-remote --tags https://gitee.com/openkylin/peony.git refs/tags/upstream/3.20.4.14
git ls-remote --tags https://gitee.com/openkylin/ukui-kwin.git refs/tags/upstream/1.0.2kylin6
git ls-remote --tags https://gitee.com/openkylin/ukui-session-manager.git refs/tags/upstream/3.1.1.10

# peony 源码关键行
git clone --depth 1 -b upstream/3.20.4.14 https://gitee.com/openkylin/peony.git
grep -n 'WA_X11NetWmWindowTypeDesktop\|WA_TranslucentBackground' \
  peony/peony-qt-desktop/desktopbackgroundwindow.cpp
grep -n 'QPixmap(defaultBg)\|pictureFilename' \
  peony/peony-qt-desktop/desktop-background-manager.cpp

# shim 依赖的本机 ABI
nm -D /usr/bin/peony-qt-desktop | grep QPixmapC1ERK7QString

# 运行期属性
xprop -root _NET_SUPPORTED | tr ',' '\n' | \
  grep -E '_NET_SHOWING_DESKTOP|_NET_WM_STATE_BELOW'
gdbus call --session --dest org.ukui.KWin --object-path /Compositor \
  --method org.freedesktop.DBus.Properties.Get org.ukui.kwin.Compositing active
```

## 非 UKUI、但与本仓库运行相关的包

- `mate-desktop-common`：提供 `org.mate.background` schema；本仓库的
  `gsettings get org.mate.background picture-filename` 依赖它。精简系统若缺该
  schema，会退回 AccountsService 背景目录。
- `accountsservice`：提供 `org.freedesktop.Accounts` 的 `BackgroundFile` 和
  `/var/lib/AccountsService/backgrounds/`，是 peony 的壁纸回退路径。
- `ubuntukylin-wallpapers`：提供 `/usr/share/backgrounds/*` 默认图；shim 已把
  该目录整体视为壁纸路径。
