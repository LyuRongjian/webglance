cmake_minimum_required(VERSION 3.20)

project(webglance VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# ----------------------------------------------------------------------------
# 依赖：全部 vendored 在 deps/ 下，构建期禁止联网（规矩 R7）
# ----------------------------------------------------------------------------

# --- SDL3：只要窗口 / 事件 / 渲染，其余子系统全部关掉以控制体积 ---
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
add_subdirectory(deps/SDL3 EXCLUDE_FROM_ALL)

# --- litehtml（含内置 gumbo 解析器）---
set(LITEHTML_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(LITEHTML_ENABLE_LINT OFF CACHE BOOL "" FORCE)
set(LITEHTML_BUILD_GRID_TESTS OFF CACHE BOOL "" FORCE)
set(LITEHTML_BUILD_MATH_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(deps/litehtml EXCLUDE_FROM_ALL)

# --- Lexbor（阶段2：HTML 解析与 DOM；只要静态库，测试/示例/工具全关）---
set(LEXBOR_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(LEXBOR_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(LEXBOR_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LEXBOR_BUILD_TESTS_CPP OFF CACHE BOOL "" FORCE)
set(LEXBOR_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(LEXBOR_BUILD_UTILS OFF CACHE BOOL "" FORCE)
set(LEXBOR_BUILD_BENCHMARKS OFF CACHE BOOL "" FORCE)
set(LEXBOR_INSTALL_HEADERS OFF CACHE BOOL "" FORCE)
add_subdirectory(deps/lexbor EXCLUDE_FROM_ALL)

# ----------------------------------------------------------------------------
# 主程序
# ----------------------------------------------------------------------------

# --- WAMR（WebAssembly Micro Runtime）：只开解释器，配置见 cmake/wamr/CMakeLists.txt ---
option(WEBGLANCE_WAMR_SIMD "Enable WAMR fixed-width SIMD through vendored SIMDe" ON)
option(WEBGLANCE_WAMR_GC "Enable WAMR WebAssembly GC" ON)
add_subdirectory(cmake/wamr EXCLUDE_FROM_ALL)

# --- QuickJS（阶段3：JS 引擎）---
# 只用核心四个 .c：dtoa / libregexp / libunicode / quickjs。
# 不编译 quickjs-libc.c（那是 qjs 命令行工具的标准库，页面脚本用不到），
# 也不改它一行源码（规矩 R1）。
add_library(quickjs STATIC
    deps/quickjs/dtoa.c
    deps/quickjs/libregexp.c
    deps/quickjs/libunicode.c
    deps/quickjs/quickjs.c
)
target_include_directories(quickjs PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/deps/quickjs)
target_compile_definitions(quickjs PRIVATE _GNU_SOURCE WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0601)
set_target_properties(quickjs PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
# --- Eruda（阶段24：DevTools 面板，**内嵌**进 exe，单文件分发不依赖旁路 eruda.js） ---
# 做法：objcopy 把 assets/eruda.js 转成一个只读数据目标文件，链接后以
# _binary_eruda_js_start/_end 符号访问（deps 里不加任何东西，规矩 R1）。
set(ERUDA_JS ${CMAKE_CURRENT_SOURCE_DIR}/assets/eruda.js)
if(NOT EXISTS ${ERUDA_JS})
    message(FATAL_ERROR "缺少 assets/eruda.js（Eruda 3.4.3 的正式包）")
endif()
find_program(OBJCOPY_EXECUTABLE NAMES objcopy)
if(NOT OBJCOPY_EXECUTABLE)
    message(FATAL_ERROR "需要 objcopy 把 eruda.js 转成目标文件")
endif()
set(ERUDA_OBJ ${CMAKE_CURRENT_BINARY_DIR}/eruda_js.o)
add_custom_command(
    OUTPUT ${ERUDA_OBJ}
    COMMAND ${CMAKE_COMMAND} -E copy ${ERUDA_JS} ${CMAKE_CURRENT_BINARY_DIR}/eruda.js
    COMMAND ${OBJCOPY_EXECUTABLE} --input-target binary --output-target pe-x86-64
            --binary-architecture i386:x86-64
            eruda.js eruda_js.o
    WORKING_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}
    DEPENDS ${ERUDA_JS}
    COMMENT "嵌入 eruda.js"
    VERBATIM
)

add_executable(webglance
    src/main.c
    src/page_litehtml.cpp
    src/lexbor_bridge.cpp
    src/js_dom.cpp
    src/native_win.c
    src/canvas_host.cpp
    src/image_win.c
    src/svg_host.cpp
    src/render_olive.c
    src/font_face.cpp
    src/storage_win.cpp
    src/net_win.cpp
    src/wasm_host.cpp
    src/ui_shell.c
    src/tray.c
    src/tray_icon.c
    src/eruda_asset.cpp
    src/crash.cpp
    src/logsink.cpp
    deps/puff/puff.c
    ${ERUDA_OBJ}
)

# deps/canvas_ity：阶段14 的单头文件 Canvas2D（ISC 许可，逐字节原样引入，规矩 R1）
target_include_directories(webglance PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/olive.c
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/stb
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/clay
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/canvas_ity
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/nanosvg
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/puff
)
if(WEBGLANCE_WAMR_GC)
    target_compile_definitions(webglance PRIVATE WASM_ENABLE_GC=1)
endif()

target_link_libraries(webglance PRIVATE litehtml lexbor_static quickjs wamr SDL3::SDL3)

# 阶段5 托盘：只用系统 DLL（user32 早就链了，这里补 shell32 的 Shell_NotifyIcon）
# psapi：只给 --churn 诊断读 WorkingSetSize 用（GetProcessMemoryInfo）
if(WIN32)
    target_link_libraries(webglance PRIVATE shell32 user32 psapi winhttp windowscodecs ole32 comdlg32 ws2_32 dbghelp)
    # 阶段27：给崩溃报告留一份链接期符号表（exe 本身不带符号，靠这张 map 把
    # `webglance.exe+0x偏移` 翻成函数名；工具见 tools\crash_symbolize.ps1）
    target_link_options(webglance PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/webglance.map")
endif()

# 全静态链接：产物单文件、不依赖 MinGW 运行时 DLL（双击即可运行）
if(MINGW)
    target_compile_options(webglance PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(webglance PRIVATE -static -static-libgcc -static-libstdc++ -Wl,--gc-sections)
endif()

# 构建后 strip，进一步压缩体积（Release 才有意义）
if(MINGW AND CMAKE_BUILD_TYPE STREQUAL "Release")
    find_program(STRIP_EXECUTABLE NAMES strip)
    if(STRIP_EXECUTABLE)
        add_custom_command(TARGET webglance POST_BUILD
            COMMAND ${STRIP_EXECUTABLE} --strip-all $<TARGET_FILE:webglance>)
    endif()
endif()

# 把测试页面放到可执行文件旁边，方便直接运行
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/index.html
               ${CMAKE_CURRENT_BINARY_DIR}/index.html COPYONLY)
