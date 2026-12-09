#include "x11_session.hpp"

#include <QtDBus/QDBusConnection>
#include <QtDBus/QDBusInterface>
#include <QtDBus/QDBusReply>
#include <QtDBus/QDBusVariant>

#include <algorithm>
#include <array>
#include <concepts>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <vector>

namespace {

constexpr int kMaxWindows = 8192;
constexpr uint32_t kAllDesktops = 0xFFFFFFFFu;
constexpr uint32_t kNetWmStateRemove = 0u;
constexpr uint32_t kNetWmStateAdd = 1u;

struct FreeDeleter {
    void operator()(void *pointer) const noexcept { std::free(pointer); }
};

template <typename T> using XcbReply = std::unique_ptr<T, FreeDeleter>;

[[nodiscard]] bool containsAtom(std::span<const xcb_atom_t> atoms,
                                xcb_atom_t wanted) {
    return std::ranges::find(atoms, wanted) != atoms.end();
}

[[nodiscard]] std::optional<std::uint64_t>
windowArea(xcb_connection_t *connection, xcb_window_t window) {
    xcb_get_geometry_cookie_t cookie = xcb_get_geometry(connection, window);
    const XcbReply<xcb_get_geometry_reply_t> geometry{
        xcb_get_geometry_reply(connection, cookie, nullptr)};
    if (!geometry) {
        return std::nullopt;
    }

    const auto area = static_cast<std::uint64_t>(geometry->width) *
                      static_cast<std::uint64_t>(geometry->height);
    if (area == 0) {
        return std::nullopt;
    }
    return area;
}

template <std::invocable<xcb_window_t> Visitor>
void forEachViewableWindow(xcb_connection_t *connection, xcb_window_t root,
                           Visitor &&visitor) {
    std::vector<xcb_window_t> pending;
    pending.push_back(root);
    int visited = 0;

    while (!pending.empty() && visited++ < kMaxWindows) {
        const xcb_window_t window = pending.back();
        pending.pop_back();

        xcb_query_tree_cookie_t treeCookie = xcb_query_tree(connection, window);
        XcbReply<xcb_query_tree_reply_t> tree{
            xcb_query_tree_reply(connection, treeCookie, nullptr)};
        if (tree) {
            const xcb_window_t *children = xcb_query_tree_children(tree.get());
            const int count = xcb_query_tree_children_length(tree.get());
            for (int i = 0; i < count; ++i) {
                pending.push_back(children[i]);
            }
        }

        if (window == root) {
            continue;
        }

        xcb_get_window_attributes_cookie_t attrCookie =
            xcb_get_window_attributes(connection, window);
        XcbReply<xcb_get_window_attributes_reply_t> attrs{
            xcb_get_window_attributes_reply(connection, attrCookie, nullptr)};
        if (!attrs || attrs->map_state != XCB_MAP_STATE_VIEWABLE) {
            continue;
        }

        visitor(window);
    }
}

} // namespace

X11Session::X11Session() {
    int screen = 0;
    m_connection = xcb_connect(nullptr, &screen);
    if (m_connection == nullptr ||
        xcb_connection_has_error(m_connection) != 0) {
        m_error = QStringLiteral("无法连接 X11 显示");
        if (m_connection != nullptr) {
            xcb_disconnect(m_connection);
            m_connection = nullptr;
        }
        return;
    }

    m_screen = screen;
    xcb_screen_iterator_t iterator =
        xcb_setup_roots_iterator(xcb_get_setup(m_connection));
    for (int i = 0; i < screen && iterator.rem > 0; ++i) {
        xcb_screen_next(&iterator);
    }
    if (iterator.data == nullptr) {
        m_error = QStringLiteral("找不到 X11 屏幕");
        return;
    }
    m_root = iterator.data->root;

    xcb_intern_atom_cookie_t *cookies =
        xcb_ewmh_init_atoms(m_connection, &m_ewmh);
    if (cookies == nullptr ||
        xcb_ewmh_init_atoms_replies(&m_ewmh, cookies, nullptr) == 0) {
        m_error = QStringLiteral("无法初始化 EWMH atom");
        return;
    }
    m_ewmhReady = true;

    m_pidAtom = internAtom("_NET_WM_PID");
    m_wmClassAtom = internAtom("WM_CLASS");
    m_wmHintsAtom = internAtom("WM_HINTS");
}

X11Session::~X11Session() {
    if (m_connection != nullptr) {
        if (m_ewmhReady) {
            xcb_ewmh_connection_wipe(&m_ewmh);
        }
        xcb_disconnect(m_connection);
    }
}

