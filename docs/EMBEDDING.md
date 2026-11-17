# 宿主嵌入 API（阶段 1）

目标：让 webglance 不再只是一个独立 exe，而是能被 Win32 宿主当 WebView 用。当前交付的是**最小闭环**，不是完整 WebView2 对等物。

## 产物

构建后在 `build\`：

| 文件 | 用途 |
|---|---|
| `webglance.dll` | 嵌入运行时；导出 `include/webglance.h` 里的 C ABI |
| `webglance.dll.a` | MinGW 导入库；宿主链接 `-lwebglance` 用 |
| `include\webglance.h` | 公开头文件，不依赖 Windows 头 |
| `webglance_embed_host.exe` | 最小示例宿主，同时带 `--selftest` / `--capture` |
| `webglance.exe` | 原来的独立浏览器壳；和 DLL 共用同一套引擎对象文件 |

DLL 已静态收掉 MinGW 运行库，只依赖 Windows 系统 DLL；不需要额外分发 `libwinpthread-1.dll` / `libstdc++-6.dll`。

便携包里的布局：

```text
webglance-0.1.0-win64\
  webglance.exe
  index.html
  embed\
    webglance.dll
    webglance.dll.a
    webglance_embed_host.exe
    include\webglance.h
```

宿主只需要 `embed\webglance.dll`、`embed\webglance.dll.a` 和 `embed\include\webglance.h`。示例宿主放在 `embed\` 是为了让 DLL 搜索路径自然命中同目录。

## 最小接入

```c
#include "webglance.h"

static void on_event(void *user, int type, int code, const char *text)
{
    /* UI 线程回调；text 只在下一次回调前有效。 */
}

HWND parent = ...; /* 宿主自己的窗口 */
webglance_options opt = {0};
opt.width = 1000;
opt.height = 700;

webglance_t *w = webglance_create(parent, &opt, on_event, NULL);
webglance_load_file(w, "C:\\path\\to\\index.html");
webglance_navigate(w, "https://example.com/");
```

子窗口由 DLL 创建，父窗口只需要正常跑消息循环；尺寸变化时调用 `webglance_resize`，或者让示例宿主那样在 `WM_SIZE` 里转发。

MinGW 链接：

```powershell
g++ host.cpp -I include -L build -lwebglance -o host.exe
```

MSVC 用 `build\dist\embed\webglance.lib`（由 `tools\make_msvc_lib.ps1` 从 DLL 生成，COFF x86-64 导入库）；本机没有 MSVC `cl.exe`/`link.exe`，所以只做了符号与格式检查，真实 MSVC 链接/运行验收未做。

## API 一览

| 函数 | 说明 |
|---|---|
| `webglance_create(parent, options, cb, user)` | 创建子 HWND + 页面；必须在父窗口所属 UI 线程调用 |
| `webglance_destroy` | 销毁页面和子窗口 |
| `webglance_hwnd` | 取内部子窗口，用于焦点/可见性控制 |
| `webglance_load_html(html, base_dir, document_url)` | 加载内存 HTML；`base_dir` 解析相对资源，`document_url` 作为 `location.href` |
| `webglance_load_file(path)` | 加载 UTF-8 本地文件；路径本身也按 UTF-8 解释，内部用 `_wfopen`，支持中文/非 ASCII 路径；自动取文件目录做 `base_dir`，生成 `file:///` URL |
| `webglance_navigate(url)` | 同步导航 http(s) 文档；WinHTTP 抓取、手动跟随最多 10 跳重定向、按响应头/`<meta>` charset 解码、最终 URL 作为 `location.href` 与相对资源基准；逐跳读写共享 cookie jar |
| `webglance_navigate_async(url)` | 异步导航；立即返回，后台线程抓取，结果通过 `LOAD_FINISHED` 回到创建线程建页；抓取过程发 `LOAD_PROGRESS`，可用 `cancel_navigation` 协作式取消 |
| `webglance_is_loading(handle)` | 是否有异步导航在途；抓取完成但结果尚未回 UI 线程时仍返回 1 |
| `webglance_cancel_navigation(handle)` | 标记取消当前异步导航；协作式，读响应体时尽快退出，阻塞在连接/发送/接收时最长等一个超时 |
| `webglance_resize(w, h)` | 改子窗口和页面视口 |
| `webglance_tick(now_ms)` | 手动推一帧；子窗口自带 16ms 定时器，普通宿主不用调 |
| `webglance_eval(code, out, cap, err, cap)` | 在页面全局作用域求值；成功 0、异常 -1 |
| `webglance_title` | 当前页面标题（内部指针，下一次 load 后失效） |
| `webglance_last_error` | 最近一次加载/宿主错误 |
| `webglance_repaint` | 请求整窗重绘 |

