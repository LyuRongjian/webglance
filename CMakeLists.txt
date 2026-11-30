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
# 依赖：源码固定在 deps/ 下，构建期禁止联网（规矩 R7）。
# 17 个依赖用 git submodule 钉定 commit；7 个单文件/amalgamation/small-tree
# 依赖（stb、canvas_ity、miniaudio、nanosvg、portablegl、sqlite3、sljit）
# 直接入库，避免为几个文件拉整仓。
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

# --- libpsl（阶段47：Public Suffix List，cookie Domain 校验与 SameSite 站点判定）---
# 只编库本体 + 内置 DAFSA 数据；不启用 libidn2/ICU 运行时 IDNA（纯 C 可移植，
# Windows / Android 同一份源码）。DAFSA 由 src/psl-make-dafsa 预生成在
# src/suffixes_dafsa.h，构建期不联网、不跑 Python。
# libpsl.h 由上游 libpsl.h.in 在构建目录生成，避免依赖未入库的生成文件。
set(LIBPSL_VERSION "0.23.3")
set(LIBPSL_VERSION_MAJOR 0)
set(LIBPSL_VERSION_MINOR 23)
set(LIBPSL_VERSION_PATCH 3)
set(LIBPSL_VERSION_NUMBER "0x00170003")
set(COPYRIGHT_YEAR "2024")
file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/libpsl_include)
configure_file(
    deps/libpsl/include/libpsl.h.in
    ${CMAKE_CURRENT_BINARY_DIR}/libpsl_include/libpsl.h
    @ONLY
)
add_library(psl STATIC
    deps/libpsl/src/psl.c
    deps/libpsl/src/lookup_string_in_fixed_set.c
)
target_include_directories(psl PUBLIC
    ${CMAKE_CURRENT_BINARY_DIR}/libpsl_include
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/libpsl/include
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/libpsl/src
)
target_compile_definitions(psl PRIVATE ENABLE_BUILTIN PACKAGE_VERSION="0.23.3")
set_target_properties(psl PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)

# --- IXWebSocket（阶段47：替换 WinHTTP 高层 WebSocket，支持 RFC7692 permessage-deflate）---
# WinHTTP 的 WinHttpWebSocket* API 不透传 RSV1/扩展协商，无法做 permessage-deflate。
# IXWebSocket 是 BSD-3-Clause、无 Boost 的客户端/服务端实现，默认支持 permessage-deflate；
# Windows/Android 都用 mbedTLS + zlib，行为一致。
set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
add_subdirectory(deps/mbedtls EXCLUDE_FROM_ALL)
set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
add_subdirectory(deps/zlib EXCLUDE_FROM_ALL)

