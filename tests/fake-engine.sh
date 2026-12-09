#!/bin/bash
# 契约测试用的假引擎：只实现 linux-wallpaperengine 的少量 CLI，
# 用于覆盖管理程序的能力探测、参数注入、就绪判断和生命周期路径。
set -eu

mode="${FAKE_ENGINE_MODE:-ready}"
caps="${FAKE_ENGINE_CAPS:-native}"
log="${FAKE_ENGINE_LOG:-}"
screenshot=""
delay=""
term_file="${FAKE_ENGINE_TERM:-}"
screen_mode=0
window_mode=0

if [ "${1:-}" = "--help" ]; then
    echo "用法：fake-engine [选项] 背景 ID"
    echo "  --window、--screen-root、--screen-span、--bg、--screenshot"
    if [ "$caps" = "native" ]; then
        echo "  --x11-presentation root-pixmap 或 desktop-window"
    fi
    exit 0
fi

if [ -n "$log" ]; then
    : > "$log"
    for arg in "$@"; do
        printf '%s\n' "$arg" >> "$log"
    done
fi

while [ "$#" -gt 0 ]; do
    case "$1" in
        --screenshot)
            screenshot="${2:-}"
            shift 2
            ;;
        --screenshot=*)
            screenshot="${1#--screenshot=}"
            shift
            ;;
        --screenshot-delay)
            delay="${2:-}"
            shift 2
            ;;
        --screenshot-delay=*)
            delay="${1#--screenshot-delay=}"
            shift
            ;;
        --screen-root|--screen-span|-r)
            screen_mode=1
            shift
            ;;
        --screen-root=*|--screen-span=*)
            screen_mode=1
            shift
            ;;
        --window|-w)
            window_mode=1
            shift
            ;;
        --window=*)
            window_mode=1
            shift
            ;;
        *)
            shift
            ;;
    esac
done

write_frame() {
    # 新引擎在所有输出模式下都会写就绪标记。
    if [ "$caps" = "native" ] && [ -n "${XDG_RUNTIME_DIR:-}" ] &&
        { [ "$screen_mode" = "1" ] || [ "$window_mode" = "1" ]; }; then
        : > "$XDG_RUNTIME_DIR/wallpaperengine.ready"
    fi
    if [ -n "$screenshot" ]; then
        printf 'PNG\n' > "$screenshot"
    fi
}

case "$mode" in
    ready)
        write_frame
        sleep 2
        exit 0
        ;;
    timeout)
        # 永不产生首帧；管理程序必须超时。
        exec sleep 30
        ;;
    exit7)
        write_frame
        sleep 0.3
        exit 7
        ;;
    crash)
        write_frame
        sleep 0.3
        kill -SEGV $$
        ;;
    trap)
        write_frame
        trap 'if [ -n "$term_file" ]; then echo term > "$term_file"; fi; exit 0' TERM INT
        while :; do sleep 0.1; done
        ;;
    *)
        printf '未知的 FAKE_ENGINE_MODE=%s\n' "$mode" >&2
        exit 2
        ;;
esac
