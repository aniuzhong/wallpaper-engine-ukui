#include "desktop_click_forwarder.h"

#include "log.h"

#include <QApplication>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QMetaObject>
#include <QMouseEvent>
#include <QString>
#include <QTimer>
#include <QWidget>
#include <Qt>

// Qt 头必须在 X11 之前 —— X11 的 Bool/Status/None 宏会污染 Qt 声明。
#include <X11/Xlib.h>

#include <chrono>
#include <cstdlib>
#include <thread>

DesktopClickForwarder::DesktopClickForwarder(unsigned long engineWindow,
                                             QObject *parent)
    : QObject(parent), m_engineWindow(engineWindow) {
    Display *display = XOpenDisplay(nullptr);
    m_display = display;
    if (display != nullptr) {
        m_root = DefaultRootWindow(display);
    }
    this->rescan();
}

DesktopClickForwarder::~DesktopClickForwarder() {
    if (m_display != nullptr) {
        XCloseDisplay(static_cast<Display *>(m_display));
    }
}

void DesktopClickForwarder::rescan() {
    const QWidgetList widgets = QApplication::allWidgets();
    for (QWidget *widget : widgets) {
        if (widget == nullptr) {
            continue;
        }
        const QByteArray className = widget->metaObject()->className();
        if (!className.contains("DesktopIconView")) {
            continue;
        }
        auto *view = qobject_cast<QListView *>(widget);
        if (view == nullptr) {
            continue;
        }
        this->watch(view);
    }
}

bool DesktopClickForwarder::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() != QEvent::MouseButtonPress &&
        event->type() != QEvent::MouseButtonRelease) {
        return false;
    }

    auto *mouse = static_cast<QMouseEvent *>(event);
    if (mouse->button() != Qt::LeftButton) {
        return false;
    }

    QListView *view = this->viewFor(watched);
    if (view == nullptr || view->viewport() == nullptr) {
        return false;
    }

    QWidget *viewport = view->viewport();
    const QPoint viewportPos = viewport->mapFromGlobal(mouse->globalPos());
    if (!viewport->rect().contains(viewportPos)) {
        return false;
    }

    if (event->type() == QEvent::MouseButtonPress) {
        // 点击图标属于 peony;只有空白桌面的事件也送给壁纸窗口。
        if (view->indexAt(viewportPos).isValid()) {
            return false;
        }

        m_leftPressed = true;
        this->sendButton(ButtonPress, mouse);
    } else {
        if (!m_leftPressed) {
            return false;
        }
        m_leftPressed = false;
        this->sendButton(ButtonRelease, mouse);
    }

    // 不消费事件:peony 仍需处理选择、框选、图标和菜单。
    return false;
}

void DesktopClickForwarder::watch(QListView *view) {
    for (const QPointer<QListView> &existing : m_views) {
        if (existing.data() == view) {
            return;
        }
    }

    m_views.append(QPointer<QListView>(view));
    shim_log("[shim] 正在监听桌面图标视图 %p，用于转发壁纸点击\n",
             static_cast<void *>(view));
}

QListView *DesktopClickForwarder::viewFor(QObject *watched) const {
    for (const QPointer<QListView> &existing : m_views) {
        QListView *view = existing.data();
        if (view == nullptr) {
            continue;
        }
        if (watched == view) {
            return view;
        }
        if (view->viewport() != nullptr && watched == view->viewport()) {
            return view;
        }
    }
    return nullptr;
}