file(GLOB IXWEBSOCKET_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/ixwebsocket/ixwebsocket/*.cpp
)
add_library(ixwebsocket STATIC ${IXWEBSOCKET_SOURCES})
target_include_directories(ixwebsocket PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/ixwebsocket
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/ixwebsocket/ixwebsocket
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/mbedtls/include
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/zlib
)
target_compile_definitions(ixwebsocket PUBLIC
    IXWEBSOCKET_USE_TLS
    IXWEBSOCKET_USE_MBED_TLS
    IXWEBSOCKET_USE_MBED_TLS_MIN_VERSION_3
    IXWEBSOCKET_USE_ZLIB
)
target_link_libraries(ixwebsocket PUBLIC mbedtls mbedx509 mbedcrypto zlibstatic)
if(WIN32)
    target_link_libraries(ixwebsocket PUBLIC ws2_32)
endif()

# --- libiconv（阶段48：字符集解码适配层）---
# 只编 iconv 本体（lib/iconv.c + 编码表），不编命令行、测试、libcharset 探测链。
# locale_charset() 由 localcharset_stub.c 固定返回 UTF-8；webglance 永远显式传
# 源编码，不依赖系统 locale。LGPL-2.1，源码随仓库分发。
add_library(libiconv STATIC
    deps/libiconv/lib/iconv.c
    deps/libiconv/localcharset_stub.c
)
target_include_directories(libiconv PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/libiconv
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/libiconv/lib
)
set_target_properties(libiconv PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
if(MSVC)
    # GNU libiconv 的别名表用 (int)(long)&offset 存字符串池偏移；MSVC 不报这个。
else()
    target_compile_options(libiconv PRIVATE -Wno-pointer-to-int-cast)
endif()

# --- libdeflate（阶段47：HTTP `Content-Encoding: deflate` 的快速解压）---
# 只编静态库，不编 gzip 命令行/测试；MIT，纯 C，Windows/Android 通用。
set(LIBDEFLATE_BUILD_STATIC_LIB ON CACHE BOOL "" FORCE)
set(LIBDEFLATE_BUILD_SHARED_LIB OFF CACHE BOOL "" FORCE)
set(LIBDEFLATE_BUILD_GZIP OFF CACHE BOOL "" FORCE)
set(LIBDEFLATE_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LIBDEFLATE_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(deps/libdeflate EXCLUDE_FROM_ALL)

# --- BearSSL SHA-2（阶段47：Android/非 Windows 的 SRI 哈希后端）---
# 只取 BearSSL 的 SHA-224/256/384/512 实现（MIT），不引入 TLS/网络栈。
# Windows 走 BCrypt；这一份保证 Android/其它平台同一套 SRI 代码可用。
add_library(bearssl_hash STATIC
    deps/bearssl/src/hash/sha2small.c
    deps/bearssl/src/hash/sha2big.c
)
target_include_directories(bearssl_hash PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/bearssl/inc
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/bearssl/src
)
set_target_properties(bearssl_hash PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)

# --- Brotli / WOFF2（阶段44：@font-face 的 woff2 解码）---
# 直接复用 Google woff2 的解码器，不自己实现 Brotli；只编 decoder，不编 encoder/tools。
# Brotli 只取 c/common + c/dec，不引入 c/enc、CLI 和测试，避免把 60+ MB 的仓库全带进构建。
add_library(brotlidec STATIC
    deps/woff2/brotli/c/common/constants.c
    deps/woff2/brotli/c/common/context.c
    deps/woff2/brotli/c/common/dictionary.c
    deps/woff2/brotli/c/common/platform.c
    deps/woff2/brotli/c/common/shared_dictionary.c
    deps/woff2/brotli/c/common/transform.c
    deps/woff2/brotli/c/dec/bit_reader.c
    deps/woff2/brotli/c/dec/decode.c
    deps/woff2/brotli/c/dec/huffman.c
    deps/woff2/brotli/c/dec/prefix.c
    deps/woff2/brotli/c/dec/state.c
    deps/woff2/brotli/c/dec/static_init.c
)
target_include_directories(brotlidec PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/woff2/brotli/c/include
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/woff2/brotli/c/common
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/woff2/brotli/c/dec
)

add_library(woff2dec STATIC
    deps/woff2/src/table_tags.cc
    deps/woff2/src/variable_length.cc
    deps/woff2/src/woff2_common.cc
    deps/woff2/src/woff2_dec.cc
    deps/woff2/src/woff2_out.cc
)
target_include_directories(woff2dec PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/woff2/include
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/woff2/src
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/woff2/brotli/c/include
)
target_compile_definitions(woff2dec PRIVATE __STDC_FORMAT_MACROS FONT_COMPRESSION_BIN)
target_link_libraries(woff2dec PRIVATE brotlidec)

# ----------------------------------------------------------------------------
# 主程序
# ----------------------------------------------------------------------------

# --- SLJIT（阶段51：JS / 正则 / 选择器共用的机器码生成后端）---
# 只编 sljitLir.c；平台后端和 executable allocator 由 sljitLir.c 内部按目标选择。
# 许可证 BSD-2-Clause，源码逐字节 vendored，构建期不联网。
add_library(sljit STATIC
    deps/sljit/sljit_src/sljitLir.c
)
target_include_directories(sljit PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/deps/sljit/sljit_src)
set_target_properties(sljit PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)

# SLJIT 自带的 Thompson NFA 正则 JIT 样例：只作为“非 JS JIT 的第一个客户”，
# 用来验证同一个 SLJIT 后端可以服务不同前端。正则语义兼容性子集由 jit_regex.cpp 把关，
# 不兼容的 pattern 一律回退 QuickJS libregexp 解释器。
add_library(sljit_regex STATIC
    deps/sljit/regex_src/regexJIT.c
)
target_include_directories(sljit_regex PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/sljit/sljit_src
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/sljit/regex_src
)
target_link_libraries(sljit_regex PUBLIC sljit)
set_target_properties(sljit_regex PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)

# --- SQLite（阶段57：IndexedDB 的落盘后端）---
# amalgamation 单文件，public domain；不启用 load_extension，避免把动态库加载面打开。
add_library(sqlite3 STATIC deps/sqlite3/sqlite3.c)
target_include_directories(sqlite3 PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/deps/sqlite3)
target_compile_definitions(sqlite3 PRIVATE
    SQLITE_THREADSAFE=1
    SQLITE_OMIT_LOAD_EXTENSION
    SQLITE_DQS=0
    SQLITE_DEFAULT_MEMSTATUS=0
)
set_target_properties(sqlite3 PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)

# --- miniaudio（阶段57：WebAudio 的设备/振荡器后端）---
# 单头文件，public domain 或 MIT-0；只编 playback，不接解码器。
add_library(miniaudio STATIC src/audio_miniaudio.c)
target_include_directories(miniaudio PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/deps/miniaudio)
if(WIN32)
    target_link_libraries(miniaudio PUBLIC ole32)
endif()

# --- WAMR（WebAssembly Micro Runtime）：只开解释器，配置见 cmake/wamr/CMakeLists.txt ---
option(WEBGLANCE_WAMR_SIMD "Enable WAMR fixed-width SIMD through vendored SIMDe" ON)
option(WEBGLANCE_WAMR_GC "Enable WAMR WebAssembly GC" ON)
add_subdirectory(cmake/wamr EXCLUDE_FROM_ALL)

# --- QuickJS（阶段3：JS 引擎）---
# 只用核心四个 .c：dtoa / libregexp / libunicode / quickjs。
# 不编译 quickjs-libc.c（那是 qjs 命令行工具的标准库，页面脚本用不到），
# 阶段52 起按 R1.1 只允许 jit_js.h 钩子这一处例外；其余仍不改源码。
add_library(quickjs STATIC
    deps/quickjs/dtoa.c
    deps/quickjs/libregexp.c
    deps/quickjs/libunicode.c
    deps/quickjs/quickjs.c
)
target_include_directories(quickjs PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/deps/quickjs)
# R1.1: quickjs.c includes exactly one project header (jit_js.h) for the JIT
# frame hook.  This does not expose QuickJS private types to src/jit.
target_include_directories(quickjs PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/jit)
target_compile_definitions(quickjs PRIVATE _GNU_SOURCE WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0601)
set_target_properties(quickjs PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)

# 阶段51：不改 libregexp.c 一行。只在这一份 TU 里把两个入口重命名成 *_interp，
# 由 src/jit/jit_regex.cpp 提供同名 lre_compile / lre_exec 包装：
#   - lre_compile 记录 pattern（JIT 需要源码文本，bytecode 里没有）
#   - lre_exec 命中兼容子集走 SLJIT，否则原样调 *_interp
set_source_files_properties(deps/quickjs/libregexp.c PROPERTIES
    COMPILE_DEFINITIONS "lre_compile=lre_compile_interp;lre_exec=lre_exec_interp"
)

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

# 阶段43：引擎抽成 object library，exe 与 webglance.dll 共用同一批对象文件。
# 以前所有源码只编进一个 exe，宿主无法链接；现在宿主只要 webglance.dll + webglance.h。
set(WEBGLANCE_ENGINE_SOURCES
    src/page_litehtml.cpp
    src/lexbor_bridge.cpp
    src/js_dom.cpp
    src/jit/jit_common.cpp
    src/jit/jit_regex.cpp
    src/jit/jit_selector.cpp
    src/jit/jit_js.cpp
    src/native_win.c
    src/canvas_host.cpp
    src/webgl_host.cpp
    src/swpaint/swpaint.cpp
    src/glsl_eval.cpp
    src/image_win.c
    src/svg_host.cpp
    src/render_olive.c
    src/font_face.cpp
    src/storage_win.cpp
    src/net_win.cpp
    src/cookie_jar.cpp
    src/sri.cpp
    src/ws_win.cpp
    src/wasm_host.cpp
    src/web_api.cpp
    src/tray.c
    src/tray_icon.c
    src/eruda_asset.cpp
    src/logsink.cpp
    src/text_encoding.cpp
)

add_library(webglance_engine OBJECT ${WEBGLANCE_ENGINE_SOURCES})

# deps/canvas_ity：阶段14 的单头文件 Canvas2D（ISC 许可，逐字节原样引入，规矩 R1）
target_include_directories(webglance_engine PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/jit
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/sljit/sljit_src
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/sljit/regex_src
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/olive.c
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/stb
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/clay
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/canvas_ity
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/nanosvg
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/portablegl
)
if(WEBGLANCE_WAMR_GC)
    target_compile_definitions(webglance_engine PRIVATE WASM_ENABLE_GC=1)
endif()

# object library 不参与最终链接，但编译期同样需要 litehtml/lexbor/quickjs/wamr/SDL3
# 的 usage requirements（include 路径与宏）。这一行以前由 exe 的 target_link_libraries 代劳，
# 抽库后必须显式补回来。
target_link_libraries(webglance_engine PRIVATE litehtml lexbor_static quickjs wamr SDL3::SDL3 woff2dec psl bearssl_hash libdeflate_static ixwebsocket zlibstatic libiconv sljit sljit_regex sqlite3 miniaudio)

add_executable(webglance
    src/main.c
    src/ui_shell.c
    src/crash.cpp
    ${ERUDA_OBJ}
    $<TARGET_OBJECTS:webglance_engine>
)

target_include_directories(webglance PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/olive.c
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/stb
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/clay
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/canvas_ity
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/nanosvg
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/portablegl
)

# 阶段43：宿主 DLL。对外只有 include/webglance.h 里的 C ABI；内部仍是同一套 page_t。
# ---------------------------------------------------------------------------
# 阶段76：Glanceasy 后端（纯 CPU 的 GLES 3.0 实现，
# https://github.com/LyuRongjian/glanceasy）。取舍与软件画家后端相同：它导出标准
# gl* 符号，只能进 webglance_glanceasy 这一个可执行文件。
#
# 它自带的 deps/sljit 不能 add_subdirectory —— 会和 webglance 已有的 sljit 目标撞名，
# 且两份 sljitLir.c 版本不同。这里把源码列表并进本项目的 target，直接复用已有 sljit。
set(GLANCEASY_SOURCES
    deps/glanceasy/src/glanceasy_context.cpp
    deps/glanceasy/src/glanceasy_raster.cpp
    deps/glanceasy/src/glanceasy_texture.cpp
    deps/glanceasy/src/glanceasy_texture_compressed.cpp
    deps/glanceasy/src/glanceasy_draw.cpp
    deps/glanceasy/src/glanceasy_fastmath.cpp
    deps/glanceasy/src/glanceasy_simd.cpp
    deps/glanceasy/src/glanceasy_api_common.cpp
    deps/glanceasy/src/glanceasy_api_state.cpp
    deps/glanceasy/src/glanceasy_api_buffer.cpp
    deps/glanceasy/src/glanceasy_api_texture.cpp
    deps/glanceasy/src/glanceasy_api_texture3d.cpp
    deps/glanceasy/src/glanceasy_api_framebuffer.cpp
    deps/glanceasy/src/glanceasy_api_program.cpp
    deps/glanceasy/src/glanceasy_api_draw.cpp
    deps/glanceasy/src/glanceasy_api_stubs.cpp
    deps/glanceasy/src/glsl/glsl_types.cpp
    deps/glanceasy/src/glsl/glsl_lexer.cpp
    deps/glanceasy/src/glsl/glsl_parser.cpp
    deps/glanceasy/src/glsl/glsl_program.cpp
    deps/glanceasy/src/glsl/glsl_eval.cpp
)
if(NOT WEBGLANCE_GLANCEASY_NO_JIT)
    list(APPEND GLANCEASY_SOURCES deps/glanceasy/src/glsl/glsl_jit.cpp)
endif()

# 平台相关的 NEON/SSE2 路径统一走 glanceasy_simd.h 里的 GLANCEASY_HAVE_* 开关。
# 关掉这个选项只定义 GLANCEASY_NO_SIMD=1，引擎退回纯标量实现（移植/排查数值差异用）。
option(WEBGLANCE_GLANCEASY_SIMD "glanceasy 的 NEON/SSE2 向量化路径" ON)
# 片元热路径（ShadeFragment -> Program::RunFragment -> ShaderJit::Run）跨三个
# 翻译单元，不内联时每片元要多付 0.4us 左右的调用/搬运开销（Cortex-A7 实测）。
# 只对 glanceasy 这一个静态库开 LTO，采样实现已经用 GLANCEASY_NOINLINE 钉住，
# 避免纹理代码被塞进片元循环把 32KB L1 挤爆。
option(WEBGLANCE_GLANCEASY_LTO "glanceasy 静态库启用 LTO（片元热路径内联）" ON)
add_library(glanceasy STATIC ${GLANCEASY_SOURCES})
if(WEBGLANCE_GLANCEASY_LTO)
    set_target_properties(glanceasy PROPERTIES INTERPROCEDURAL_OPTIMIZATION TRUE)
endif()
if(NOT WEBGLANCE_GLANCEASY_SIMD)
    target_compile_definitions(glanceasy PRIVATE GLANCEASY_NO_SIMD=1)
endif()
target_include_directories(glanceasy
    PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/deps/glanceasy/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/deps/glanceasy
)
target_compile_definitions(glanceasy PUBLIC KHRONOS_STATIC=1)
if(NOT WEBGLANCE_GLANCEASY_NO_JIT)
    target_compile_definitions(glanceasy PRIVATE GLANCEASY_ENABLE_JIT=1)
    target_link_libraries(glanceasy PUBLIC sljit)
endif()
if(MINGW)
    target_compile_options(glanceasy PRIVATE -w)
endif()

set(WEBGLANCE_ENGINE_SOURCES_GLANCEASY ${WEBGLANCE_ENGINE_SOURCES})
list(REMOVE_ITEM WEBGLANCE_ENGINE_SOURCES_GLANCEASY src/webgl_host.cpp)
list(APPEND WEBGLANCE_ENGINE_SOURCES_GLANCEASY src/webgl_host_glanceasy.cpp)

add_library(webglance_glanceasy_engine OBJECT ${WEBGLANCE_ENGINE_SOURCES_GLANCEASY})
target_include_directories(webglance_glanceasy_engine PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/glanceasy/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/jit
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/sljit/sljit_src
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/sljit/regex_src
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/olive.c
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/stb
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/clay
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/canvas_ity
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/nanosvg
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/portablegl
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/SDL3/src/video/khronos
)
target_compile_definitions(webglance_glanceasy_engine PRIVATE KHRONOS_STATIC=1)
if(WEBGLANCE_WAMR_GC)
    target_compile_definitions(webglance_glanceasy_engine PRIVATE WASM_ENABLE_GC=1)
endif()
target_link_libraries(webglance_glanceasy_engine PRIVATE litehtml lexbor_static quickjs wamr SDL3::SDL3 woff2dec psl bearssl_hash libdeflate_static ixwebsocket zlibstatic libiconv sljit sljit_regex sqlite3 miniaudio)

add_executable(webglance_glanceasy
    src/main.c
    src/ui_shell.c
    src/crash.cpp
    ${ERUDA_OBJ}
    $<TARGET_OBJECTS:webglance_glanceasy_engine>
)
target_include_directories(webglance_glanceasy PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/glanceasy/include
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/olive.c
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/stb
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/clay
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/canvas_ity
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/nanosvg
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/portablegl
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/SDL3/src/video/khronos
)
target_link_libraries(webglance_glanceasy PRIVATE litehtml lexbor_static quickjs wamr SDL3::SDL3 woff2dec psl bearssl_hash libdeflate_static ixwebsocket zlibstatic libiconv sljit sljit_regex sqlite3 miniaudio glanceasy)
if(WEBGLANCE_GLANCEASY_LTO)
    # 链接期也要 -flto，否则链接器不会调 LTO 插件，库里的内联机会全丢。
    target_link_options(webglance_glanceasy PRIVATE -flto)
endif()
if(WIN32)
    target_link_libraries(webglance_glanceasy PRIVATE shell32 user32 psapi winhttp windowscodecs ole32 comdlg32 ws2_32 dbghelp bcrypt)
    target_link_options(webglance_glanceasy PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/webglance_glanceasy.map")
endif()
if(MINGW)
    target_compile_options(webglance_glanceasy PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(webglance_glanceasy PRIVATE -static -static-libgcc -static-libstdc++ -Wl,--gc-sections)
endif()

add_library(webglance_embed SHARED
    src/host_api.cpp
    ${ERUDA_OBJ}
    $<TARGET_OBJECTS:webglance_engine>
)
set_target_properties(webglance_embed PROPERTIES
    OUTPUT_NAME "webglance"
    PREFIX ""
    IMPORT_PREFIX ""
)
target_include_directories(webglance_embed PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/olive.c
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/stb
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/clay
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/canvas_ity
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/nanosvg
    ${CMAKE_CURRENT_SOURCE_DIR}/deps/portablegl
)
target_compile_definitions(webglance_embed PRIVATE WEBGLANCE_EMBED_EXPORTS)

target_link_libraries(webglance PRIVATE litehtml lexbor_static quickjs wamr SDL3::SDL3 woff2dec psl bearssl_hash libdeflate_static ixwebsocket zlibstatic libiconv sljit sljit_regex sqlite3 miniaudio)
target_link_libraries(webglance_embed PRIVATE litehtml lexbor_static quickjs wamr SDL3::SDL3 woff2dec psl bearssl_hash libdeflate_static ixwebsocket zlibstatic libiconv sljit sljit_regex sqlite3 miniaudio)

# 阶段43：最小宿主示例。它只 include include/webglance.h，用来证明 DLL + 子 HWND 路径。
add_executable(webglance_embed_host samples/embed_host/main.cpp)
target_include_directories(webglance_embed_host PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(webglance_embed_host PRIVATE webglance_embed user32 shell32)

# 阶段5 托盘：只用系统 DLL（user32 早就链了，这里补 shell32 的 Shell_NotifyIcon）
# psapi：只给 --churn 诊断读 WorkingSetSize 用（GetProcessMemoryInfo）
if(WIN32)
    target_link_libraries(webglance PRIVATE shell32 user32 psapi winhttp windowscodecs ole32 comdlg32 ws2_32 dbghelp bcrypt)
    target_link_libraries(webglance_embed PRIVATE shell32 user32 psapi winhttp windowscodecs ole32 comdlg32 ws2_32 bcrypt)
    # 阶段27：给崩溃报告留一份链接期符号表（exe 本身不带符号，靠这张 map 把
    # `webglance.exe+0x偏移` 翻成函数名；工具见 tools\crash_symbolize.ps1）
    target_link_options(webglance PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/webglance.map")
endif()

# 全静态链接：产物单文件、不依赖 MinGW 运行时 DLL（双击即可运行）
if(MINGW)
    target_compile_options(webglance PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(webglance PRIVATE -static -static-libgcc -static-libstdc++ -Wl,--gc-sections)
    target_compile_options(webglance_embed PRIVATE -ffunction-sections -fdata-sections)
    # DLL 也走 -static：只改变静态库选择，仍然输出 shared library。
    # 不加的话会漏出 libwinpthread-1.dll 依赖，宿主加载即 0xC0000135。
    target_link_options(webglance_embed PRIVATE -static -static-libgcc -static-libstdc++ -Wl,--gc-sections)
    # 示例宿主也要能单独拷走运行，不依赖 libstdc++-6.dll / libgcc_s_seh-1.dll。
    target_compile_options(webglance_embed_host PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(webglance_embed_host PRIVATE -static -static-libgcc -static-libstdc++ -Wl,--gc-sections)
endif()

# 构建后 strip，进一步压缩体积（Release 才有意义）
if(MINGW AND CMAKE_BUILD_TYPE STREQUAL "Release")
    find_program(STRIP_EXECUTABLE NAMES strip)
    if(STRIP_EXECUTABLE)
        add_custom_command(TARGET webglance POST_BUILD
            COMMAND ${STRIP_EXECUTABLE} --strip-all $<TARGET_FILE:webglance>)
        add_custom_command(TARGET webglance_embed POST_BUILD
            COMMAND ${STRIP_EXECUTABLE} --strip-all $<TARGET_FILE:webglance_embed>)
        add_custom_command(TARGET webglance_embed_host POST_BUILD
            COMMAND ${STRIP_EXECUTABLE} --strip-all $<TARGET_FILE:webglance_embed_host>)
    endif()
endif()

# 把测试页面放到可执行文件旁边，方便直接运行
configure_file(${CMAKE_CURRENT_SOURCE_DIR}/index.html
               ${CMAKE_CURRENT_BINARY_DIR}/index.html COPYONLY)
