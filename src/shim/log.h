#pragma once

// printf 风格日志,写入 $XDG_DATA_HOME/wallpaper-engine-ukui/peony-alpha.log
// (默认 ~/.local/share/wallpaper-engine-ukui/peony-alpha.log)。
// 实现在 log.cpp;整个进程共享同一个日志 fd。
void shim_log(const char *format, ...) __attribute__((format(printf, 1, 2)));
