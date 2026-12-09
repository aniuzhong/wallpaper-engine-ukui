#include "peony_desktop.hpp"

#include <QtCore/QByteArray>
#include <QtCore/QCoreApplication>
#include <QtCore/QDebug>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QProcess>
#include <QtCore/QProcessEnvironment>
#include <QtCore/QStandardPaths>
#include <QtCore/QStringList>

#include <QtDBus/QDBusConnection>
#include <QtDBus/QDBusInterface>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <ranges>
#include <thread>

#include <unistd.h>

namespace {

using namespace std::chrono_literals;

constexpr auto kStopTimeout = 3s;
constexpr auto kPollInterval = 100ms;
constexpr auto kAttachTimeout = 12s;
constexpr auto kRestoreTimeout = 10s;
constexpr auto kPeonyKillGrace = 300ms;

[[nodiscard]] constexpr int toMs(std::chrono::milliseconds duration) {
    return static_cast<int>(duration.count());
}

constexpr const char *kPeonyBinary = "peony-qt-desktop";
constexpr const char *kShimMarker = "peony-alpha";
constexpr const char *kShimWallpaperEnv = "PEONY_ALPHA_WALLPAPER";
constexpr const char *kAccountsBackgroundDir =
    "/var/lib/AccountsService/backgrounds/";
constexpr const char *kSessionManagerService = "org.gnome.SessionManager";
constexpr const char *kSessionManagerPath = "/org/gnome/SessionManager";
constexpr const char *kSessionManagerIface = "org.gnome.SessionManager";

QString cleanPath(const QString &value) {
    QString result = value.trimmed();
    if (result.size() >= 2 && ((result.startsWith(QLatin1Char('\'')) &&
                                result.endsWith(QLatin1Char('\''))) ||
                               (result.startsWith(QLatin1Char('"')) &&
                                result.endsWith(QLatin1Char('"'))))) {
        result = result.mid(1, result.size() - 2);
    }
    return result;
}

bool hasUnsafePreloadCharacters(const QString &path) {
    return path.contains(QLatin1Char(' ')) ||
           path.contains(QLatin1Char('\t')) || path.contains(QLatin1Char(':'));
}

QString findProgram(const QString &name) {
    const QString path = QStandardPaths::findExecutable(name);
    if (!path.isEmpty()) {
        return path;
    }
    const QString absolute = QStringLiteral("/usr/bin/%1").arg(name);
    return QFileInfo::exists(absolute) ? absolute : QString{};
}

QProcessEnvironment sanitizedEnvironment(QProcessEnvironment environment) {
    environment.remove(QStringLiteral("LD_PRELOAD"));
    environment.remove(QString::fromLatin1(kShimWallpaperEnv));
    return environment;
}

struct DefaultEnvironment {
    const char *key;
    const char *value;
};

constexpr DefaultEnvironment kEnvironmentDefaults[] = {
    {.key = "QT_QPA_PLATFORMTHEME", .value = "ukui"},
    {.key = "QT_QPA_PLATFORM", .value = "xcb"},
    {.key = "XDG_CURRENT_DESKTOP", .value = "UKUI"},
    {.key = "XDG_SESSION_DESKTOP", .value = "ukui"},
    {.key = "DESKTOP_SESSION", .value = "ukui"},
};

// 注入的 shell 是 supervisor 的子进程,不属于 UKUI session manager。从最小
// 环境(systemd、服务、裸 shell)启动时,补上 UKUI 主题和图标所需的会话
// 变量;捕获环境中已有的值不覆盖。
void applyUkuiSessionDefaults(QProcessEnvironment &environment) {
    for (const auto &[key, value] : kEnvironmentDefaults) {
        const QString name = QString::fromLatin1(key);
        if (!environment.contains(name)) {
            environment.insert(name, QString::fromLatin1(value));
        }
    }
}

QProcessEnvironment readProcessEnvironment(qint64 pid) {
    QProcessEnvironment environment;
    QFile file(QStringLiteral("/proc/%1/environ").arg(pid));
    if (!file.open(QIODevice::ReadOnly)) {
        return environment;
    }

    const QByteArray data = file.readAll();
    for (const QByteArray &entry : data.split('\0')) {
        if (entry.isEmpty()) {
            continue;
        }
        const int equals = entry.indexOf('=');
        if (equals <= 0) {
            continue;
        }
        environment.insert(QString::fromLocal8Bit(entry.left(equals)),
                           QString::fromLocal8Bit(entry.mid(equals + 1)));
    }
    return environment;
}

QProcessEnvironment cleanEnvironment() {
    return sanitizedEnvironment(QProcessEnvironment::systemEnvironment());
}

} // namespace

