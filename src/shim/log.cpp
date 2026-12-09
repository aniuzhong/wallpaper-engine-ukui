#include "log.h"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <fcntl.h>
#include <pwd.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

// 日志路径按 XDG_DATA_HOME / HOME 回退。shim_log_path 必须与
// PeonyDesktop::logPath() 保持一致;目录由 supervisor 创建,这里只追加。
namespace {

std::string home_dir() {
    const char *home = getenv("HOME");
    if (home != nullptr && *home != '\0') {
        return home;
    }
    if (const passwd *pw = getpwuid(getuid());
        pw != nullptr && pw->pw_dir != nullptr) {
        return pw->pw_dir;
    }
    return {};
}

std::string data_home() {
    const char *dataHome = getenv("XDG_DATA_HOME");
    if (dataHome != nullptr && *dataHome != '\0') {
        return dataHome;
    }
    return home_dir() + "/.local/share";
}

std::string shim_log_path() {
    return data_home() + "/wallpaper-engine-ukui/peony-alpha.log";
}

// 首次调用时解析路径并打开日志;fd 在进程内共享,
// O_CLOEXEC 不传给子进程。
int log_fd() {
    static const int fd = []() {
        const std::string path = shim_log_path();
        if (path.empty()) {
            return -1;
        }
        return open(path.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC,
                    0644);
    }();
    return fd;
}

} // namespace

// 栈缓冲 + write(2):首次打开后不再分配堆内存;O_APPEND 让多进程日志尽量
// 整行写入。行首带墙钟与 pid,便于对照 peony 的重启代际。
void shim_log(const char *format, ...) {
    const int fd = log_fd();
    if (fd < 0) {
        return;
    }

    timespec now{};
    clock_gettime(CLOCK_REALTIME, &now);
    std::array<char, 1024> buffer{};
    int length = snprintf(buffer.data(), buffer.size(), "%lld.%03ld [pid %ld] ",
                          static_cast<long long>(now.tv_sec),
                          now.tv_nsec / 1000000L, static_cast<long>(getpid()));
    if (length < 0 || static_cast<size_t>(length) >= buffer.size()) {
        return;
    }

    const size_t space = buffer.size() - static_cast<size_t>(length);
    va_list arguments;
    va_start(arguments, format);
    const int appended =
        vsnprintf(buffer.data() + length, space, format, arguments);
    va_end(arguments);
    if (appended < 0) {
        return;
    }
    length +=
        static_cast<int>(std::min(static_cast<size_t>(appended), space - 1));

    if (length <= 0 || buffer[static_cast<size_t>(length) - 1] != '\n') {
        if (length >= static_cast<int>(buffer.size()) - 1) {
            length = static_cast<int>(buffer.size()) - 2;
        }
        buffer[static_cast<size_t>(length)] = '\n';
        ++length;
    }

    size_t written = 0;
    while (written < static_cast<size_t>(length)) {
        const ssize_t n = write(fd, buffer.data() + written,
                                static_cast<size_t>(length) - written);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            break;
        }
        written += static_cast<size_t>(n);
    }
}
