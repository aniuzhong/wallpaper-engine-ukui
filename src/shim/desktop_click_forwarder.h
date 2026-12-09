#pragma once

#include <QList>
#include <QListView>
#include <QObject>
#include <QPointer>

class QMouseEvent;

// 监听 peony 的桌面图标视图,把空白桌面的左键按下/抬起复制给
// 引擎窗口。原事件始终不消费,图标、菜单、框选、拖拽仍由 peony 处理。
//
// 头文件不引入 X11/Xlib.h:窗口 id 用 unsigned long,Display 指针
// 用 void*,避免 Bool/Status/None 宏污染后续包含的 Qt 头文件。
class DesktopClickForwarder final : public QObject {
public:
    explicit DesktopClickForwarder(unsigned long engineWindow,
                                   QObject *parent = nullptr);
    ~DesktopClickForwarder() override;

    void rescan();
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void watch(QListView *view);
    [[nodiscard]] QListView *viewFor(QObject *watched) const;
    void sendButton(int type, const QMouseEvent *mouse);

    unsigned long m_engineWindow = 0;
    void *m_display = nullptr;
    unsigned long m_root = 0;
    QList<QPointer<QListView>> m_views;
    bool m_leftPressed = false;
};

// 从 LINUX_WALLPAPER_ENGINE_WINDOW 读取引擎窗口 id;未设置时静默禁用。
// constructor 阶段 QApplication 尚未创建,内部会等待 GUI 线程后安装。
void start_click_forwarder();
