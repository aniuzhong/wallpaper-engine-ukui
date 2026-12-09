#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "log.h"
#include "shim_common.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>

#include <xcb/xcb.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <span>

// ---- 窗口属性改写(xcb/Xlib) ----
//
// ukui-kwin 会把 DESKTOP 型窗口按不透明合成。这里在窗口 map 前把
// _NET_WM_WINDOW_TYPE_DESKTOP 改成 NORMAL,并向 _NET_WM_STATE 追加 BELOW,
// 让 peony 被当作普通半透明窗口管理。

namespace {

// 属性数组上限;挂钩路径使用栈缓冲,避免分配。
constexpr uint32_t k_max_property_atoms = 32;

struct XcbAtoms {
    xcb_atom_t wm_type = 0;
    xcb_atom_t type_desktop = 0;
    xcb_atom_t type_normal = 0;
    xcb_atom_t wm_state = 0;
    xcb_atom_t state_below = 0;

    explicit XcbAtoms(xcb_connection_t *connection) {
        struct AtomBinding {
            const char *name;
            xcb_atom_t *slot;
        };
        const std::array<AtomBinding, 5> bindings{{
            {.name = "_NET_WM_WINDOW_TYPE", .slot = &wm_type},
            {.name = "_NET_WM_WINDOW_TYPE_DESKTOP", .slot = &type_desktop},
            {.name = "_NET_WM_WINDOW_TYPE_NORMAL", .slot = &type_normal},
            {.name = "_NET_WM_STATE", .slot = &wm_state},
            {.name = "_NET_WM_STATE_BELOW", .slot = &state_below},
        }};
        for (const auto &[name, slot] : bindings) {
            const xcb_intern_atom_cookie_t cookie =
                xcb_intern_atom(connection, 0, strlen(name), name);
            if (xcb_intern_atom_reply_t *reply =
                    xcb_intern_atom_reply(connection, cookie, nullptr)) {
                *slot = reply->atom;
                free(reply);
            }
        }
        shim_log(
            "[shim] xcb atom 已就绪（type=%u desktop=%u normal=%u state=%u "
            "below=%u）\n",
            static_cast<unsigned>(wm_type), static_cast<unsigned>(type_desktop),
            static_cast<unsigned>(type_normal), static_cast<unsigned>(wm_state),
            static_cast<unsigned>(state_below));
    }
};

using xcb_ccp_t = xcb_void_cookie_t (*)(xcb_connection_t *, uint8_t,
                                        xcb_window_t, xcb_atom_t, xcb_atom_t,
                                        uint8_t, uint32_t, const void *);

} // namespace

__attribute__((visibility("default"))) xcb_void_cookie_t xcb_change_property(
    xcb_connection_t *c, uint8_t mode, xcb_window_t window, xcb_atom_t property,
    xcb_atom_t type, uint8_t format, uint32_t data_len, const void *data) {
    static const xcb_ccp_t real = next_symbol<xcb_ccp_t>("xcb_change_property");

    if (shim_enabled() && type == XCB_ATOM_ATOM && format == 32 &&
        data_len > 0 && data_len <= k_max_property_atoms) {
        // Atom 编号在 X server 内全局;首次调用时用该连接初始化一次。
        static const XcbAtoms atoms{c};
        const std::span<const xcb_atom_t> values{
            static_cast<const xcb_atom_t *>(data), data_len};

        if (property == atoms.wm_type) {
            std::array<xcb_atom_t, k_max_property_atoms> buffer{};
            std::ranges::copy(values, buffer.begin());
            if (std::ranges::find(values, atoms.type_desktop) != values.end()) {
                std::ranges::replace(buffer.begin(), buffer.begin() + data_len,
                                     atoms.type_desktop, atoms.type_normal);
                shim_log("[shim] 窗口 0x%x：WINDOW_TYPE 由 DESKTOP 改为 "
                         "NORMAL\n",
                         static_cast<unsigned>(window));
                return real(c, mode, window, property, type, format, data_len,
                            buffer.data());
            }
        } else if (property == atoms.wm_state) {
            if (std::ranges::find(values, atoms.state_below) == values.end() &&
                data_len < k_max_property_atoms) {
                std::array<xcb_atom_t, k_max_property_atoms + 1> buffer{};
                std::ranges::copy(values, buffer.begin());
                buffer[data_len] = atoms.state_below;
                shim_log("[shim] 窗口 0x%x：追加 STATE BELOW（共 %u 个 "
                         "atom）\n",
                         static_cast<unsigned>(window),
                         static_cast<unsigned>(data_len + 1));
                return real(c, mode, window, property, type, format,
                            data_len + 1, buffer.data());
            }
        }
    }
    return real(c, mode, window, property, type, format, data_len, data);
}

