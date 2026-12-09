// wallpaper-engine-ukui 入口:解析命令行,构造 LaunchOptions,
// 然后交给 Launcher 运行。

#include "launcher.hpp"

#include <QtCore/QCoreApplication>
#include <QtCore/QDebug>
#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QTextStream>

#include <optional>

#ifndef WALLPAPER_ENGINE_UKUI_VERSION
#define WALLPAPER_ENGINE_UKUI_VERSION "0.0.0"
#endif

namespace {

constexpr int kUsageExitCode = 2;
constexpr int kMaxReadyTimeoutSec = 3600;

void printUsage(QTextStream &out) {
    out.setCodec("UTF-8");
    out << QString::fromUtf8(
        R"(用法：wallpaper-engine-ukui [选项] [--] [引擎参数...]

选项：
  --engine PATH        指定 linux-wallpaperengine 可执行文件或发布包目录
  --no-attach          不挂接 UKUI 桌面（测试/调试用）
  --restore            恢复干净的 peony 桌面后退出
  --ready-timeout SEC  首帧超时（秒，默认 60）
  -h, --help           显示帮助
  --version            显示版本

引擎按 --engine、$LWE_BIN、编译时默认路径、PATH 的顺序查找。
其余参数会原样传给引擎；与管理程序选项冲突的参数请放在 -- 之后。

使用 --screen-root/--screen-span 时，如果引擎支持，管理程序会自动
选择 desktop-window X11 后端。旧版引擎可以使用 --window，管理程序
会把该窗口提升到桌面层。
)");
}

struct Option {
    QString name;
    std::optional<QString> value;
};

[[nodiscard]] Option splitOption(const QString &arg) {
    const int equals = arg.indexOf(QLatin1Char('='));
    if (equals < 0) {
        return {arg, std::nullopt};
    }
    return {arg.left(equals), arg.mid(equals + 1)};
}

[[nodiscard]] std::optional<int> parseTimeout(const QString &value) {
    bool ok = false;
    const int seconds = value.toInt(&ok);
    if (!ok || seconds <= 0 || seconds > kMaxReadyTimeoutSec) {
        return std::nullopt;
    }
    return seconds;
}

} // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(
        QStringLiteral("wallpaper-engine-ukui"));
    QCoreApplication::setApplicationVersion(
        QStringLiteral(WALLPAPER_ENGINE_UKUI_VERSION));
    qSetMessagePattern(QStringLiteral(
        "[%{time yyyy-MM-dd hh:mm:ss.zzz}] [%{type}] %{message}"));

    QTextStream out(stdout);
    const QStringList args = app.arguments().mid(1);

    if (args.isEmpty()) {
        printUsage(out);
        return kUsageExitCode;
    }

    LaunchOptions options;
    QString error;

    for (int i = 0; i < args.size(); ++i) {
        const QString &arg = args[i];

        if (arg == QStringLiteral("--")) {
            options.engineArgs = args.mid(i + 1);
            break;
        }
        if (arg == QStringLiteral("-h") || arg == QStringLiteral("--help")) {
            printUsage(out);
            return 0;
        }
        if (arg == QStringLiteral("--version")) {
            out << "wallpaper-engine-ukui "
                << QCoreApplication::applicationVersion() << "\n";
            return 0;
        }
        if (arg == QStringLiteral("--no-attach")) {
            options.attach = false;
            continue;
        }
        if (arg == QStringLiteral("--restore")) {
            PeonyDesktop desktop;
            desktop.detach(PeonyDesktop::RestoreMode::Force);
            return 0;
        }

        Option option = splitOption(arg);
        if (option.name == QStringLiteral("--engine") ||
            option.name == QStringLiteral("--ready-timeout")) {
            if (!option.value) {
                if (i + 1 >= args.size()) {
                    error =
                        QStringLiteral("选项 %1 缺少参数值").arg(option.name);
                    break;
                }
                option.value = args[++i];
            }
            if (option.value->isEmpty()) {
                error = QStringLiteral("选项 %1 的参数值为空").arg(option.name);
                break;
            }
            if (option.name == QStringLiteral("--engine")) {
                options.enginePath = *option.value;
            } else {
                const std::optional<int> seconds = parseTimeout(*option.value);
                if (!seconds) {
                    error = QStringLiteral("--ready-timeout 参数无效：%1")
                                .arg(*option.value);
                    break;
                }
                options.readyTimeoutSec = *seconds;
            }
            continue;
        }

        options.engineArgs = args.mid(i);
        break;
    }

    if (!error.isEmpty()) {
        qCritical().noquote() << error;
        printUsage(out);
        return kUsageExitCode;
    }

    Launcher launcher;
    const int rc = launcher.run(options);
    if (rc != 0) {
        return rc;
    }

    return app.exec();
}
