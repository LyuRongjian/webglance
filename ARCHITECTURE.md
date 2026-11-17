# webglance 架构

## 1. 定位

webglance 是“轻量 Web 运行时”，不是完整浏览器。它要在 Windows 桌面应用中承担 WebView 的职责，但只承诺现代主流网页/后台界面可用，不承诺 Chromium 级平台完整性。

```text
宿主应用（C/C++/C#/Rust/Electron 替代外壳）
        │  计划中的稳定 C ABI
        ▼
webglance 外壳（Win32 / SDL3 / 托盘 / 标签）
        │
        ├── page：litehtml 布局 + olive.c 光栅化
        │      └── Lexbor：HTML 解析 / DOM
        ├── JS：QuickJS + DOM/Web API 绑定
        ├── net：WinHTTP + gzip + cookie
        └── host 能力：Canvas 2D / SVG / WASM / 存储 / 日志 / 崩溃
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

## 4. 宿主接入（下一阶段）

目前没有稳定的“被别的应用嵌入”接口，只有独立 exe。要替代 WebView，至少需要：

```c
webglance_t* webglance_create(HWND parent, const webglance_options_t*);
void         webglance_destroy(webglance_t*);
int          webglance_navigate(webglance_t*, const char* url);
int          webglance_resize(webglance_t*, int w, int h);
int          webglance_eval(webglance_t*, const char* js, char** result);
int          webglance_on_event(webglance_t*, webglance_event_cb, void*);
```

设计约束：

- 子窗口嵌入优先：宿主给父 HWND，webglance 不抢焦点、不创建独立顶层窗口；
- 所有 API 只在 UI 线程调用，或提供明确的跨线程投递；
- 导航、标题、加载状态、控制台错误、请求失败通过回调上报；
- 先做进程内嵌入，再评估进程外隔离；进程外能隔离崩溃，但窗口嵌入、输入、焦点和 IPC 成本更高；
- 不把内部 C++ 类型暴露给宿主，ABI 只用 C 结构和不透明指针。

## 5. 存储与网络

- localStorage 落盘在 `%LOCALAPPDATA%\webglance\storage\<hash>.dat`，格式头 `webglance-storage 1`；页面实例创建时读、变更时整份写。
- WinHTTP 会话是进程级共享的；cookie 由 WinHTTP 管理。
- `document.cookie` 仍是页面 JS 的独立内存表，尚未和 WinHTTP jar 合并，也不跨进程持久化。这是替代 WebView 的第一优先缺口之一，因为登录后台、接口鉴权都依赖它。
- gzip 只作用于普通 `do_http`，流式下载保持 identity；br/deflate 未接。

## 6. 安全边界

当前没有 Chromium 那样的站点隔离、沙箱和多进程权限边界。它适合加载**可信或半可信**的内部页面；不要把不受信任的公网内容当成 Chromium 同等安全地运行。宿主 API 阶段需要明确：

- 文件系统能力默认最小化；
- 原生桥只暴露白名单能力；
- 跨域、cookie、下载、文件选择都要有宿主可控的策略；
- 进程外隔离作为高风险页面的后续方案，而不是默认假设。

## 7. 构建与验收

- 构建：`build.ps1`，CMake + Ninja + MinGW；目标 `webglance`，产物 `build\webglance.exe`。
- 自检：`--selftest-js`、`--selftest-ui`、`--selftest-tray`，必须在 `build` 目录运行。
- 页面验收：`--html` + `--dump` 离屏截图；真窗口验收用 Win32 `PrintWindow`，避免依赖 CU 桌面切换。
- 兼容性口径见 `docs/COMPATIBILITY.md`，阶段计划见 `ROADMAP.md`。