PeonyDesktop::~PeonyDesktop() { detach(); }

PeonyDesktop::Status PeonyDesktop::inspect() const {
    const QList<qint64> pids = findPids();
    if (pids.isEmpty()) {
        return {};
    }

    const qint64 pid = pids.first();
    return Status{
        .pid = pid,
        .injected = shimMapped(pid),
    };
}

QList<qint64> PeonyDesktop::findPids() {
    QList<qint64> pids;
    const QDir proc(QStringLiteral("/proc"));
    const QStringList entries =
        proc.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);

    for (const QString &entry : entries) {
        bool ok = false;
        const qint64 pid = entry.toLongLong(&ok);
        if (!ok) {
            continue;
        }
        if (QFileInfo(QStringLiteral("/proc/%1").arg(pid)).ownerId() !=
            ::getuid()) {
            continue;
        }

        QFile cmdline(QStringLiteral("/proc/%1/cmdline").arg(pid));
        if (!cmdline.open(QIODevice::ReadOnly)) {
            continue;
        }
        if (isPeonyDesktopCmdline(cmdline.readAll())) {
            pids.append(pid);
        }
    }
    return pids;
}

bool PeonyDesktop::isPeonyDesktopCmdline(const QByteArray &cmdline) {
    const QList<QByteArray> parts = cmdline.split('\0');
    const auto first = std::ranges::find_if(
        parts, [](const QByteArray &part) { return !part.isEmpty(); });
    if (first == parts.end()) {
        return false;
    }
    const QString argv0 = QString::fromLocal8Bit(*first);
    return QFileInfo(argv0).fileName() == QString::fromLatin1(kPeonyBinary);
}

bool PeonyDesktop::shimMapped(qint64 pid) {
    if (pid <= 0) {
        return false;
    }
    QFile maps(QStringLiteral("/proc/%1/maps").arg(pid));
    if (!maps.open(QIODevice::ReadOnly)) {
        return false;
    }
    return maps.readAll().contains(kShimMarker);
}

void PeonyDesktop::stopSessionManagedDesktop() {
    QDBusInterface sessionManager(QString::fromLatin1(kSessionManagerService),
                                  QString::fromLatin1(kSessionManagerPath),
                                  QString::fromLatin1(kSessionManagerIface),
                                  QDBusConnection::sessionBus());
    if (!sessionManager.isValid()) {
        return;
    }

    // stopModule 的 key 是桌面文件名,不是进程名;该调用会把模块标记为
    // 终止,避免被重新拉起。
    sessionManager.call(QDBus::NoBlock, QStringLiteral("stopModule"),
                        QStringLiteral("peony-desktop.desktop"));
    // 该方法是 Q_NOREPLY;在发送 SIGTERM 前给 session manager 一点处理时间。
    std::this_thread::sleep_for(kPollInterval);
}

void PeonyDesktop::stopPeony() {
    stopSessionManagedDesktop();

    for (const qint64 pid : findPids()) {
        ::kill(static_cast<pid_t>(pid), SIGTERM);
    }

    const auto deadline = std::chrono::steady_clock::now() + kStopTimeout;
    while (std::chrono::steady_clock::now() < deadline) {
        if (findPids().isEmpty()) {
            break;
        }
        std::this_thread::sleep_for(kPollInterval);
    }

    for (const qint64 pid : findPids()) {
        ::kill(static_cast<pid_t>(pid), SIGKILL);
    }
    std::this_thread::sleep_for(kPeonyKillGrace);
}

