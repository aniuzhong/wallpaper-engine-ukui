#!/bin/sh
# 构建可发布的 deb、源码包和校验和。
# 正式发布前必须提交并打 tag；本地测试可使用 ALLOW_DIRTY=1。
set -eu

repo_dir=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
cd "$repo_dir"

version=$(sed -n 's/^project(wallpaper-engine-ukui VERSION \([^ ]*\).*/\1/p' CMakeLists.txt)
# Debian 版本 = 上游版本 + 修订号；例如 WALLPAPER_ENGINE_UKUI_PACKAGE_REVISION=kylin10。
revision=${WALLPAPER_ENGINE_UKUI_PACKAGE_REVISION:-kylin10}
build_dir=${BUILD_DIR:-build-release}
dist_dir=${DIST_DIR:-dist}
cxx=${CXX:-g++-10}
allow_dirty=${ALLOW_DIRTY:-0}

if [ -z "$version" ]; then
    echo "无法从 CMakeLists.txt 读取版本号" >&2
    exit 1
fi

if [ "$allow_dirty" != "1" ] && [ -n "$(git status --porcelain)" ]; then
    echo "工作区不干净；请先提交（测试时可用 ALLOW_DIRTY=1）" >&2
    exit 1
fi

if [ "$allow_dirty" != "1" ] && ! git rev-parse --verify "v$version" >/dev/null 2>&1; then
    echo "缺少发布 tag：v$version" >&2
    exit 1
fi

for tool in cmake cpack dpkg-deb sha256sum "$cxx"; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "缺少构建工具：$tool" >&2
        exit 1
    fi
done

rm -rf "$build_dir" "$dist_dir"
mkdir -p "$dist_dir"

cmake -S . -B "$build_dir" \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_CXX_COMPILER="$cxx" \
    -DCMAKE_INSTALL_PREFIX=/opt/wallpaper-engine-ukui \
    -DWALLPAPER_ENGINE_UKUI_PACKAGE_REVISION="$revision"

cmake --build "$build_dir" --parallel "$(nproc)"
./tests/run.sh "$build_dir/wallpaper-engine-ukui"

(
    cd "$build_dir"
    cpack -G DEB
)

deb=$(find "$build_dir" -maxdepth 1 -name '*.deb' -print -quit)
if [ -z "$deb" ]; then
    echo "cpack 未生成 deb" >&2
    exit 1
fi
cp "$deb" "$dist_dir/"

if [ "$allow_dirty" = "1" ]; then
    tar -czf "$dist_dir/wallpaper-engine-ukui-$version.tar.gz" \
        --exclude=.git \
        --exclude=build \
        --exclude=build-release \
        --exclude=dist \
        --exclude=.cache \
        --exclude=.ruff_cache \
        --transform "s,^\.,wallpaper-engine-ukui-$version," .
else
    git archive --format=tar.gz \
        --prefix="wallpaper-engine-ukui-$version/" \
        -o "$dist_dir/wallpaper-engine-ukui-$version.tar.gz" \
        "v$version"
fi

(
    cd "$dist_dir"
    sha256sum *.deb *.tar.gz > SHA256SUMS
)

echo
echo "发布产物："
ls -lh "$dist_dir"
echo
dpkg-deb -I "$dist_dir"/*.deb
