#ifndef WEBGLANCE_WASM_HOST_H
#define WEBGLANCE_WASM_HOST_H

// Phase 19 First: WAMR (wasm-micro-runtime 2.4.5) host.
// The head file only exposed the life cycle and one installation entrance, QuickJS all forward declarations,
// This js_dom.cpp does not have to bring the details of the asm into the main engine structure.
// 阶段19 第一片：WAMR（wasm-micro-runtime 2.4.5）宿主。
// 头文件只暴露生命周期和一个安装入口，QuickJS 类型全部前向声明，
// 这样 js_dom.cpp 不必把 wasm 的细节带进主引擎结构。

struct JSContext;

namespace mini_ele {

struct wasm_host;

// One JS engine corresponds to one host (WAMR running on a single global case).
// 一台 JS 引擎对应一个 host（WAMR 的运行时是全局单例）。
wasm_host* wasm_host_create(JSContext* ctx);
void       wasm_host_destroy(wasm_host* host);

// Install WebAssembly on the global of the current JS subject. Must be called after the host has been created.
// 在当前 JS context 的 global 上安装 WebAssembly。必须在 host 创建之后调用。
void wasm_install_webassembly(JSContext* ctx, wasm_host* host);

}  // namespace mini_ele

#endif