void PeonyDesktop::clearSingleInstanceLocks() {
    const QDir tmp(QStringLiteral("/tmp"));
    const QStringList locks = tmp.entryList(
        QStringList{QStringLiteral("qtsingleapp-peonyq*")},
        QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    for (const QString &lock : locks) {
        QFile::remove(tmp.filePath(lock));
    }
}

PeonyDesktop::WallpaperSource PeonyDesktop::wallpaperList() {
    const WallpaperSource fallback{
        .path = QString::fromLatin1(kAccountsBackgroundDir),
        .expectNullify = false,
    };

    QProcess gsettings;
    gsettings.setProgram(QStringLiteral("gsettings"));
    gsettings.setArguments(QStringList{QStringLiteral("get"),
                                       QStringLiteral("org.mate.background"),
                                       QStringLiteral("picture-filename")});
    gsettings.setProcessEnvironment(cleanEnvironment());
    gsettings.start();
    if (!gsettings.waitForStarted(1000) || !gsettings.waitForFinished(3000)) {
        gsettings.kill();
        gsettings.waitForFinished(1000);
        return fallback;
    }

    const QString path =
        cleanPath(QString::fromLocal8Bit(gsettings.readAllStandardOutput()));
    if (path.isEmpty() || !QFileInfo::exists(path)) {
        return fallback;
    }

    return WallpaperSource{
        .path = path,
        .expectNullify = true,
    };
}

QString PeonyDesktop::dataDir() {
    QString base =
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    if (base.isEmpty()) {
        base = QDir::homePath() + QStringLiteral("/.local/share");
    }
    const QString dir =
        QDir(base).filePath(QStringLiteral("wallpaper-engine-ukui"));
    QDir().mkpath(dir);
    return dir;
}

QString PeonyDesktop::logPath() {
    return QDir(dataDir()).filePath(QStringLiteral("peony-alpha.log"));
}

// peony 及其插件会向 stdout/stderr 输出大量日志。把输出重定向到文件,
// 避免脱离 supervisor 后在终端继续打印。
QString PeonyDesktop::stdioLogPath() {
    return QDir(dataDir()).filePath(QStringLiteral("peony-desktop.log"));
}

QString PeonyDesktop::shimPath() {
    const QString override = qEnvironmentVariable("LWE_SHIM");
    if (!override.isEmpty()) {
        return override;
    }

    const QString local = QCoreApplication::applicationDirPath() +
                          QStringLiteral("/peony-alpha.so");
    if (QFileInfo::exists(local)) {
        return local;
    }

    const QString sibling =
        QCoreApplication::applicationDirPath() +
        QStringLiteral("/../libexec/wallpaper-engine-ukui/peony-alpha.so");
    if (QFileInfo::exists(sibling)) {
        return sibling;
    }

#ifdef LWE_SHIM_PATH
    const QString installed = QStringLiteral(LWE_SHIM_PATH);
    if (QFileInfo::exists(installed)) {
        return installed;
    }
#endif
    return {};
}

QString PeonyDesktop::stageShim(const QString &source, QString *error) {
    if (source.isEmpty() || !QFileInfo(source).isFile()) {
        *error = QStringLiteral("找不到 peony-alpha.so");
        return {};
    }

    // ld.so 会按空格和 ':' 拆分 LD_PRELOAD,因此把 shim 暂存到日志旁的
    // 稳定路径,而不是直接从构建目录加载。
    QString dir = dataDir();
    if (hasUnsafePreloadCharacters(dir)) {
        dir = QDir::tempPath() +
              QStringLiteral("/wallpaper-engine-ukui-%1").arg(::getuid());
        QDir().mkpath(dir);
    }

    const QString destination =
        QDir(dir).filePath(QStringLiteral("peony-alpha.so"));
    if (QFileInfo(source).canonicalFilePath() ==
        QFileInfo(destination).canonicalFilePath()) {
        return destination;
    }

    QFile input(source);
    if (!input.open(QIODevice::ReadOnly)) {
        *error =
            QStringLiteral("无法读取 %1：%2").arg(source, input.errorString());
        return {};
    }
    const QByteArray bytes = input.readAll();
    input.close();

    const QString temporary = destination + QStringLiteral(".staging");
    QFile output(temporary);
    if (!output.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("无法写入 %1：%2")
                     .arg(temporary, output.errorString());
        return {};
    }
    if (output.write(bytes) != bytes.size()) {
        *error = QStringLiteral("写入 %1 时发生短写").arg(temporary);
        output.close();
        QFile::remove(temporary);
        return {};
    }
    output.close();
    output.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                          QFileDevice::ExeOwner | QFileDevice::ReadGroup |
                          QFileDevice::ExeGroup | QFileDevice::ReadOther |
                          QFileDevice::ExeOther);

    QFile::remove(destination);
    if (!QFile::rename(temporary, destination)) {
        *error = QStringLiteral("无法把 shim 暂存到 %1").arg(destination);
        QFile::remove(temporary);
        if (!hasUnsafePreloadCharacters(source)) {
            return source;
        }
        return {};
    }
    return destination;
}