void DesktopClickForwarder::sendButton(int type, const QMouseEvent *mouse) {
    auto *display = static_cast<Display *>(m_display);
    const auto engineWindow = static_cast<Window>(m_engineWindow);
    const auto root = static_cast<Window>(m_root);
    if (display == nullptr || engineWindow == None) {
        return;
    }

    XWindowAttributes attributes{};
    if (XGetWindowAttributes(display, engineWindow, &attributes) == 0) {
        return;
    }
    if (attributes.map_state != IsViewable) {
        return;
    }

    // supervisor 只传一个引擎窗口 id,而所有桌面视图都会转发点击;按 root
    // 坐标判断点击是否落在引擎窗口覆盖的输出内。
    int originX = 0;
    int originY = 0;
    Window child = None;
    if (XTranslateCoordinates(display, engineWindow, root, 0, 0, &originX,
                              &originY, &child) == 0) {
        return;
    }

    int rootX = 0;
    int rootY = 0;
    int windowX = 0;
    int windowY = 0;
    unsigned int mask = 0;
    Window rootReturn = None;
    Window childReturn = None;
    if (XQueryPointer(display, root, &rootReturn, &childReturn, &rootX, &rootY,
                      &windowX, &windowY, &mask) == 0) {
        return;
    }
    if (rootX < originX || rootX >= originX + attributes.width ||
        rootY < originY || rootY >= originY + attributes.height) {
        return;
    }

    unsigned int state = 0;
    if (mouse->modifiers() & Qt::ShiftModifier) {
        state |= ShiftMask;
    }
    if (mouse->modifiers() & Qt::ControlModifier) {
        state |= ControlMask;
    }
    if (mouse->modifiers() & Qt::AltModifier) {
        state |= Mod1Mask;
    }
    if (mouse->modifiers() & Qt::MetaModifier) {
        state |= Mod4Mask;
    }

    XButtonEvent event{
        .type = type,
        .serial = 0,
        .send_event = False,
        .display = display,
        .window = engineWindow,
        .root = root,
        .subwindow = None,
        .time = static_cast<Time>(mouse->timestamp()),
        .x = rootX - originX,
        .y = rootY - originY,
        .x_root = rootX,
        .y_root = rootY,
        .state = state,
        .button = Button1,
        .same_screen = True,
    };

    XSendEvent(display, engineWindow, False, 0,
               reinterpret_cast<XEvent *>(&event));
    XFlush(display);

    shim_log("[shim] 已把%s转发到引擎窗口 0x%lx（%d,%d）\n",
             type == ButtonPress ? "左键按下" : "左键释放",
             static_cast<unsigned long>(engineWindow), event.x, event.y);
}

// 引擎窗口 id 由 supervisor 通过 LINUX_WALLPAPER_ENGINE_WINDOW 传入;
// 未设置时静默禁用。
namespace {

constexpr const char *k_engine_window_env = "LINUX_WALLPAPER_ENGINE_WINDOW";

Window engine_window_from_env() {
    const char *value = getenv(k_engine_window_env);
    if (value == nullptr || *value == '\0') {
        return None;
    }

    char *end = nullptr;
    const unsigned long parsed = strtoul(value, &end, 0);
    if (end == value || parsed == 0) {
        return None;
    }
    return static_cast<Window>(parsed);
}

void install_click_forwarder(Window engineWindow) {
    if (QGuiApplication::platformName() != QStringLiteral("xcb")) {
        shim_log("[shim] 点击转发已禁用：Qt 平台不是 xcb\n");
        return;
    }

    QCoreApplication *app = QCoreApplication::instance();
    if (app == nullptr) {
        return;
    }

    auto *forwarder = new DesktopClickForwarder(engineWindow, app);
    app->installEventFilter(forwarder);

    // peony 可能延迟创建 DesktopIconView,每 2 秒重扫。
    auto *timer = new QTimer(forwarder);
    timer->setInterval(2000);
    QObject::connect(timer, &QTimer::timeout, forwarder,
                     [forwarder] { forwarder->rescan(); });
    timer->start();

    shim_log("[shim] 桌面点击转发器已安装，引擎窗口 0x%lx\n",
             static_cast<unsigned long>(engineWindow));
}

} // namespace

void start_click_forwarder() {
    const Window engineWindow = engine_window_from_env();
    if (engineWindow == None) {
        shim_log("[shim] 未设置 %s，桌面点击仍由 peony 处理\n",
                 k_engine_window_env);
        return;
    }

    // constructor 阶段 QApplication 尚未创建;最多等待 60 秒,
    // 再在 GUI 线程安装。
    std::thread([engineWindow] {
        for (int attempt = 0; attempt < 600; ++attempt) {
            QCoreApplication *app = QCoreApplication::instance();
            if (app != nullptr) {
                QMetaObject::invokeMethod(
                    app,
                    [engineWindow] { install_click_forwarder(engineWindow); },
                    Qt::QueuedConnection);
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }).detach();
}