bool X11Session::valid() const {
    return m_connection != nullptr && m_root != XCB_NONE && m_ewmhReady;
}

const QString &X11Session::error() const { return m_error; }

xcb_atom_t X11Session::internAtom(const char *name) const {
    xcb_intern_atom_cookie_t cookie =
        xcb_intern_atom(m_connection, 0, std::strlen(name), name);
    const XcbReply<xcb_intern_atom_reply_t> reply{
        xcb_intern_atom_reply(m_connection, cookie, nullptr)};
    return reply ? reply->atom : XCB_NONE;
}

bool X11Session::hasCompositor() const {
    if (!valid()) {
        return false;
    }

    // UKUI KWin 在合成开启时不一定设置 _NET_WM_CM_S0;先查询它自己的
    // D-Bus 接口,其他窗管再回退到 EWMH selection。
    QDBusInterface properties(QStringLiteral("org.ukui.KWin"),
                              QStringLiteral("/Compositor"),
                              QStringLiteral("org.freedesktop.DBus.Properties"),
                              QDBusConnection::sessionBus());
    if (properties.isValid()) {
        properties.setTimeout(1000);
        QDBusReply<QDBusVariant> reply = properties.call(
            QStringLiteral("Get"), QStringLiteral("org.ukui.kwin.Compositing"),
            QStringLiteral("active"));
        if (reply.isValid()) {
            return reply.value().variant().toBool();
        }
    }

    xcb_window_t owner = XCB_NONE;
    if (xcb_ewmh_get_wm_cm_owner_reply(
            &m_ewmh, xcb_ewmh_get_wm_cm_owner(&m_ewmh, m_screen), &owner,
            nullptr) != 0) {
        return owner != XCB_NONE;
    }
    return false;
}

qint64 X11Session::readPid(xcb_window_t window) const {
    if (m_pidAtom == XCB_NONE) {
        return 0;
    }

    xcb_get_property_cookie_t cookie = xcb_get_property(
        m_connection, 0, window, m_pidAtom, XCB_ATOM_CARDINAL, 0, 1);
    const XcbReply<xcb_get_property_reply_t> reply{
        xcb_get_property_reply(m_connection, cookie, nullptr)};
    if (!reply) {
        return 0;
    }

    if (reply->format != 32 || xcb_get_property_value_length(reply.get()) < 4) {
        return 0;
    }
    const auto *value =
        static_cast<const uint32_t *>(xcb_get_property_value(reply.get()));
    return static_cast<qint64>(*value);
}

QString X11Session::readWmClass(xcb_window_t window) const {
    if (m_wmClassAtom == XCB_NONE) {
        return {};
    }

    xcb_get_property_cookie_t cookie = xcb_get_property(
        m_connection, 0, window, m_wmClassAtom, XCB_ATOM_STRING, 0, 256);
    const XcbReply<xcb_get_property_reply_t> reply{
        xcb_get_property_reply(m_connection, cookie, nullptr)};
    if (!reply || reply->format != 8 ||
        xcb_get_property_value_length(reply.get()) <= 0) {
        return {};
    }

    const char *data =
        static_cast<const char *>(xcb_get_property_value(reply.get()));
    const int length = xcb_get_property_value_length(reply.get());
    // WM_CLASS 格式为 "instance\0class\0";存在 class 时保留 class 名。
    const QByteArray bytes(data, length);
    QString result;
    for (const QByteArray &part : bytes.split('\0')) {
        if (!part.isEmpty()) {
            result = QString::fromLatin1(part);
        }
    }
    return result;
}

bool X11Session::windowHasType(xcb_window_t window, xcb_atom_t wanted) const {
    xcb_ewmh_get_atoms_reply_t types;
    if (xcb_ewmh_get_wm_window_type_reply(
            &m_ewmh, xcb_ewmh_get_wm_window_type(&m_ewmh, window), &types,
            nullptr) == 0) {
        return false;
    }

    const bool found = containsAtom(
        std::span<const xcb_atom_t>{types.atoms, types.atoms_len}, wanted);
    xcb_ewmh_get_atoms_reply_wipe(&types);
    return found;
}

bool X11Session::windowHasState(xcb_window_t window, xcb_atom_t wanted) const {
    xcb_ewmh_get_atoms_reply_t states;
    if (xcb_ewmh_get_wm_state_reply(&m_ewmh,
                                    xcb_ewmh_get_wm_state(&m_ewmh, window),
                                    &states, nullptr) == 0) {
        return false;
    }

    const bool found = containsAtom(
        std::span<const xcb_atom_t>{states.atoms, states.atoms_len}, wanted);
    xcb_ewmh_get_atoms_reply_wipe(&states);
    return found;
}

