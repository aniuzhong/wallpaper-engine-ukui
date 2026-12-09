#pragma once

#include <dlfcn.h>

#include <cstdlib>
#include <type_traits>

// 所有 hook 共用的环境变量开关与动态符号解析。

inline constexpr const char *k_wallpaper_env = "PEONY_ALPHA_WALLPAPER";

[[nodiscard]] inline bool shim_enabled() {
    const char *value = getenv(k_wallpaper_env);
    return value && *value;
}

// 从当前 DSO 之后解析被拦截符号;调用方用函数局部 static
// 缓存结果。
template <typename Function>
    requires std::is_pointer_v<Function>
[[nodiscard]] Function next_symbol(const char *name) {
    return reinterpret_cast<Function>(dlsym(RTLD_NEXT, name));
}
