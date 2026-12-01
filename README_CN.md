<p align="center">
  <a href="README.md"><img src="https://img.shields.io/badge/English-switch-9e9e9e?style=for-the-badge" alt="English"></a>
  <a href="README_CN.md"><img src="https://img.shields.io/badge/%E4%B8%AD%E6%96%87-current-2563eb?style=for-the-badge" alt="简体中文"></a>
</p>

# webglance

**面向 Windows 的轻量、可嵌入 Web 运行时。**

webglance 是一个原生 HTML/CSS/JS 引擎，适合“需要真正网页渲染、但不值得背上 Chromium 体积”的场景：管理后台、内部工具、数据看板、Vue/React 风格 SPA，以及以内容展示为主的现代网页。它最终会打包成一个体积可控、可自包含分发的桌面应用。

它**不是** Chromium 的复刻，也不追求浏览器 API 的全量覆盖。目标是可落地的现代 Web 子集、稳定的 C ABI 宿主接入，以及一套可量化、可复跑的兼容性验收。

<p>
  <img src="https://img.shields.io/badge/platform-Windows%2010%2F11-0078D4?style=flat-square" alt="平台 Windows 10/11">
  <img src="https://img.shields.io/badge/build-CMake%20%2B%20MinGW-6f42c1?style=flat-square" alt="CMake + MinGW">
  <img src="https://img.shields.io/badge/status-pre--1.0-f0a020?style=flat-square" alt="Pre-1.0">
</p>

## 为什么选择 webglance

- **不依赖 WebView2 或 Chromium 运行时。** 引擎直接编译进应用。
- **真正的布局与 JavaScript。** Lexbor 解析 HTML，litehtml 负责 CSS 布局，QuickJS 执行页面脚本。
- **CPU 优先的图形路径。** glanceasy 提供软件光栅化和基于 GLES 2/3 的 WebGL 后端；核心体验不要求 GPU 驱动。
- **桌面能力内置。** 多标签、托盘、Eruda DevTools、离屏 PNG 抓图、iframe，以及 Win32 嵌入宿主。
- **体积可控、结构可查。** 当前 Windows Release 产物是约 21 MB 的单文件可执行程序，依赖按 commit 钉定，不捆绑浏览器内核。

## 主要能力

- **HTML / CSS**：Lexbor HTML 解析与 DOM、litehtml CSS 布局、CSS 变量、flexbox、grid、表格、transform、filter、`@font-face`（TTF/OTF/WOFF/WOFF2）、SVG 基础。
- **JavaScript**：QuickJS，支持 ES2020、ESM、动态 `import()`、DOM 绑定、定时器、Promise，以及持续扩展的 Web API。
- **图形**：Canvas 2D、WebGL 1 子集、WebGL2 Lite；glanceasy 提供软件 GLES 渲染。WebGL2 已覆盖常见 VAO、instancing、MRT、depth renderbuffer、3D texture、`getBufferSubData` 路径，但不是完整一致性实现。
- **网络**：HTTP/HTTPS、重定向、响应字符集、gzip/deflate/Brotli、共享持久 cookie jar（SameSite、PSL 校验）、ETag/Last-Modified 缓存、CORS 预检、SRI，以及 WebSocket（`ws`/`wss`、文本/二进制、permessage-deflate）。
- **存储与 Worker**：`localStorage`、`sessionStorage`、基于 SQLite 的 IndexedDB 子集、WebAudio 振荡器/增益子集，以及 classic/module/Blob/HTTP Worker。
- **桌面外壳**：标签页、托盘图标、Clay 原生面板、页面缩放、拖拽打开、崩溃报告、滚动日志、离屏 PNG 渲染。
- **宿主嵌入**：`include/webglance.h` 提供 C ABI；支持子 HWND 渲染、同步/异步导航、进度与取消、JS 求值、缩放和事件回调。

## 架构

```text
宿主应用 / webglance 桌面外壳
                │
                ▼
        webglance runtime
        ├─ Lexbor       HTML 解析 + DOM
        ├─ litehtml     CSS 布局
        ├─ glanceasy    CPU 光栅 + GLES 2/3 / WebGL 后端
        ├─ QuickJS      JavaScript + Web API 绑定
        ├─ WinHTTP      HTTP(S)、重定向、缓存、cookie
        ├─ SDL3         窗口、输入、事件循环
        └─ Clay         原生外壳布局
```

主构建目标是 `webglance_glanceasy`。旧的 `webglance` 目标仍保留在仓库中，用于对照和回退；新功能以 glanceasy 目标为准。

运行时目前是单进程、基本单线程模型：页面布局、绘制和 JavaScript 执行都在 UI 线程上。页面脚本长时间占用线程会阻塞宿主，因此进程隔离留到后续阶段。

## 兼容性概览

