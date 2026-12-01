# webglance 架构

## 1. 定位

webglance 是“轻量 Web 运行时”，不是完整浏览器。它要在 Windows 桌面应用中承担 WebView 的职责，但只承诺现代主流网页/后台界面可用，不承诺 Chromium 级平台完整性。

```text
宿主应用（C/C++/C#/Rust/Electron 替代外壳）
        │  webglance.dll + include/webglance.h（C ABI）
        ▼
webglance 嵌入层（host_api.cpp：子 HWND + DIB + 定时器/消息映射）
        │
        ├── page：litehtml 布局 + olive.c 光栅化
        │      └── Lexbor：HTML 解析 / DOM
        ├── JS：QuickJS + DOM/Web API 绑定
        ├── JIT：SLJIT（正则安全子集 + 简单 CSS 选择器 + QuickJS 非装箱数值 tier；失败回退解释器/Lexbor）
        ├── net：WinHTTP + gzip + cookie
        └── host 能力：Canvas 2D / SVG / WASM / 存储 / 日志 / 崩溃

独立 webglance.exe：同一套引擎对象 + ui_shell/tray/多标签外壳
```

## 2. 继承关系

- 引擎代码、依赖和验收夹具来自 `mini-ele` 提交 `754895b`（阶段 42）。
- 新仓库保留引擎内部命名空间 `mini_ele`，避免无意义的大规模符号重命名；对用户可见的品牌、可执行文件、数据目录、日志、UA、安装标记已切换为 `webglance`。
- `docs/heritage/` 是 mini-ele 的原始工程记录，包含每个阶段的实现和验收证据，供追溯，不代表 webglance 当前产品契约。

## 3. 运行模型

当前是单进程、UI 线程模型：

- Win32/SDL3 窗口和事件泵在 UI 线程；
- 页面布局、绘制、JS 执行也在 UI 线程；
- 网络请求通过宿主回调异步进行，完成后回到页面泵；
- 多标签是同一进程内的多个页面实例；
- `window.open` 目前是独立进程窗口，没有 WindowProxy/opener。

这意味着一个页面脚本长时间占用 UI 线程会拖住整个外壳。嵌入到第三方应用前，需要明确这条约束；后续是否做进程隔离，是宿主 API 阶段的关键决策。

## 4. 宿主接入

阶段 1 已落地最小闭环：

```c
webglance_t* webglance_create(void* parent_hwnd, const webglance_options*,
                              webglance_event_cb, void* user);
void         webglance_destroy(webglance_t*);
int          webglance_load_html(webglance_t*, const char* html,
                                 const char* base_dir, const char* document_url);
int          webglance_load_file(webglance_t*, const char* path);
int          webglance_resize(webglance_t*, int w, int h);
int          webglance_eval(webglance_t*, const char* js,
                            char* out, int out_cap, char* err, int err_cap);
```

实现要点：

- 引擎源码抽成 CMake object library，`webglance.exe` 与 `webglance.dll` 共用同一批对象文件；不再维护两份编译。
- DLL 内部创建子 HWND `WebGlance.Embed.Child`，用 32 位 top-down DIB 做帧缓冲；`page_render` / `page_render_dirty` 后 `BitBlt` 到子窗口。
- 子窗口自带 16ms `WM_TIMER` 驱动 `page_tick`；宿主父窗口继续拥有自己的消息循环。
- 鼠标 move/drag/leave/down/up/wheel、键盘、字符输入、Tab 焦点、光标形状都在 DLL 内映射到 `page_*`。
- 回调上报加载、标题、console、导航意图、新标签、错误；`NAVIGATION` 不自动跳转，由宿主决策。
- `webglance_navigate` 直接走 WinHTTP：跟随 302、按响应头/`<meta>` charset 解码、最终 URL 作为 `location.href` 和相对资源基准；gzip 由网络层处理。
- `webglance_navigate_async` 把同一套抓取放到后台线程，完成后 `PostMessage` 回子窗口，在 UI 线程建页；`cancel_navigation` 用协作式取消标志，读响应体时检查；网络层按 Content-Length 回调 `LOAD_PROGRESS`，销毁会等待抓取线程结束。
- `webglance_eval` 走新增的 `js_eval_global_capture` / `page_eval`，返回字符串结果；对象只得到 `[object Object]`。

