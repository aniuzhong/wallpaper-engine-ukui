#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "launcher.hpp"

#include "x11_session.hpp"

#include <QtCore/QCoreApplication>
#include <QtCore/QDebug>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QProcessEnvironment>
#include <QtCore/QStandardPaths>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <iterator>
#include <ranges>

#include <fcntl.h>
#include <unistd.h>

namespace {

using namespace std::chrono_literals;

constexpr auto kReadyPollInterval = 50ms;
constexpr auto kDesktopPollInterval = 100ms;
constexpr auto kEngineStartTimeout = 3s;
constexpr auto kCapabilityProbeTimeout = 3s;
constexpr auto kWindowSettleTimeout = 1500ms;
constexpr auto kTerminateWait = 3s;
constexpr auto kKillWait = 1s;
constexpr auto kFinalWait = 500ms;
constexpr int kDesktopRescanTicks = 20;
constexpr int kSignalExitBase = 128;
constexpr int kReadyTimeoutExitCode = 124;

[[nodiscard]] constexpr int toMs(std::chrono::milliseconds duration) {
    return static_cast<int>(duration.count());
}

int g_signalWriteFd = -1;

void relaySignal(int signal) {
    if (g_signalWriteFd < 0) {
        return;
    }

    const unsigned char byte = static_cast<unsigned char>(signal);
    const ssize_t written = ::write(g_signalWriteFd, &byte, 1);
    (void)written; // 管道满说明已有待处理信号,丢弃当前字节可接受
}

[[nodiscard]] QString resolveEngine(const QString &explicitPath) {
    const auto resolve = [](QString path) -> QString {
        if (path.isEmpty()) {
            return {};
        }
        if (path.startsWith(QStringLiteral("~/"))) {
            path.replace(0, 1, QDir::homePath());
        }

        QFileInfo info(path);
        if (info.isDir()) {
            info = QFileInfo(
                QDir(info.filePath())
                    .filePath(QStringLiteral("linux-wallpaperengine")));
        }
        return info.isExecutable() ? info.canonicalFilePath() : QString{};
    };

    if (!explicitPath.isEmpty()) {
        return resolve(explicitPath);
    }

    const QString fromEnvironment = qEnvironmentVariable("LWE_BIN");
    if (!fromEnvironment.isEmpty()) {
        return resolve(fromEnvironment);
    }

#ifdef LWE_BIN_DEFAULT
    if (const QString baked = resolve(QStringLiteral(LWE_BIN_DEFAULT));
        !baked.isEmpty()) {
        return baked;
    }
#endif

    return resolve(QStandardPaths::findExecutable(
        QStringLiteral("linux-wallpaperengine")));
}

[[nodiscard]] bool hasArgument(const QStringList &args, const QString &name) {
    return std::ranges::any_of(args, [&name](const QString &arg) {
        return arg == name || arg.startsWith(name + QLatin1Char('='));
    });
}

[[nodiscard]] QProcessEnvironment engineEnvironment() {
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.remove(QStringLiteral("LD_PRELOAD"));
    environment.remove(QStringLiteral("PEONY_ALPHA_WALLPAPER"));
    return environment;
}

} // namespace

Launcher::Launcher() = default;

Launcher::~Launcher() {
    m_readyTimer.stop();
    m_signalTimer.stop();
    m_desktopTimer.stop();
    stopEngineBlocking();
    m_shell.detach();

    if (!m_readyPath.isEmpty()) {
        QFile::remove(m_readyPath);
    }

    g_signalWriteFd = -1;
    for (int &fd : m_signalFds) {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    }
}

int Launcher::run(const LaunchOptions &options) {
    m_options = options;

    if (!setupSignals()) {
        return 1;
    }

    m_enginePath = resolveEngine(m_options.enginePath);
    if (m_enginePath.isEmpty()) {
        qCritical().noquote()
            << "找不到 linux-wallpaperengine；请使用 --engine PATH 或设置 "
               "LWE_BIN";
        return 1;
    }

    if (m_options.attach) {
        m_x11 = std::make_unique<X11Session>();
        if (!m_x11->valid()) {
            qCritical().noquote() << "X11 预检失败：" << m_x11->error();
            return 1;
        }
        if (!m_x11->hasCompositor()) {
            qCritical().noquote()
                << "没有运行中的合成器（UKUI KWin 合成已关闭）";
            return 1;
        }
    }

    const QString xdg = qEnvironmentVariable("XDG_RUNTIME_DIR");
    const QDir dir(xdg.isEmpty() ? QDir::tempPath() : xdg);
    if (!dir.exists()) {
        qCritical().noquote() << "运行时目录不存在：" << dir.path();
        return 1;
    }
    m_readyPath = dir.filePath(QStringLiteral("wallpaperengine.ready"));
    QFile::remove(m_readyPath);

    m_capabilities = probeEngineCapabilities();
    qInfo().noquote() << QStringLiteral("引擎能力：%1，%2")
                             .arg(m_capabilities.x11Presentation
                                      ? "x11-presentation"
                                      : "legacy-x11",
                                  m_capabilities.desktopWindow
                                      ? "desktop-window"
                                      : "root-pixmap");

    if (!startEngine()) {
        return 1;
    }

    m_readyTimer.setInterval(toMs(kReadyPollInterval));
    QObject::connect(&m_readyTimer, &QTimer::timeout, [this] { checkReady(); });
    m_readyTimer.start();
    m_desktopTimer.setInterval(toMs(kDesktopPollInterval));
    QObject::connect(&m_desktopTimer, &QTimer::timeout,
                     [this] { syncDesktopState(); });
    checkReady();
    if (finished()) {
        return m_exitCode;
    }

    QTimer::singleShot(toMs(std::chrono::seconds{m_options.readyTimeoutSec}),
                       [this] {
                           if (!m_readySeen && !finished()) {
                               fail(QStringLiteral("引擎在 %1 秒内未产生首帧")
                                        .arg(m_options.readyTimeoutSec),
                                    kReadyTimeoutExitCode);
                           }
                       });
    return 0;
}

