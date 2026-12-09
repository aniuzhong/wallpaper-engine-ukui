#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "log.h"
#include "shim_common.h"

#include <QByteArray>
#include <QFileInfo>
#include <QPixmap>
#include <QString>
#include <QStringList>
#include <Qt>

#include <algorithm>
#include <cstdlib>

// ---- QPixmap 构造器钩子 ----
//
// peony 通过 QPixmap(路径) 加载壁纸。命中 PEONY_ALPHA_WALLPAPER
// 列表或系统壁纸目录时替换为同尺寸透明 pixmap,让下层引擎桌面透出。
//
// peony 引用的符号是
//   _ZN7QPixmapC1ERK7QStringPKc6QFlagsIN2Qt19ImageConversionFlagEE
// (nm -D /usr/bin/peony-qt-desktop)。这里以精确 mangled 名导出普通函数,
// 再经 dlsym(RTLD_NEXT) 调用真构造器,无需包含 Qt 私有头文件。

namespace {

using pixmap_ctor3_t = void (*)(QPixmap *, const QString &, const char *,
                                Qt::ImageConversionFlags);

// PEONY_ALPHA_WALLPAPER 是冒号分隔的路径列表;命中完整路径或
// 文件名即替换。/var/lib/AccountsService/backgrounds/ 和系统壁纸目录
// 整体视为壁纸,因为 peony 可能加载 accountsservice 归一化后的路径或
// 发行版默认图。
static constexpr const char *k_accounts_background_dir =
    "/var/lib/AccountsService/backgrounds/";
static constexpr const char *k_system_background_dirs[] = {
    "/usr/share/backgrounds/",
    "/usr/share/wallpapers/",
};

bool is_wallpaper_path(const QString &file_name) {
    const char *list = getenv(k_wallpaper_env);
    if (!list || !*list) {
        return false;
    }
    if (file_name.isEmpty()) {
        return false;
    }
    if (file_name.startsWith(k_accounts_background_dir)) {
        return true;
    }
    if (std::ranges::any_of(k_system_background_dirs, [&](const char *dir) {
            return file_name.startsWith(QLatin1String(dir));
        })) {
        return true;
    }
    const QString base = QFileInfo(file_name).fileName();
    // Qt 5.12 使用 QString::SkipEmptyParts;Qt::SkipEmptyParts 从 5.14 起。
    const QStringList entries = QString::fromLocal8Bit(list).split(
        QLatin1Char(':'), QString::SkipEmptyParts);
    return entries.contains(file_name) || entries.contains(base);
}

void nullify_if_wallpaper(QPixmap *pm, const QString &file_name) {
    if (!pm->isNull() && is_wallpaper_path(file_name)) {
        // 同尺寸全透明替换;fill(transparent) 得到合法的预乘 alpha=0 像素
        QPixmap transparent(pm->size());
        transparent.fill(Qt::transparent);
        *pm = transparent;
        const QByteArray name = file_name.toUtf8();
        shim_log("[shim] 壁纸 pixmap 已替换为透明：%s（%dx%d）\n",
                 name.constData(), pm->size().width(), pm->size().height());
    }
}

} // namespace

// 以下符号是 ABI 而非 API:名称必须是 mangled 名/C 库符号,
// 不可改动。

extern "C" __attribute__((visibility("default"))) void
_ZN7QPixmapC1ERK7QStringPKc6QFlagsIN2Qt19ImageConversionFlagEE(
    QPixmap *pm, const QString &file_name, const char *format,
    Qt::ImageConversionFlags flags) {
    static const pixmap_ctor3_t real = next_symbol<pixmap_ctor3_t>(
        "_ZN7QPixmapC1ERK7QStringPKc6QFlagsIN2Qt19ImageConversionFlagEE");
    real(pm, file_name, format, flags);
    nullify_if_wallpaper(pm, file_name);
}

extern "C" __attribute__((visibility("default"))) void
_ZN7QPixmapC2ERK7QStringPKc6QFlagsIN2Qt19ImageConversionFlagEE(
    QPixmap *pm, const QString &file_name, const char *format,
    Qt::ImageConversionFlags flags) {
    static const pixmap_ctor3_t real = next_symbol<pixmap_ctor3_t>(
        "_ZN7QPixmapC2ERK7QStringPKc6QFlagsIN2Qt19ImageConversionFlagEE");
    real(pm, file_name, format, flags);
    nullify_if_wallpaper(pm, file_name);
}