边界：

- 所有 API 必须和父窗口在同一个 UI 线程调用；
- 先做进程内嵌入，进程外隔离后续再评估；
- ABI 只用 C 结构和不透明指针，不暴露 C++ 类型；
- `load_file` 只读 UTF-8；`navigate` 已接 HTTP/charset/重定向，`navigate_async` 提供后台抓取、协作式取消和进度回调；进度只统计网络层已收字节。


## 5. 存储与网络

- localStorage 落盘在 `%LOCALAPPDATA%\webglance\storage\<hash>.dat`，格式头 `webglance-storage 1`；页面实例创建时读、变更时整份写。
- WinHTTP 会话是进程级共享的；cookie 不再交给 WinHTTP 自动管理，而是由 `src/net/cookie_jar.cpp` 统一。
- 网络层关闭 `WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_REDIRECTS`，`do_http` 手写最多 10 跳重定向；每跳解析 `Set-Cookie` 写 jar，下一跳按 jar 发 `Cookie`。
- `document.cookie` 与网络请求读同一份 jar：getter 排除 HttpOnly，setter 以 `from_script=1` 写入并拒绝覆盖同 key 的 HttpOnly cookie。
- jar 支持 host-only / `Domain` / `Path` / `Expires` / `Max-Age` / `Secure` / `HttpOnly`，落盘 `%LOCALAPPDATA%\webglance\cookies.dat`（格式头 `webglance-cookies 1`，字段百分号转义）；不做 SameSite、Public Suffix List、分区 cookie，多进程并发写为最后写入者胜。
- gzip 只作用于普通 `do_http`，流式下载保持 identity；br/deflate 未接。

## 6. 安全边界

当前没有 Chromium 那样的站点隔离、沙箱和多进程权限边界。它适合加载**可信或半可信**的内部页面；不要把不受信任的公网内容当成 Chromium 同等安全地运行。宿主 API 阶段需要明确：

- 文件系统能力默认最小化；
- 原生桥只暴露白名单能力；
- 跨域、cookie、下载、文件选择都要有宿主可控的策略；
- 进程外隔离作为高风险页面的后续方案，而不是默认假设。

## 7. 构建与验收

- 构建：`build.ps1`，CMake + Ninja + MinGW；`build.ps1` 显式传 `CMAKE_C_COMPILER` / `CMAKE_CXX_COMPILER`，优先项目内 `codeblocks-25.03mingw-nosetup\MinGW`，不再依赖已有 build 缓存。
- 目标：`webglance.exe`（独立壳）与 `webglance.dll`（宿主嵌入），两者共用 `webglance_engine` object library；示例宿主 `webglance_embed_host.exe`。
- 自检：`--selftest-js`、`--selftest-ui`、`--selftest-tray`，必须在 `build` 目录运行。
- 嵌入自检：`webglance_embed_host.exe --selftest index.html`，覆盖加载、正文、求值、异常、缩放、内存 HTML。
- 嵌入抓图：`webglance_embed_host.exe --capture index.html _embed.bmp`，走子窗口 `WM_PRINTCLIENT`；`--capture-url` 对 HTTP 页面做同样抓图。
- 页面验收：`--html` + `--dump` 离屏截图；真窗口验收用 Win32 `PrintWindow`，避免依赖 CU 桌面切换。
- 兼容性口径见 `docs/COMPATIBILITY.md`，宿主接入细节见 `docs/EMBEDDING.md`，阶段计划见 `ROADMAP.md`。