bool Launcher::setupSignals() {
    if (::pipe2(m_signalFds.data(), O_CLOEXEC | O_NONBLOCK) != 0) {
        qCritical().noquote() << "创建信号管道失败：" << std::strerror(errno);
        return false;
    }
    g_signalWriteFd = m_signalFds[1];

    struct sigaction action{};
    action.sa_handler = &relaySignal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;

    for (const int signal : {SIGINT, SIGTERM, SIGHUP, SIGQUIT}) {
        if (::sigaction(signal, &action, nullptr) != 0) {
            qCritical().noquote()
                << "安装信号处理器失败：" << std::strerror(errno);
            return false;
        }
    }

    // Qt 5.12 的 QSocketNotifier::activated() 带有 QPrivateSignal,
    // 无法直接连接;改用定时器轮询信号管道。
    m_signalTimer.setInterval(toMs(kReadyPollInterval));
    QObject::connect(&m_signalTimer, &QTimer::timeout,
                     [this] { handleSignals(); });
    m_signalTimer.start();
    return true;
}

Launcher::EngineCapabilities Launcher::probeEngineCapabilities() const {
    EngineCapabilities capabilities;

    QProcess probe;
    probe.setProcessEnvironment(engineEnvironment());
    probe.setWorkingDirectory(QFileInfo(m_enginePath).absolutePath());
    probe.setProcessChannelMode(QProcess::MergedChannels);
    probe.setProgram(m_enginePath);
    probe.setArguments({QStringLiteral("--help")});

    probe.start();
    if (!probe.waitForStarted(toMs(kEngineStartTimeout))) {
        qWarning().noquote() << "无法探测引擎能力：" << probe.errorString();
        return capabilities;
    }
    if (!probe.waitForFinished(toMs(kCapabilityProbeTimeout))) {
        probe.kill();
        probe.waitForFinished(toMs(kKillWait));
        qWarning().noquote() << "探测引擎能力超时";
        return capabilities;
    }

    const QString help = QString::fromLocal8Bit(probe.readAll());
    capabilities.x11Presentation =
        help.contains(QStringLiteral("--x11-presentation"));
    capabilities.desktopWindow =
        capabilities.x11Presentation &&
        help.contains(QStringLiteral("desktop-window"));
    return capabilities;
}

Launcher::EngineCommand Launcher::buildEngineCommand() const {
    EngineCommand command;
    command.args = m_options.engineArgs;

    const bool screenMode =
        hasArgument(command.args, QStringLiteral("--screen-root")) ||
        hasArgument(command.args, QStringLiteral("--screen-span")) ||
        hasArgument(command.args, QStringLiteral("-r"));
    const bool windowMode =
        hasArgument(command.args, QStringLiteral("--window")) ||
        hasArgument(command.args, QStringLiteral("-w"));
    const bool explicitPresentation =
        hasArgument(command.args, QStringLiteral("--x11-presentation"));
    command.windowMode = windowMode;

    if (explicitPresentation && !m_capabilities.x11Presentation) {
        command.error =
            QStringLiteral("该引擎不支持 --x11-presentation；请移除该参数或升级"
                           "引擎");
        return command;
    }

    if (screenMode && !windowMode) {
        if (!explicitPresentation) {
            if (!m_capabilities.desktopWindow) {
                command.error = QStringLiteral(
                    "该引擎不支持 desktop-window X11 后端；请使用 --window，或"
                    "升级到支持 --x11-presentation desktop-window 的版本");
                return command;
            }

            // 引擎本身不感知桌面环境,默认使用 root-pixmap;UKUI 需要真正的
            // 桌面窗口,所以在这里自动选择 desktop-window,不把它暴露为用户选项。
            command.args.prepend(QStringLiteral("desktop-window"));
            command.args.prepend(QStringLiteral("--x11-presentation"));
        }
        command.readyFile = true;
    } else {
        // 新引擎在 window 模式下也会写就绪标记;旧引擎只暴露窗口,
        // 因此回退到观察窗口。
        command.readyFile = m_capabilities.desktopWindow;
    }

    return command;
}