std::optional<X11Session::WindowInfo>
X11Session::findEngineWindow(qint64 pid) const {
    if (!valid()) {
        return std::nullopt;
    }

    std::optional<WindowInfo> bestPid;
    std::optional<WindowInfo> bestClass;
    const auto consider = [](std::optional<WindowInfo> &best,
                             const WindowInfo &info) {
        if (!best || info.area > best->area) {
            best = info;
        }
    };

    forEachViewableWindow(m_connection, m_root, [&](xcb_window_t window) {
        const std::optional<std::uint64_t> area =
            windowArea(m_connection, window);
        if (!area) {
            return;
        }
        const qint64 windowPid = readPid(window);
        const QString wmClass = readWmClass(window);
        const bool pidMatch = pid > 0 && windowPid == pid;
        const bool classMatch = wmClass.contains(
            QStringLiteral("linux-wallpaperengine"), Qt::CaseInsensitive);
        if (!pidMatch && !classMatch) {
            return;
        }

        const WindowInfo info{
            .window = window,
            .area = *area,
        };
        if (pidMatch) {
            consider(bestPid, info);
        } else {
            consider(bestClass, info);
        }
    });

    if (bestPid) {
        return bestPid;
    }
    return bestClass;
}

bool X11Session::hasEngineWindow(qint64 pid) const {
    return findEngineWindow(pid).has_value();
}

xcb_window_t X11Session::engineWindowId(qint64 pid) const {
    const std::optional<WindowInfo> info = findEngineWindow(pid);
    return info ? info->window : XCB_NONE;
}

bool X11Session::showingDesktop() const {
    if (!valid()) {
        return false;
    }

    xcb_get_property_cookie_t cookie =
        xcb_get_property(m_connection, 0, m_root, m_ewmh._NET_SHOWING_DESKTOP,
                         XCB_ATOM_CARDINAL, 0, 1);
    const XcbReply<xcb_get_property_reply_t> reply{
        xcb_get_property_reply(m_connection, cookie, nullptr)};
    if (!reply || reply->format != 32 ||
        xcb_get_property_value_length(reply.get()) < 4) {
        return false;
    }

    return *static_cast<const uint32_t *>(
               xcb_get_property_value(reply.get())) != 0;
}

std::vector<xcb_window_t>
X11Session::findPeonyDesktopWindows(qint64 pid) const {
    std::vector<xcb_window_t> result;
    if (!valid() || pid <= 0) {
        return result;
    }

    xcb_get_geometry_cookie_t rootCookie =
        xcb_get_geometry(m_connection, m_root);
    const XcbReply<xcb_get_geometry_reply_t> rootGeometry{
        xcb_get_geometry_reply(m_connection, rootCookie, nullptr)};
    if (!rootGeometry) {
        return result;
    }
    const auto rootArea = static_cast<std::uint64_t>(rootGeometry->width) *
                          static_cast<std::uint64_t>(rootGeometry->height);
    if (rootArea == 0) {
        return result;
    }

    forEachViewableWindow(m_connection, m_root, [&](xcb_window_t window) {
        if (readPid(window) != pid) {
            return;
        }
        const std::optional<std::uint64_t> area =
            windowArea(m_connection, window);
        if (!area) {
            return;
        }
        // 一个桌面窗口通常覆盖一个输出;同进程的菜单和对话框小得多。
        // 要求面积至少为虚拟桌面的 1/8,以兼容 2x2 及更大的多屏布局。
        if (*area * 8 < rootArea) {
            return;
        }
        result.push_back(window);
    });

    return result;
}

void X11Session::sendRootClientMessage(xcb_window_t window, xcb_atom_t type,
                                       std::span<const uint32_t, 5> data) {
    xcb_client_message_event_t event{};
    event.response_type = XCB_CLIENT_MESSAGE;
    event.format = 32;
    event.window = window;
    event.type = type;
    std::ranges::copy(data, event.data.data32);

    xcb_send_event(m_connection, false, m_root,
                   XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT |
                       XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY,
                   reinterpret_cast<const char *>(&event));
}