| 领域 | 当前状态 |
| --- | --- |
| HTML / DOM / CSS | 现代后台页面子集：表单、表格、flexbox、grid、变量、transform、filter、font-face、SVG 基础 |
| JavaScript | ES2020、ESM、动态 import、DOM 事件、fetch/XHR、定时器、Promise |
| WebGL | WebGL 1 子集 + WebGL2 Lite，软件 GLES 后端 |
| 网络 | HTTP(S)、重定向、字符集解码、压缩、cookie jar、缓存、CORS、SRI、WebSocket |
| 存储 | localStorage、sessionStorage、IndexedDB 子集、cookie 持久化 |
| 媒体 / Worker | Canvas 2D、WebAudio 子集、Worker 子集、WebAssembly SIMD/GC |
| 桌面 | 标签页、托盘、Eruda DevTools、iframe、PNG 抓图、C ABI 嵌入 |

这是产品兼容性契约，不是“和 Chromium 一样”的承诺。完整能力清单见 [docs/COMPATIBILITY.md](docs/COMPATIBILITY.md)。

## WPT 兼容验收

项目跟踪一份冻结的 WPT v1.1 **核心 DOM 子集**：`dom/nodes`、`dom/events`、`html/dom` 共 143 个测试文件。

| 指标 | 结果 |
| --- | --- |
| 测试文件 | 143 |
| 断言数 | 70,763 |
| PASS | **68,636（96.99%）** |
| 每文件通过率均值（M） | **90.59%** |
| 全过文件 | **127 / 143** |
| 无结果 / 超时 / 崩溃 | 3 / 0 / 0 |

同一二进制独立跑两遍，逐文件指标 0 差异。这是核心 DOM 定向子集，**不是全量 WPT**，也不能表述为“通过 WPT”。口径与证据见 [docs/WPT_ACCEPTANCE.md](docs/WPT_ACCEPTANCE.md) 和 [docs/CONFORMANCE_SUITES.md](docs/CONFORMANCE_SUITES.md)。

## 快速开始

### 环境要求

- Windows 10/11 x64
- Git
- CMake 3.20 或更高
- Ninja
- MinGW-w64 GCC（已用 GCC 14.2 验证）
- Python 3（仅本地 HTTP fixture 与 WPT 代理需要）

### 克隆

```powershell
git clone --recurse-submodules https://github.com/LyuRongjian/webglance.git
Set-Location webglance
```

如果克隆时没有拉子模块：

```powershell
git submodule update --init --recursive
```

### 构建

便捷脚本按 `WEBGLANCE_MINGW_BIN`、项目内 Code::Blocks MinGW 目录或本机开发路径查找工具链：

```powershell
$env:WEBGLANCE_MINGW_BIN = "C:\path\to\mingw64\bin"
.\build.ps1
```

手动构建：

```powershell
$env:PATH = "$env:WEBGLANCE_MINGW_BIN;$env:PATH"

cmake -S . -B build -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_C_COMPILER="$env:WEBGLANCE_MINGW_BIN\gcc.exe" `
  -DCMAKE_CXX_COMPILER="$env:WEBGLANCE_MINGW_BIN\g++.exe" `
  -DCMAKE_C_FLAGS_RELEASE="-O2 -DNDEBUG" `
  -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG"