bool Launcher::startEngine() {
    const QString setsid =
        QStandardPaths::findExecutable(QStringLiteral("setsid"));
    const EngineCommand command = buildEngineCommand();
    if (!command.error.isEmpty()) {
        qCritical().noquote() << command.error;
        return false;
    }
    m_readiness =
        command.readyFile ? Readiness::ReadyFile : Readiness::WindowVisible;
    m_windowMode = command.windowMode;
    const QStringList &args = command.args;

    m_engine.setProcessEnvironment(engineEnvironment());
    m_engine.setProcessChannelMode(QProcess::ForwardedChannels);
    m_engine.setWorkingDirectory(QFileInfo(m_enginePath).absolutePath());

    if (!setsid.isEmpty()) {
        // setsid 会 exec 引擎而不 fork(QProcess 子进程不是进程组组长),
        // 因此 processId() 仍是引擎 pid,kill(-pid) 也能覆盖 mpv/CEF 子进程。
        m_engine.setProgram(setsid);
        m_engine.setArguments(QStringList{m_enginePath} << args);
    } else {
        m_engine.setProgram(m_enginePath);
        m_engine.setArguments(args);
    }

    QObject::connect(&m_engine,
                     qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
                     [this](int exitCode, QProcess::ExitStatus exitStatus) {
                         onEngineFinished(exitCode, exitStatus);
                     });

    qInfo().noquote() << QStringLiteral("正在启动引擎：%1 %2")
                             .arg(m_enginePath, args.join(QLatin1Char(' ')));
    m_engine.start();
    if (!m_engine.waitForStarted(toMs(kEngineStartTimeout))) {
        qCritical().noquote() << "启动引擎失败：" << m_engine.errorString();
        return false;
    }

    return true;
}

void Launcher::checkReady() {
    if (m_readySeen || finished()) {
        return;
    }

    // --window 引擎创建的是普通浮动窗口。窗口一出现就提升,而不是等首帧,
    // 否则引擎启动期间它会遮住整个桌面。原生 screen-root 窗口在显示前
    // 已自行完成配置。
    if (m_options.attach && m_windowMode && !m_enginePromoted && m_x11) {
        const QString error =
            m_x11->promoteEngineWindowOnce(m_engine.processId());
        if (error.isEmpty()) {
            m_enginePromoted = true;
        }
    }

    if (m_readiness == Readiness::WindowVisible) {
        if (m_x11 != nullptr && !m_x11->hasEngineWindow(m_engine.processId())) {
            m_windowSeen = false;
            return;
        }
        if (!m_windowSeen) {
            m_windowSeen = true;
            m_windowSeenTimer.start();
            return;
        }
        if (!m_windowSeenTimer.hasExpired(toMs(kWindowSettleTimeout))) {
            return;
        }
    } else {
        const QFileInfo info(m_readyPath);
        if (!info.isFile() || info.ownerId() != ::getuid()) {
            return;
        }
    }

    m_readySeen = true;
    m_readyTimer.stop();
    qInfo().noquote() << "引擎首帧已就绪";

    if (!m_options.attach) {
        return;
    }

    const qint64 enginePid = m_engine.processId();
    const QString promoteError = m_x11->promoteEngineWindowOnce(enginePid);
    if (!promoteError.isEmpty()) {
        fail(QStringLiteral("引擎没有提供可用的 X11 桌面窗口：%1\n"
                            "旧版引擎请使用 --window，或升级到支持 "
                            "--x11-presentation desktop-window 的版本")
                 .arg(promoteError));
        return;
    }

    const quint32 engineWindow =
        static_cast<quint32>(m_x11->engineWindowId(enginePid));
    const QString error = m_shell.attach(engineWindow);
    if (!error.isEmpty()) {
        fail(QStringLiteral("桌面挂接失败：%1").arg(error));
        return;
    }

    m_engineWindow = engineWindow;
    m_desktopTimer.start();
    syncDesktopState();

    qInfo().noquote() << "桌面已挂接";
}