QString PeonyDesktop::startInjected(const QString &shim,
                                    const QString &wallpaper,
                                    quint32 engineWindow) {
    const QString peony = findProgram(QString::fromLatin1(kPeonyBinary));
    if (peony.isEmpty()) {
        return QStringLiteral("找不到 peony-qt-desktop");
    }

    const QString setsid = findProgram(QStringLiteral("setsid"));
    const QString env = findProgram(QStringLiteral("env"));
    if (setsid.isEmpty() || env.isEmpty()) {
        return QStringLiteral(
            "找不到 setsid/env；无法在不预加载辅助库的情况下启动注入桌面");
    }

    QStringList envArgs;
    envArgs << QStringLiteral("LD_PRELOAD=%1").arg(shim)
            << QStringLiteral("%1=%2").arg(
                   QString::fromLatin1(kShimWallpaperEnv), wallpaper);
    if (engineWindow != 0) {
        // shim 读取该变量,把空白桌面点击转发给壁纸窗口,同时保留 peony
        // 的全部桌面交互。
        envArgs << QStringLiteral("LINUX_WALLPAPER_ENGINE_WINDOW=0x%1")
                       .arg(engineWindow, 0, 16);
    }
    envArgs << peony << QStringLiteral("-w") << QStringLiteral("-d");

    // setsid/env 使用捕获的会话环境(已去掉 LD_PRELOAD);env 只在最终
    // exec peony 时应用 shim。把 peony 的 stdio 写入文件:该子进程会脱离
    // supervisor,否则会在退出后继续写终端。
    m_process = std::make_unique<QProcess>();
    m_process->setProgram(setsid);
    m_process->setArguments(QStringList{env} << envArgs);
    m_process->setProcessEnvironment(environmentForShell());
    m_process->setProcessChannelMode(QProcess::MergedChannels);
    m_process->setStandardOutputFile(stdioLogPath(), QIODevice::Append);
    m_process->setWorkingDirectory(QDir::homePath());

    m_process->start();
    if (!m_process->waitForStarted(3000)) {
        const QString error =
            QStringLiteral("启动注入的 peony-qt-desktop 失败：%1")
                .arg(m_process->errorString());
        m_process.reset();
        return error;
    }

    return {};
}

QString PeonyDesktop::waitInjected(bool expectNullify, int timeoutMs) {
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        if (m_process && m_process->state() == QProcess::NotRunning) {
            return QStringLiteral("注入的 peony-qt-desktop 在启动过程中退出");
        }

        for (const qint64 pid : findPids()) {
            if (!shimMapped(pid)) {
                continue;
            }
            if (expectNullify) {
                QFile log(logPath());
                if (!log.open(QIODevice::ReadOnly)) {
                    continue;
                }
                if (!log.readAll().contains("壁纸 pixmap 已替换为透明")) {
                    continue;
                }
            }
            m_injectedPid = pid;
            // 保持 m_restoreNeeded 为 true:即使注入进程在清理前已经退出,
            // detach 也必须启动一个干净的 shell。
            return {};
        }
        std::this_thread::sleep_for(kPollInterval);
    }

    return QStringLiteral("peony 未在 %1 毫秒内以注入状态启动（shim 日志：%2）")
        .arg(timeoutMs)
        .arg(logPath());
}

bool PeonyDesktop::waitClean(int timeoutMs) {
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        for (const qint64 pid : findPids()) {
            if (!shimMapped(pid)) {
                return true;
            }
        }
        std::this_thread::sleep_for(kPollInterval);
    }
    return false;
}

void PeonyDesktop::captureSessionEnvironment() {
    if (m_sessionEnvironmentCaptured) {
        return;
    }

    for (const qint64 pid : findPids()) {
        const QProcessEnvironment environment = readProcessEnvironment(pid);
        if (!environment.isEmpty()) {
            m_sessionEnvironment = environment;
            m_sessionEnvironmentCaptured = true;
            return;
        }
    }
}

QProcessEnvironment PeonyDesktop::environmentForShell() const {
    QProcessEnvironment environment =
        m_sessionEnvironmentCaptured ? m_sessionEnvironment
                                     : QProcessEnvironment::systemEnvironment();
    environment = sanitizedEnvironment(environment);
    applyUkuiSessionDefaults(environment);
    return environment;
}

