// peony-alpha.so:LD_PRELOAD 拦截层,让 peony-qt-desktop 使用透明桌面,
// 并把空白桌面的左键事件复制给下层引擎窗口。被钩符号经
// dlsym(RTLD_NEXT) 链到真实现,不修改宿主内存。
//
// 未设置 PEONY_ALPHA_WALLPAPER 时,壁纸/属性改写和点击转发关闭;
// constructor 仍会清除 LD_PRELOAD,避免传给子进程。
//
// 拦截点:QPixmap 构造器、xcb_change_property、XChangeProperty。
// ABI 对照 peony 3.20.4.14 / Qt 5.12。
//
// 堆叠:引擎(DESKTOP 层)< peony(NORMAL+BELOW,透明)< 普通窗口。

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "desktop_click_forwarder.h"
#include "log.h"
#include "shim_common.h"

#include <cstdlib>

// ---- 阻止 LD_PRELOAD 传染给子进程 ----
//
// LD_PRELOAD 会被 peony 的子进程继承;本库含未解析的 Qt 符号,
// 非 Qt 子进程会因 qt_version_tag 未定义而启动失败。constructor
// 执行时库已映射,清除变量即可。
__attribute__((constructor)) static void shim_drop_preload_for_children() {
    shim_log("[shim] 拦截层已映射，启用=%d\n", shim_enabled() ? 1 : 0);
    unsetenv("LD_PRELOAD");
    shim_log("[shim] 已清除 LD_PRELOAD，子进程可正常加载\n");

    if (shim_enabled()) {
        start_click_forwarder();
    }
}