void X11Session::sendWmState(xcb_window_t window, WmStateAction action,
                             xcb_atom_t state) {
    const std::array<uint32_t, 5> data{
        action == WmStateAction::Add ? kNetWmStateAdd : kNetWmStateRemove,
        state,
        0u,
        2u,
        0u,
    };
    sendRootClientMessage(window, m_ewmh._NET_WM_STATE, data);
}

void X11Session::setAllDesktops(xcb_window_t window) {
    if (!valid() || window == XCB_NONE) {
        return;
    }
    constexpr std::array<uint32_t, 5> data{kAllDesktops, 2u, 0u, 0u, 0u};
    sendRootClientMessage(window, m_ewmh._NET_WM_DESKTOP, data);
    xcb_flush(m_connection);
}

void X11Session::ensurePeonyShowDesktopState(xcb_window_t window,
                                             bool showing) {
    if (!valid() || window == XCB_NONE) {
        return;
    }

    // KWin 的 show-desktop 模式会提升桌面窗口并隐藏 normal/below 窗口,
    // 因此模式激活时透明 peony shell 必须位于 ABOVE;退出后恢复 BELOW,
    // 让普通窗口覆盖图标。KWin 可能丢弃连续的 _NET_WM_STATE 请求,
    // 所以每个定时器 tick 只推进一步。
    const bool above = windowHasState(window, m_ewmh._NET_WM_STATE_ABOVE);
    const bool below = windowHasState(window, m_ewmh._NET_WM_STATE_BELOW);

    if (showing) {
        if (below) {
            sendWmState(window, WmStateAction::Remove,
                        m_ewmh._NET_WM_STATE_BELOW);
        } else if (!above) {
            sendWmState(window, WmStateAction::Add, m_ewmh._NET_WM_STATE_ABOVE);
        }
    } else {
        // 先加 BELOW;KWin 在 ABOVE 仍存在时会让 keepBelow 生效,
        // 这样 shell 不会在应用窗口之上停留一个 tick。
        if (!below) {
            sendWmState(window, WmStateAction::Add, m_ewmh._NET_WM_STATE_BELOW);
        } else if (above) {
            sendWmState(window, WmStateAction::Remove,
                        m_ewmh._NET_WM_STATE_ABOVE);
        }
    }
    xcb_flush(m_connection);
}

QString X11Session::setDesktopWindow(xcb_window_t window) {
    const xcb_atom_t type = m_ewmh._NET_WM_WINDOW_TYPE_DESKTOP;
    xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, window,
                        m_ewmh._NET_WM_WINDOW_TYPE, XCB_ATOM_ATOM, 32, 1,
                        &type);

    const std::array<xcb_atom_t, 3> states{
        m_ewmh._NET_WM_STATE_BELOW,
        m_ewmh._NET_WM_STATE_SKIP_TASKBAR,
        m_ewmh._NET_WM_STATE_SKIP_PAGER,
    };
    xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, window,
                        m_ewmh._NET_WM_STATE, XCB_ATOM_ATOM, 32,
                        static_cast<uint32_t>(states.size()), states.data());

    // XWMHints: InputHint, input = False。壁纸窗口永远不应获得焦点。
    if (m_wmHintsAtom != XCB_NONE) {
        constexpr std::array<uint32_t, 9> hints{
            1 /* InputHint */, 0 /* input=False */, 0, 0, 0, 0, 0, 0, 0};
        xcb_change_property(m_connection, XCB_PROP_MODE_REPLACE, window,
                            m_wmHintsAtom, m_wmHintsAtom, 32,
                            static_cast<uint32_t>(hints.size()), hints.data());
    }

    const uint32_t stackMode = XCB_STACK_MODE_BELOW;
    xcb_configure_window(m_connection, window, XCB_CONFIG_WINDOW_STACK_MODE,
                         &stackMode);
    xcb_flush(m_connection);

    if (!windowHasType(window, m_ewmh._NET_WM_WINDOW_TYPE_DESKTOP)) {
        return QStringLiteral("引擎窗口未接受 _NET_WM_WINDOW_TYPE_DESKTOP");
    }
    if (!windowHasState(window, m_ewmh._NET_WM_STATE_BELOW)) {
        return QStringLiteral("引擎窗口未接受 _NET_WM_STATE_BELOW");
    }
    return {};
}

QString X11Session::promoteEngineWindowOnce(qint64 pid) {
    if (!valid()) {
        return QStringLiteral("X11 会话无效：%1").arg(m_error);
    }

    const std::optional<WindowInfo> info = findEngineWindow(pid);
    if (!info) {
        return QStringLiteral("未找到引擎窗口");
    }
    return setDesktopWindow(info->window);
}