QString PeonyDesktop::restoreClean(RestoreMode mode) {
    const bool ensureClean = mode == RestoreMode::Force;

    if (m_process) {
        if (m_process->state() != QProcess::NotRunning) {
            m_process->terminate();
            if (!m_process->waitForFinished(1000)) {
                m_process->kill();
                m_process->waitForFinished(1000);
            }
        }
        m_process.reset();
    }

    const QList<qint64> pids = findPids();
    if (pids.isEmpty() && !m_restoreNeeded && !ensureClean) {
        m_injectedPid = 0;
        return {};
    }

    if (!pids.isEmpty()) {
        const bool anyInjected = std::ranges::any_of(
            pids, [](qint64 pid) { return shimMapped(pid); });
        // 干净的 shell 已经是目标状态;--restore 不应为了证明执行过而
        // 重新启动它。
        if (!anyInjected && !m_restoreNeeded) {
            m_injectedPid = 0;
            return {};
        }
    }

    stopPeony();
    clearSingleInstanceLocks();

    const QString peony = findProgram(QString::fromLatin1(kPeonyBinary));
    if (peony.isEmpty()) {
        return QStringLiteral("找不到 peony-qt-desktop；无法恢复桌面");
    }

    const QString setsid = findProgram(QStringLiteral("setsid"));
    const QString shell = findProgram(QStringLiteral("sh"));
    if (shell.isEmpty()) {
        return QStringLiteral("找不到 sh；无法重定向 peony 的标准输出");
    }

    // startDetached() 会继承当前 stdio,而该 shell 要在 supervisor 退出后
    // 继续运行;通过 sh 重定向输出,避免终端被 peony 日志刷屏。
    const QString script =
        QStringLiteral("log=$1; shift; exec \"$@\" >>\"$log\" 2>&1");
    QStringList shellArgs{QStringLiteral("-c"), script, QStringLiteral("sh"),
                          stdioLogPath(),       peony,  QStringLiteral("-w"),
                          QStringLiteral("-d")};

    QProcess clean;
    if (!setsid.isEmpty()) {
        shellArgs.prepend(shell);
        clean.setProgram(setsid);
    } else {
        clean.setProgram(shell);
    }
    clean.setArguments(shellArgs);
    clean.setProcessEnvironment(environmentForShell());
    clean.setWorkingDirectory(QDir::homePath());

    qint64 pid = 0;
    if (!clean.startDetached(&pid)) {
        return QStringLiteral("启动干净的 peony-qt-desktop 失败：%1")
            .arg(clean.errorString());
    }

    if (!waitClean(toMs(kRestoreTimeout))) {
        return QStringLiteral("干净的 peony-qt-desktop 未出现");
    }

    m_restoreNeeded = false;
    m_injectedPid = 0;
    return {};
}

QString PeonyDesktop::attach(quint32 engineWindow) {
    captureSessionEnvironment();

    const Status status = inspect();
    if (status.injected) {
        m_injectedPid = status.pid;
        m_restoreNeeded = true;
        return {};
    }

    const QString source = shimPath();
    if (source.isEmpty()) {
        return QStringLiteral(
            "找不到 peony-alpha.so；请构建 shim 或设置 LWE_SHIM");
    }

    QString error;
    const QString shim = stageShim(source, &error);
    if (shim.isEmpty()) {
        return error;
    }

    const WallpaperSource wallpaper = wallpaperList();

    const QString dir = dataDir();
    QDir().mkpath(dir);
    QFile::remove(logPath());

    stopPeony();
    clearSingleInstanceLocks();
    m_restoreNeeded = true;

    error = startInjected(shim, wallpaper.path, engineWindow);
    if (!error.isEmpty()) {
        const QString restoreError = restoreClean();
        if (!restoreError.isEmpty()) {
            error += QStringLiteral("；恢复失败：%1").arg(restoreError);
        }
        return error;
    }

    error = waitInjected(wallpaper.expectNullify, toMs(kAttachTimeout));
    if (!error.isEmpty()) {
        const QString restoreError = restoreClean();
        if (!restoreError.isEmpty()) {
            error += QStringLiteral("；恢复失败：%1").arg(restoreError);
        }
        return error;
    }

    return {};
}

void PeonyDesktop::detach(RestoreMode mode) {
    const QString error = restoreClean(mode);
    if (!error.isEmpty()) {
        qWarning().noquote() << "恢复 peony-qt-desktop 失败：" << error;
    }
}