void Launcher::syncDesktopState() {
    if (!m_x11 || m_engineWindow == 0) {
        return;
    }

    const qint64 shellPid = m_shell.injectedPid();
    if (shellPid <= 0) {
        return;
    }

    const bool showing = m_x11->showingDesktop();

    if (!m_engineAllDesktops) {
        m_x11->setAllDesktops(m_engineWindow);
        m_engineAllDesktops = true;
    }

    // 注入的 peony 生命周期内 shell 窗口相对稳定。定期重扫(尚无窗口时
    // 立即重扫),以发现延迟映射的窗口或输出热插拔。
    if (m_shellWindows.isEmpty() ||
        ++m_desktopTicks % kDesktopRescanTicks == 0) {
        const std::vector<xcb_window_t> windows =
            m_x11->findPeonyDesktopWindows(shellPid);
        QList<quint32> ids;
        ids.reserve(static_cast<int>(windows.size()));
        std::ranges::transform(
            windows, std::back_inserter(ids),
            [](xcb_window_t window) { return static_cast<quint32>(window); });
        if (ids != m_shellWindows) {
            m_shellWindows = ids;
            for (const quint32 window : m_shellWindows) {
                m_x11->setAllDesktops(window);
            }
        }
    }

    // 每个 tick 只推进一步状态,同时修复 shim 初始状态被丢弃或竞争的情况
    // (例如 peony 还在 map 时 BELOW 丢失)。
    for (const quint32 window : m_shellWindows) {
        m_x11->ensurePeonyShowDesktopState(window, showing);
    }
}

void Launcher::handleSignals() {
    unsigned char byte = 0;
    while (::read(m_signalFds[0], &byte, 1) == 1) {
        if (finished()) {
            return;
        }

        const int signal = static_cast<int>(byte);
        if (shuttingDown()) {
            qWarning().noquote() << "收到第二个信号，正在强制结束引擎";
            signalEngine(SIGKILL);
            if (m_engine.state() != QProcess::NotRunning) {
                m_engine.waitForFinished(toMs(kKillWait));
            }
            finish(kSignalExitBase + SIGKILL);
            return;
        }

        m_lifecycle = Lifecycle::ShuttingDown;
        m_readyTimer.stop();
        m_desktopTimer.stop();
        qInfo().noquote()
            << QStringLiteral("收到信号 %1，正在停止").arg(signal);
        m_shell.detach();

        if (m_engine.state() == QProcess::NotRunning) {
            finish(kSignalExitBase + signal);
            return;
        }

        signalEngine(signal);
        QTimer::singleShot(toMs(kTerminateWait), [this] {
            if (finished() || m_engine.state() == QProcess::NotRunning) {
                return;
            }
            qWarning().noquote() << "引擎未能及时停止，正在强制结束";
            signalEngine(SIGKILL);
            QTimer::singleShot(toMs(kKillWait), [this] {
                if (!finished() && m_engine.state() != QProcess::NotRunning) {
                    m_engine.waitForFinished(toMs(kFinalWait));
                    finish(kSignalExitBase + SIGKILL);
                }
            });
        });
    }
}

void Launcher::onEngineFinished(int exitCode, QProcess::ExitStatus exitStatus) {
    if (finished()) {
        return;
    }

    int code = exitStatus == QProcess::CrashExit ? kSignalExitBase + exitCode
                                                 : exitCode;
    if (!shuttingDown()) {
        if (m_options.attach && !m_readySeen) {
            qCritical().noquote()
                << QStringLiteral("引擎在首帧前退出，退出码 %1").arg(code);
            if (code == 0) {
                code = 1;
            }
        } else {
            qInfo().noquote()
                << QStringLiteral("引擎已退出，退出码 %1").arg(code);
        }
    }

    finish(code);
}

void Launcher::fail(const QString &message, int exitCode) {
    if (finished()) {
        return;
    }

    qCritical().noquote() << message;
    m_lifecycle = Lifecycle::Finished;
    stopEngineBlocking();
    cleanup(exitCode);
}

void Launcher::finish(int exitCode) {
    if (finished()) {
        return;
    }

    m_lifecycle = Lifecycle::Finished;
    cleanup(exitCode);
}

void Launcher::cleanup(int exitCode) {
    m_lifecycle = Lifecycle::Finished;
    m_exitCode = exitCode;
    m_readyTimer.stop();
    m_desktopTimer.stop();
    m_shell.detach();
    if (!m_readyPath.isEmpty()) {
        QFile::remove(m_readyPath);
    }
    QCoreApplication::exit(exitCode);
}

void Launcher::signalEngine(int signal) {
    const qint64 pid = m_engine.processId();
    if (pid <= 0) {
        return;
    }

    const auto child = static_cast<pid_t>(pid);
    if (::kill(-child, signal) != 0) {
        ::kill(child, signal);
    }
}

void Launcher::stopEngineBlocking() {
    if (m_engine.state() == QProcess::NotRunning) {
        return;
    }

    signalEngine(SIGTERM);
    if (!m_engine.waitForFinished(toMs(kTerminateWait))) {
        signalEngine(SIGKILL);
        m_engine.waitForFinished(toMs(kKillWait));
    }
}
