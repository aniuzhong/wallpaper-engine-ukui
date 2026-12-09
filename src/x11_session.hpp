#pragma once

#include <QtCore/QString>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include <xcb/xcb.h>
#include <xcb/xcb_ewmh.h>

// X11/EWMH 辅助:查找引擎与 peony 窗口、维护桌面层叠状态、检测合成器。
class X11Session final {
public:
    X11Session();
    ~X11Session();

    X11Session(const X11Session &) = delete;
    X11Session &operator=(const X11Session &) = delete;

    [[nodiscard]] bool valid() const;
    [[nodiscard]] const QString &error() const;
    [[nodiscard]] bool hasCompositor() const;

    // 当存在属于 pid 的已映射窗口(或回退到 WM_CLASS 为
    // linux-wallpaperengine 的窗口)时返回 true。
    [[nodiscard]] bool hasEngineWindow(qint64 pid) const;

    // 已映射引擎窗口的 X11 id;未找到时返回 XCB_NONE。
    [[nodiscard]] xcb_window_t engineWindowId(qint64 pid) const;

    // KWin 的 show-desktop 状态(_NET_SHOWING_DESKTOP)。
    [[nodiscard]] bool showingDesktop() const;

    // 覆盖至少 1/8 虚拟桌面的 peony-qt-desktop 窗口(每个输出一个);
    // 更小的菜单和对话框会被忽略。
    [[nodiscard]] std::vector<xcb_window_t>
    findPeonyDesktopWindows(qint64 pid) const;

    // 用于让壁纸 shell 在虚拟桌面和 KWin show-desktop 模式下保持可用的
    // EWMH 请求。
    void setAllDesktops(xcb_window_t window);
    void ensurePeonyShowDesktopState(xcb_window_t window, bool showing);

    // 把引擎窗口提升到桌面层:
    //   _NET_WM_WINDOW_TYPE_DESKTOP + _NET_WM_STATE_BELOW + InputHint=False
    // 带 desktop-window 后端的引擎通常已自行设置;--window 引擎需要在这里
    // 提升。操作幂等,成功返回空字符串。
    [[nodiscard]] QString promoteEngineWindowOnce(qint64 pid);

private:
    struct WindowInfo {
        xcb_window_t window = XCB_NONE;
        std::uint64_t area = 0;
    };

    enum class WmStateAction {
        Remove,
        Add,
    };

    [[nodiscard]] xcb_atom_t internAtom(const char *name) const;
    [[nodiscard]] qint64 readPid(xcb_window_t window) const;
    [[nodiscard]] QString readWmClass(xcb_window_t window) const;
    [[nodiscard]] bool windowHasType(xcb_window_t window,
                                     xcb_atom_t wanted) const;
    [[nodiscard]] bool windowHasState(xcb_window_t window,
                                      xcb_atom_t wanted) const;
    [[nodiscard]] std::optional<WindowInfo> findEngineWindow(qint64 pid) const;
    [[nodiscard]] QString setDesktopWindow(xcb_window_t window);
    void sendRootClientMessage(xcb_window_t window, xcb_atom_t type,
                               std::span<const uint32_t, 5> data);
    void sendWmState(xcb_window_t window, WmStateAction action,
                     xcb_atom_t state);

    xcb_connection_t *m_connection = nullptr;
    mutable xcb_ewmh_connection_t m_ewmh{};
    xcb_window_t m_root = XCB_NONE;
    int m_screen = 0;
    xcb_atom_t m_pidAtom = XCB_NONE;
    xcb_atom_t m_wmClassAtom = XCB_NONE;
    xcb_atom_t m_wmHintsAtom = XCB_NONE;
    QString m_error;
    bool m_ewmhReady = false;
};
