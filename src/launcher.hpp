#pragma once

#include <QtCore/QElapsedTimer>
#include <QtCore/QList>
#include <QtCore/QProcess>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QTimer>

#include <array>
#include <memory>

#include "peony_desktop.hpp"

class X11Session;

struct LaunchOptions {
    QString enginePath;
    QStringList engineArgs;
    int readyTimeoutSec = 60;
    bool attach = true;
};

// 管理单个前台引擎:完成一次桌面壳挂接/恢复,并把信号转发给引擎进程组。
class Launcher final {
public:
    Launcher();
    ~Launcher();

    Launcher(const Launcher &) = delete;
    Launcher &operator=(const Launcher &) = delete;

    int run(const LaunchOptions &options);

private:
    enum class Lifecycle {
        Running,
        ShuttingDown,
        Finished,
    };

    struct EngineCommand {
        QStringList args;
        bool readyFile = true;
        bool windowMode = false;
        QString error;
    };

    struct EngineCapabilities {
        bool x11Presentation = false;
        bool desktopWindow = false;
    };

    enum class Readiness {
        ReadyFile,
        WindowVisible,
    };

    [[nodiscard]] bool finished() const {
        return m_lifecycle == Lifecycle::Finished;
    }
    [[nodiscard]] bool shuttingDown() const {
        return m_lifecycle == Lifecycle::ShuttingDown ||
               m_lifecycle == Lifecycle::Finished;
    }

    [[nodiscard]] bool setupSignals();
    [[nodiscard]] EngineCapabilities probeEngineCapabilities() const;
    [[nodiscard]] bool startEngine();
    void checkReady();
    void handleSignals();
    void onEngineFinished(int exitCode, QProcess::ExitStatus exitStatus);
    void fail(const QString &message, int exitCode = 1);
    void finish(int exitCode);
    void cleanup(int exitCode);
    void signalEngine(int signal);
    void stopEngineBlocking();
    [[nodiscard]] EngineCommand buildEngineCommand() const;
    void syncDesktopState();

    QProcess m_engine;
    PeonyDesktop m_shell;
    QTimer m_readyTimer;
    QTimer m_signalTimer;
    QTimer m_desktopTimer;
    std::unique_ptr<X11Session> m_x11;
    QElapsedTimer m_windowSeenTimer;
    QList<quint32> m_shellWindows;
    QString m_enginePath;
    QString m_readyPath;
    LaunchOptions m_options;
    EngineCapabilities m_capabilities;
    std::array<int, 2> m_signalFds = {-1, -1};
    quint32 m_engineWindow = 0;
    int m_exitCode = 0;
    int m_desktopTicks = 0;
    Readiness m_readiness = Readiness::ReadyFile;
    bool m_windowMode = false;
    bool m_windowSeen = false;
    bool m_enginePromoted = false;
    bool m_readySeen = false;
    Lifecycle m_lifecycle = Lifecycle::Running;
    bool m_engineAllDesktops = false;
};
