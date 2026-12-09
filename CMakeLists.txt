cmake_minimum_required(VERSION 3.16)

project(wallpaper-engine-ukui VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# GCC 9 接受 -std=c++2a，但标准库缺少 <span>/<ranges>；项目要求 GCC >= 10。
if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 10)
    message(FATAL_ERROR
        "wallpaper-engine-ukui 需要 GCC >= 10 以支持 C++20 "
        "(<span>、<ranges>、指定初始化器)。"
        "请通过 -DCMAKE_CXX_COMPILER=g++-10 配置。")
endif()

include(GNUInstallDirs)

find_package(PkgConfig REQUIRED)
pkg_check_modules(XCB REQUIRED IMPORTED_TARGET xcb xcb-ewmh)

# 麒麟 V10 SP1 的软件源提供 Qt 5.12。
find_package(Qt5 5.12 REQUIRED COMPONENTS Core Gui DBus Widgets)
find_package(Threads REQUIRED)

# 编译进管理程序的默认引擎路径。运行时的 --engine 或 $LWE_BIN 优先。
# 默认引擎应提供 X11 桌面窗口；仅支持 root-pixmap 的构建需要 --window，
# 以便提升为桌面窗口。
set(LWE_BIN "" CACHE FILEPATH "默认的 linux-wallpaperengine 可执行文件")

add_executable(wallpaper-engine-ukui
    src/main.cpp
    src/launcher.cpp
    src/peony_desktop.cpp
    src/x11_session.cpp
)

target_include_directories(wallpaper-engine-ukui PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(wallpaper-engine-ukui PRIVATE
    Qt5::Core
    Qt5::Gui
    Qt5::DBus
    PkgConfig::XCB
)

target_compile_options(wallpaper-engine-ukui PRIVATE
    -Wall
    -Wextra
    -Wpedantic
)

target_compile_definitions(wallpaper-engine-ukui PRIVATE
    WALLPAPER_ENGINE_UKUI_VERSION="${PROJECT_VERSION}"
    LWE_SHIM_PATH="${CMAKE_INSTALL_FULL_LIBEXECDIR}/wallpaper-engine-ukui/peony-alpha.so"
)

if (LWE_BIN)
    target_compile_definitions(wallpaper-engine-ukui PRIVATE
        LWE_BIN_DEFAULT="${LWE_BIN}"
    )
endif()

set_target_properties(wallpaper-engine-ukui PROPERTIES
    OUTPUT_NAME "wallpaper-engine-ukui"
)

install(TARGETS wallpaper-engine-ukui
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
