#!/bin/bash
# 需要手动启用的实机集成测试。它会停止并重启真实的
# peony-qt-desktop，因此故意不纳入 CTest。
#
# 用法：
#   LWE_TEST_ATTACH=1 ./tests/attach-live.sh \
#       ./build/wallpaper-engine-ukui \
#       /path/to/linux-wallpaperengine \
#       /path/to/wallpaper_engine/project-or-workshop-dir \
#       [输出名]
#
# 默认输出为 DP-0。管理程序会为该引擎注入
# --x11-presentation desktop-window。
set -euo pipefail

if [ "${LWE_TEST_ATTACH:-}" != "1" ]; then
    echo "请设置 LWE_TEST_ATTACH=1 后再运行实机测试" >&2
    exit 0
fi

wrapper="${1:?用法：attach-live.sh 管理程序 引擎 壁纸 [输出]}"
engine="${2:?缺少引擎路径}"
background="${3:?缺少壁纸路径}"
output="${4:-DP-0}"

[ -n "${DISPLAY:-}" ] || { echo "未设置 DISPLAY" >&2; exit 1; }
[ -x "$wrapper" ] || { echo "管理程序不可执行：$wrapper" >&2; exit 1; }
[ -x "$engine" ] || { echo "引擎不可执行：$engine" >&2; exit 1; }

tmp="$(mktemp -d "${TMPDIR:-/tmp}/wallpaper-engine-ukui-live.XXXXXX")"
log="$tmp/wrapper.log"
wpid=""

cleanup() {
    if [ -n "$wpid" ] && kill -0 "$wpid" 2>/dev/null; then
        kill -TERM "$wpid" 2>/dev/null || true
        wait "$wpid" 2>/dev/null || true
    fi
    # 双保险：管理程序通常会在退出时自行恢复 peony。
    "$wrapper" --restore >/dev/null 2>&1 || true
    rm -rf "$tmp"
}
trap cleanup EXIT INT TERM HUP QUIT

XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/$(id -u)}" \
    "$wrapper" --engine "$engine" --ready-timeout 45 -- \
    --screen-root "$output" --bg "$background" --scaling fill --clamp border \
    --fps 5 --silent --no-fullscreen-pause --disable-mouse >"$log" 2>&1 &
wpid=$!

for _ in $(seq 1 120); do
    if grep -q '桌面已挂接' "$log"; then
        break
    fi
    if ! kill -0 "$wpid" 2>/dev/null; then
        echo "管理程序在挂接前退出：" >&2
        cat "$log" >&2
        exit 1
    fi
    sleep 0.5
done
grep -q '桌面已挂接' "$log" || { echo "挂接超时：" >&2; cat "$log" >&2; exit 1; }

peony_pid="$(pgrep -f '^/usr/bin/peony-qt-desktop -w -d$' | head -1 || true)"
[ -n "$peony_pid" ] || { echo "挂接后 peony-qt-desktop 未运行" >&2; exit 1; }
grep -q 'peony-alpha' "/proc/$peony_pid/maps" || { echo "shim 未映射到 peony 进程 $peony_pid" >&2; exit 1; }
shim_log="${XDG_DATA_HOME:-$HOME/.local/share}/wallpaper-engine-ukui/peony-alpha.log"
grep -q '壁纸 pixmap 已替换为透明' "$shim_log" \
    || { echo "shim 未替换壁纸 pixmap" >&2; exit 1; }

echo "已挂接：peony pid $peony_pid；正在发送 SIGTERM"
kill -TERM "$wpid"
wait "$wpid" 2>/dev/null || true
wpid=""

for _ in $(seq 1 60); do
    peony_pid="$(pgrep -f '^/usr/bin/peony-qt-desktop -w -d$' | head -1 || true)"
    if [ -n "$peony_pid" ] && ! grep -q 'peony-alpha' "/proc/$peony_pid/maps"; then
        echo "已恢复：干净的 peony pid $peony_pid"
        exit 0
    fi
    sleep 0.2
done

echo "SIGTERM 后干净的 peony 未恢复" >&2
exit 1
