#ifndef WEBGLANCE_WEB_API_H
#define WEBGLANCE_WEB_API_H

// Stage 57: Lightweight Web API backend.
// - IndexedDB Subset: SQLite Crash, press origin isolation;
// - WebAudio Subset: miniaudio oscillator/gain;
// - Worker subset: each Worker independent JSRuntime + thread, data:/Inline script.
// Only three life-cycle entrances are exposed; specific JS global by web_api_install registration.
// All realizations remain unchanged QuickJS / SDL3 / mineudio source code.
// 阶段57：轻量 Web API 后端。
// - IndexedDB 子集：SQLite 落盘，按 origin 隔离；
// - WebAudio 子集：miniaudio 振荡器/增益；
// - Worker 子集：每个 Worker 独立 JSRuntime + 线程，data:/内联脚本。
// 这里只暴露三个生命周期入口；具体 JS 全局由 web_api_install 注册。
// 所有实现都不改 QuickJS / SDL3 / miniaudio 源码。

struct JSContext;

namespace mini_ele
{
struct js_host;
}

int  web_api_install(JSContext* ctx, const mini_ele::js_host* host);
void web_api_tick(JSContext* ctx);
void web_api_destroy(JSContext* ctx);

#endif /* WEBGLANCE_WEB_API_H */
