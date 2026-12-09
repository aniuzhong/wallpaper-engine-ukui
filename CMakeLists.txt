cmake_minimum_required(VERSION 3.16)

project(wallpaper-engine-ukui VERSION 0.1.0 LANGUAGES CXX)

# 默认安装到 /opt/wallpaper-engine-ukui，避免与系统包管理器冲突。
if (CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "/opt/wallpaper-engine-ukui"
        CACHE PATH "安装前缀" FORCE)
endif()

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

# 拦截层通过 LD_PRELOAD 注入 peony-qt-desktop。它不是可供链接的库：
# 构建时需要 Qt 头文件，但必须在宿主进程中解析 Qt 符号，不能依赖自己的
# Qt 库。
add_library(peony-alpha MODULE
    src/shim/peony_alpha.cpp
    src/shim/desktop_click_forwarder.cpp
    src/shim/pixmap_hook.cpp
    src/shim/x11_property_hook.cpp
    src/shim/log.cpp
)

find_package(X11 REQUIRED)

target_include_directories(peony-alpha PRIVATE
    ${Qt5Core_INCLUDE_DIRS}
    ${Qt5Gui_INCLUDE_DIRS}
    ${Qt5Widgets_INCLUDE_DIRS}
    ${X11_INCLUDE_DIR}
    ${XCB_INCLUDE_DIRS}
)

target_compile_options(peony-alpha PRIVATE
    -O2
    -Wall
    -Wformat=2
    -fvisibility=hidden
)

target_link_libraries(peony-alpha PRIVATE
    ${X11_LIBRARIES}
    ${XCB_LIBRARIES}
    Threads::Threads
    ${CMAKE_DL_LIBS}
)

target_link_options(peony-alpha PRIVATE
    "LINKER:--version-script=${CMAKE_CURRENT_SOURCE_DIR}/src/shim/peony_alpha.map"
)

set_target_properties(peony-alpha PROPERTIES
    PREFIX ""
    OUTPUT_NAME "peony-alpha"
    NO_SONAME TRUE
)

install(TARGETS wallpaper-engine-ukui
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

install(TARGETS peony-alpha
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/wallpaper-engine-ukui
)

install(FILES README.md
    DESTINATION ${CMAKE_INSTALL_DOCDIR}
)
install(FILES LICENSE
    DESTINATION ${CMAKE_INSTALL_DOCDIR}
    RENAME copyright
)
install(DIRECTORY docs/
    DESTINATION ${CMAKE_INSTALL_DOCDIR}/docs
)

# CPack 生成上游发布用的 deb。
set(WALLPAPER_ENGINE_UKUI_PACKAGE_REVISION "kylin10" CACHE STRING "Debian 包修订号")
set(CPACK_GENERATOR "DEB")
set(CPACK_PACKAGE_NAME "wallpaper-engine-ukui")
set(CPACK_PACKAGE_VENDOR "Wallpaper Engine UKUI")
set(CPACK_PACKAGE_CONTACT "aniuzhong <zxy_9125@163.com>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "UKUI/Kylin 壁纸引擎管理程序")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_RESOURCE_FILE_README "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
set(CPACK_PACKAGING_INSTALL_PREFIX "${CMAKE_INSTALL_PREFIX}")
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_NAME "wallpaper-engine-ukui")
set(CPACK_DEBIAN_PACKAGE_RELEASE "${WALLPAPER_ENGINE_UKUI_PACKAGE_REVISION}")
set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
set(CPACK_DEBIAN_PACKAGE_PRIORITY "optional")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_DEPENDS
    "peony (>= 3.20.4.14), libglib2.0-bin, util-linux")
set(CPACK_DEBIAN_COMPRESSION_TYPE "xz")
include(CPack)
