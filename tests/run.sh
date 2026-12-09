#!/bin/sh
# 契约测试。使用 --no-attach 隔离当前桌面，不接触 X11、peony 或合成器。
set -eu

wrapper="${1:?用法：run.sh /path/to/wallpaper-engine-ukui}"
here="$(cd "$(dirname "$0")" && pwd)"
fake="$here/fake-engine.sh"
tmp="$(mktemp -d "${TMPDIR:-/tmp}/wallpaper-engine-ukui-test.XXXXXX")"
trap 'rm -rf "$tmp"' EXIT INT TERM HUP QUIT

export XDG_RUNTIME_DIR="$tmp"
export FAKE_ENGINE_LOG="$tmp/args.log"
export FAKE_ENGINE_TERM="$tmp/term.log"
unset LWE_BIN LWE_SHIM LD_PRELOAD PEONY_ALPHA_WALLPAPER 2>/dev/null || true

chmod +x "$fake"

fail() {
    printf '失败：%s\n' "$*" >&2
    exit 1
}

# 1. --help / --version 不产生副作用。
"$wrapper" --help >/dev/null
"$wrapper" --version | grep -q '^wallpaper-engine-ukui '

# 1b. 缺失、空值和越界的选项值应返回用法错误。
set +e
"$wrapper" --engine >/dev/null 2>&1
missing_rc=$?
"$wrapper" --engine= --no-attach >/dev/null 2>&1
empty_rc=$?
"$wrapper" --ready-timeout=0 --no-attach >/dev/null 2>&1
zero_rc=$?
"$wrapper" --ready-timeout=3601 --no-attach >/dev/null 2>&1
high_rc=$?
set -e
[ "$missing_rc" -eq 2 ] || fail "缺少 --engine 参数值，返回 $missing_rc，期望 2"
[ "$empty_rc" -eq 2 ] || fail "--engine 参数值为空，返回 $empty_rc，期望 2"
[ "$zero_rc" -eq 2 ] || fail "--ready-timeout 参数无效，返回 $zero_rc，期望 2"
[ "$high_rc" -eq 2 ] || fail "--ready-timeout 超出范围，返回 $high_rc，期望 2"

# 2. 原生 screen-root 引擎会自动获得 desktop-window，且不会注入
#    screenshot 就绪探测。
FAKE_ENGINE_MODE=ready FAKE_ENGINE_CAPS=native \
    "$wrapper" --no-attach --ready-timeout 5 --engine "$fake" -- \
    --screen-root DP-0 --bg 1214148605 --scaling fill >/dev/null
grep -qx -- '--screen-root' "$FAKE_ENGINE_LOG" || fail "缺少 --screen-root"
grep -qx -- 'DP-0' "$FAKE_ENGINE_LOG" || fail "缺少 DP-0"
grep -qx -- '--bg' "$FAKE_ENGINE_LOG" || fail "缺少 --bg"
grep -qx -- '1214148605' "$FAKE_ENGINE_LOG" || fail "缺少背景 ID"
grep -A1 -qx -- '--x11-presentation' "$FAKE_ENGINE_LOG" || fail "缺少 --x11-presentation"
grep -A1 -- '--x11-presentation' "$FAKE_ENGINE_LOG" | grep -qx -- 'desktop-window' \
    || fail "未选择 desktop-window"
if grep -q -- '--screenshot' "$FAKE_ENGINE_LOG"; then
    fail "管理程序注入了 --screenshot"
fi

# 2b. 显式指定的 presentation 会被尊重，且不会重复添加。
FAKE_ENGINE_MODE=ready FAKE_ENGINE_CAPS=native \
    "$wrapper" --no-attach --ready-timeout 5 --engine "$fake" -- \
    --x11-presentation root-pixmap --screen-root DP-0 --bg 1214148605 >/dev/null
[ "$(grep -c -- '--x11-presentation' "$FAKE_ENGINE_LOG")" -eq 1 ] \
    || fail "显式的 --x11-presentation 被重复添加"
grep -A1 -- '--x11-presentation' "$FAKE_ENGINE_LOG" | grep -qx -- 'root-pixmap' \
    || fail "显式 root-pixmap 未被保留"

# 2c. 旧版引擎在 UKUI 上不能使用 screen-root；应在启动前失败。
rm -f "$FAKE_ENGINE_LOG"
set +e
FAKE_ENGINE_MODE=ready FAKE_ENGINE_CAPS=legacy \
    "$wrapper" --no-attach --ready-timeout 1 --engine "$fake" -- \
    --screen-root DP-0 >"$tmp/legacy.log" 2>&1
legacy_rc=$?
set -e
[ "$legacy_rc" -eq 1 ] || fail "旧版引擎使用 screen-root 返回 $legacy_rc，期望 1"
grep -q 'desktop-window' "$tmp/legacy.log" || fail "旧版 screen-root 错误缺少可操作提示"
[ ! -s "$FAKE_ENGINE_LOG" ] || fail "引擎不支持 screen-root 却仍被启动"

# 2d. 旧版 --window 仍通过观察已映射窗口来支持。
FAKE_ENGINE_MODE=ready FAKE_ENGINE_CAPS=legacy \
    "$wrapper" --no-attach --ready-timeout 5 --engine "$fake" -- \
    --window 0x0x800x600 --bg 1214148605 >/dev/null
grep -qx -- '--window' "$FAKE_ENGINE_LOG" || fail "旧版 --window 未被传递"
if grep -q -- '--screenshot' "$FAKE_ENGINE_LOG"; then
    fail "管理程序为旧版 --window 注入了 --screenshot"
fi

# 3. 首帧超时返回 124。
set +e
FAKE_ENGINE_MODE=timeout FAKE_ENGINE_CAPS=native \
    "$wrapper" --no-attach --ready-timeout 1 --engine "$fake" -- \
    --screen-root DP-0 >/dev/null 2>&1
rc=$?
set -e
[ "$rc" -eq 124 ] || fail "首帧超时返回 $rc，期望 124"

# 4. 引擎退出状态会被传递。
set +e
FAKE_ENGINE_MODE=exit7 FAKE_ENGINE_CAPS=native \
    "$wrapper" --no-attach --ready-timeout 5 --engine "$fake" -- \
    --screen-root DP-0 >/dev/null 2>&1
rc=$?
set -e
[ "$rc" -eq 7 ] || fail "退出码传递返回 $rc，期望 7"

# 5. 引擎崩溃转换为 128 + 信号编号。
set +e
FAKE_ENGINE_MODE=crash FAKE_ENGINE_CAPS=native \
    "$wrapper" --no-attach --ready-timeout 5 --engine "$fake" -- \
    --screen-root DP-0 >/dev/null 2>&1
rc=$?
set -e
[ "$rc" -eq 139 ] || fail "崩溃退出码返回 $rc，期望 139"

# 6. SIGTERM 会转发给引擎，关闭流程正常完成。
FAKE_ENGINE_MODE=trap FAKE_ENGINE_CAPS=native \
    "$wrapper" --no-attach --ready-timeout 5 --engine "$fake" -- \
    --screen-root DP-0 >/dev/null 2>&1 &
wpid=$!
sleep 1
kill -TERM "$wpid" 2>/dev/null || true
set +e
wait "$wpid"
rc=$?
set -e
[ -f "$FAKE_ENGINE_TERM" ] || fail "引擎未收到 SIGTERM"
case "$rc" in
    0|143) ;;
    *) fail "信号关闭返回 $rc，期望 0 或 143" ;;
esac

printf '契约测试通过\n'