事件：

| 事件 | code | text |
|---|---|---|
| `LOAD_STARTED` | 0 | URL / 路径 |
| `LOAD_FINISHED` | 0 成功 / -1 失败 | 错误说明 |
| `TITLE_CHANGED` | 0 | 新标题 |
| `CONSOLE` | 0 log / 1 warn / 2 error | 一行 |
| `NAVIGATION` | 1 replace / 2 reload | URL |
| `NEW_TAB` | 0 | URL |
| `ERROR` | -1 | 宿主级错误 |
| `LOAD_PROGRESS` | 百分比 0–100；总长度未知时 -1 | `received/total` 字节数 |

`NAVIGATION` / `NEW_TAB` 只是**页面意图**，不会自动跳转；宿主收到后自己决定是重建页面、开新窗口还是忽略。这是阶段 1 的刻意选择，避免把浏览器导航策略塞进 DLL。

## Cookie

- 网络层与 `document.cookie` 共用一份进程级 jar；导航、`fetch`、`XHR`、图片/脚本等请求都走同一套。
- 重定向由网络层手动逐跳跟随（最多 10 跳）；每跳 `Set-Cookie` 立即写入 jar，下一跳自动带 `Cookie`。303 与 301/302 的 POST 降成 GET，307/308 保留方法和请求体。
- `document.cookie` 读不到 HttpOnly；脚本写同名 HttpOnly 会被拒绝。普通同名 cookie 覆盖、`Max-Age=0` 删除按浏览器语义生效。
- 落盘 `%LOCALAPPDATA%\webglance\cookies.dat`，格式版本 `webglance-cookies 1`；默认跨进程保持。多实例同时写是最后写入者胜，没有文件锁。
- 未实现 SameSite、Public Suffix List、分区 cookie、跨进程合并。

## 线程与生命周期

- 单进程、单 UI 线程。页面、子窗口、回调都在创建它的线程上。
- `webglance_navigate` 是同步的，最长等 `http_timeout_ms`（默认 15 秒），网络慢时宿主窗口会短暂无响应；需要不阻塞消息循环时用 `webglance_navigate_async`，并用 `webglance_is_loading` 判断在途状态。
- 异步导航同一句柄同一时间只允许一个；同步 `navigate` 在异步在途时会返回 -1。`webglance_cancel_navigation` 是协作式取消，取消结果仍走 `LOAD_FINISHED(-1)`。
- 销毁句柄会等待后台抓取结束（最多一个超时周期）。
- 不要在回调里做阻塞等待；页面正在渲染/重建，重入容易把状态搅乱。
- `webglance_destroy` 之后句柄不可再用；宿主父窗口销毁前应先调它。
- `webglance_eval` 是轻量探针，不是 CDP：对象结果是 `[object Object]`，DOM 对象不能结构化返回。
- `webglance_load_file` 目前只读 UTF-8 **文件内容**；GBK 等编码需要宿主先转成 UTF-8，或者等后续把主程序的 charset 读取逻辑抽出来。路径参数始终是 UTF-8，示例宿主用 `CommandLineToArgvW` 接收宽字符命令行再转 UTF-8，避免中文路径被 ANSI 截断。

## 验收