namespace {

// Xlib 路径:部分库仍直接调用 XChangeProperty。
// format=32 的数据按 long 数组传入。
using xlib_ccp_t = int (*)(Display *, Window, Atom, Atom, int, int,
                           const unsigned char *, int);

struct XlibAtoms {
    Atom wm_type = 0;
    Atom type_desktop = 0;
    Atom type_normal = 0;
    Atom wm_state = 0;
    Atom state_below = 0;

    explicit XlibAtoms(Display *display) {
        wm_type = XInternAtom(display, "_NET_WM_WINDOW_TYPE", False);
        type_desktop =
            XInternAtom(display, "_NET_WM_WINDOW_TYPE_DESKTOP", False);
        type_normal = XInternAtom(display, "_NET_WM_WINDOW_TYPE_NORMAL", False);
        wm_state = XInternAtom(display, "_NET_WM_STATE", False);
        state_below = XInternAtom(display, "_NET_WM_STATE_BELOW", False);
        shim_log("[shim] xlib atom 已就绪\n");
    }
};

} // namespace

__attribute__((visibility("default"))) int
XChangeProperty(Display *display, Window w, Atom property, Atom type,
                int format, int mode, const unsigned char *data,
                int nelements) {
    static const xlib_ccp_t real = next_symbol<xlib_ccp_t>("XChangeProperty");

    if (shim_enabled() && format == 32 && nelements > 0 &&
        nelements <= static_cast<int>(k_max_property_atoms)) {
        // 同上:首次调用时用该 display 初始化。
        static const XlibAtoms atoms{display};
        const auto *in = reinterpret_cast<const unsigned long *>(data);
        const std::span<const unsigned long> values{
            in, static_cast<size_t>(nelements)};

        if (type == XA_ATOM && property == atoms.wm_type) {
            std::array<unsigned long, k_max_property_atoms> buffer{};
            std::ranges::copy(values, buffer.begin());
            if (std::ranges::find(
                    values, static_cast<unsigned long>(atoms.type_desktop)) !=
                values.end()) {
                std::ranges::replace(
                    buffer.begin(), buffer.begin() + nelements,
                    static_cast<unsigned long>(atoms.type_desktop),
                    static_cast<unsigned long>(atoms.type_normal));
                shim_log("[shim] xlib 窗口 0x%lx：DESKTOP 改为 NORMAL\n",
                         static_cast<unsigned long>(w));
                return real(
                    display, w, property, type, format, mode,
                    reinterpret_cast<const unsigned char *>(buffer.data()),
                    nelements);
            }
        } else if (type == XA_ATOM && property == atoms.wm_state) {
            if (std::ranges::find(
                    values, static_cast<unsigned long>(atoms.state_below)) ==
                values.end()) {
                std::array<unsigned long, k_max_property_atoms + 1> buffer{};
                std::ranges::copy(values, buffer.begin());
                buffer[nelements] =
                    static_cast<unsigned long>(atoms.state_below);
                shim_log("[shim] xlib 窗口 0x%lx：追加 BELOW\n",
                         static_cast<unsigned long>(w));
                return real(
                    display, w, property, type, format, mode,
                    reinterpret_cast<const unsigned char *>(buffer.data()),
                    nelements + 1);
            }
        }
    }
    return real(display, w, property, type, format, mode, data, nelements);
}