cmake --build build --target webglance_glanceasy -j 8
```

请使用 Release 构建。缺少 `NDEBUG` 的构建可能在进程退出时触发 QuickJS 断言，导致测试结果出现误导性的失败。

主程序为 `build\webglance_glanceasy.exe`。

### 运行

```powershell
.\build\webglance_glanceasy.exe --html .\index.html
.\build\webglance_glanceasy.exe --html https://example.com --width 1200 --height 800
.\build\webglance_glanceasy.exe --html .\index.html --dump frame.png --width 1200 --height 800
```

`--dump` 会离屏渲染一帧并导出 PNG，适合无头烟雾测试和视觉回归。

### 自检

从 `build` 目录运行，因为部分夹具使用相对该目录的路径：

```powershell
Set-Location .\build
.\webglance_glanceasy.exe --selftest-js --width 400 --height 300
.\webglance_glanceasy.exe --selftest-ui --width 900 --height 700
.\webglance_glanceasy.exe --selftest-tray
.\webglance_glanceasy.exe --selftest-tabs
```

## 宿主嵌入

宿主接口是 [`include/webglance.h`](include/webglance.h) 中的 C ABI。它在现有 Win32 窗口内创建子 HWND 渲染目标，提供导航、加载、求值、缩放和事件回调。

最小宿主示例位于 [`samples/embed_host/main.cpp`](samples/embed_host/main.cpp)：

```powershell
.\build\webglance_embed_host.exe index.html
.\build\webglance_embed_host.exe --selftest index.html
.\build\webglance_embed_host.exe --capture index.html embed.bmp
```

消息循环由宿主拥有；webglance 持有子窗口，并用 16 ms 定时器驱动页面 tick。所有 API 调用必须在宿主 UI 线程完成。

## 目录结构

| 路径 | 内容 |
| --- | --- |
| `src/app/` | 程序入口、桌面外壳、崩溃处理、日志落盘 |
| `src/browser/` | litehtml 页面桥、Lexbor 桥、文本编码、内嵌资源 |
| `src/js/` | QuickJS DOM 绑定、WebIDL 层、Web API |
| `src/graphics/` | 软件光栅化、canvas/SVG 宿主、字体缓存、软件画笔 |
| `src/webgl/` | GLSL 求值器、WebGL 宿主、WebAssembly 运行时 |
| `src/net/` | WinHTTP 与 WebSocket 传输、cookie jar、SRI |
| `src/platform/` | 原生窗口、存储、图片解码、音频设备 |
| `src/ui/` | 托盘图标与托盘菜单 |
| `src/embed/` | 公开宿主 C ABI |
| `src/jit/` | 选择器、正则与 JS JIT 后端 |
| `include/` | 公开 C ABI（`webglance.h`）与 GLES 头文件 |
| `deps/` | 钉定版本的 git 子模块与 vendored 第三方库 |
| `tools/` | 构建辅助、基准、ARM 交叉编译脚本、WPT 验收跑器 |
| `tests/` | 烟雾页、能力探针、HTTP fixture、视觉与 WebGL 样例 |
| `docs/` | 兼容性、WPT、后端和设计记录 |
| `samples/` | 宿主嵌入示例 |
| `build/` | 生成的构建目录（Git 忽略） |

## 依赖

17 个外部源码依赖以 git submodule 钉定 commit：

- `deps/glanceasy` — CPU GLES 渲染器与 WebGL 后端
- `deps/litehtml` — CSS 布局引擎
- `deps/lexbor` — HTML 解析与 DOM
- `deps/quickjs` — JavaScript 引擎
- `deps/SDL3` — 窗口、输入与平台层
- `deps/clay` — 原生外壳布局
- `deps/wamr` — WebAssembly 运行时
- `deps/simde` — WAMR 快速解释器使用的 SIMD 头文件
- `deps/olive.c` — 旧路径使用的轻量 2D 光栅辅助
- `deps/mbedtls` — IXWebSocket 的 TLS 后端
- `deps/zlib` — HTTP gzip 与 WebSocket 压缩
- `deps/libdeflate` — HTTP deflate 快速解压
- `deps/ixwebsocket` — WebSocket 传输层
- `deps/libpsl` — cookie 校验使用的 Public Suffix List
- `deps/libiconv` — 字符集解码
- `deps/bearssl` — 非 Windows SRI 使用的 SHA-2 子集
- `deps/woff2` — 裁剪后的 WOFF2/Brotli 解码器快照

`litehtml` 和 `quickjs` 指向项目 fork，因为它们带少量本地补丁。`mbedtls`、`libpsl`、`libiconv`、`bearssl`、`woff2` 指向固定版本的 Webglance 源码镜像，因为它们需要构建期配置、生成数据或只保留解码器子集。其余 7 个组件有意保留为文件入库：`stb`、`canvas_ity`、`miniaudio`、`nanosvg`、`portablegl`、`sqlite3`、`sljit`。所有 pin 与来源记录在 [`deps/VERSIONS.md`](deps/VERSIONS.md)。

## 文档

- [ARCHITECTURE.md](ARCHITECTURE.md) — 运行模型与嵌入边界
- [docs/COMPATIBILITY.md](docs/COMPATIBILITY.md) — A/B/C 兼容性分级
- [docs/GLANCEASY_BACKEND.md](docs/GLANCEASY_BACKEND.md) — WebGL 后端与分辨率预算
- [docs/WPT_ACCEPTANCE.md](docs/WPT_ACCEPTANCE.md) — 冻结 WPT 范围与计分规则
- [docs/CONFORMANCE_SUITES.md](docs/CONFORMANCE_SUITES.md) — 最新兼容性与性能结果
- [ROADMAP.md](ROADMAP.md) — 后续计划
- [RULES.md](RULES.md) — 工程约束与历史决策

大部分长文档目前为中文；README 提供中英双语版本。

## 范围与限制

- **Windows 优先。** Windows 10/11 x64 是当前支持的桌面目标。其他平台和历史 ARM 实验不属于当前支持承诺。
- **不是 Chromium 替代品。** 不支持 WebGPU、WebRTC、Service Worker、DRM、完整 GLSL 或完整 DevTools 协议。
- **子集 API 是明确边界。** IndexedDB、WebAudio、Worker、WebGL2 都是可用的实用子集，不是完整语义实现。
- **软件渲染有代价。** 复杂页面和重型 WebGL 场景会比 GPU 浏览器慢。
- **单 UI 线程。** 长时间运行的脚本会阻塞外壳；进程隔离属于后续工作。
- **Pre-1.0。** 公开 API、兼容性目标和构建布局仍可能变化。

## 状态

webglance 是仍在推进的原型。引擎、桌面外壳、嵌入宿主、依赖钉定和验收工具已经就位；下一步是扩大真实页面覆盖、补齐剩余兼容性缺口，并加固宿主 API。

## 许可

webglance 自身源码的许可证尚未单独声明。重新分发前请先补充 `LICENSE` 文件。第三方组件仍按各自许可证分发，详见 [deps/VERSIONS.md](deps/VERSIONS.md)。