在 `build\` 目录：

```powershell
.\webglance_embed_host.exe --selftest index.html
```

当前通过项：

- 子 HWND 创建成功；
- 本地 `index.html` 加载成功；
- `document.body.textContent.length = 775`；
- `1+1` 求值返回 `2`；
- `throw new Error('embed-boom')` 返回 -1 且 err 非空；
- `webglance_resize(800,600)` 后 `documentElement.clientWidth/Height = 800x600`；
- `webglance_load_html` 加载内存页，标题/正文都能读回。

HTTP 导航验收（先起本地 fixture）：

```powershell
python tests\http_fixture.py --port 18123
.\webglance_embed_host.exe --selftest-url http://127.0.0.1:18123/ `
    http://127.0.0.1:18123/ http-title http-body
.\webglance_embed_host.exe --selftest-url http://127.0.0.1:18123/redirect `
    http://127.0.0.1:18123/final redirect-title redirect-body
.\webglance_embed_host.exe --selftest-url http://127.0.0.1:18123/gbk `
    http://127.0.0.1:18123/gbk 中文标题 中文正文
.\webglance_embed_host.exe --selftest-url http://127.0.0.1:18123/gbk-meta `
    http://127.0.0.1:18123/gbk-meta meta标题 meta正文
.\webglance_embed_host.exe --selftest-url-async http://127.0.0.1:18123/ `
    http://127.0.0.1:18123/ http-title http-body
.\webglance_embed_host.exe --selftest-url-cancel http://127.0.0.1:18123/slow
.\webglance_embed_host.exe --selftest-url-progress http://127.0.0.1:18123/big
.\webglance_embed_host.exe --selftest-input
.\webglance_embed_host.exe --selftest-cookie http://127.0.0.1:18123/cookie-page
.\webglance_embed_host.exe --selftest-cookie-read http://127.0.0.1:18123/cookie-read-page
```

当前通过项：同步和异步的 200 文档、302 最终 URL、响应头 GBK、`<meta>` GBK、gzip 响应、相对 `fetch('pixel.png')`（base_dir 生效）、`img.src` 绝对 URL、`/slow` 取消（`is-loading-after=0`、`last-error=navigate: canceled`）、`/big` 进度（`percent=100 bytes=262237/262237`），以及宿主输入/焦点（点选输入框、`WM_CHAR` 输入、按钮内联 `onclick`）。

cookie 验收：`/cookie-page` 里脚本写 `document.cookie`，再依次请求 `/cookie-server`（返回 HttpOnly `auth`）、`/cookie-redirect`（302 + `hop`）、`/echo-cookie`。通过项包括 `document.cookie` 能看到 `client=js` 与 `theme`/`hop`，但看不到 HttpOnly `auth`；回显请求里 `auth=server`、`client=js`、`hop=one` 都在；脚本写同名 `auth=evil` 被拒绝；普通 `theme` 同 key 覆盖生效；`Max-Age=0` 删除后读与请求都不再有 `client`。`/cookie-read-page` 在另一个进程里只读回显，仍能带出 `auth=server`、`hop=one`，证明 cookie 落盘 `%LOCALAPPDATA%\webglance\cookies.dat` 后跨进程保持。

抓图：

```powershell
.\webglance_embed_host.exe --capture index.html _embed.bmp
```

`WM_PRINTCLIENT` 会把子窗口当前帧画到 DIB，示例宿主保存 BMP。`docs/evidence/embed-host.png` 是本地页验收的 PNG 版本；`docs/evidence/embed-http-gbk.png` 是 `--capture-url http://127.0.0.1:18123/gbk` 的 GBK 页面抓图。

## 尚未做

- 异步导航有 `LOAD_PROGRESS`，但连接/发送/接收阻塞时回调无法推进；同步导航不发进度事件；阻塞时取消要等一个超时周期。
- MSVC `.lib` 已生成，但本机没有 MSVC 工具链，真实链接/运行验收未做；没有多实例压力测试。
- 没有进程隔离/沙箱；内容按可信或半可信处理。
- `window.open`、`postMessage` 仍是后续阶段；cookie 已统一，但 SameSite/Public Suffix List/多进程并发写未做。
- 宿主没有拿到滚动条/光标形状之外的可访问性信息；需要更多宿主控制时再加 API，而不是把内部结构暴露出去。
