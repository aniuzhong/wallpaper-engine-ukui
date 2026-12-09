#pragma once

#include <QtCore/QList>
#include <QtCore/QProcessEnvironment>
#include <QtCore/QString>

#include <memory>

class QProcess;

// 管理注入后的 peony-qt-desktop:attach() 使其透明,detach() 恢复干净
// 桌面;两个操作均幂等。
class PeonyDesktop final {
public:
    enum class RestoreMode {
        IfNeeded,
        Force,
    };

    struct Status {
        qint64 pid = 0;
        bool injected = false;
    };

    PeonyDesktop() = default;
    ~PeonyDesktop();

    PeonyDesktop(const PeonyDesktop &) = delete;
    PeonyDesktop &operator=(const PeonyDesktop &) = delete;

    [[nodiscard]] Status inspect() const;
    // 壁纸窗口的 X11 id;注入后的 shell 会把空白桌面点击转发给它,
    // 不影响图标点击和菜单。
    [[nodiscard]] QString attach(quint32 engineWindow = 0);
    [[nodiscard]] qint64 injectedPid() const { return m_injectedPid; }
    void detach(RestoreMode mode = RestoreMode::IfNeeded);

private:
    struct WallpaperSource {
        QString path;
        bool expectNullify = false;
    };

    static QList<qint64> findPids();
    static bool shimMapped(qint64 pid);
    static bool isPeonyDesktopCmdline(const QByteArray &cmdline);
    static void stopSessionManagedDesktop();
    static void stopPeony();
    static void clearSingleInstanceLocks();
    [[nodiscard]] static WallpaperSource wallpaperList();
    static QString shimPath();
    static QString dataDir();
    static QString logPath();
    static QString stdioLogPath();
    [[nodiscard]] static QString stageShim(const QString &source,
                                           QString *error);

    [[nodiscard]] QString startInjected(const QString &shim,
                                        const QString &wallpaperList,
                                        quint32 engineWindow);
    [[nodiscard]] QString
    restoreClean(RestoreMode mode = RestoreMode::IfNeeded);
    [[nodiscard]] QString waitInjected(bool expectNullify, int timeoutMs);
    [[nodiscard]] bool waitClean(int timeoutMs);
    void captureSessionEnvironment();
    [[nodiscard]] QProcessEnvironment environmentForShell() const;

    std::unique_ptr<QProcess> m_process;
    QProcessEnvironment m_sessionEnvironment;
    qint64 m_injectedPid = 0;
    bool m_restoreNeeded = false;
    bool m_sessionEnvironmentCaptured = false;
};
