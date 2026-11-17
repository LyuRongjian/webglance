# WAMR 静态库（只开解释器 + FAST_INTERP + REF_TYPES，AOT/JIT/WASI/SIMD/GC 全关，控制体积）
# 这里不直接 include runtime_lib.cmake：它在 Windows 上会 enable_language(ASM_MASM)，
# MinGW 没有 ml64；本项目也不需要 WAMR 的汇编源，所以按同样的源清单手工组装。

set(WAMR_ROOT_DIR "${CMAKE_SOURCE_DIR}/deps/wamr")
set(WAMR_BUILD_PLATFORM "windows")
set(WAMR_BUILD_TARGET "X86_64")
set(WAMR_BUILD_INTERP 1)
set(WAMR_BUILD_FAST_INTERP 1)
set(WAMR_BUILD_AOT 0)
set(WAMR_BUILD_JIT 0)
set(WAMR_BUILD_FAST_JIT 0)
set(WAMR_BUILD_LIBC_BUILTIN 0)
set(WAMR_BUILD_LIBC_WASI 0)
set(WAMR_BUILD_LIBC_UVWASI 0)
if(WEBGLANCE_WAMR_SIMD)
    set(WAMR_BUILD_SIMD 1)
    set(_webglance_simde_dir "${CMAKE_SOURCE_DIR}/deps/simde")
else()
    set(WAMR_BUILD_SIMD 0)
    set(_webglance_simde_dir "")
endif()
set(WAMR_BUILD_REF_TYPES 1)
if(WEBGLANCE_WAMR_GC)
    set(WAMR_BUILD_GC 1)
else()
    set(WAMR_BUILD_GC 0)
endif()
set(WAMR_BUILD_MULTI_MODULE 0)
set(WAMR_BUILD_BULK_MEMORY 1)
set(WAMR_BUILD_SHARED_MEMORY 0)
set(WAMR_BUILD_SHRUNK_MEMORY 1)
set(WAMR_BUILD_TAIL_CALL 0)
set(WAMR_BUILD_MEMORY64 0)
set(WAMR_BUILD_MULTI_MEMORY 0)
set(WAMR_BUILD_DEBUG_INTERP 0)
set(WAMR_BUILD_THREAD_MGR 0)
set(WAMR_BUILD_LIB_PTHREAD 0)
set(WAMR_BUILD_LIB_WASI_THREADS 0)
# MinGW 没有 MSVC 的 SEH __try；WAMR 的硬件边界检查在 Windows 下用 SEH 实现，
# 这里改用 WAMR 自带的软件边界检查（功能一致，代价是每次内存访问多一条比较）。
set(WAMR_DISABLE_HW_BOUND_CHECK 1)
set(WAMR_DISABLE_STACK_HW_BOUND_CHECK 1)

set(SHARED_DIR "${WAMR_ROOT_DIR}/core/shared")
set(IWASM_DIR "${WAMR_ROOT_DIR}/core/iwasm")

include("${WAMR_ROOT_DIR}/build-scripts/config_common.cmake")
include("${IWASM_DIR}/interpreter/iwasm_interp.cmake")
include("${SHARED_DIR}/platform/windows/shared_platform.cmake")
include("${SHARED_DIR}/mem-alloc/mem_alloc.cmake")
include("${IWASM_DIR}/common/iwasm_common.cmake")
include("${SHARED_DIR}/utils/shared_utils.cmake")
if(WEBGLANCE_WAMR_GC)
    include("${IWASM_DIR}/common/gc/iwasm_gc.cmake")
endif()

set(WAMR_SOURCES
    ${PLATFORM_SHARED_SOURCE}
    ${MEM_ALLOC_SHARED_SOURCE}
    ${UTILS_SHARED_SOURCE}
    ${IWASM_COMMON_SOURCE}
    ${IWASM_INTERP_SOURCE}
    ${IWASM_GC_SOURCE}
    "${IWASM_DIR}/common/arch/invokeNative_mingw_x64.s"
    "${CMAKE_CURRENT_SOURCE_DIR}/wasm_host_access.c"
)

# WAMR 单模块构建为了减少边界检查，会把多页 linear memory 压成“一个大页”
# （init/max_page_count 都变成 1），于是 WebAssembly.Memory.grow 永远返回 -1。
# vendored 源码保持干净，这里在构建目录生成一份只关掉该压缩的副本。
set(_wamr_loader_src "${IWASM_DIR}/interpreter/wasm_loader.c")
file(READ "${_wamr_loader_src}" _wamr_loader_code)
string(REPLACE
    "#if WASM_ENABLE_MULTI_MODULE == 0\n        if (module->import_memory_count)"
    "#if WASM_ENABLE_MULTI_MODULE == 0 && !defined(WAMR_DISABLE_MEMORY_SQUASH)\n        if (module->import_memory_count)"
    _wamr_loader_code "${_wamr_loader_code}")
string(REPLACE
    "#if WASM_ENABLE_MULTI_MODULE == 0\n        if (module->memory_count)"
    "#if WASM_ENABLE_MULTI_MODULE == 0 && !defined(WAMR_DISABLE_MEMORY_SQUASH)\n        if (module->memory_count)"
    _wamr_loader_code "${_wamr_loader_code}")
set(_wamr_loader_patched "${CMAKE_CURRENT_BINARY_DIR}/wasm_loader_patched.c")
file(WRITE "${_wamr_loader_patched}" "${_wamr_loader_code}")
list(REMOVE_ITEM WAMR_SOURCES "${_wamr_loader_src}")
list(APPEND WAMR_SOURCES "${_wamr_loader_patched}")

enable_language(ASM)
add_library(wamr STATIC ${WAMR_SOURCES})
target_include_directories(wamr PUBLIC
    "${IWASM_DIR}/include"
    "${SHARED_DIR}/platform/include"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_include_directories(wamr PRIVATE
    "${IWASM_DIR}/interpreter"
    "${IWASM_DIR}/common"
    "${WAMR_ROOT_DIR}/core/shared/utils"
)
if(WEBGLANCE_WAMR_SIMD)
    target_include_directories(wamr PRIVATE "${_webglance_simde_dir}")
    target_compile_definitions(wamr PRIVATE WASM_ENABLE_SIMDE=1)
endif()
target_compile_options(wamr PRIVATE
    -std=gnu99
    -ffunction-sections
    -fdata-sections
    -Wall
    -Wno-unused-parameter
    -Wno-pedantic
)
target_compile_definitions(wamr PRIVATE
    BH_PLATFORM_WINDOWS
    HAVE_STRUCT_TIMESPEC
    _WINSOCK_DEPRECATED_NO_WARNINGS
    # WAMR 在单模块构建里会把多页压成“一个大页”，并把 max_page 锁成 1，
    # 导致 WebAssembly.Memory.prototype.grow 永远失败。这里关掉这个压缩。
    WAMR_DISABLE_MEMORY_SQUASH=1
)
set_target_properties(wamr PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
