# 第三方依赖版本记录（规矩 R7：锁定版本、记录来源）

> **依赖策略（2026-11-18 起）**：新增能力优先复用轻量、成熟、许可证兼容的开源实现，
> 不再默认从头自研；只有找不到合适库、或集成成本明显高于收益时才自己写。
> 便携包（zip）体积上限放宽到 **20 MB**，当前未压缩二进制约 30 MB、zip 约 14 MB。新依赖必须记录来源、版本、
> 许可证、编译后体积增量与选型理由。

构建期不联网。**2026-11-14 起第三方源码改走 git 子模块**；**2026-11-30 已扩到 17 个**
（`.gitmodules`，含 `glanceasy`），覆盖渲染、JS、网络、压缩、字符集和 WebSocket 依赖。
`stb`、`canvas_ity`、`miniaudio`、`nanosvg`、`portablegl`、`sqlite3`、`sljit` 这 7 个
单文件/amalgamation/小树依赖仍以文件入库，不为几个文件拉整仓。本机网络环境下
`raw.githubusercontent.com` 与 `github.com` 的 git 协议不稳定，取包走
`codeload.github.com` / `cdn.jsdelivr.net`，API 走 `api.github.com`。

| 依赖 | 目录 | 来源 | 版本/分支 | 获取日期 | 备注 |
| --- | --- | --- | --- | --- | --- |
| glanceasy | `deps/glanceasy/` | https://github.com/lyurongjian/glanceasy | submodule @ `59072582` | 2026-11-30 | BSD-3；核心 HTML/CSS 渲染后端，阶段73 接替 zcat；宿主适配层在 `src/webgl_host_glanceasy.cpp` |
| olive.c | `deps/olive.c/` | https://github.com/tsoding/olive.c | submodule @ `e2a3edb5` | 2026-11-13 | 单文件 2D 光栅库，MIT |
| litehtml | `deps/litehtml/` | https://github.com/LyuRongjian/litehtml | submodule @ `c537e328` | 2026-11-30 | BSD-3；上游 `5ab33701` + 本地 CSS/layout 扩展（22 文件），原来靠 `deps/patches/litehtml-local.patch`，现改为 fork 提交 |
| lexbor | `deps/lexbor/` | https://github.com/lexbor/lexbor | submodule @ `775b995f` | 2026-11-13 | Apache-2.0；阶段2 的 HTML 解析与 DOM（只链 `lexbor_static`，关掉 shared/tests/examples/utils） |
| quickjs | `deps/quickjs/` | https://github.com/LyuRongjian/quickjs | submodule @ `254a09da` | 2026-11-30 | MIT；上游 `f265a18a` + 本地补丁（`performance.now` 5µs 栅格、`build_backtrace` 空指针保护）。只编 `dtoa.c / libregexp.c / libunicode.c / quickjs.c` 四个文件（`libquickjs.a` 1.38 MB），关掉 qjs/qjsc 等可执行与测试 |
| clay | `deps/clay/` | https://github.com/nicbarker/clay | `0.14`（submodule @ `e6cc3694`） | 2026-11-13 | MIT；阶段5 的原生外壳布局（顶栏/菜单/面板）。单文件 303,701 字节，`CLAY_IMPLEMENTATION` 只在 `src/ui_shell.c` 里定义一次 |
| SDL3 | `deps/SDL3/` | https://github.com/libsdl-org/SDL | submodule @ `fff6448f` | 2026-11-13 | Zlib；源码内置构建 |
| WAMR | `deps/wamr/` | https://github.com/bytecodealliance/wasm-micro-runtime | submodule @ `25bd7eb6`（tag `WAMR-2.4.5`） | 2026-11-16 | Apache-2.0 WITH LLVM-exception；阶段19 接入、阶段20 扩展为解释器 + FAST_INTERP + REF_TYPES，阶段21 再开 SIMD（SIMDe）与 GC；构建选项与补丁见文末「阶段19」「阶段20」「阶段21」 |
| SIMDe | `deps/simde/` | https://github.com/simd-everywhere/simde | v0.8.2（submodule @ `71fd833d`） | 2026-11-17 | MIT；WAMR Fast 解释器在 Windows 上的 SIMD 实现靠它 |
| ~~puff~~ | ~~`deps/puff/`~~ | ~~zlib `contrib/puff`~~ | 2.3（2026-11-17 入库，2026-11-18 移除） | 阶段25 曾用于 WOFF1 表解压、阶段42 曾用于 HTTP gzip；阶段47 统一改走已在树内的 zlib，`deps/puff` 不再随源码分发 |
| woff2 | `deps/woff2/` | https://github.com/LyuRongjian/woff2 | submodule @ `326f4f5`（裁剪快照） | 2026-11-18 | MIT；只保留 decoder 需要的 `include/woff2/` 与 `src/{table_tags,variable_length,woff2_common,woff2_dec,woff2_out}` 及头文件；Brotli 解码子集随该子模块入库 |
| Brotli | `deps/woff2/brotli/` | https://github.com/google/brotli | 随 `deps/woff2` 子模块入库 | 2026-11-18 | MIT；只保留 `c/include/brotli` + `c/common` + `c/dec`，不编 `c/enc`、CLI、测试；供 woff2 解码使用 |
| stb_truetype.h | `deps/stb/` | https://github.com/nothings/stb | `master`（文件入库） | 2026-11-13 | Public Domain |
| stb_image.h | `deps/stb/` | https://github.com/nothings/stb | `master`（文件入库） | 2026-11-13 | Public Domain |
| stb_image_write.h | `deps/stb/` | https://github.com/nothings/stb | `master`（文件入库） | 2026-11-13 | 仅用于调试帧导出 |
| libpsl | `deps/libpsl/` | https://github.com/LyuRongjian/libpsl | submodule @ `12f4b61`（0.23.3 + DAFSA） | 2026-11-18 | MIT；只编 `psl.c` + `lookup_string_in_fixed_set.c`；`src/suffixes_dafsa.h` 已随镜像入库，`libpsl.h` 由 `libpsl.h.in` 在构建目录生成；cookie Domain 边界用 `psl_is_cookie_domain_acceptable` |
| libdeflate | `deps/libdeflate/` | https://github.com/ebiggers/libdeflate | v1.26（submodule @ `92e6a0d`） | 2026-11-18 | MIT；只编静态库，关 shared/gzip/tests/install；HTTP `Content-Encoding: deflate` 用 `libdeflate_zlib_decompress`，失败回退裸 deflate |
| libiconv | `deps/libiconv/` | https://github.com/LyuRongjian/libiconv | submodule @ `66fcc4d`（1.18 + 构建配置） | 2026-11-18 | LGPL-2.1；只编 `lib/iconv.c` + 编码表，不编 CLI/tests/libcharset；`localcharset_stub.c` 固定 UTF-8；镜像保留 `config.h` / `iconv.h` / `localcharset.h` |
| BearSSL（哈希子集） | `deps/bearssl/` | https://github.com/LyuRongjian/bearssl | submodule @ `42529da`（0.6 快照） | 2026-11-18 | MIT；只取 `sha2small.c` + `sha2big.c`（SHA-224/256/384/512），不引 TLS/网络栈；非 Windows 的 SRI 后端 |
| IXWebSocket | `deps/ixwebsocket/` | https://github.com/machinezone/IXWebSocket | v12.1.0（submodule @ `bf7ad53`） | 2026-11-18 | BSD-3-Clause；WebSocket 传输层，默认启用 `permessage-deflate`；客户端/服务端同源，无 Boost |
| mbedTLS | `deps/mbedtls/` | https://github.com/LyuRongjian/mbedtls | submodule @ `7006283`（v3.6.2 + framework） | 2026-11-18 | Apache-2.0；IXWebSocket 的 TLS 后端；镜像直接包含 `framework` 树，无需嵌套子模块 |
| zlib | `deps/zlib/` | https://github.com/madler/zlib | v1.4（submodule @ `99623ef`） | 2026-11-18 | zlib 许可；IXWebSocket 的 permessage-deflate 压缩后端，阶段47 起也负责 HTTP gzip 与 WOFF1 表解压 |

> 阶段4（鼠标事件 / 命中测试 / 滚动）**没有引入任何新依赖**：命中测试用 litehtml 现成的
> `on_mouse_*` 与 `get_over_element()`，事件派发与冒泡在已接入的 QuickJS 里做，光标用 SDL 系统光标。
> 因此本文件在阶段4 无版本变化，产物体积也持平（9,411,086 字节）。
>
> 阶段4.5（脏矩形局部重绘 + motion 事件合并）同样**没有引入任何新依赖**：脏区来自 litehtml 现有的
> `redraw_box` 回调，裁剪用 olive.c 现成的裁剪栈，事件合并只是主循环里少存几个 SDL 事件。
> 本文件无版本变化；产物从 9,412,622 涨到 9,417,230 字节（+4,608，全部是自检开关与脏区代码）。
>
> 阶段5（Clay 原生外壳）**引入了本项目唯一一个纯 UI 依赖**：`deps/clay/clay.h`（0.14，MIT，
> 303,701 字节单头文件）。它只负责算布局、产出矩形/文字/边框的绘制指令，不做任何光栅化；
> 真正画像素仍然是 olive.c。产物从 9,417,230 涨到 9,608,206 字节（+190,976 ≈ 0.19 MB，
> 全部是 Clay 编译进 `ui_shell.c` 的布局代码），离 15 MB 硬线（R17）还有 5.8 MB 余量。
>
> 运行时内存代价也记一笔：Clay 默认按 8192 元素预留 arena（5,785,280 字节）。外壳总共十几个元素，
> 因此 `ui_init()` 里用 `Clay_SetMaxElementCount(512)` + `Clay_SetMaxMeasureTextCacheWordCount(2048)`
> 把 arena 压到 **445,120 字节**（0.42 MB）。外壳字体复用页面的 `msyh.ttc`（走 `font_blob` 引用计数，
> 不额外拉 `msyhbd.ttc` 那 16.10 MB）。
>
> 阶段5 收尾（下拉面板跟随被点项对齐 + 托盘图标）**依然没有引入任何新依赖**：面板对齐是一次
> "布局后再排一遍"的循环；托盘全部走系统 DLL（`shell32` 的 `Shell_NotifyIcon`、`user32` 的
> `TrackPopupMenu`），构建时只是显式链上 `shell32 user32`。产物从 9,608,206 涨到
> **9,613,838 字节**（+5,632）。运行内存方面托盘线程约 +0.16 MB 私有 / +0.1 MB 工作集。
> 依赖清单（R8）仍是原来那几个，`deps/` 下没有新增目录。
>
> 阶段5 收尾后的统一测试（滚轮归属改为按坐标现算 + 托盘抢前台）**同样零新依赖**：前者只加了一个
> 只读判定 `ui_hit_test()`，后者用的是 `user32` 里现成的 `AttachThreadInput` /
> `SetForegroundWindow` / `BringWindowToTop` / `GetCursorPos`。产物从 9,613,838 涨到
> **9,614,862 字节**（+1,024，主要是几串中文字面量）。
>
> 阶段6（外壳接线：面板动作行 + 快捷键 + 标题 + 关窗退托盘）**依然零新依赖，`deps/` 下没有任何新增目录**。
> 「打开本地 HTML」用的是 SDL3 自带的 `SDL_ShowOpenFileDialog`（需要 `SDL_Init` 时带上
> `SDL_INIT_VIDEO`，本来就已带上），不引 Win32 的 `GetOpenFileName`、也不引任何文件对话框库；
> 标题是 `page_litehtml.cpp` 里扫原始 HTML 文本的 `extract_title()`；关窗退托盘只用了 SDL 的
> `SDL_HideWindow` + 一条 hint `SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE=0`。产物从 9,614,862 涨到
> **9,623,054 字节**（+8,192）。
>
> 阶段7（JS 能力补齐：`scrollTop` 读写 / `wheel` 投 JS / `setTimeout`·`requestAnimationFrame` /
> `removeEventListener` / `document.addEventListener` / `document.scrollingElement`）**依然零新依赖，
> `deps/` 下没有任何新增目录**：全部代码在 `src/js_dom.cpp` + `src/page_litehtml.cpp` +
> `src/main.c` 里，用的是 QuickJS 原有的 `JS_DefinePropertyGetSet / JS_SetPropertyStr /
> JS_NewNumber` 与 litehtml 原有的 `on_mouse_over / on_lbutton_*`。没有引新计时器库（不引
> `setitimer`、不引 `SDL_AddTimer`），时间完全由主循环的 `page_tick` 给；`scrollTop` 的存取走
> `js_host` 三个函数指针，没有把 litehtml/olive 的头文件带进 JS 层。产物从 9,623,054 涨到
> **9,637,902 字节**（+14,848，约 14.5 KB）。
>
> 阶段8（重建后按快照 diff 只重画变了的盒子）**依然零新依赖，`deps/` 下没有任何新增目录**，
> 也没有为了它改任何第三方源码（R1 未破）：`lexbor_node_signature()` 用的是我们自己的 FNV-1a
> 实现（读 `lxb_dom_element_*` 的公开接口），diff 用的容器是 `<unordered_map>` / `<vector>`
> （静态 libstdc++ 本来就链着，`--gc-sections` 后净增有限），盒子范围来自 litehtml 现有的
> `element::get_placement()` / `render_item::pos()`，去伪脏只是在 `js_dom.cpp` 的 setter 里
> **先比再写**。产物从 9,637,902 涨到 **9,645,070 字节**（+7,168，约 7.0 KB），15 MB 硬线
> 余量约 5.69 MB。运行时内存方面本阶段没有新增常驻结构（`snap` 向量按元素个数增长、每轮复用
> 容量），但顺带量出了"每次重建约 5 KB 分配不回收"这一既有问题（见 `ARCHITECTURE.md` §8.8，
> 用户已说先不动）。
>
> 阶段8 收尾（修内存增长）**同样零新依赖**：修法是把 9 处 `lxb_dom_node_text_content()`
> 换成我们自己的零分配 `lexbor_node_text()`（读 Lexbor 的 `lxb_dom_character_data_t` 公开
> 结构，不改任何第三方源码，R1 未破）；新增的三个诊断入口（`--churn` / `--bench` /
> `--bench-only`）只多链一个系统的 `psapi`（读工作集），不是新目录也不是新版本。
> 产物从 9,645,070 涨到 **9,649,166 字节**（+4,096，约 4.0 KB），15 MB 硬线余量约 5.69 MB。
>
> 阶段9（容器级滚动）**零新依赖、零新源文件**：用的是 litehtml 自带的 `scroll_view` 与
> `document::on_scroll()`，外壳这边只多了一段调用、一次"文档坐标→视口坐标"换算与
> `scroll_count` 字段；`tests\overflow.html` 是演示/验收页，不是库。
> 产物从 9,649,166 涨到 **9,651,726 字节**（+2,560，约 2.5 KB），15 MB 硬线余量约 5.69 MB。
>
> 阶段10（容器滚动的 JS 侧）**零新依赖、零新库头文件**：改动全在本项目源码里——
> `js_dom` 的两个 host 钩子（读/写元素滚动位置）与不冒泡的 `js_dispatch_scroll`、
> `lexbor_bridge` 的节点→元素精确反查、`page_litehtml` 的 `get_element_by_point` 命中 +
> `after_elem_scroll` + `scroll_state_save/restore`。用到的仍是 litehtml 已有的
> `render_item::get_scroll_top/left`、`scroll_view`、`get_element_by_point`（只 include 了
> `litehtml/render_item.h`，属正式依赖而非调试用）；`tests\scroll_top.html` 是验收页，不是库。
> 产物从 9,651,726 涨到 **9,660,430 字节**（+8,704，约 8.5 KB），占 15 MB 硬线的 61.42%，
> 余量约 5.79 MB。运行时没有新增常驻结构（`scroll_state` 向量只在重建瞬间存在，
> 存的是非零偏移的节点指针 + 两个 int）。
>
> 阶段11（元素几何）**零新依赖、零新库文件**：只用 litehtml 的 `render_item::pos()`、
> `get_placement()` 与 `element::v_scroll/h_scroll`（都是既有公开 API），外加 QuickJS 的
> `JS_NewCFunctionMagic`（已在用的头文件）。没有启用 Lexbor 的 `tag` 表、没有加任何
> `#include` 新头文件（`render_item.h` 阶段10 已引入）；`tests\geometry.html` 是验收页。
> 产物从 9,660,430 涨到 **9,665,550 字节**（+5,120，约 5 KB），占 15 MB 硬线的 61.45%，
> 余量约 5.78 MB。运行时零新增常驻内存（几何是每次读取现算，不缓存）。

> 阶段12 第一片（键盘事件通道）**零新依赖、零新库文件**：只用 SDL3 的 SDL_Event.key
> （keycode / scancode / mod / repeat）与既有 QuickJS 事件派发路径；dispatch_event()
> 的新形参 key 带默认值 nullptr，不传即老行为（五张基线图逐字节未变是它的证明）。
> 产物从 9,665,550 涨到 **9,670,158 字节**（+4,608，约 4.5 KB），占 15 MB 硬线的 61.48%，
> 余量约 5.78 MB。运行时零新增常驻内存（键名表是静态字符串，g_swallow[8] 是 32 字节）。
> 阶段12 第二片（焦点链）**零新依赖、零新库文件**：只用 Lexbor 已带的 DOM 查询 API
> （`lxb_dom_element_local_name` / `lxb_dom_element_get_attribute` / `node->first_child`）
> 和 QuickJS 的 `JS_DefinePropertyGetSet` / `JS_NewCFunction` / `JS_DupValue`，三者都已在使用。
> 产物从 9,670,158 涨到 **9,680,910 字节**（+10,752，约 10.5 KB），占 15 MB 硬线的 61.55%，
> 余量约 5.77 MB。运行时新增的常驻只有"包装对象缓存"（`unordered_map`，条目数 = 被 JS 取过的节点数，
> 几十个量级，每条 8~16 字节 + 一个 JS 引用），没有新线程、没有新缓冲。
> 阶段12 第三片（`<input>` 值与光标）**零新依赖、零新库文件**：只用 Lexbor 已有的
> `lxb_dom_character_data_replace` / `lxb_dom_document_create_text_node` / `lxb_dom_interface_node`
> 与 litehtml 的公开 `element::css()` / `css_properties::get_font()·get_font_metrics()` / `get_padding()`、
> 以及本工程自己的 `text_width()`；QuickJS 侧只多注册了六个 `JS_CFUNC_generic_magic` 访问器。
> 产物从 9,680,910 涨到 **9,699,342 字节**（+18,432，约 18 KB），占 15 MB 硬线的 61.67%，
> 余量约 5.75 MB。运行时新增常驻只有"编辑态 4 个字段 + 一个值副本"（一个 `std::string`，
> 大小 = 当前输入框的值长度），不进文档池、不新建节点（改文本走原地 `character_data_replace`），
> 所以阶段 8 那种"文档池越用越大"的路径在这条改动上不存在。
> 阶段13 第一片（localStorage 落盘）**零新依赖、零新库文件**：只用 Win32 的三件事
> （`_wgetenv(L"LOCALAPPDATA")`、`MultiByteToWideChar`/`WideCharToMultiByte`、`_wfopen` + `MoveFileExW`）、
> C 运行时的 `fread/fwrite`，以及 QuickJS 已有的 `JS_NewObject` / `JS_NewCFunction` / `JS_SetPropertyStr` /
> `JS_DupValue`。**没有引入 sqlite / json 库 / Winsock / WinHTTP**——文件那一层是一个新 TU
> `src\storage_win.cpp`（三个 `extern "C"` 函数：算路径、整份读、整份写），存在的唯一原因是
> `windows.h` 的 `mouse_event` 与 `litehtml::mouse_event` 同名、`far`/`near`/`interface` 是会咬人的空宏，
> 混进 `page_litehtml.cpp` 就编译不过（R39 记了这一条）。
> 产物从 9,699,342 涨到 **9,725,966 字节**（+26,624，约 26 KB），占 15 MB 硬线的 61.84%，
> 余量约 5.72 MB。运行时新增常驻 = 一个 `std::map<std::string,std::string>`（条目数 = 页面用的键数，
> 库上限 64 KB）+ 一个 JS 对象；**没有新线程、没有定时器、没有后台 flush**（R12 照旧成立）。
> 每次 `setItem` 写盘 = 一次 `fwrite` + 一次 `MoveFileExW`，量级是几十字节到几 KB。

> 阶段13 第二片（`fetch` / WinHTTP）**零新依赖、零新库文件**：用的是系统自带的 `winhttp.dll`，
> 只多链接一个 6,787 字节的导入库 `libwinhttp.a`。为了不在这一步凭感觉决定，
> 先做了一次体积探针：同一套 `-O2 -s -static` 下，"只有 printf" 的空程序是 21,504 字节，
> 加上 `WinHttpOpen/Connect/OpenRequest/SendRequest/QueryHeaders/ReadData` 六个调用后是 22,016 字节
> ——**整条 WinHTTP 静态链接只值 512 字节**。对照 libcurl（几百 KB 量级、还带 zlib/nghttp2 依赖）
> 结论很干脆：不引第三方网络库。
> 产物从 9,725,966 涨到 **9,764,366 字节**（+38,400，约 37.5 KB），占 15 MB 硬线的 62.08%，
> 余量约 5.69 MB。增量几乎全在代码上：`net_win.cpp` 一个 TU（400 余行）+ `js_dom.cpp` 的
> Response/fetch 段（400 余行），库本身只有那 512 字节。
> 运行时新增常驻 = 一次 fetch 期间的 WinHTTP session/connect/request 三个句柄 + 64 KB 读缓冲；
> 请求结束全部关闭，没有连接池、没有缓存、没有后台线程（R12 照旧成立）。
> 单次响应的内存上界由 8 MB 的响应体上限兜住；页面拿到的 `Response` 是堆上一个 C++ 结构，
> 被 GC 时由 finalizer 释放。
> 阶段13 第三片（`sessionStorage` + `storage` 事件）**零新依赖、零新库文件**：没有引 sqlite 之外的任何
> 存储库（本来也没有），也没有引事件总线；用的全是已有的 QuickJS 对象/函数与 `GetFileAttributesExW`
> （在已有的 `src\storage_win.cpp` 里多一个 `extern "C"` 函数 `mini_ele_storage_stamp`，只取文件时间戳与大小）。
> 产物从 9,764,366 涨到 **9,778,190 字节**（+13,824，约 13.5 KB），占 15 MB 硬线的 62.17%，
> 余量约 5.67 MB。增量全在代码：sessionStorage 五个回调 + 两个库对象 + `storage` 事件的派发/广播/对差
> + `setInterval` 的重排逻辑 + `js_text_of` 的一处修根。
> 运行时新增常驻 = 一个 sessionStorage 的 `std::map`（上限 64 KB）+ 每条引擎两个 `std::string`
> （库路径、页面 URL）+ 一个 64 位"代"。轮询是**每 16 帧一次 stat**（不读文件），文件真变了才读 ≤ 64 KB；
> 没有新线程、没有新定时器对象、没有后台 flush（R12 照旧成立）。
> PyPI / vendored 库清单没有变化：`deps\` 下仍是 litehtml / lexbor / olive.c / stb / clay / QuickJS / SDL3。## 已知替代方案（记录，不采用）

- litehtml 自带的 `containers/test` 参考实现用的是 **canvas_ity**（单头文件 Canvas2D，
  自带抗锯齿、渐变、路径、TTF 文字）。它比 olive.c 更省事、质量更高。
  **页面本身仍按既定决策使用 olive.c + stb_truetype**（见 `ARCHITECTURE.md` 2.2）；
  阶段14 已把 canvas_ity **只用于 `<canvas>` 位图**（见下节），页面渲染路径一行未改——
  两者是"分工"，不是"替换"。

## 阶段14 新增：canvas_ity（`<canvas>` 2D 光栅器）

| 项 | 值 |
| --- | --- |
| 文件 | `deps\canvas_ity\canvas_ity.hpp`（单头，声明 + 实现靠 `#define CANVAS_ITY_IMPLEMENTATION 1` 打开） |
| 版本 | v1.00（头文件内注） |
| 字节数 | **161,102**（3494 行） |
| SHA256 | `61D32D06E982805A5727D624811FF7FC8EEA13394D984157A3DE4C55BE8AD27C` |
| 许可 | ISC |
| 来源 | 与 `deps\litehtml\containers\test\canvas_ity.hpp` **逐字节相同**（同一份上游文件的另一份拷贝） |
| 为什么单独拷一份 | 不把 `deps\litehtml\containers\test\` 加进 include 路径——那是 litehtml 的**测试容器**目录，里面还有整个参考容器实现；为了一个头文件把测试目录拉进构建，会给以后"以为自己在用测试容器"埋坑 |
| R1 | 只 include，不改。实现由 `src\canvas_host.cpp` 单独一个 TU 打开宏（`js_dom.cpp` 只拿声明） |

体积与常驻：

- 产物 9,778,190 → **9,919,502 字节**（+141,312，约 138 KB），占 15 MB 硬线的 63.08%。
  增量基本就是 canvas_ity 的实现代码（`-O2 -s -static` 之后）。
- 运行时：每块 `<canvas>` 一个 `canvas_ity::canvas` 实例（位图 `w*h*4` 字节，按 `width/height` 属性分配）
  + 一份进程级字体字节（`Deng.ttf`，16.3 MB 只在**进程内存里读一次**，不随包分发）。
  没有 GPU、没有线程、没有离屏 FBO；绘制是纯 CPU 的覆盖式光栅（R12 照旧成立）。
- 一张 420×200 的画布 = 336,000 字节位图；页面里四块就是 1.3 MB 上界（实际按属性尺寸）。

## 阶段15 第一片：零新依赖

标题跟随与滚动位置保持全部用已有部件：`lexbor_node_text` / `lexbor_node_set_text`（阶段8、12 已有）、
`page_scroll`（阶段9 已有）、SDL 的 `SDL_SetWindowTitle`（阶段6 已在用）。
产物 9,919,502 → **9,926,158 字节**（+6,656，63.11%），增量是纯代码，`deps\` 下一个文件都没多。

## 阶段15 第二片：零新依赖

多矩形脏区与 blit-scroll 都是纯算法 + 一次 `memmove`（`<cstring>` 早就在 `page_litehtml.cpp` 里），
`main.c` 只多了一个 `page_set_top_inset()` 调用与 `ui_bar_height()/ui_is_open()` 这两个既有接口。
产物 9,926,158 → **9,937,934 字节**（+11,776，63.18%），`deps\` 依然一个文件没多。

## 阶段15 第三片：零新依赖

多标签没有引入任何新部件：标签表（`tab_slot`）与增删逻辑是纯 C 数组操作，标签条用的仍然是
Clay 0.14（`CLAY(CLAY_IDI(...))` 的循环 GOAL）与 `ui_shell` 既有的矩形自判命中；多引擎安全只是把
`js_dom.cpp` 的一条文件级 `g_dirty` 挪进 `js_engine` 结构；拖拽打开用的是 SDL3 的
`SDL_EVENT_DROP_FILE`（依赖早就链进来了，不需要 `DragAcceptFiles` 自己写）。
产物 9,937,934 → **9,961,998 字节**（+24,064，63.34%），`deps\` 下一个文件都没多、也没有任何
第三方源码被改（R1 未破）。
## 阶段15 第四片：零新依赖

两项都是"自己写像素 + 自己算脏区"，没碰任何库：

1. **菜单条带脏区**只用 `ui_shell.c` 里既有的 `g_panel_*` 矩形与 Clay 的布局结果，新增的
   `ui_mark_chrome_band()` / `g_panel_drawn` 是纯 C 状态量；
2. **自绘托盘图标**新增 `src\tray_icon.c`（本仓库自己的文件，不是第三方），它**不含** `windows.h`、
   不碰 GDI，只把归一化形状算成 RGBA 再拼成 ICO 字节；`tray.c` 那边用的 `CreateDIBSection` /
   `CreateBitmap` / `CreateIconIndirect` 全在既有的 `comctl32`+`gdi32`+`user32` 里（阶段5 就链了）。

产物 9,961,998 → **9,978,894 字节**（+16,896，63.44%）。顺带记一条**体积口径**的教训：
`static unsigned char rgba[256*256*4]` 会被放进 **`.data`（有初值区）**，一次就是 262,144 字节、
strip 也带不走（首版构建 10,265,102，`.bss` 只有 17,868 就是证据）；改成栈上 `rgba[64*64*4]` 之后
体积才回到 9,978,894。以后新增"大查找表/像素缓冲"一律先看 `size.exe` 的 `.data` 列。
## 阶段16 第一片：零新依赖

这一片全在"接口补齐 + 口径换算"，一个库都没加，也没动任何第三方源码：

1. **文本通道**用 SDL 自带的 `SDL_StartTextInput` / `SDL_StopTextInput` / `SDL_SetTextInputArea` 与
   `SDL_EVENT_TEXT_INPUT` / `SDL_EVENT_TEXT_EDITING`（SDL 3.2 早就有，只是我们从没接）；
2. **UTF-8 码点辅助**（`u8_len / u8_next / u8_prev / u8_count / u8_cp_of_byte / u8_byte_of_cp`）
   是 `page_litehtml.cpp` 里的静态函数，纯字节运算、零分配，不引用 ICU / utf8proc；
3. **preedit 绘制**复用既有的 `render_draw_text` / `render_fill_rect` / `render_text_width`
   （olive 那条路），没有引入任何文本整形库——也就意味着组合串是**按字面画**的，不做连字/上下标。

产物 9,978,894 → **9,987,598 字节**（+8,704，63.5%）。记一条**依赖口径**的教训：
`TEXT_EDITING` 在真机上收不到时，第一反应是"SDL 没带 IME 支持"——其实 **SDL 是带的**，
是 Windows 的微软拼音走 TSF、IMM32 那一层拿不到组合串（`SDL_SendEditingText` 由
`SDL_windowskeyboard.c` 在 `WM_IME_COMPOSITION` 里调 `ImmGetCompositionStringW` 取 `GCS_COMPSTR`）。
要真拿到组合串，得换 TSF（`ITfTextInputProcessor`）或引第三方输入法框架 —— 那是几 MB 的量级，
本片不做，先在 README/ARCHITECTURE 里把这条写清楚。
---

## 阶段16 收尾：第三方源码改子模块（2026-11-14）

用户口径：**"第三方源码用子模块的方式，不要全部源码都放进 git 中"**。
首个提交曾把 110 MB 第三方源码全量入库，本次改造把 6 个大件改成 git 子模块，
两个凑不出上游提交的小件继续以文件入库。

### 钉定提交（每个都要求「整棵树逐文件一致」，不是"看着像"）

| 目录 | 上游仓库 | 钉定提交 | 提交日期 | 核对结果 |
|---|---|---|---|---|
| `deps/litehtml` | `litehtml/litehtml` | `5ab33701846c003b13fbd1ea996ccc68be2b1001` | 2026-11-13 00:18 | **不再是原树**：钉定提交 + `deps/patches/litehtml-local.patch`（21 文件 / 63661 字节），应用后 251 / 251 逐文件一致 |
| `deps/lexbor` | `lexbor/lexbor` | `775b995f972ecc40ae5871f8870150d8692eb00f` | 2026-11-12 16:21 | 1088 / 1088 全一致 |
| `deps/quickjs` | `quickjs-ng/quickjs` | `f265a18a0192f40d7b2db98e9d0eddc19cf3732f` | 2026-11-12 21:35 | 235 / 235 全一致 |
| `deps/SDL3` | `libsdl-org/SDL` | `fff6448f523f01e705d771a9f0ae782982b71482` | 2026-11-12 23:44 | 2391 / 2391 全一致 |
| `deps/olive.c` | `tsoding/olive.c` | `e2a3edb585ea643717f4f0d7f927ee83c9ec472c` | 2025-09-27 08:21 | 85 / 85 全一致 |
| `deps/clay` | `nicbarker/clay` | `e6cc36941ab2af5d81107617039d6f527a1c660b` | 2026-05-20 02:17 | `clay.h` blob `7d9cf4cc7a…`、`LICENSE.md` blob `2968c61bcd…` 均一致 |

⚠️ **`deps/litehtml` 已被本地改造过**（flex / table / `pointer-events` 等，见阶段 61~68
与阶段 24），而 submodule 的内容**不由本仓库追踪**：改了文件 `git status` 里也看不到，
别人 clone 后得到的是钉定提交的原树，构建结果与你手里的不同。所以偏离统一导出成
`deps/patches/litehtml-local.patch`，**取源码后必须应用它再构建**（用法与重新生成见
`deps/patches/README.md`）。已核对：`5ab3370` 原树 + 该补丁 = 本地 251 / 251 逐文件一致。
其余五个子模块仍是原树，未打补丁。

**核对方法**（可复现）：`https://codeload.github.com/<owner>/<repo>/tar.gz/<sha>` 下 tar，
`$env:SystemRoot\System32\tar.exe -xzf` 解包，对整棵树逐文件算 SHA256，与 `deps/<lib>` 同名文件比：
判定"命中"的条件是 `相同 == 本地文件数` 且 `仅本地 == 0` 且 `仅上游 == 0`（三件都为 0 才算逐字节一致）。

- `clay` 的 tar 包解出来报 `Archive entry has empty or unreadable filename`，改用
  `api.github.com/repos/.../contents/<path>?ref=<sha>` 返回的 blob sha 对比（`git hash-object` 求本地值）。
- 反复踩到的两个坑：`tar.exe` / `curl.exe` 都**不在 PATH**（tar 要用全路径）；
  `System.Formats.Tar` 在本机 pwsh 里没有 2 参 `ExtractToDirectory` 重载，只能走 `tar.exe`。
- 部分仓库"越新的提交差得越多"（litehtml 从 tip 往回走：24 → 10 → 5 → 3 → 1 → 0），
  说明本地副本是某个较早提交的快照，**往回扫**才对得上，别只比 tip。

### 两个例外：继续以文件入库（合计 0.73 MB）

1. **`deps/stb`（3 个头文件，567,794 字节）**：三个文件来自**不同时间点**，上游**没有任何单一提交**能同时凑齐：
   - `stb_truetype.h`（blob `ff5d70ce57`）、`stb_image.h`（blob `dcc7c7fe18`）= tip（2026-11-13）的内容；
   - `stb_image_write.h`（blob `36a0b32e2c`）= 2026-11-09 提交 `48fb1c97` 的内容（该提交下另两个头文件不匹配；
     tip 下 `stb_image_write.h` 已是 `e696946eb6`）。
   → 要么升 `stb_image_write.h`（会动到 `--dump` 出的 PNG 字节，十张基线 SHA 可能全变），
     要么钉一个"两个对、一个错"的提交。两者都比 568 KB 的代价大，**保留文件入库**。
2. **`deps/canvas_ity`（`canvas_ity.hpp`，161,102 字节 / 3494 行 / v1.00）**：
   单头文件，上游**没有独立仓库**，它只存在于 `litehtml/containers/test/canvas_ity.hpp`（与本文件逐字节相同）。
   把 litehtml 的测试容器目录拉进 include 路径，正是本文件 L172 明确拒绝的坑（会把 gumbo 等测试依赖一起卷进来）。
   → 没有可钉的仓库，**保留文件入库**；ISC 许可与来源本来就在 `deps/canvas_ity/README.txt`。

### 仓库侧结果

- 受版本控制条目：**4,089 → 63**（6 个 gitlink + 57 个文件/文档）。
- 受版本控制字节：约 111 MB → **1.80 MB**（不含子模块工作区）。
- `.git` **0.60 MB**（585.91 KiB / 71 个对象，`git fsck` 无报错）：删掉归档分支 `archive/vendored-deps`、
  `reflog expire --expire=now --all` + `gc --prune=now` 之后，原来 31.47 MB 的对象库（含首提里那 110 MB 源码 blob）被回收。
  代价是**旧提交 `69bf103` 已不可恢复**——要回到「全量 vendored」得按上表 SHA 重新取包，没有 `git checkout` 快捷路。
- 构建不受影响：`cmake --build build` 直接 `no work to do`，`mini-ele.exe` 仍是 **9,987,598 字节**，
  `--selftest-js` 138 OK / 0 FAIL、`--selftest-ui` 全通过、`--selftest-tray` 通过。

### 拉取与回退

```powershell
$env:PATH = "C:\Program Files\Git\cmd;" + $env:PATH
git submodule update --init --recursive
```

本机 `github.com` 的 git 协议不稳定（`git clone` 多次 `Connection was reset` / 443 超时），
`codeload.github.com` 稳定。所以 `submodule update` 失败时可退化为手工落盘：
按上表 SHA 下 tar.gz、解包到 `deps/<lib>`，构建照旧；此时 `git status` 会把这些目录报成
"modified content"，属正常（工作区内容和 gitlink 指向的是同一份代码）。
改回全量 vendored：按上表 SHA 逐个下 tar.gz 解包到 `deps/<lib>`，再 `git rm -r --cached deps/<lib>` 后 `git add deps/<lib>`，gitlink 就变回普通文件。

### 阶段16 第二片（点击聚焦 + 点选落点 + 选区，2026-11-14）

**本片零依赖变化**：六个子模块的 SHA、`.gitmodules`、以及 `stb` / `canvas_ity` 两个 vendored 文件全部没动
（`git status` 里 `deps/` 一条都没有）。新增的东西全在本项目自己的代码里（7 改 1 新：`page.h` / `js_dom.h` /
`lexbor_bridge.h` / `lexbor_bridge.cpp` / `page_litehtml.cpp` / `js_dom.cpp` / `main.c` + `tests/select.html`）。

产物 `mini-ele.exe` **9,998,862 字节**（9.54 MB / 15 MB 硬线的 **63.6%**，余量 5,729,778 ≈ 5.46 MB），
比第一片 +11,264 字节；同一轮回归：`--selftest-js` **166 OK / 0 FAIL**、`--selftest-ui` 49、
`--selftest-tabs` 22、`--selftest-tray` 通过（`ICO 容器 = 17542 字节`）、九页 dirty 全 `不一致 0`。

### 阶段17 第一片（外链 `<script src>` + 异常 stack，2026-11-14）

**本片零依赖变化**：六个子模块的 SHA、`.gitmodules`、`stb` / `canvas_ity` 两个 vendored 文件全部没动
（`git status` 里 `deps/` 一条都没有）。新增能力全部是"复用现有接口"：外链脚本读文件走 `net_win.h` 已经导出的
`mini_ele_file_request()`（`fetch` 用的同一个函数），异常 stack 走 QuickJS 错误对象自带的 `stack` 属性。
动了 1 个源文件（`src\js_dom.cpp`：`script_block` 加 `src`/`module`、`collect_scripts` 收 `type`、
新增 `script_base_dir()` 与 `js_exception_text()`、`js_run_document_scripts` 重写执行循环），
新增 2 个测试文件（`tests\script_src.html` + `tests\script_src_lib.js`）。

产物 `mini-ele.exe` **10,002,446 字节**（9.54 MB / 15 MB 硬线的 **63.6%**，余量 5,726,194 ≈ 5.46 MB），
比阶段16 第二片 +3,584 字节；同一轮回归：`--selftest-js` **166 OK / 0 FAIL**、`--selftest-ui` 49、
`--selftest-tabs` 22、`--selftest-tray` 通过（`ICO 容器 = 17542 字节`）、九页 dirty 全 `不一致 0`、
十张基线 `--dump` 与 `stage16b_chk_*` **SHA 全 SAME**。

### 阶段17 第二片（DOM 核心 API，2026-11-14）

**本片同样零依赖变化**：六个子模块 SHA、`.gitmodules`、`deps\stb`（3 个头）、`deps\canvas_ity\canvas_ity.hpp`
全部没动。新增能力全部落在既有库的**已导出接口**上：

- 建节点 → `lxb_dom_document_create_element` / `create_document_fragment` / `create_text_node` / `create_comment`（`lexbor`）；
- 挂/摘/克隆 → `lxb_dom_node_insert_child` / `insert_before` / `append_child` / `remove` / `clone`（`lexbor`）；
- `innerHTML` → `lxb_html_document_parse_fragment`（`lexbor`，与官方 `inner_html_set` 同一条路）；
- 文本值 → `lxb_dom_node_text_content_set`（`lexbor`）；
- `Symbol.hasInstance` 与 `JS_CFUNC_constructor_magic` → `quickjs.h`（后者是导出宏，前者要靠运行时 `Symbol` 对象绕）。

**新入库的第三方二进制资源（不是依赖）**：`tests\vendor\vue.global.prod.js`（Vue **3.5.13** 的 **IIFE（global）构建**
——不是标准 UMD，Vue 3 没有 UMD 产物，157,924 字节，原样保存，未做任何修改）——它只在验收页里被 `<script src>` 引用，
不参与编译、不进 exe。
**要不要长期留在仓库里仍待定**（另一条路子是验收时从 `%TEMP%` 探路副本读，见 `RULES.md` R50）。

动了 2 个源文件（`src\js_dom.cpp` 为主体；`src\page_litehtml.cpp` 只改 `hit_node` 一处），
新增 2 个测试页（`tests\dom_core.html`、`tests\click_probe.html`）+ 1 个 vendor 资源目录。

产物 `mini-ele.exe` **10,019,342 字节**（9.56 MB / 15 MB 硬线的 **63.7%**，余量 5,709,298 ≈ 5.44 MB），
比阶段17 第一片 +16,896 字节；同一轮回归：`--selftest-js` **166 OK / 0 FAIL**、`--selftest-ui` 49、
`--selftest-tabs` 22、`--selftest-tray` 通过（`ICO 容器 = 17542 字节`）、九页 dirty 483/482/479×6/480 全 `不一致 0`、
十张基线 `--dump` 与 `stage16b_chk_*` **SHA 全 SAME**、第一片验收页 `stage17b_script_src.png` 仍 34,257 字节。

### 阶段17 第三片（ESM：`type="module"` + 静态 `import`）

**没有引入任何新依赖，也没有改动一行第三方源码（R1）**——这一片只用 QuickJS 公开的模块接口和 Lexbor 的既有能力：

- 模块挂载 → `JS_SetModuleLoaderFunc`（`quickjs.h` L1254）（`quickjs`）；
- specifier 归一化 → `JSModuleNormalizeFunc`（L1203）（`quickjs`）；
- 模块加载 → `JSModuleLoaderFunc`（L1211）+ `JS_Eval(JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY)`（L450）（`quickjs`）；
- 模块定义取指针 → `JS_VALUE_GET_PTR` + `JS_FreeValue`（与 `quickjs-libc.c` L886-952 的 `js_module_load` 同款）（`quickjs`）；
- 模块源码读取 → `mini_ele_file_request`（本工程 `net_win.cpp`，认盘符绝对路径，**不新增 Win32 依赖**）；
- 页面目录绝对化 → `_fullpath`（MinGW / UCRT 自带，`<stdlib.h>`，零体积代价）。

**新入库的第三方二进制资源（不是依赖）**：`tests\vendor\vue.esm-browser.prod.js`（Vue **3.5.13** bundled ESM，
162,653 字节，9 行、0 条 `import` 语句、0 处 `import.meta`、仅尾部一处 `export{…}`，原样保存，未做任何修改）
——只在验收页里被 `import`，不参与编译、不进 exe。它和上一片的 `vue.global.prod.js` 是同一个库的两种发行形态，
一起留着的好处是"IIFE / ESM 两条通道各有一份可复跑的证据"；**要不要长期留在仓库里仍待定**（见 `RULES.md` R50/R51）。

动了 1 个源文件（`src\js_dom.cpp`；`src\page_litehtml.cpp` 未动），新增 2 个测试页（`tests\esm_vue.html`、
`tests\esm_fail.html`）与 2 个自写辅助模块（`tests\vendor\esm_lib.js`、`esm_lib2.js`）。

产物 `mini-ele.exe` **10,029,070 字节**（9.57 MB / 15 MB 硬线的 **63.8%**，余量 5,699,570 ≈ 5.44 MB），
比阶段17 第二片 +9,728 字节；同一轮回归：`--selftest-js` **166 OK / 0 FAIL**、`--selftest-ui` 49、
`--selftest-tabs` 22、`--selftest-tray` 通过（`ICO 容器 = 17542 字节`）、九页 dirty 483/482/479×6/480 全 `不一致 0`、
十张基线 `--dump` 与 `stage16b_chk_*` **SHA 全 SAME**、前两片验收页 `stage17c_dom_core.png`（51,349）与
`stage17c_script_src.png`（34,257）与旧图**同 SHA**。

### 阶段17 第四片（查询与几何：`querySelectorAll` / `matches` / `closest` / `getBoundingClientRect` / `scrollIntoView`）

**没有引入任何新依赖，也没有改动一行第三方源码（R1）**——这一片第一次真正用上 Lexbor 的 CSS 选择器子模块，
但它本来就在链接的静态库里，只是此前没被引用：

- 选择器解析 → `lxb_css_parser_create` / `lxb_css_parser_init` / `lxb_css_parser_selectors_init` /
  `lxb_css_selectors_parse`（`deps\lexbor\source\lexbor\css\parser.c`、`css\selectors\selectors.c`）（`lexbor` 775b995f…）；
- 选择器匹配 → `lxb_selectors_create` / `lxb_selectors_init` / `lxb_selectors_find` /
  `lxb_selectors_match_node` / `lxb_selectors_destroy`（`source\lexbor\selectors\selectors.{h,c}`）（`lexbor`）；
- 选择器列表释放 → `lxb_css_selector_list_destroy`（**不是** `_destroy_memory`，理由见 `ARCHITECTURE.md` §8.28.3）；
- 几何 → 既有的 `host->elem_metric` 钩子（页面层 `host_elem_metric` → `lexbor_element_for_node` →
  `render_item::pos()` / `get_placement()`），**没有新增页面层钩子**（R2：口径只在页面层定义一处）；
- 滚动 → 既有的 `host->scroll_y` / `host->scroll_max` / `host->set_scroll_y`。

**没有新增入库的第三方文件**（`tests\query_geometry.html`、`tests\inline_hit.html` 都是自写验收页）。

动了 1 个源文件（`src\js_dom.cpp`；`src\page_litehtml.cpp` 未动），新增 2 个测试页。

产物 `mini-ele.exe` **10,283,022 字节**（9.81 MB / 15 MB 硬线的 **65.4%**，余量 5,445,618 ≈ 5.19 MB），
比阶段17 第三片 **+253,952 字节**——这笔是 CSS 语法 tokenizer + 选择器解析状态机 + 匹配引擎的目标码，
取舍见 `ROADMAP.md` 第四片第 5 节；同一轮回归：`--selftest-js` **166 OK / 0 FAIL**、`--selftest-ui` 49、
`--selftest-tabs` 22、`--selftest-tray` 通过（`ICO 容器 = 17542 字节`）、十页 dirty 483/482/479×7/480 全 `不一致 0`、
十张基线 `--dump` 与 `stage16b_chk_*` **SHA 全 SAME**、前三片验收页 `stage17d_dom_core.png`（51,349）、
`stage17d_script_src.png`（34,257）、`stage17d_esm.png`（35,171）与 `stage17c_*` **全同 SHA**。

### 阶段17 第五片（属性家族：`classList` / `dataset` / `attributes` / `outerHTML` / `insertAdjacentHTML`）

**没有引入任何新依赖，也没有改动一行第三方源码（R1）**。这一片第一次用上 Lexbor 的
**另一层**插入 API，但封的还是原来那个子模块：

- 属性存在性 → `lxb_dom_element_attr_by_name`（`deps\lexbor\source\lexbor\dom\interfaces\element.h:136`）（`lexbor` 775b995f…）；
- 属性读值 → `lxb_dom_attr_qualified_name` / `_local_name` / `_value`（同一个头文件）；
- 片段解析 → `lxb_html_document_parse_fragment`（**返回上下文元素，不是 fragment**，见 `ARCHITECTURE.md` §8.29.3）；
- 规范插入 → `lxb_dom_node_insert(parent, node, child, suppress)`（内部 `lxb_dom_node_adopt`，会先把节点从旧父上摘掉）；
  **不用** `lxb_dom_node_insert_before` / `insert_child`（裸链接，不摘链，会把 `while(container->first_child)` 变成死循环）；
- 摘链 / 销毁 → `lxb_dom_node_remove` / `lxb_dom_node_destroy`（空容器才销毁）；
- 类名与 `data-*` → 既有的 `get_attr_string` / `set_attr_string`（没有新的宿主钩子，R2 口径不变）；
- 序列化 → 自写的 `serialize_element()`（`is_void_tag` / `escape_attr_value`），不走第三方。

QuickJS 这一侧只用已核实过的两个入口：`JS_NewProxy`（`quickjs.h:972`）与
`JS_NewCFunctionData2`（`:1382`，内部 `js_dup` 复制 func_data），**没有改 `quickjs.c`**。
`classList` 是自建 JSClass（`g_classlist_class`），`dataset` 是 Proxy 六个 trap，都在本工程代码里。

**没有新增入库的第三方文件**（`tests\attrs.html` 是自写验收页）。`tests\vendor\vue.*` 与这一片无关。

动了 1 个源文件（`src\js_dom.cpp`；`src\page_litehtml.cpp` 未动），新增 1 个测试页。

产物 `mini-ele.exe` **10,305,038 字节**（约 9.83 MB / 15 MB 硬线的 **65.5%**，余量 5,423,602 ≈ 5.17 MB），
比阶段17 第四片 **+22,016 字节**——几乎全是 JS 侧包装（Proxy handler、DOMTokenList 类、序列化器），
没有第三方目标码；同一轮回归：`--selftest-js` **166 OK / 0 FAIL**、`--selftest-ui` 49、
`--selftest-tabs` 22、`--selftest-tray` 通过（`ICO 容器 = 17542 字节`）、十页 dirty 483/482/479×7/480 全 `不一致 0`、
十张基线 `--dump` 与 `stage16b_chk_*` **SHA 全 SAME**、前四片验收页 `stage17e_dom_core.png`（51,349）、
`stage17e_script_src.png`（34,257）、`stage17e_esm.png`（35,171）、`stage17e_query_geo.png`（63,636）
与 `stage17b/17a/17c/17d` **全同 SHA**。

唯一"动到别人语义"的地方是**读 Lexbor 源码纠正自己的用法**（R1 要求的是不改源码，不是不读源码）：
`lxb_dom_node_insert_before` 在 `dom\interfaces\node.c:405`、`lxb_dom_node_insert` 在 `:667`、
`lxb_dom_node_adopt` 在 `:1810`，三处读完才明白"裸链接"与"规范插入"的差别。
### 阶段17 第六片（异步与观察者：`queueMicrotask` / `MutationObserver` / `CustomEvent`）

**没有引入任何新依赖，也没有改动一行第三方源码（R1）**，连"读别人源码纠正自己用法"这一步都没发生——
这一片全用已有入口：

- `JS_ExecutePendingJob`（QuickJS 的 job 泵）仍是跑 Promise 的唯一途径，这一片只是把它包进
  `drain_microtasks(engine)`，让"排进来的微任务 → pending job"在一个检查点里按轮次交替跑到收敛
  （`deps\quickjs` f265a18a…，未改）；
- 事件对象是**普通 JS 对象**（`JS_NewObject` + `JS_SetPropertyStr`），不是新 JSClass；
  `Event` / `CustomEvent` 两个构造器共用 `JS_NewCFunction2(...,JS_CFUNC_constructor,0)` 注册（`quickjs.h`）；
- `MutationObserver` 是自建 JSClass（`g_observer_class`，finalizer 只 `delete` C 记账），走已有的
  `JS_NewObjectProtoClass` / `JS_SetOpaque` / `JS_GetOpaque2`（`quickjs.h`）；
- 记账挂在 Lexbor 的既有写入点上（`lxb_dom_element_attr_by_name` 判存在性、`lxb_dom_node_insert` /
  `lxb_dom_node_remove` 搬与摘、`lxb_html_document_parse_fragment` 解析片段）；**没有新的 Lexbor 入口**。

**没有新增入库的第三方文件**（`tests\async_observe.html` 是自写验收页）。`tests\vendor\vue.*` 与本片无关。

动了 1 个源文件（`src\js_dom.cpp`；`src\page_litehtml.cpp` 未动），新增 1 个测试页。

产物 `mini-ele.exe` **10,328,590 字节**（约 9.85 MB / 15 MB 硬线的 **65.7%**，余量 5,400,050 ≈ 5.15 MB），
比阶段17 第五片 **+23,552 字节**——全部是 C 记账结构（`mut_record` / `mut_target` / `mut_observer`）与
JS 侧包装（记录打包、观察者类、事件构造器），零第三方目标码。同一轮回归：`--selftest-js` **166 OK / 0 FAIL**、
`--selftest-ui` 49、`--selftest-tabs` 22、`--selftest-tray` 通过（`ICO 容器 = 17542 字节`）、
十页 dirty 483/482/479×7/480 全 `不一致 0`、十张基线 `stage17f_chk_*.png` 与 `stage16b_chk_*` **SHA 全 SAME**、
第五片验收页 `stage17f_attrs.png`（46,996）与 `stage17e_attrs.png` **同 SHA**（`attrs.html` 仍 48/0）。

这一片踩的坑都在本工程自己身上，没有一条能推给第三方：
① **double free**——C 侧同时持 `callback` 与 `self`，销毁与 finalizer 各放一遍，进程在退出路径上崩
（exit `-1073741819`）；② **选项写成了 observer 全局一份**——第二次 `observe` 别的节点把第一套
`attributes` 静默冲掉（B15 撞出来的真语义缺口），改成每个目标一套。
### 阶段17 第七片（动态 import / import map / 命中与滚动 / NamedNodeMap）

**没有引入任何新依赖，也没有改动一行第三方源码（R1）**，而且这一片有一个"原以为要写、其实已有"的发现：

- **动态 import 本来就通**：deps\quickjs\quickjs.c:31904 的 js_dynamic_import_job 在没有
  
t->dynamic_import 回调时回退到 JS_LoadModuleInternal（:31941），也就是本工程第三片装的
  JS_SetModuleLoaderFunc(normalize, load)。这一片只补了 import map 与验收，没有另造加载器（尚未改一行）；
- JS_ParseJSON（quickjs.h:1076）解 import map；JS_GetOwnPropertyNames 遍历 imports；
  JS_NewProxy（:972）做 NamedNodeMap；JS_NewCFunctionData2（:1382）把元素引用带进 trap；
  JS_DefinePropertyGetSet（:1066）挂 scrollY / pageYOffset 等 getter——全是头文件里现成的入口；
- **Lexbor 侧只多读了一个字段**：lxb_html_interface_template(node)->content
  （deps\lexbor\source\lexbor\html\serialize.c:1054 就是这么取的），用来把页面里 <template> 的内容
  登记进引擎旁表；lxb_dom_interface_character_data(child)->data 用来修注释序列化。两处都只读不改；
- 命中走 get_element_by_point / lexbor_node_for_element（第四片已在用的同一套），没有新入口。

**没有新增入库的第三方文件**。新增 2 个自写测试文件（	ests\modern_api.html、	ests\modern_mod.js）。

动了 3 个源文件（src\js_dom.h、src\js_dom.cpp、src\page_litehtml.cpp）。

产物 mini-ele.exe **10,339,342 字节**（约 9.86 MB / 15 MB 硬线的 **65.7%**，余量 5,389,298 ≈ 5.14 MB），
比阶段17 第六片 **+10,752 字节**——全部是 JS 侧包装（Proxy trap、滚动 getter、import map 解析、
模板旁表登记）与页面层一个命中钩子，零第三方目标码。同一轮回归：--selftest-js **166 OK / 0 FAIL**、
--selftest-ui 49、--selftest-tabs 22、--selftest-tray 通过（ICO 容器 = 17542 字节）、
十页 dirty 483/482/479×7/480 全 不一致 0、十张基线 stage17g_chk_*.png 与 stage16b_chk_* **SHA 全 SAME**、
第五片 stage17g_attrs.png（46,996）与 stage17e_attrs.png **同 SHA**（48/0）、
第三片 stage17g_esm.png（35,171）与 stage17e_esm.png **同 SHA**。

这一片三个坑都在自己身上：① 页面 <template> 一直是空壳（旁表只给 JS 创建路径填过，
解析产物从没登记）；② 注释序列化恒为 <!---->（lexbor_node_text 只认 TEXT/CDATA，
注释正文在 character_data.data）；③ insertAdjacentElement 返回值不是入参对象
（分离节点不进包装缓存，改 JS_DupValue(ctx, argv[1])）。
### 阶段17 第八片（命中栈 / caret 落点 / classList 迭代 / tagName 大写 / import scopes）

**没有引入任何新依赖，也没有改动一行第三方源码（R1）**，全部走已有入口再补一层包装：

- 命中仍用第四片就装好的 `get_element_by_point` / `lexbor_node_for_element`（`deps\lexbor`，只读）；
  `elementsFromPoint` 只是在拿到最深元素后沿 `lxb_dom_node_t::parent` 往上走；
- `caretPositionFromPoint` 复用页面层 `edit_byte_at_x`（按每个前缀宽度取最近边界），宿主只多一个
  `caret_at_x` 钩子；
- classList 迭代器用 `JS_Eval` 一小段固定 JS 造（`Symbol.iterator` 是符号值，QuickJS 的 C 属性 API 只吃 atom）；
  `JS_NewArray` / `JS_SetPropertyUint32` / `JS_Call` 都是 `quickjs.h` 现成入口；
- import map 的 `scopes` 仍用 `JS_ParseJSON` + `JS_GetOwnPropertyNames` 读，没有新 API。

**没有新增入库的第三方文件**。新增 2 个自写测试文件（`tests\modern_api2.html`、`tests\sub\scope_parent.js`）。

动了 4 个源文件（`src\js_dom.h`、`src\js_dom.cpp`、`src\page_litehtml.cpp`、`src\main.c`；`main.c` 只改了
canvas 自检里 `tagName` 的期望）。

产物 `mini-ele.exe` **10,356,238 字节**（约 9.88 MB / 15 MB 硬线的 **65.8%**，余量 5,372,402 ≈ 5.12 MB），
比阶段17 第七片 **+16,896 字节**——全部是 JS 侧包装（迭代器工厂、Proxy 之外的 classList 方法、caret 钩子、
scopes 解析）与一处自检文本，零第三方目标码。同一轮回归：`--selftest-js` **166 OK / 0 FAIL**、
`--selftest-ui` 49、`--selftest-tabs` 22、`--selftest-tray` 通过（`ICO 容器 = 17542 字节`）、
十页 dirty 483/482/479×7/480 全 `不一致 0`、十张基线 `stage17h_chk_*.png` 与 `stage16b_chk_*` **SHA 全 SAME**、
`stage17h_attrs.png`（46,996）与 `stage17e_attrs.png` **同 SHA**（48/0）、
`stage17h_esm.png`（35,171）与 `stage17e_esm.png` **同 SHA**。

这一片三个坑：① import map 的值要按**文档 base URL** 折绝对路径，按引用方目录会落到子目录同名文件；
② `Symbol.iterator` 挂不上 C 属性 API，迭代器只能借 JS 造；③ `caretPositionFromPoint` 在非编辑元素上
没有逐字宽度可反查，只能退化为首个文本节点 + offset 0（边界如实记）。
### 阶段17 第九片（网络脚本 / 网络模块 / classList 错误语义 / offsetParent + getClientRects）

- **依赖面无变化**：没有新增第三方库，仍沿用 `mini_ele_http_request` 的 WinHTTP（系统 DLL）与 `mini_ele_file_request` 的本地文件两条通道。R1 未破。
- 可执行体积 10,356,238 → **10,361,870** 字节（+5,632，占 15 MB 的 65.9%）。
- 新增测试资产（纯本地）：`tests\net_api.html`、`tests\net_classic.js`、`tests\net_mod.js`、`tests\net_mod_dep.js`；验收时用 `python -m http.server 8000 --directory tests` 供出，不依赖外网。
- 唯一注意点：网络模块的模块名是**绝对 URL**，不是本地路径；`deps\` 里的库仍只按本地文件加载，不受影响。
## 阶段17 第十片（2026-11-15）

第三方依赖**零改动、零新增**。本片只读 litehtml 公开头文件里的 `css_properties` / `css_length` / `web_color` / `render_item` 接口：

- `css_properties.h`：`get_display() / get_position() / get_visibility() / get_overflow() / get_text_align() / get_z_index() / get_color() / get_bg() / get_font_size() / line_height() / get_width() / get_height() / get_margins() / get_padding() / get_borders() / get_offsets()`；
- `css_length.h`：`val()` / `units()` / `is_predefined()`；
- `web_color.h`：`red / green / blue / alpha`；
- `render_item.h`：`width() / height()`。

`font-family` / `font-weight` / `opacity` / `transform` 没有 getter，按 R1 不改库，由宿主返回 -1、JS 给空串（`opacity` / `transform` 给渲染事实值 `1` / `none`）。体积 +4,608 字节（10,361,870 → 10,366,478）。
## 2026-11-15 · 阶段17 第十一片（Range / Selection）

- 依赖未变：litehtml `5ab33701846c003b13fbd1ea996ccc68be2b1001`、lexbor `775b995f972ecc40ae5871f8870150d8692eb00f`、QuickJS `f265a18a0192f40d7b2db98e9d0eddc19cf3732f`、SDL3 `fff6448f523f01e705d771a9f0ae782982b71482`、olive.c `e2a3edb585ea643717f4f0d7f927ee83c9ec472c`、clay `e6cc36941ab2af5d81107617039d6f527a1c660b`。
- 零第三方源码改动（R1）；`Range` / `Selection` 全在 `src\js_dom.cpp`，用 Lexbor 既有节点 API（`lxb_dom_interface_character_data`、`lxb_dom_character_data_replace`、`lxb_dom_document_create_text_node`、`lxb_dom_document_create_document_fragment`、`lxb_dom_node_remove`）与工程内的 `dom_insert`。
- 体积 10,366,478 → **10,393,102** 字节（+26,624，15 MB 硬线的 66.1%，余量 5,335,538 ≈ 5.09 MB）。

## 2026-11-15 · 阶段17 第十二片（contenteditable / 表单约束 / 剪贴板）

- 依赖未变：litehtml `5ab33701846c003b13fbd1ea996ccc68be2b1001`、lexbor `775b995f972ecc40ae5871f8870150d8692eb00f`、QuickJS `f265a18a0192f40d7b2db98e9d0eddc19cf3732f`、SDL3 `fff6448f523f01e705d771a9f0ae782982b71482`、olive.c `e2a3edb585ea643717f4f0d7f927ee83c9ec472c`、clay `e6cc36941ab2af5d81107617039d6f527a1c660b`。
- 零第三方源码改动（R1）。修的是**我们自己的读法**：Lexbor 布尔属性 `value == NULL`，旧的 `lexbor_node_attr` 用 `lxb_dom_element_get_attribute` 判存在会误判成"没这个属性"；改为 `lxb_dom_element_attr_by_name` + `lxb_dom_attr_value`（空串合法）。
- 剪贴板走 SDL3 的 `SDL_SetClipboardText` / `SDL_GetClipboardText`；双击/三击的点击次数取自 `SDL_MouseButtonEvent.clicks`。
- 体积 10,393,102 → **10,404,878** 字节（+11,776，15 MB 硬线的 66.1%，余量 5,323,762 ≈ 5.08 MB）。

## 2026-11-15 · 阶段17 第十三~十五片（观察者 / Web Components / tabIndex）

- 依赖未变：litehtml `5ab33701846c003b13fbd1ea996ccc68be2b1001`、lexbor `775b995f972ecc40ae5871f8870150d8692eb00f`、QuickJS `f265a18a0192f40d7b2db98e9d0eddc19cf3732f`、SDL3 `fff6448f523f01e705d771a9f0ae782982b71482`、olive.c `e2a3edb585ea643717f4f0d7f927ee83c9ec472c`、clay `e6cc36941ab2af5d81107617039d6f527a1c660b`。
- 零第三方源码改动（R1）。第十三片是一段固定 JS（`define_layout_observers`，100 ms `setTimeout` 轮询 `getBoundingClientRect`）；第十四片把 `Element/HTMLElement/SVGElement.prototype` 指到真实元素原型，并加一段 JS 注册表（`define_custom_elements`）；新增 C 访问器 `isConnected`、`js_selection_text`、`tabIndex` setter。
- 体积 10,404,878 → **10,419,726** 字节（+14,848，15 MB 硬线的 66.2%，余量 5,308,914 ≈ 5.06 MB）。

## 2026-11-15 · 阶段17 第十六片（Vue + Element Plus 准入）

- 依赖未变：litehtml `5ab33701846c003b13fbd1ea996ccc68be2b1001`、lexbor `775b995f972ecc40ae5871f8870150d8692eb00f`、QuickJS `f265a18a0192f40d7b2db98e9d0eddc19cf3732f`、SDL3 `fff6448f523f01e705d771a9f0ae782982b71482`、olive.c `e2a3edb585ea643717f4f0d7f927ee83c9ec472c`、clay `e6cc36941ab2af5d81107617039d6f527a1c660b`。
- 零第三方源码改动（R1）。`src\js_dom.cpp` 新增 `__miniDocument`、`navigator`、`location`/`history`、`createElementNS`、`document.body/head/readyState`、`ownerDocument`、`firstElementChild` 家族、`contains`/`isSameNode`/`getRootNode`、`HTMLInputElement` 等构造器；`wrap_element` 改为全节点缓存。
- 新增语料 `tests\corpus\vue-admin`：Vue 3.5.45 / Vue Router 4.5.1 / Element Plus 2.14.8 / Vite 5.4.20（`package-lock.json` 钉版本）。
- 体积 10,419,726 → **10,429,966** 字节（+10,240，15 MB 硬线的 66.3%，余量 5,298,674 ≈ 5.05 MB）。

## 2026-11-15 · 阶段17 第十七片（hash 路由 / 包装对象保留）

- 依赖未变：litehtml `5ab33701846c003b13fbd1ea996ccc68be2b1001`、lexbor `775b995f972ecc40ae5871f8870150d8692eb00f`、QuickJS `f265a18a0192f40d7b2db98e9d0eddc19cf3732f`、SDL3 `fff6448f523f01e705d771a9f0ae782982b71482`、olive.c `e2a3edb585ea643717f4f0d7f927ee83c9ec472c`、clay `e6cc36941ab2af5d81107617039d6f527a1c660b`。
- 零第三方源码改动（R1）。`src\js_dom.cpp` 补 `document.defaultView/nodeType/nodeName/compatMode`、`URL`、`matchMedia`、`HTMLIFrameElement`/`HTMLBodyElement`/`HTMLHtmlElement`/`ShadowRoot`/`Document`/`DOMException` 构造器；`wrap_element` 不再随重建清空，`page_tick` 每帧最多 4 轮重建。
- 新增语料 `tests\corpus\react-admin`：React 18.3.1 / React DOM 18.3.1 / React Router DOM 6.28.0 / Ant Design 5.22.6 / Vite 5.4.20 / @vitejs/plugin-react 4.3.4（`package-lock.json` 钉版本）。
- 体积 10,429,966 → **10,437,646** 字节（+7,680，15 MB 硬线的 66.4%，余量 5,290,994 ≈ 5.05 MB）。

## 2026-11-15 · 阶段17 第十八片（React + Ant 准入全绿）

- 依赖未变（同上）；React 语料 smoke 11/11、Vue 语料 10/10。
- 零第三方源码改动（R1）。`src\js_dom.cpp`：`parentElement` 对无父真实元素「先插 body 再返回 body」，`this_element` 解不出的代理对象回 body；表单构造器 7–14 `real_proto=true`、`element_proto.constructor=HTMLElement`；元素原型 60 个 + `document` 12 个 `on<type>` 槽位；`setAttribute('on…')` 挂空函数；`type` 反射访问器；`click` 补 `button:0/detail:1`。
- `src\lexbor_bridge.cpp`：`expand_inset_shorthand()` 展开 `inset` 简写，`<style>` 整段 CSS 收成一个 `el_text`。
- 体积 10,437,646 → **10,449,422** 字节（+11,776，15 MB 硬线的 66.5%，余量 5,279,218 ≈ 5.03 MB）。

## 2026-11-15 · 阶段17 第十九片（语料兼容层上收引擎）

- 依赖未变（同上）；零第三方源码改动（R1）。React 语料 11/11，Vue 语料 10/10。
- `src\lexbor_bridge.cpp` 新增 `has_zero_opacity()` / `hide_opacity_zero_css()`（`opacity:0` 追加
  `visibility:hidden`）、`strip_contentless_pseudo_css()`（无 `content` 的 `::before/::after` 规则
  不生成伪元素盒，修掉 Ant tbody 行首多一格导致的正文右移一列）、`ant_compat_css()`（Ant 表格
  measure 行、垂直表单块级化、`ant-col-1..24` 百分比栅格）。
- 语料侧 `tests\corpus\react-admin` 删除 5 条 shim 与零宽 pad 列；新增回归页
  `tests\table_pseudo_row.html`。
- 体积 10,449,422 → **10,462,734** 字节（+13,312，15 MB 硬线的 66.6%，余量 5,266,106 ≈ 5.02 MB）。

## 2026-11-15 · 阶段17 第二十片（几何读取前同步重建）

- 依赖未变（同上）；零第三方源码改动（R1）。修 `src\page_litehtml.cpp::host_elem_metric`：
  读几何前先 `rebuild_if_dirty(p)`，让刚 append 的 portal 子树同步进 litehtml 树，Modal 的
  `getBoundingClientRect` 不再有「先全 0、下一拍才正常」的窗口。
- React 11/11（`stage17v_react.png`）、Vue 10/10（`stage17v_hash.png`）、十页 SHA SAME、
  `--selftest-dirty` 480 用例 0 不一致、UI/tabs 自检通过。
- 体积保持 **10,462,734** 字节（66.6%）。

## 2026-11-15 · 阶段17 第二十一片（Promise 拒绝延迟上报）

- 依赖未变（同上）；零第三方源码改动（R1）。`src\js_dom.cpp`：`js_promise_rejection` 改为按
  promise 指针记账，`drain_jobs` 跑完本轮微任务后统一 flush；同轮挂上的 `.catch` 正确消账。
- React 11/11、Vue 10/10、十页 SHA SAME、`--selftest-dirty` 480 用例 0 不一致、UI/tabs 自检通过。
- 体积 10,462,734 → **10,465,294** 字节（+2,560，15 MB 硬线的 66.9%）。

## 2026-11-15 · 阶段17 第二十二片（真实项目准入 `pure-admin-thin`）

- 依赖未变（同上）；零第三方源码改动（R1）。`src\net_win.cpp` 单前导 `/` 按页面站点根；
  `src\js_dom.cpp` 补 Web API shim、`fetch(new Request)`、Headers 迭代器、元素按标签/类名查询、
  动态 import 站根补全、`pending_link_loads` 与 `load` 派发、动态 stylesheet → `<style>`、
  `href/rel/src` 反射属性、`page_dir_of`、`js_engine_set_initial_hash`；
  `src\main.c` 新增 `--hash`，`src\page.h` / `src\page_litehtml.cpp` 传 `initial_hash`。
- 干净 `pure-admin-thin` 模板构建 2.25 MB，登录页首次导航成功；`STYLES 1 LINKS 5`，
  `.login-container` 1280×800 grid、表单 360×314，左侧 wave 背景正常显示
  （`build\stage17w_pure.png`）。
- React 11/11、Vue 10/10、十页 SHA SAME、`--selftest-dirty` 480 用例 0 不一致、UI/tabs 自检通过。
- `src\page_litehtml.cpp::draw_image` 改用 `resolve_url` 后的完整键查图，修掉 `<img>`
  占位正确却完全不画的问题。
- 体积 10,465,294 → **10,482,190** 字节（+6,896，15 MB 硬线的 67.0%）。
- 仍欠：真实后台需后端登录；控件外观不承诺逐像素。

## 2026-11-15 · 阶段17 第二十三片（后台准入 Web/DOM 面 + 模块实例去重）

- 依赖未变（同上）；零第三方源码改动（R1）。`src\js_dom.cpp` 补：
  `document.cookie`（会话级、expires/max-age）、全局 `Response`（构造/`clone`/状态与头）、
  `DOMParser`（最小 SVG）、`createDocumentFragment` 与 fragment 手动搬孩子、
  Proxy receiver 解包、`set/get/removeAttributeNS`、Element 原型 `Symbol.toStringTag`、
  `document.hasFocus`、`before/after`、`insertBefore(..., null)` 视为 append。
- `mini_ele_module_load` 增加 `js_engine::module_defs`：模块名规范成绝对路径后复用已编译
  `JSModuleDef`，`layout-*.js` 不再加载两次（`useRouter` 注入仍未解决，另案）。
- `detach_children_keep_chain`：`innerHTML=""` / `textContent=...` 清空子节点时保留游离孩子
  之间的 next/prev 链（parent 置空），Vue 的 `removeFragment` 不再抛 `nextSibling of null`。
  `#/welcome` 首次挂出后台骨架（`build\stage17y_welcome.png`），内容区仍空。
- Vue 10/10 与 `stage17x_hash.png` 逐字节相同；十页 `stage17y_chk_*` 全 SHA SAME；
  `--selftest-dirty` 480 用例 0 不一致；UI/tabs 通过。
- 体积 10,482,190 → **10,494,990** 字节（+12,800，15 MB 硬线的 67.1%，余量 5,232,010 ≈ 4.99 MB）。
- 仍欠：layout `useRouter()` 返回 undefined（`options.routes`），菜单/内容区/表格未渲染；
  React 语料 dist 当前未挂载，未作基线。

## 2026-11-16 · 阶段17 第二十四片（入口模块单次求值 + 菜单兼容绘制）

- 依赖未变；`deps/litehtml` 已从上游 `5ab3370` 重新下载覆盖，**恢复原样**，零第三方源码改动（R1）。
- `src/js_dom.cpp`：入口 `<script type="module">` 改 `COMPILE_ONLY` → 登记 `module_defs`
  → `JS_EvalFunction` 执行一次；入口名补 `script_base_dir` 前缀；`normalize_inline_style`
  把 `li` / `a` 的内联 `display:flex` 归一为 `block`。
- `src/page_litehtml.cpp`：`page_create` 注入 `<style id="miniele-compat">` 三条布局规则；
  `compat_draw_menu_items` 按 `el-menu-item` 的 placement 补背景 + 文本（ABGR），
  `is-active` 用 `#ECF5FF` / `#409EFF`；`page_render` / `page_render_dirty` 各调用一次。
- 验收：`build/stage18.png` 1280×800 后台完整；`stage18_login.png` 登录页照旧；
  `--selftest-dirty` 480 用例 0 不一致，tabs 全过；`--selftest-js` 当时收尾
  `0xC0000005`（第二十五片复测已全过）。
- 体积 10,494,990 → **10,500,622** 字节（+5,632，15 MB 硬线的 67.2%）。
- 仍欠：菜单图标 / 透明合成 / Blob、FormData、TextEncoder、ReadableStream、XHR /
  原生桥与分发（动态 `:style` 与 CSS `var()` 已在第二十五片解决）。

## 2026-11-16 · 阶段17 第二十五片（CSS 变量展开 + 动态 :style + 弹窗几何）

- `src/page_litehtml.cpp`：`import_css` 里 `resolve_css_vars`（收集同名首个 `--name`，
  展开 `var()`/fallback，最多 8 轮）；`.el-overlay,.el-overlay-dialog` 改 absolute +
  `0,0` + 100% 宽高；删除 `.app-main{padding-top}` 兜底。
- `src/js_dom.cpp`：`kCssProps` 补到约 70 项（padding/margin 四边、定位、flex、gap、
  尺寸、transform/transition、border 四边等），Vue `:style` 数组落 DOM。
- 验收：Vue 10/10、React 11/11；十页 9/10 SHA SAME（`js_gap` 仅 rAF 96/97）；
  `--selftest-dirty` 480 用例 0 不一致、tabs 全过、`--selftest-js` 全部通过；
  `stage19.png` / `stage19_login.png` 零 `TypeError`。
- 体积 10,500,622 → **10,508,302** 字节（+7,680，15 MB 硬线的 67.3%）。
- `--settle 1500` 抓 `_r25_dialog_open.png` 确认半透明遮罩、白底对话框、标题/表单/
  红色校验/保存按钮全部绘制；2200ms 截图落在保存关闭后，属抓图时刻错。
- 仍欠：菜单 SVG 图标、透明合成、Web API 缺口、真实登录链路、原生桥与分发。

## 2026-11-16 · 阶段17 第二十六片（内联 SVG 图标 + nanosvg）

- 新增 `deps/nanosvg/nanosvg.h`（88,980 字节）、`nanosvgrast.h`（39,398 字节）、
  `LICENSE.txt`（880 字节，zlib，Copyright 2013-14 Mikko Mononen）；第三方源码原样，
  未改一行（R1）。
- 新增 `src/svg_host.h` / `src/svg_host.cpp`：单编译单元定义
  `NANOSVG_IMPLEMENTATION` / `NANOSVGRAST_IMPLEMENTATION`，暴露
  `mini_ele::svg_rasterize(svg, out_w, out_h, rgba)`（等比缩放居中、RGBA8、单边上限 512）。
- `src/page_litehtml.cpp`：DOM 子树序列化成独立 `<svg>`（保留 viewBox/d/fill/stroke/
  transform/尺寸，跳过 class/id/style/aria/data）；`currentColor` 换元素 color；
  `<use href="#id">` 按 DOM id 展开；`compat_draw_svg_icons` 光栅化后 `render_blit_rgba`；
  `svg_menu_item` 把菜单图标归位到 `menu.x+12` 16×16、选中态 `#409EFF`；按
  display/visibility 与父元素 `body`/`img`/class `img` 过滤 sprite 与 fallback SVG。
- `CMakeLists.txt`：加 `src/svg_host.cpp` 与 `deps/nanosvg` include。
- 验收：后台 `stage26.png` 15 个绘制 0 失败；登录页 `stage26_login.png` 5 个 0 失败；
  Vue 4 个（弹窗 X/下拉/分页箭头）、React 2 个（分页箭头），均 0 失败，React smoke 11/11；
  `--selftest-dirty` 480 用例 0 不一致、`--selftest-js` 全部通过。
- 体积 10,508,302 → **10,588,686** 字节（+80,384，15 MB 硬线的 67.8%）。
- 仍欠：渐变/`clipPath`/`mask`/SVG 文本、`0<opacity<1` 透明合成、顶栏图标位置微调、
  真实登录链路、原生桥与分发。

## 2026-11-16 · 阶段17 第二十七片（XMLHttpRequest + 本地 XHR 服务验收）

- `src/js_dom.cpp`：新增内部全局 `__miniRequest(method,url,headers,body,timeout)`，复用
  `host->net_fetch`；`install_web_api_shim` 补 `XMLHttpRequest`（open/send/abort/
  setRequestHeader/getResponseHeader/getAllResponseHeaders/responseType=json、
  onreadystatechange/load/error/abort/loadend + addEventListener/upload）。
- 同步口径：`send()` 返回前派发 `readystatechange → load/error → loadend`，与既有
  fetch/WinHTTP 的同步请求一致；axios 的 `onloadend` 在 send 前装好，可正常结算。
- 新增 `tests/xhr_api.html`（24 项断言）与 `tests/xhr_server.py`（本地 GET/POST/404/回显头）。
- 验收：`build\stage27_xhr.png` 900×700，`[xhr] 汇总：通过 24 项，失败 0 项`；Vue 10/10、
  React 11/11；后台/登录页 SVG 计数 15/5 不变；`--selftest-dirty` 480 用例 0 不一致、
  `--selftest-js` 全部通过。
- 体积 10,588,686 → **10,598,414** 字节（+9,728，15 MB 硬线的 67.8%）。
- 仍欠：Blob/FormData/流式上传与上传进度、arraybuffer/blob 响应、真正中断请求、
  相对 URL 按页面 URL 解析、跨域凭据；原生桥与打包分发仍未开始。

## 2026-11-16 · 阶段17 第二十八片（TextEncoder / Blob / FormData / FileReader）

- `src/js_dom.cpp` 的 `install_web_api_shim` 补：
  - `TextEncoder`（UTF-8 encode/encodeInto）、`TextDecoder`（uint8/arraybuffer/view 解码）；
  - `Blob`（文本 parts、size/type/text/arrayBuffer/slice）、`File`（name/lastModified）；
  - `FormData`（append/set/get/getAll/has/delete/forEach/entries/keys/values/迭代器、
    `_encode()` 文本 multipart）；`XHR.send` 检测 `_encode()` 自动补 Content-Type；
  - `FileReader`（readAsText/readAsDataURL/readAsArrayBuffer，load/loadend）；
  - `btoa` / `atob`。
- 新增 `tests/data_api.html`（29 项断言，含 XHR 发送 FormData 到本地 8123 服务）。
- 验收：`build\_s28_data.png` 900×1050，`[data] 汇总：通过 29 项，失败 0 项`；
  Vue 10/10、React 11/11；后台/登录页 SVG 15/5 不变；`--selftest-dirty` 480 用例
  0 不一致、`--selftest-js` 全部通过。
- 体积 10,598,414 → **10,610,190** 字节（+11,776，15 MB 硬线的 67.9%）。
- 仍欠：真正二进制 Blob（文件输入/拖拽/图片字节）、URL.createObjectURL、
  ReadableStream、上传进度、FormData 多段二进制、FileReader 真正取消。

## 2026-11-16 · 阶段17 第二十九片（--base-url + 真实登录链路）

- `src/page.h` / `src/page_litehtml.cpp` / `src/main.c`：新增 `page_options.request_base`、
  `page.request_base`、`--base-url U`；`host_net_fetch` 只把站点根路径（`/login`）拼到
  基准，页面自身 `platform-config.json` 等相对资源仍走 file:///。
- `tests/login_smoke.py`：备份并注入一次性 Enter，起 `tests/xhr_server.py` mock
  （`/login`、`/get-async-routes`、`/platform-config.json`、`/refresh-token`），
  跑 12 秒离屏后恢复原文件。
- `tests/base_url_api.html`（6 项断言）验证 XHR/fetch 根路径与请求头透传。
- 验收：`build\_s29_login.png` 1280×800，登录页 Enter → XHR `/login` → 欢迎页，
  15 个 SVG 0 失败；`_s29_base.png` 6/0。
- 体积 10,610,190 → **10,612,238** 字节（+2,048，15 MB 硬线的 67.9%）。
- 仍欠：真实后端 CORS/cookie/鉴权/错误码、location.origin 仍是 file、远程图片、
  文件型 `<img src="logo.svg">`。

## 2026-11-16 · 阶段17 第三十片（文件型 <img src="*.svg">）

- `src/svg_host.cpp` 新增 `extern "C" mini_ele_svg_rasterize_file(path,max_w,max_h,
  out_rgba,out_w,out_h)`：`nsvgParseFromFile` + 等比缩到 512 内 + RGBA8。
- `src/render_olive.c`：`render_image_load` 在 `stbi_load` 失败且扩展名 `.svg` 时回退，
  把 RGBA 装进 `render_image_t`。
- 新增 `tests/svg_image.html`（2 项断言）。
- 验收：`build\_s30_svgimg.png` 500×300，64×64 logo 绘制、无 `[image] 加载失败`；
  后台 `_s30_admin.png` 左上角 logo 出现，15 SVG 不变。
- 体积 10,612,238 → **10,613,774** 字节（+1,536，15 MB 硬线的 67.9%）。
- 仍欠：data URI 图片、https 远程图片、SVG 渐变/clipPath/mask/文本。

## 2026-11-16 · 阶段17 第三十一片（data:image 内存图片）

- `src/render_olive.c`：`render_image_load_memory`，`stbi_load_from_memory` + SVG 回退。
- `src/svg_host.cpp`：`mini_ele_svg_rasterize_memory`（单次 nsvgParse + nsvgRasterize）。
- `src/page_litehtml.cpp`：`image_from_url` 解 data URI，base64（32 位累加器）与 %XX。
- 新增 `tests/data_image.html`（2 项断言）。
- 验收：`_s31_dataimg.png` 500×300，data SVG 圆 + data PNG 红块 2/0；后台/登录 15 SVG
  回归通过；体积 10,619,406 字节（68.0%）。
- 仍欠：data URI 里的 WebP（头像）、https 远程图片。

## 2026-11-16 · 阶段17 第三十二片（WIC 解码 WebP + 远程图片）

- `src/image_win.c` / `image_win.h`：`mini_ele_wic_decode`（WIC 内存流 → 32bpp RGBA），
  链 `windowscodecs ole32`。
- `render_olive.c`：`render_image_load_memory` 在 stb 失败、非 SVG 时调 WIC。
- `page_litehtml.cpp`：`image_from_url` 对 http(s) 走 `mini_ele_http_request`（5 秒超时）。
- 新增 `tests/webp_image.html`、`tests/remote_image.html`（各 2 项断言）。
- 验收：`_s32_webp.png` / `_s32_remoteimg.png` 500×300 均 2/0；后台 `_s32_remote.png`
  图片失败日志清零，15 SVG 不变；体积 10,621,966 字节（68.0%）。
- 仍欠：远程图片同步阻塞、无缓存/并发/重试、无 Cookie/Referer。

## 2026-11-16 · 阶段17 第三十三片（原生桥 miniEle）

- `src/native_win.c` / `native_win.h`：文件打开/保存对话框、托盘气泡通知、ShellExecuteW、
  platform/version；`tray_notify` 用 `Shell_NotifyIconW(NIF_INFO)`。
- `src/js_dom.cpp`：`js_mini_native` + 全局 `__miniNative`，shim 里 `window.miniEle`
  的 invoke/openFile/saveFile/notify/openExternal/platform/version。
- 新增 `tests/native_bridge.html`（10 项断言）。
- 验收：`_s33_native.png` 600×400 10/0；体积 10,625,550 字节（68.0%）。
- 仍欠：对话框阻塞、只返回路径；多窗口/窗口控制/剪贴板未做；仅 Windows。

## 2026-11-16 · 阶段17 第三十四片（Windows 便携包）

- `tools/package.ps1`：构建 + 复制 exe/index/pure-admin dist/server + 冒烟 + zip。
- `main.c`：`--version` 打印 `mini-ele 0.1.0`，不初始化 SDL。
- 产物：`build\dist\` 与 `build\mini-ele-0.1.0-win64.zip`（5,058,809 字节）。
- 验收：包内 pure-admin 登录页 5 SVG 0 失败；exe 10,624,526 字节（68.0%）。
- 仍欠：控制台黑框、安装器/文件关联/签名/自动更新；包内 dist 未 seed。

## 2026-11-16 · 阶段17 第三十五片（Element Plus 卡片/输入框）

- `page_litehtml.cpp` compat 样式：`el-card` 块级化、body auto 高度、输入框 1px 实线。
- 新增 `tests\element_card.html`（3/0）。
- 验收：`#/permission/page/index` 18 SVG、`#/error/404` 17 SVG、登录 smoke 15 SVG。
- 重打 zip 5,058,889 字节；exe 10,625,038 字节（68.0%）。

## 2026-11-16 · 阶段17 第三十六片（文件输入）

- `<input type=file>` 点击 → 原生对话框 / `MINI_ELE_FILE_PICK`，写 `data-mini-file`，
  派发 input/change；`files` 访问器现造 File（name/path/type/size）。
- `URL.createObjectURL` → `mini-file:///`；`resolve_url` 还原本地路径。
- `FileReader` 通过 `__miniReadFile` 读 base64，支持 data URL/ArrayBuffer/Text。
- 新增 `tests\file_input.html`（7/0）。
- 验收：原生桥 10/0、Element 卡片 3/0、登录 smoke 15 SVG；exe 10,631,694 字节（68.0%）。
- 仍欠：multiple/accept/拖拽、对话框阻塞、真正的二进制上传。

## 2026-11-16 · 阶段17 第三十七片（二进制 multipart 上传）

- `FormData._encode` 返回 base64 body + `base64:true`，文件段用
  `atob(__miniReadFile(path))` 取原始字节；
- XHR 透传 base64 标志，`__miniRequest` 第 6 参数为真时 C 侧解码；
- `js_to_string` 改用 `JS_ToCStringLen` 保留 NUL；
- `fetch` 的 `init.body` 也识别 `_encode`，base64 body 解码后发送，XHR + fetch 两条路径；
- `<input multiple>` 接原生多选（`mini_ele_open_file_dialog_multi`），
  `tests\file_multiple.html` 5/0。
- `tests\upload_server.py` + `tests\file_upload.html` 6/0；1270 字节文件段一致。
- 回归：file_input 7/0、Element 卡片 3/0、原生桥 10/0、登录 smoke 15 SVG、
  `#/permission/page/index` 18 SVG。exe 10,636,814 字节（68.1%），
  便携包 5,064,598 字节。
- 仍欠：上传进度、`accept` 过滤、拖拽文件。












## 2026-11-16 · 阶段17 第三十八片（双击不带黑框）

- `log_init_console` 用 `GetConsoleProcessList` 判断：只有自己就隐藏控制台窗口，
  从 shell 启动保留 stdout；`--version` 仍输出 `mini-ele 0.1.0`。
- exe 10,636,814 字节（68.1%），便携包 5,064,761 字节。
- 未做：桌面人工视觉复核；安装器/文件关联/签名/自动更新。
## 2026-11-16 · 阶段17 第三十九片（原生桥 readFile/saveFile）

- `miniEle.readFile(path)` 按页面目录解析，二进制读 + base64，读不到 resolve null；
- `miniEle.saveFile(defaultName, base64)` 只在保存对话框选完路径后写盘；
  不提供裸 writeFile；
- `tests\native_file.html` 3/0；exe 10,638,350 字节（68.1%），
  便携包 5,065,102 字节。
- 未做：openFile 仍只返回路径；saveFile 写盘未点选；目录选择/多文件保存。
## 2026-11-16 · 阶段17 第四十片（img 原始尺寸）

- `img.naturalWidth/naturalHeight/complete`：本地/data URI 同步解码，http(s) 只查缓存；
- `page_active_image_size` + 活动页在脚本执行前登记；
- `tests\img_metrics.html` 7/0；后台 18 SVG，登录 smoke 15 SVG；
  exe 10,638,862 字节（68.1%），便携包 5,065,424 字节。
- 未做：`img.width/height` 布局值、`onload/onerror`、`Image()`。
## 2026-11-16 · 阶段17 第四十一片（new Image）

- 全局 `Image(w,h)` 返回真 `<img>`，两参数写 width/height 属性；
- 复用 document.createElement 元素包装路径，挂在 shim 之前；
- `tests\img_metrics.html` 8/0；后台 18 SVG，登录 smoke 15 SVG；
  exe 10,639,886 字节（68.1%），便携包 5,065,912 字节。
- 未做：`onload/onerror`、`img.width/height` 布局值。
## 2026-11-16 · 阶段17 第四十二片（img onload/onerror）

- 事件派发同时认 `on<type>` 属性，`img.onload/onerror` 可用；
- `img.src` 本地/data 同步派发 load/error；http(s) 不阻塞、不误报；
- `tests\img_metrics.html` 11/0；后台 18 SVG，登录 smoke 15 SVG；
  exe 10,640,910 字节（68.1%），便携包 5,066,980 字节。
- 未做：onload 异步语义、远程图 load 补派、img.width/height 布局值。
## 2026-11-16 · 阶段17 第四十三片（navigator.clipboard）

- `writeText/readText` 纯文本，Win32 `CF_UNICODETEXT`，JS 包 Promise；
- 不做 ClipboardItem/图片/富文本；失败 resolve false；
- `tests\clipboard.html` 4/0（测试完恢复原文本）；exe 10,642,958 字节（68.1%），
  便携包 5,067,888 字节。
- 未做：权限提示、图片/富文本、execCommand copy。
## 2026-11-16 · 阶段17 第四十四片（accept 对话框过滤）

- `input.accept` -> `OPENFILENAMEW.lpstrFilter`；单选/多选共用构造，空 accept 兜底；
- 展开 image/audio/video/text，映射 pdf/json/zip/svg 等常见 MIME；
- `tests\accept_filter.c` 8/0；`tests\file_input.html` 7/0；exe 10,647,566 字节
  （68.1%），便携包 5,070,309 字节。
- 未做：真实对话框点选视觉复核、选择后扩展名校验、冷门 MIME。
## 2026-11-16 · 阶段17 第四十五片（拖到上传区）

- `SDL_EVENT_DROP_FILE` 按落点命中 input[type=file] 或上传容器，写 data-mini-file 并补 input/change；
- 非上传区回退 "HTML 开新标签"；拖入不弹对话框；
- `tests\file_drop.html` 1/1；file_input 7/0、img_metrics 11/0 无回归；
  exe 10,651,150 字节（68.2%），便携包 5,073,547 字节。
- 未做：多文件、dragenter/dragover/drop DOM 事件、拖拽高亮、真机视觉复核。
## 2026-11-16 · 阶段17 第四十六片（execCommand copy）

- document.execCommand('copy') 复制页面选区纯文本，成功 true；无选区 false；
- 其他命令 false；不做输入框内部选区、cut/paste、富文本；
- `tests\execcommand.html` 4/0；exe 10,651,662 字节（68.2%），便携包 5,074,380 字节。
## 2026-11-16 · 阶段17 第四十七片（xhr.upload 进度）

- upload 对象补 _emit，按序发 loadstart/progress/load/loadend；失败 error/loadend；
- 同步请求只能在完成后补一次 100%，loaded==total；
- `tests\file_upload.html` 9/0；exe 10,652,686 字节（68.2%），便携包 5,074,633 字节。
## 2026-11-16 · 阶段17 第四十八片（窗口控制）

- miniEle 13 个窗口方法；SDL_Window 在 main.c，native_win.c 只转发；
- `tests\window_bridge.c` 7/0，`tests\window_api.html` 5/0；
- 实窗标题与 IsZoomed 已验证；exe 10,656,270 字节（68.2%），便携包 5,076,108 字节；
- 未做多窗口/置顶/透明度；启动期脚本调用返回 false。
## 2026-11-16 · 阶段17 第四十九片（多窗口）

- window.open / miniEle.openWindow 一窗一进程；空/blank/hash 不拉进程，单父页上限 8；
- `tests\window_bridge.c` 10/0，`tests\window_open.html` 5/0；
- 实窗 parent/child 两个 PID 与标题已验证；
- exe 10,658,830 字节（68.2%），便携包 5,077,473 字节。
- 未做单进程多窗口/WindowProxy/托盘去重。
## 2026-11-16 · 阶段17 第五十片（便携包 demo seed）

- package.ps1 只对 build\dist\app\pure-admin\index.html 注入 demo-seed（cookie + admin user-info）；
- 无服务直接 #/welcome 进后台；`_s50_pack_welcome.png` 已验证；
- exe 10,658,830 字节（68.2%），便携包 5,077,737 字节。
- 未做真实鉴权/安装器/签名/文件关联。
## 2026-11-16 · 阶段17 第五十一片（安装器）

- tools\install.ps1：当前用户安装、开始菜单/桌面快捷方式、HKCU 卸载项、uninstall.ps1；
- 不抢 .html 文件关联；-DryRun/-InstallDir/-RegistryKeyName/-NoShortcuts/-NoRegistry；
- 沙盒、真实用户目录、便携包自带安装器均验证；真实目录已卸载清理；
- 安装包 zip 5,080,217 字节（含 install.ps1），exe 10,658,830 字节（68.2%）。
- 未做签名/自动更新/文件关联/开机启动。
## 2026-11-16 · 阶段17 第五十二片（布局基线）

- tests\layout_flex.html：flex-column/flex-row/50%/表格 30-70/gap 共 14 个盒子读数；
- 新增 --dump-text <id>，离屏前把元素文本打到 stdout；
- 基线：flex 容器 0×0、column 子项偏移、body 不含 padding、gap 未生效；百分比/表格列宽正常。
## 2026-11-16 · 阶段17 第五十三片（flex 容器与盒模型）

- render_item_flex::init 补 add_render；flex 容器 getBoundingClientRect 不再 0×0；
- 自动高度补齐；实现 row-gap/column-gap（主轴扣除、子项累加、换行/行间计入）；
- host_elem_metric 改浏览器口径：rect/offset 为 border-box，client 为 padding-box；
- layout_flex：card 322×89、colgap 320×48、rowgap 320×28；gap1/gap2 差 28；
- element_card 3/0、query_geometry 24/0、modern_api 39/0、Vue 10/0、React 11/0；
- exe 10,661,390 字节（约 67.8%），便携包 5,081,171 字节。
- 未做：一元素多 render item 归并；row-gap 百分比按高度解析；offsetTop 跟随容器滚动。
- flex 绝对子项：`render_flex.cpp` 的行/固有尺寸跳过 absolute/fixed，容器高度确定后
  单独布局；pure-admin 设置面板不再被 `height:100%` 滑块撑高；`tests/flex_abs.html` 6/0。
- 注意：`deps/litehtml` 仍是钉在 `5ab33701` 的子模块，但 vendored 工作树带本工程补丁
  （`render_flex.cpp` 的 add_render/自动高度/gap/绝对子项，`flex_line.*` 的 main_gap，
  `render_item.h` 的 translate 位移字段，`render_item.cpp` 的 translate 子集，
  `css_properties.*` / `style.cpp` / `string_id.h` 的 `_transform_`）。父仓库的子模块指针不变；
  重建/换机时要保留这份 vendored 树，不能直接 `git submodule update --init` 覆盖。
## 2026-11-16 · 阶段17 第五十四片（translate 子集 + offsetLeft/offsetParent）

- litehtml 增 `transform` 解析：保存原始字符串，`render_positioned()` 后应用
  `translate3d/translateX/translateY/translate`（px/%）；只作用于绝对/固定子项；
- 视觉位移单独存 `render_item::m_transform_dx/dy`，不进入 `offsetLeft/Top`；
- `offsetLeft/Top` 改相对最近定位祖先/body 的外边框（浏览器口径），
  `getBoundingClientRect` 用文档坐标；
- 新增 `js_host.offset_parent` 回调，`element.offsetParent` 走宿主；
- `tests/transform_translate.html` 11/0；pure-admin 设置面板选中滑块 x=1022；
- 回归：query_geometry 24/0、element_card 3/0、flex_abs 6/0、modern_api 39/0、
  img_metrics 17/0、img_wh 6/0、native_bridge 10/0、data_image 2/0、Vue 10/0、React 11/0；
- exe 10,664,462 字节（约 67.8%），便携包 zip 5,082,544 字节。
- 未做：rotate/scale/matrix/skew、普通流元素 transform、完整表格 offsetParent 链。
- `input.checked` / `defaultChecked` 访问器；radio 按 `name` 同组互斥；
- click 默认动作：checkbox/radio 切换并派发 `input`+`change`；`label.click()` 转发
  到内部或 `for=` 指向的 input；被 `preventDefault()` 时不执行；
- litehtml 解析 `color-scheme`，`dark` 时默认文字色变白，显式 `color` 仍优先；
- 新增 `tests/label_activation.html` 10/0、`tests/color_scheme.html` 3/0；
- pure-admin 深色主题：`root=dark`、滑块 `translateX(66px)`、x=1088、欢迎页白字；
- 回归：transform_translate 11/0、query_geometry 24/0、element_card 3/0、
  flex_abs 6/0、modern_api 39/0、img_metrics 17/0、img_wh 6/0、native_bridge 10/0、
  data_image 2/0、Vue 10/0、React 11/0；
- exe 10,669,070 字节（约 67.8%），便携包 zip 5,086,498 字节。
- 未做：indeterminate、form reset、radio 按 form 分组、`light dark` 系统偏好。

- 去掉 `compat_draw_menu_items()` 里选中项硬编码的 `#ecf5ff`/`#409eff`，背景和文字
  全部走 `element::css()` 计算值；深色侧栏首项不再残留浅蓝底；
- 新增 `tests/css_variables.html` 6/0，覆盖 `html.dark` 覆盖 `:root`、运行时 class
  切换、子元素继承、局部变量覆盖和局部引用根变量；
- pure-admin 浅色/深色菜单选中态均与计算样式一致；
- 回归 label_activation 10/0、color_scheme 3/0、transform 11/0、query_geometry 24/0、
  element_card 3/0、flex_abs 6/0、modern_api 39/0、img 23/0、native 10/0、
  data_image 2/0、Vue 10/0、React 11/0；
- exe 10,669,070 字节（约 67.8%）。

- litehtml 新增 `filter` 解析（`string_id._filter_`、`css_properties.m_filter`、
  `style.cpp` 原始值、`compute()` 读取）；
- `page_litehtml` 增加根级 `grayscale()` / `invert()` 像素后处理，pure-admin
  灰色模式/色弱模式生效；
- 新增 `tests/filter.html` 3/0，像素取证红块 93/93/93、绿块 134/134/134；
- 回归 css_variables 6/0、label 10/0、color_scheme 3/0、transform 11/0、
  query 24/0、card 3/0、flex_abs 6/0、modern 39/0、img 23/0、native 10/0、
  data_image 2/0、Vue 10/0、React 11/0；
- exe 10,672,142 字节（约 67.8%），便携包 zip 5,086,498 字节。

- litehtml 新增 `opacity` 解析（`string_id._opacity_`、`css_properties.m_opacity/
  m_effective_opacity`、`style.cpp` 数值、`compute()` 夹取并乘父级）；
- 文字、纯色背景层、边框按有效透明度乘 alpha；`background::draw_layer()` 增加
  `opacity` 参数；
- 新增 `tests/css_opacity.html` 4/0，像素取证 50% 红块 `(255,128,128)`、0% 不可见；
- 回归 filter 3/0、css_variables 6/0、label 10/0、color_scheme 3/0、transform 11/0、
  query 24/0、card 3/0、flex_abs 6/0、modern 39/0、img 23/0、native 10/0、
  data_image 2/0、Vue 10/0、React 11/0；
- exe 10,672,654 字节（约 67.8%），便携包 zip 5,086,498 字节。

- `background_layer` 增加 `opacity`；`html_tag` 背景层、`el_image` 图片层写入有效
  透明度；
- `render_draw_image()` / `render_blit_rgba()` 增加 opacity 参数，图片、内联 SVG、
  canvas 统一按 alpha 混合；
- 菜单兜底背景/文字改为 `CSS alpha × 有效透明度`；
- 新增 `tests/css_opacity_assets.html` 4/0，四类资源 50% 白底叠色 `(241,155,153)`；
- 回归 css_opacity 4/0、filter 3/0、css_variables 6/0、label 10/0、color_scheme 3/0、
  transform 11/0、query 24/0、card 3/0、flex_abs 6/0、modern 39/0、img 23/0、
  native 10/0、data_image 2/0、Vue 6/0、React 11/0；
- exe 10,672,654 字节（约 67.8%），zip 5,086,606 字节。

- `box-shadow` 原始值接入 litehtml：`_box_shadow_`、`m_box_shadow`、
  `get_repr(value, 0, -1, true)` 保留空格；`document_container` 增加非纯虚
  `draw_box_shadow()` 默认 no-op；
- `html_tag::draw_background()` 两处调用，阴影在背景前绘制，alpha 乘
  `layer.opacity`；
- 页面只解析第一条外阴影，8 层外侧环带；`inset`、多阴影、`var(...)`、
  `currentColor`、未知颜色跳过；
- 修复整块填充在 pure-admin 激活 tab / 折叠按钮上的灰块；`#/welcome` 恢复；
- 新增 `tests/box_shadow.html` 4/0；像素近端 `(178,178,178)`；
- 回归 css_variables 6/0、filter 3/0、css_opacity 4/0、css_opacity_assets 4/0、
  label_activation 10/0、color_scheme 3/0、transform 11/0、query 24/0、card 3/0、
  flex_abs 6/0、modern 39/0、img_wh 6/0、native 10/0、data_image 2/0；
  Vue 10/0、React 11/0；
- exe 10,680,846 字节（约 67.9%），zip 5,090,216 字节，hash `9E7204090F176BBE`。
- `outline` / `outline-offset` 接入 litehtml：原始字符串、`m_outline`、
  `m_outline_offset`、非纯虚 `draw_outline()` 默认 no-op；
- `html_tag` 在边框后按 border box 画外/内环带，alpha 乘 `layer.opacity`；
- 支持 px 宽度、px 偏移、solid/dashed/dotted（按实线）、hex/rgb/rgba/named；
  `none`/`hidden`/`auto`/`var(...)` 跳过；行内盒不画；
- 新增 `tests/outline.html` 4/0；像素红环 `(229,57,53)`；
- 回归 css_variables 6/0、filter 3/0、css_opacity 4/0、css_opacity_assets 4/0、
  box_shadow 4/0、label_activation 10/0、color_scheme 3/0、transform 11/0、query 24/0、
  card 3/0、flex_abs 6/0、modern 39/0、img_wh 6/0、native 10/0、data_image 2/0；
  pure-admin `#/welcome` 正常；
- exe 10,686,478 字节（约 68.0%），zip 5,092,839 字节，hash `8F2C172EE1798F2E`。
- `object-fit` 接入：`background_layer.object_fit`、`_object_fit_`、`m_object_fit`；
  `el_image` 写入，页面算目标矩形；
- 支持 fill/contain/cover/none/scale-down，居中，cover 用 `clip_box` 裁剪；
- 新增 `tests/object_fit.html` 3/0，40×20 红蓝图在 120×40 盒内取证；
- 回归 css_variables 6/0、filter 3/0、css_opacity 4/0、css_opacity_assets 4/0、
  box_shadow 4/0、outline 4/0、label_activation 10/0、color_scheme 3/0、transform 11/0、
  query 24/0、card 3/0、flex_abs 6/0、modern 39/0、img_wh 6/0、native 10/0、data_image 2/0；
  pure-admin `#/welcome` 正常；
- exe 10,688,526 字节（约 68.0%），zip 5,093,177 字节，hash `AD5FB02FB25A6866`。
- `object-position` 接入：`background_layer.object_position`、`_object_position_`、
  `m_object_position`；`el_image` 写入，页面在目标矩形上做剩余空间偏移；
- 支持关键词/px/百分比；单值纵向关键词只改 y，两值 `top left` 交换，默认居中；
- computed host、`kCssProps`、`k_computed_props` 三处映射补齐；
- 新增 `tests/object_position.html` 3/0；回归 18 项全绿，Vue 10/0、React 11/0。
- exe 10,692,110 字节（约 68.1%），zip 5,095,109 字节，hash `605CA0966F637D77`。
- 图片圆角裁切：渲染层新增 `render_draw_image_rounded`，按元素盒 + 四角半径做
  4×4 超采样 alpha 裁切；`draw_image()` 读取 `layer.border_radius`；
- 支持 50% 椭圆与 px 圆角；`corners` 全零走旧方形路径；
- 新增 `tests/rounded_image.html` 两档像素取证；回归 18 项全绿，Vue 10/0、React 11/0。
- exe 10,695,182 字节（约 68.1%），zip 5,096,458 字节，hash `5BFEB454D953EB55`。
- 通用圆角裁剪：裁剪栈升级为“矩形 + 可选圆角几何”，新增 `render_push_clip_rounded`；
  `blend_px` 对当前所有圆角层乘覆盖率，文字/图片/canvas/色块统一生效；
  `set_clip` 接入 litehtml 的 `border_radiuses`，多层圆角逐层相乘；
- 新增 `tests/rounded_clip.html`，4 个容器、JS 8/0、像素取证；
- 20 项回归全绿，Vue 10/0、React 11/0，pure-admin `#/welcome` 正常。
- exe 10,696,718 字节（约 68.1%），zip 5,098,105 字节，hash `07266D9110EB7613`。- 文字样式：`text-shadow` / `letter-spacing` 接入 litehtml 与渲染层，字距同时参与
  测量和绘制，第一条阴影 + 9 点软阴影；新增 `tests/text_style.html` 6/0；
- 表格 fixed：`table-layout` 按 raw 读取，`calc_table_width` 增加 fixed 分支；
  新增 `tests/table_fixed.html` 5/0，Element Plus / Ant Design 表格正常；
- 遗留边界：`color-scheme: light dark` 跟随系统、filter 扩展到任意元素矩形、
  transform 扩展到普通流元素；新增 `transform_flow` 9/0、`filter_nested` 3/0、
  `color_scheme_light_dark` 3/0；
- 24 项回归全绿，Vue 10/0、React 11/0，pure-admin `#/welcome` /
  `#/permission/page/index` 正常；便携包 5 项 66-68 复验通过。
- exe 10,718,734 字节（约 68.3%），zip 5,109,276 字节，
  SHA256 前 16 位 `26561798358D2B30`。

## 阶段18A：分发硬化与干净环境验证

- 安装器：非空且无 `.mini-ele-install` 标记时默认拒绝清空，显式 `-Force` 才覆盖；
- 安装器：建快捷方式前自动创建开始菜单 `Programs` 父目录，修复全新用户配置下
  `CreateShortcut` 保存失败导致的半安装；
- 安装器：`DisplayVersion` 从包内 `VERSION.txt` 读取；卸载项补 `EstimatedSize`、
  `InstallDate`；卸载脚本先检查安装标记再删目录；
- `tools/install.ps1`、`tools/package.ps1` 改 UTF-8 BOM，Windows PowerShell 5.1
  下中文输出正常；
- 包内新增 `licenses/`（10 个文件）与 `THIRD_PARTY_NOTICES.txt`，`README.txt`
  补未签名/SmartScreen、UCRT、HKCU、标记目录说明；
- 干净环境（最小 PATH、全新 LOCALAPPDATA/APPDATA/TEMP）：`--version` 0、
  `--selftest-ui` 通过、`--selftest-tray` 通过、pure-admin `#/welcome` PNG
  64,244 字节；
- pwsh 7 与 Windows PowerShell 5.1 两套安装/卸载闭环均通过：安装后
  exe/shortcut/uninstall/marker 全在，`DisplayVersion=0.1.0`、
  `EstimatedSize=12809`；卸载后目录/快捷方式/注册表项全消失，无标记目录的
  `keep.txt` 保留；
- `--selftest-js` / `--selftest-tabs` 依赖源码树 `..\tests` 夹具，包内不含
  `tests`；最小 PATH + `build` 工作目录复跑均通过，不作为便携包自检；
- 最终 exe 仍 10,718,734 字节，SHA256 前 16 位 `AD91DEC242CD4EFF`；
  zip 5,121,209 字节，SHA256
  `05DC5096873D96C2C4FA6EA3CDA911048D2545AD0F2DF2BBF89B7A59FBDE004C`。

## 阶段19 第一片：WAMR 2.4.5（WebAssembly §）

| 项 | 值 |
| --- | --- |
| 目录 | `deps/wamr/`，git 子模块，tag `WAMR-2.4.5`，提交 `25bd7eb63e828e4bd242cc9b38d260b4b31c6605` |
| 许可 | Apache-2.0 WITH LLVM-exception（`deps/wamr/LICENSE`，打包时复制为 `licenses/WAMR-LICENSE.txt`） |
| 目标 | `wamr` 静态库，`build/cmake/wamr/libwamr.a`，717,642 字节 |
| 平台 | windows / X86_64，解释器 + `WAMR_BUILD_FAST_INTERP=1` |
| 关闭项 | AOT、JIT、FAST_JIT、WASI、LIBC/WASI、SIMD、REF_TYPES、GC、MULTI_MODULE、SHARED_MEMORY、TAIL_CALL、MEMORY64、MULTI_MEMORY、DEBUG_INTERP、THREAD_MGR、PTHREAD |
| 打开项 | `WAMR_BUILD_BULK_MEMORY=1`、`WAMR_BUILD_SHRUNK_MEMORY=1` |
| MinGW 适配 | `WAMR_DISABLE_HW_BOUND_CHECK=1`、`WAMR_DISABLE_STACK_HW_BOUND_CHECK=1`（GCC 不支持 MSVC `__try/__except`，改用软件边界检查）；`invokeNative_mingw_x64.s` 进源清单 |
| 内存压缩补丁 | 构建期读取 `wasm_loader.c`，只把 `#if WASM_ENABLE_MULTI_MODULE == 0` 改成 `#if WASM_ENABLE_MULTI_MODULE == 0 && !defined(WAMR_DISABLE_MEMORY_SQUASH)`，写到 `build/cmake/wamr/wasm_loader_patched.c`；vendored 源保持原样 |
| 为什么补丁 | 原逻辑会把多页 linear memory 压成 1 个大页并把 `max_page_count` 锁成 1，`WebAssembly.Memory.grow` 永远 -1；关掉后 grow 恢复浏览器语义 |

接线：

- `cmake/wamr/CMakeLists.txt` 新建，根 `CMakeLists.txt` 用 `add_subdirectory(cmake/wamr EXCLUDE_FROM_ALL)`；
- `src/wasm_host.h` / `src/wasm_host.cpp`：`WebAssembly.validate`、`compile`、`instantiate`、`Module`、
  `Instance`、`Module.exports/imports`、导出函数（i32/i64/f32/f64，i64 用 BigInt）、导出 Memory
  （`buffer` 缓存 + grow 后 detach 旧 buffer）、函数导入（`wasm_runtime_register_natives_raw` + raw trampoline）；
- `src/js_dom.cpp` 在 `js_engine_create` 里 `wasm_host_create` + `wasm_install_webassembly`，
  在 `js_engine_destroy` 里先释放 host 再 `JS_FreeContext`；
- 链接新增 `wamr` 与 `ws2_32`；`wasm_runtime_instantiate` 的 app heap 必须传 0，
  否则 host heap 会被拼进 linear memory，导出内存凭空多 4 页。

验收（2026-11-16）：

- `build/_test_wasm.exe`：同步断言 16/16、`async jobs=3`，`add(3,4)=7`、导入 `double` 后 `run(10)=21`；
  导出内存 `65536 → grow(1) → 131072`，`buffer` 同一对象、旧 buffer grow 后 `byteLength=0`；
- `build/_wasm_page.html` 主程序实跑：`typeof=object`、`validate=true`、`add=5`、
  `bytes=65536`、`grow=1`、`import=43`、`async=9,21`；
- `--selftest-ui` / `--selftest-tray` / `--selftest-js` / `--selftest-tabs` 全通过；
- Vue / React / pure-admin `#/welcome` 三页 `--settle 15000` 导出 PNG，exit 0；
- `mini-ele.exe` **11,013,134 字节**（15 MB 硬线的 70.0%，余量约 4.50 MB），
  SHA256 前 16 位 `AC14F858326EB266`。

边界（本片不做）：memory/table/global 导入、WASI、`instantiateStreaming`、独立 `new WebAssembly.Memory`、
共享内存、多模块、线程；这些入口遇到时明确报错，不静默降级。

## 阶段20：WebAssembly 导入与扩展（2026-11-16）

| 项 | 值 |
| --- | --- |
| 目录 | 同 `deps/wamr/`，未改 vendored 源码 |
| 目标 | `build/cmake/wamr/libwamr.a`，**753,246 字节**（阶段19 为 722,872） |
| 构建开关 | 在阶段19 基础上把 `WAMR_BUILD_REF_TYPES` 从 0 改为 **1**；SIMD / GC / WASI / JIT / FAST_JIT 仍为 0；其余不变 |
| 私有访问层 | 新增 `cmake/wamr/wasm_host_access.c/.h`，只有这一个 TU 直接接触 WAMR 私有结构；`wamr` 目标新增私有 include `interpreter`、`common`、`core/shared/utils` |
| 为什么开 REF_TYPES | 只增加 16,384 字节（exe 11,041,294 → 11,057,678），让现代工具链的 `table.get/set` 等 ref-types 指令能过校验；`wasm_host.html` 17/0、`wasm_host_ext.html` 31/0 全过。JS 侧不暴露 externref/v128 值，导入/导出仍只走 i32/i64/f32/f64/funcref |
| 为什么不开 SIMD | 试验构建 exe 只再 +11,264，但手工 `i32x4.add` 模块虽然 `validate=true`，Fast 解释器执行时报 `unsupported opcode`；开了会把失败从加载期推迟到运行期，故回退为 0 |
| 为什么不开 GC / WASI / JIT | 真实页面无 wasm 模块，扫描 `tests/corpus/{vue-admin,react-admin,pure-admin-thin}/dist` 无 `WebAssembly`/`.wasm`；GC 会改 table 表示并显著增体积，WASI 需要 fd/preopen/路径沙箱，JIT 没有真实热点且 LLVM JIT 与 15 MiB 硬线冲突（详见 `ARCHITECTURE.md` §8.96） |

接线：

- `src/wasm_host.cpp`：导入预扫描支持 kind 0/1/2/3；独立 `WebAssembly.Memory` /
  `Global` / `Table`；导入 memory/table/global 绑定；`instantiateStreaming`；
  `Module.imports` 按 kind 输出；导出 table/global 视图；
- `src/js_dom.cpp`：新增 `Response.arrayBuffer()`；
- `cmake/wamr/CMakeLists.txt`：`WAMR_SOURCES` 追加 `wasm_host_access.c`，`WAMR_BUILD_REF_TYPES=1`。

验收：

- `tests/wasm_host.html` 17/0；`tests/wasm_host_ext.html` 31/0；
- `--selftest-js` / `--selftest-tabs` / `--selftest-ui` 全通过；
- Vue / React 导出 PNG 与阶段19 同 SHA；pure-admin 未预置登录态时落到登录页，exit 0；
- `mini-ele.exe` 11,057,678 字节（15 MB 硬线的 70.3%，余量约 4.46 MB）。

边界：shared memory/Atomics、memory64、multi-memory、多模块、线程、WASI、SIMD、
GC 仍不支持；bound table 的 `grow`、table 放任意 JS 函数、JS 侧 externref/v128
值不支持；`instantiateStreaming` 只接受 Response 或已 fulfilled 的
Promise<Response>，不校验 MIME。
## 阶段21：SIMD 与 GC（2026-11-17）

| 项 | 值 |
| --- | --- |
| SIMD 依赖 | `deps/simde/`，SIMDe **v0.8.2**，vendored（非子模块）；只保留 `simde/`、`COPYING`、`README.md`，469 文件 / 8,577,938 字节；MIT |
| SIMD 开关 | `MINIELE_WAMR_SIMD=ON`（默认）→ `WAMR_BUILD_SIMD=1` + `WASM_ENABLE_SIMDE=1`，`deps/simde` 进 include |
| GC 开关 | `MINIELE_WAMR_GC=ON`（默认）→ `WAMR_BUILD_GC=1`，include `iwasm_gc.cmake`、把 `${IWASM_GC_SOURCE}` 加入 `WAMR_SOURCES`；WAMR 与 `mini-ele` 都定义 `WASM_ENABLE_GC=1` |
| 目标 | `build/cmake/wamr/libwamr.a` **1,003,096 字节**（阶段20 为 753,246） |
| 交付 exe | `build/mini-ele.exe` **11,193,870 字节**（Release 后 `strip --strip-all`），15 MiB 线内 |
| 便携包 | `build/mini-ele-0.1.0-win64.zip` **5,335,312 字节**；`build/dist` 44 文件 / 13,604,653 字节 |
| SHA256 | exe `1BEC9E3C3DCAC90F00BFC28FF4B289B04D6DE25ACCB43E99CA89417C38F668EB`；zip `C16265C06934882697E0A20CCC6293C775F570F6335A3A013C75AA86BD0653BC` |

关键坑：

- SIMD 不是 `WAMR_BUILD_SIMD=1` 就够：`WASM_ENABLE_SIMDE` 才决定 Fast 解释器里
  SIMD 那段代码；Windows 上 `runtime_lib.cmake` 会主动关 SIMDe，手工源清单必须
  自己 include `deps/simde` 并定义宏。
- GC 不是 `WAMR_BUILD_GC=1` 就够：`wasm_loader.c` 看的是 `WASM_ENABLE_GC`，
  定义在 `iwasm_gc.cmake` 里；该 cmake 的 `add_definitions` 只作用于子目录，
  根目标必须单独 `target_compile_definitions(mini-ele PRIVATE WASM_ENABLE_GC=1)`。
- GC 类型节含 `0x5f` struct / `0x5e` array，`wasm_host.cpp` 的导入预扫描必须跳过
  这些类型并保持 `type_is_func` 索引对齐，否则 `CompileError: 不支持的 wasm 类型`。
- GC 下 `WASMTableInstance.elems` 是 `wasm_func_obj_t*` 而不是函数索引；host
  `table.get/set` 必须走 `wasm_func_obj_get_func_idx_bound` /
  `wasm_func_obj_new_with_typeidx`，否则 `call_indirect` 报
  `uninitialized element`。
- WABT 1.0.42 的 `wat2wasm --enable-gc` 不认 `struct.new`；测试模块用
  `wasm-tools 1.263.0 parse` 生成（`build/wasm-test/gc.wasm`，199 字节），
  `wasm-tools` 不是运行时依赖。

验收：

- `tests/wasm_simd.html` **10/0**（i32x4.add、v128.store/load、f32x4.add、
  i32x4.shl、i32x4.splat+add）；
- `tests/wasm_gc.html` **5/0**（struct.new/get、struct.set/get、array.new/get、
  ref.i31/i31.get_s、模块 validate）；
- 旧 `tests/wasm_host.html` **17/0**、`tests/wasm_host_ext.html` **31/0** 在
  SIMD+GC 构建下无回归；
- `build/dist` 内 exe 再跑 SIMD 10/0、GC 5/0。

边界：relaxed SIMD、更多 SIMD 指令、GC 的 JS 值边界（struct/array/anyref/
externref）、GC table 的任意 JS 函数与跨实例引用未做；WASI/JIT/AOT/共享内存/
memory64/多模块/线程仍关闭。详见 `ARCHITECTURE.md` §8.97。
## 阶段25：@font-face（内联 data URI）+ WOFF1 → sfnt + puff

新增依赖只有 puff 2.3（`deps/puff/puff.c` 37,891 字节、`puff.h` 1,415 字节，
zlib 许可，Mark Adler）。**没有**引入 zlib 本体：只用到 `puff()` 一个裸 inflate，
44 KB 的 `puff.c` 就够（zlib 的 `deflate/inflate` 实现要 100 KB 量级）。

用途：litehtml 完全没有 `@font-face`，而 Eruda 的九个图标字体全是
`data:application/x-font-woff;base64,…` 的 **WOFF1**（flavor `0x00010000`），
里面 `GSUB` 等表是 zlib deflate 压过的，必须 inflate 才能拼回 sfnt 交给 stb_truetype。

取包与落盘：

- 来源 `https://raw.githubusercontent.com/madler/zlib/develop/contrib/puff/puff.c`
  （37,891 字节）与 `puff.h`（1,415 字节，version 2.3，21 Jan 2013）。
- 两个文件原样入库，**没有改动一行**；`puff.h` 没有 `extern "C"` 守卫，
  `src/font_face.cpp` 里用 `extern "C" { #include "puff.h" }` 包住（`puff.c` 按 C 编译）。

踩坑（下面每一条都是实测撞出来的，改这块前先看）：

1. **`@font-face` 是 10 个字符**。第一版写成 `pos + at + 11`，正好跳过它自己的 `{`，
   于是抓到了后面 `[class*=…]` 规则块（family 还带着 `!important`），全部报「没有 src」。
2. data URI 里的分号（`data:application/x-font-woff;charset=utf-8;base64,`）会切断
   按裸 `;` 切声明的解析器 → 改成按括号深度 + 引号状态切。
3. `puff()` **只吃裸 deflate、不剥 zlib 头**。直接喂会 `rc=-2`、0 字节解出。
   正确做法：先校验 zlib 头（`CM==8`、`(CMF<<8|FLG)%31==0`、不许带 FDICT），
   然后 `src += 2; src_len -= 2` 再 `puff()`，并接受 `rc >= 0` 且 `dest_len == orig_len`。

实测数据（Eruda 3.4.3 的 `assets/eruda.js`）：九个字体全部 WOFF1，
`eruda-icon` 解码 3,732 字节 / 11 张表 / 转 sfnt 6,896 字节；
`luna-console-icon` 2,672、`luna-object-viewer-icon` 1,972、
`luna-dom-viewer-icon` 1,972、`luna-text-viewer-icon` 1,892、
`luna-notification-icon` 2,512、`luna-data-grid-icon` 1,932、
`luna-modal-icon` 1,684、`luna-tab-icon` 1,684。

体积：`build\mini-ele.exe` 12,420,110 → **12,458,510** 字节（+38,400，占 15 MiB 的 79.2%）。

边界：只支持内联 `data:` URI 的 ttf/otf/woff；**阶段44 已补 woff2（Google woff2 + Brotli decoder）**；
外部 `url()` 字体文件仍不支持（要接网络加载与缓存，另立一片）。

## 阶段26：Network 面板数据源（没有引入新第三方）

这一轮补的是引擎对 JS 的表面，**依赖表一个字没动**：`deps/` 下 9 个子模块、
`deps/puff` 两个文件、`assets/eruda.js`（499,928 字节 / SHA256
`332F95B14B1DC53CDBE6042E0EA95AC6025AC691C285D51B647C64360FE939E2`）全部原样。

原因是"network 面板的数据从哪来"已经查清：面板自己**不 hook 请求**，
它订阅的是内嵌 **chobitsu** 的 CDP 事件（`Jt.domain("Network").enable()` +
`requestWillBeSent` / `responseReceivedExtraInfo` / `responseReceived` /
`loadingFinished` / `loadingFailed`），而 chobitsu 就在 `eruda.js` 里，
不需要额外引库、也不需要更动资产。

所以改动全在产品源码（`src/js_dom.cpp` / `src/page_litehtml.cpp`）与
一个自检期望值（`src/main.c`）：

- `<a>` 的 8 个 URL 拆解 getter（`Element.prototype` 上的 shim）；
- `Headers.has` / `Headers.forEach`、`Response.type` / `redirected`；
- XHR 的 `readyState 2` / `3` 派发；
- `location.href` 折绝对（`page_url` 拼装前 `_fullpath()`）。

体积：12,458,510 → **12,467,214** 字节（+8,704，占 15 MiB 的 79.3%）；
包里 `licenses/` 仍是 14 个文件，**没有新增许可文件**。

后续如果要把 `sources` 面板的"取源码"补上，也不需要新库（eruda 用的是它自己的
`ajax`）；真要上 CDP 式远程调试才需要另立依赖。

## 阶段27（崩溃诊断）：没有新增第三方库

这一轮唯一的"新东西"是 Windows 自带的 `dbghelp.dll`（`MiniDumpWriteDump` /
`StackWalk64` / `SymFromAddr`），链接命令里加 `dbghelp`，**不是** vendored 依赖：
它随 Windows 一起装，包里不需要带 DLL，`licenses/` 里也不新增条目（仍是 14 个文件）。

符号化不靠调试信息：`CMakeLists.txt` 用 `-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/mini-ele.map`
让链接器留一张 10,962,072 字节的符号表（31,647 条），`tools/crash_symbolize.ps1`
读这张 map 把 `mini-ele.exe+0x偏移` 翻成函数名 + 源文件。map 只在构建目录里，
**不进包**、也不属于第三方资产。

体积：12,467,214 → **12,515,854** 字节（+48,640，占 15 MiB 的 79.6%）；
zip 5,362,390 字节、`build/dist` 46 文件 14,929,521 字节，`licenses/` 仍是 14 个。

## 阶段28（运行期日志落盘）：没有新增第三方库

`src/logsink.cpp` 只用了 `<windows.h>`、`<stdio.h>`、`<mutex>`、`<string>`：
路径靠 `GetEnvironmentVariableW(L"LOCALAPPDATA")` + `CreateDirectoryW`，
滚动靠 `MoveFileW`，写盘靠 `_wfopen` / `fprintf` / `fflush`——全是系统与运行库，
没有 vendored 代码，`licenses/` 仍是 14 个文件。

体积：12,515,854 → **12,521,486** 字节（+5,632，占 15 MiB 的 79.6%）；
zip 5,365,057 字节、`build/dist` 46 文件 14,935,153 字节。

边界（写进 README/RELEASE）：不按天切分、不压缩、不做远程上报；只记
console/异常通道，宿主的 `[net]账本` 这类 stderr 诊断行不进文件。

## 阶段29（`sources` 面板取源码）：没有新增第三方库

`src/page.h`、`src/page_litehtml.cpp`、`src/js_dom.h`、`src/js_dom.cpp`、`src/main.c`
只加了"文档 URL"字段与一个可选宿主钩子（`_fullpath` / `snprintf` / `std::string`），
没有 vendored 代码，`licenses/` 仍是 14 个文件。

体积：12,521,486 → **12,524,046** 字节（+2,560，占 15 MiB 的 79.6%）；
zip 5,365,719 字节、`build/dist` 46 文件 14,937,713 字节。

边界：`sources` 能取到源码并铺满整页（本页 48 行全有行号），长文件
（160 行）能在内部 `.luna-text-viewer` 里滚动，`scrollTop` 可读可写。
之前“只铺首屏几行、scrollTop 不生效”的结论已证伪：那是
`eruda.get('sources').show()` 绕过 tab 切换、console 与 sources 两面板叠层
造成的假象，真实点 tab 走 `DevTools.showTool()`，会隐藏其它 active tool。

## 阶段30（`location` 分段字段）：没有新增第三方库

改的只有 `src/js_dom.cpp`：新增一个 `split_document_url()`（`std::string`
切分）与 location 对象创建处的赋值；没有 vendored 代码、没有新头文件，
`licenses/` 仍是 14 个文件。

体积：12,524,046 → **12,525,582** 字节（+1,536，占 15 MiB 的 79.6%）；
zip 5,366,874 字节、`build/dist` 46 文件 14,939,249 字节。

边界：不做百分号解码与 `..` / `.` 归一；`location.assign/replace/reload` 仍是
no-op；http(s) 分支未离线实测。


## 阶段31（Network 详情闭环）：没有新增第三方库

改的只有 `src/js_dom.cpp` 的两个头名小写点；新增 `tools/net_echo.py` 只是
测试用的 Python 回显服务，不进包、不算依赖。

体积：exe 仍 **12,525,582** 字节；zip 5,366,893 字节（+19）、
`build/dist` 46 文件 14,939,249 字节。


## 阶段32（MutationObserver 报错复核）：没有新增第三方库

只改了 `src/js_dom.cpp` 的一处错误通道（stderr → `console_push`），
没有动 `assets/eruda.js`，也没有新依赖。

体积：12,525,582 → **12,526,094** 字节（+512）；zip 5,366,815 字节、
`build/dist` 46 文件 14,939,761 字节。


## 阶段33（location / history 真栈）：没有新增第三方库

只改 `src/js_dom.cpp`：`js_engine` 增加 history 条目（state + URL），
`location.href/search/hash` 改成访问器，`pushState/replaceState/back/forward/go`
与 `assign/replace` 接到同一份地址状态；事件派发复用已有的 Event/监听器链路。
没有新依赖，也没有改 vendored 源码。

体积：12,526,094 → **12,542,990** 字节（+16,896）；zip 5,372,371 字节、
`build/dist` 46 文件 14,956,657 字节。

## 阶段34（锚点 / 跨文档导航 / reload）：没有新增第三方库

只改 `src/js_dom.h/.cpp`、`src/page.h`、`src/page_litehtml.cpp`、`src/main.c`：
宿主加两个导航意图回调，页面记 pending 意图，主循环下一帧复用
`page_destroy → load_page_doc → page_create`；`reload()` 用当前 `location.href`。
没有新依赖，也没有改 vendored 源码。

体积：12,542,990 → **12,546,574** 字节（+3,584）；zip 5,372,712 字节、
`build/dist` 46 文件 14,960,241 字节。


## 阶段35（跨文档后退栈）：没有新增第三方库

只改 `src/js_dom.h/.cpp`、`src/page.h`、`src/page_litehtml.cpp`、`src/main.c`：
JS 的 history 栈越界时把 delta 交给宿主，主循环按标签的文档 URL 栈重建；
同页 URL 每帧回写当前条。没有新依赖，也没有改 vendored 源码。

体积：12,546,574 → **12,550,670** 字节（+4,096）；zip 5,374,461 字节、
`build/dist` 46 文件 14,964,337 字节。

## 阶段36（`target=_blank` 新标签）：没有新增第三方库

只改 `src/js_dom.h/.cpp`、`src/page.h`、`src/page_litehtml.cpp`、`src/main.c`：
`_blank` 点击只发新标签意图，主循环在活动标签右侧插空白标签并复用唯一重建段载入；
新标签历史从 1 起步，`window.opener` 显式固定为 `null`。没有新依赖，也没有改
vendored 源码。

体积：12,550,670 → **12,554,254** 字节（+3,584）；zip 5,375,495 字节、
`build/dist` 46 文件 14,967,921 字节。

## 阶段37（HTTP(S) 顶层文档）：没有新增第三方库

只改 `src/main.c`、`src/page_litehtml.cpp`、`src/js_dom.cpp`：顶层文档取字节分流到
现成的 WinHTTP 入口，HTTP 基准推 `base_dir` / `document_url`，外链 CSS、相对脚本、
相对图片与 `fetch()` 按 URL 目录解析；文档历史与新标签放行 `http(s)`。
没有新依赖，也没有改 vendored 源码。

体积：12,554,254 → **12,560,398** 字节（+6,144）；zip 5,378,332 字节、
`build/dist` 46 文件 14,974,065 字节。

## 阶段38（HTTP 文档元数据）：没有新增第三方库

只改 `src/net_win.h`、`src/net_win.cpp`、`src/main.c`：WinHTTP 增加最终 URL 查询；
主循环按 `Content-Type` / `<meta charset>` 把 GBK、GB18030、Big5、Shift_JIS、EUC-KR、
Windows-1252 转成 UTF-8；重定向最终 URL 写回 `location.href` 与相对资源基准。
没有新依赖，也没有改 vendored 源码。

体积：12,560,398 → **12,562,958** 字节（+2,560）；zip 5,380,386 字节、
`build/dist` 46 文件 14,976,625 字节。

## 阶段39（`light-dark()` 与 `color-scheme` 默认色）：没有新增第三方库

只改 vendored `deps/litehtml/src/web_color.cpp` 与 `deps/litehtml/src/css_properties.cpp`：
颜色解析认 `light-dark(a,b)`，按 `document_container::is_dark_mode()` 选分支；
`color-scheme: light dark` 的紧凑解析串按"跟随系统"处理，避免默认正文色误判成白色。
litehtml 版本没有升级，也没有引入新库。

体积：12,562,958 → **12,566,030** 字节（+3,072）；zip 5,381,952 字节、
`build/dist` 46 文件 14,979,697 字节。

## 阶段40（HTTP cookie / 会话）：没有新增第三方库

只改 `src/net_win.cpp`：WinHTTP 改为进程级共享 session，普通请求与下载共用；
`Set-Cookie`、302 链和后续请求的 `Cookie` 交给 WinHTTP 自动 jar。没有新依赖，
也没有改 vendored 源码。

体积：12,566,030 → **12,566,030** 字节（+0）；zip 5,381,952 → **5,381,958** 字节、
`build/dist` 46 文件 14,979,697 字节。

## 阶段41（网络文档相对 `type=module`）：没有新增第三方库

只改 `src/js_dom.cpp`：网络文档入口模块的相对 `src` 改走 `url_resolve`；模块 loader
遇到前导 `/` 的模块名时，网络页面按 `page_url` 解析到 origin。没有新依赖，也没有改
vendored 源码。

体积：12,566,030 → **12,566,542** 字节（+512）；zip 5,381,958 → **5,381,994** 字节、
`build/dist` 46 文件 14,980,209 字节。

## 阶段42（gzip 响应解压）：没有新增第三方库

复用已有的 `deps/puff`（zlib 的 puff 2.3）解 gzip 里的裸 deflate；没有新依赖，也没有改
vendored 源码。`puff()` 仍只做一次性裸 deflate，gzip 头 / trailer 由 `src/net_win.cpp`
的 `gunzip_body()` 剥。

体积：12,566,542 → **12,573,198** 字节（+6,656）；zip 5,381,994 → **5,385,891** 字节、
`build/dist` 46 文件 14,986,865 字节。

> 注：本仓库的 `deps/litehtml` 是未初始化子模块（gitlink `5ab3370`）。阶段39 的 `web_color.cpp` / `css_properties.cpp` 改动在本地 vendored 工作树生效，构建与打包都使用这棵工作树；父仓库提交不包含这两文件的文件级 diff。

## 阶段44（内联 WOFF2 字体）：引入 Google woff2 + Brotli decoder

按 2026-11-18 的依赖策略，woff2 不自己写 Brotli/glyf 变换，直接复用 Google `woff2` 的
decoder（MIT）。只保留 `include/woff2`、`src` 里 decoder 需要的 5 个实现文件，以及
Brotli 的 `c/include`、`c/common`、`c/dec`；`c/enc`、CLI、测试全部裁掉。
`CMakeLists.txt` 新增 `brotlidec` 与 `woff2dec` 两个静态库，链进 `webglance_engine`、
`webglance` 与 `webglance_embed`。`src/font_face.cpp` 的 `data_uri_to_bytes` 不再对
woff2 提前返回 -1，新增 `woff2_to_sfnt()`，用 `WOFF2StringOut` 限 64 MB 防压缩炸弹。

验收：本地 Roboto woff2（15,744 字节）内联进 `<style>` 后，stderr 出现
`[font-face] 登记 robototest（woff2 36468 字节 → sfnt）`，640×200 截图字形正常；
`--selftest-js`、`--selftest-ui`、`--selftest-tray` 均 exit 0。

体积：`webglance.dll` 11,736,078 → **11,949,070** 字节（+212,992）；
`webglance.exe` 12,753,422 → **12,965,390** 字节（+211,968）；
便携包 zip 9,455,445 → **9,668,503** 字节（约 9.22 MB），仍低于 20 MB 上限。
`deps/woff2` 裁剪后 49 文件、898,415 字节。

边界：仍只处理内联 `data:` URI；外部 `url()` 字体没有接网络加载与缓存。

## 阶段45（外部 @font-face）：相对路径、HTTP 与按 URL 缓存

`src/font_face.cpp` 新增 `font_face_scan_css_with_base(css, len, base_url)`，旧
`font_face_scan_css` 保留为空 base 包装。外部 `url(...)` 支持 http(s)、`file:///`
与相对路径：http(s) 复用 `mini_ele_http_request`（GET、5000 ms、8 MB 上限），
本地复用 `mini_ele_file_request`；格式按字节头判断（`wOF2`/`wOFF`/sfnt），不依赖
URL 后缀。成功结果按 `base|url` 缓存在进程内存，失败也缓存，`font_face_clear()` 一并清空。

base URL 已接进两条入口：
- `lexbor_build_document(...)` 新增 `base_url` 参数，`build_children` 逐层透传，
  处理 `<style>` 里的相对字体 URL；
- `page_litehtml.cpp` 的 `import_css` 在拿到外部 CSS 文本后以 CSS 自身 URL 为 base 扫描。

验收（均 exit 0，stderr 均出现 `[font-face] 登记 ...（external woff2 ...）`）：
- `webglance_embed_host --capture _s45_ext.html`：同目录相对 `_roboto.woff2`；
- `--capture _s45_ext_file.html`：`file:///C:/.../_roboto.woff2`；
- `--capture-url http://127.0.0.1:18124/_s45_ext_http.html`：HTTP 相对字体；
- `--capture-url http://127.0.0.1:18124/_s45_ext_link.html`：外部 CSS 内相对字体；
- `--selftest-js` / `--selftest-ui` / `--selftest-tray` / `--selftest-input`；
- HTTP 回归 `/`、`/gbk`、`/gbk-meta`、`/gzip`、`/redirect`、`/cookie-page`、
  `/cookie-read-page`，异步/取消/进度/两条 cookie 自检全部 exit 0。

体积：`webglance.dll` 11,949,070 → **11,970,062** 字节（+10,992）；
`webglance.exe` 12,965,390 → **12,987,406** 字节（+22,016）；
便携包 9,668,503 → **9,691,973** 字节（约 9.24 MB），仍低于 20 MB 上限。

边界：`unicode-range`、可变字体轴、外部字体的磁盘缓存/TTL 仍未做；外部字体
暂时只缓存在进程内存，页面销毁即释放。

## 阶段46：WebSocket / CORS / deflate+br / HTTP 缓存

**没有引入新的第三方依赖。**
- WebSocket 复用 WinHTTP 的 `WinHttpWebSocket*`（`winhttp.lib` 已在链接列表里），
  新增的是 `src/ws_win.cpp` 与 `src/ws_win.h`，没有引入 libwebsockets/uwebsockets；
- `br` 与 `deflate` 解码复用已入库的 Brotli decoder（`deps/woff2/brotli`，MIT）
  和已入库的 `puff`（zlib 许可）；`Content-Encoding` 逐层从后往前解；
- HTTP 缓存是 `src/net_win.cpp` 内部的进程内 LRU（64 条 / 32 MB），没有外部缓存库；`Intl` 是 `src/js_dom.cpp` 里的轻量 JS shim，也没有引入 ICU。

验收（均 exit 0）：
- `tests/ws_fixture.py` 回显：文本/二进制/close；
- `/cors-page` 跨域 fetch + `X-Test` 预检；
- `/cache-page` 连续两次 fetch 只发一次网络请求；
- `/codec-page` 同时读 `deflate` 与 `br`（`codec-156-250`）；
- `_s46_postmsg.html` 同窗口 `postMessage` + `MessageEvent`；
- `_s46_intl2.html` 的 `¥12,345.60` / `25%` / `2026/11/18` / `A、B和C` / `2天前`；
- `_s46_api.html` 的 `crypto` / `requestIdleCallback` / `structuredClone` /
  `document.fonts` / `visualViewport` shim；
- 旧回归 root/gzip/redirect/gbk/gbk-meta/cookie/cookie-read/async/cancel/progress 全通过；
- `--selftest-js` / `--selftest-ui` / `--selftest-tray` / `--selftest-input` 全通过。

体积：`webglance.dll` 11,970,062 → **12,051,470** 字节（+81,408）；
`webglance.exe` 12,987,406 → **13,069,326** 字节（+81,920）；
`webglance_embed_host.exe` 保持 323,598 字节；便携包 9,691,973 → **9,761,943** 字节（约 9.31 MB），仍低于 20 MB 上限。

边界：permessage-deflate、SRI、HTTP/2 显式协商、cookie SameSite/PSL、iframe
独立子文档、`window.open` 跨窗口消息桥仍未做；CORS 只覆盖标准预检路径。

## 阶段48：字符集解码统一（libiconv 适配层）

新增依赖只有 GNU libiconv 1.18（`deps/libiconv/`，LGPL-2.1，300 文件 / 5,940,005 字节）。
只 vendor `lib/` 全部编码表、生成的 `iconv.h` / `config.h`、`localcharset.h` 与
`localcharset_stub.c`；不编 CLI、tests、libcharset 平台探测链，`localcharset()` 固定返回
`UTF-8`，避免 Windows/Android 各自的 locale 差异。

`CMakeLists.txt` 新增静态库 `libiconv`（`lib/iconv.c` + `localcharset_stub.c`，C11），
`webglance_engine` / `webglance` / `webglance_embed` 三处都链接它。GNU 别名表在 64 位
Windows 用 `(int)(long)&offset` 存字符串池偏移，编译会报 `pointer-to-int-cast`；CMake 对
`libiconv` 目标加 `-Wno-pointer-to-int-cast` 抑制，不改 vendored 源码。

`src/text_encoding.{h,cpp}` 是唯一入口：
- `webglance_text_to_utf8()`：任意 charset → UTF-8，上限 64 MB，`E2BIG` 倍增缓冲；
- `webglance_text_encoding_supported()`：用 `iconv_open("UTF-8", canonical)` 探测；
- 别名归一：GBK/GB2312、GB18030、Big5/Big5-HKSCS、Shift_JIS/CP932、EUC-KR/CP949、
  windows-1252/iso-8859-1/latin1、UTF-16LE/BE；
- `EILSEQ` / `EINVAL` 写 U+FFFD `EF BF BD`，`EILSEQ` 跳 1 字节继续；未知字符集返回
  NULL，调用方保留原始字节并回退 `<meta charset>`。

`src/main.c` 与 `src/host_api.cpp` 删除 `charset_codepage` 和
`MultiByteToWideChar` / `WideCharToMultiByte` 路径，改为“响应头优先 → 不支持则扫前
4 KB `<meta charset>` → 适配层解码”。

验收（`http_fixture.py` 18123/18124）：
- `/gbk`、`/gbk-meta`、`/sjis`、`/sjis-meta`、`/big5`、`/gb18030`、`/cp1252`、
  `/utf16le`、`/unknown-meta`、`/bad-gbk` 的 title/body 全 ok；
- `/gzip`、`/codec-page`、`/cors-page`、`/cache-page` 全 ok；
- WOFF1 真实 Tahoma 页面仍渲染 `WOFF1 OK 0123`；
- WebSocket `ws-hello-deflate` 通过；
- `--selftest-js`（在 `build` 目录跑）、`--selftest-ui`、`--selftest-tray` 全通过；
- 包内 `dist/embed/webglance_embed_host.exe` 复验 `/gbk`、`/sjis`、`/unknown-meta` 全 ok。

体积：`webglance.exe` 15,217,678 字节、`webglance.dll` 14,199,310 字节、
`liblibiconv.a` 1,028,622 字节；便携包 **14,296,851 字节（13.63 MB）**，
SHA256 `64815D82D88C48ED99D759F21ED81F1F7D4E6220F326245DC8C06056E926E503`。
包内 `licenses/libiconv-1.18-source.zip` 附对应源码，便于 LGPL-2.1 重链接。

边界：Android 侧未在本机交叉编译（无 NDK/toolchain）；`config.h` 固定
`WORDS_LITTLEENDIAN=1`，现代 Android arm64/x86 为小端，未覆盖大端设备。
`ISO-2022-JP`、`EUC-JP`、`windows-874` 等别名未加，但 libiconv 认识的名字仍可直接用。

## 阶段49：iframe 嵌套浏览上下文

本阶段没有新增第三方依赖；iframe 是自己实现的嵌套浏览上下文，参考 Ladybird
`Navigable`、WebKit `FrameTree`/`FrameLoader`、Servo `WindowProxy` 的分层，没有引入
WebKit/CEF/Ultralight 这类整引擎。

`src/page_litehtml.cpp`：
- 新增 `el_iframe`（替换元素，默认 300×150，读 `width`/`height` 属性）和 `embedded_frame`
  树；`page` 增加 `parent_page` / `frame_depth` / `frame_id` / `origin` / `frames` /
  `inbox`；
- `load_frame_document()`：`srcdoc` 优先，空/`about:blank` 生成空文档，HTTP(S) 走
  `mini_ele_http_request` 并设置 cookie 上下文，`file:///` 走本地文件；非 2xx/空体生成
  “iframe 加载失败”错误页；非 UTF-8 正文走阶段48 的 libiconv 适配层；
- `load_iframes()` DFS 扫描，单页上限 16 个，子页独立 `page_create_internal`；
- `draw_frames()` 按 iframe 矩形裁剪合成，完全可见且脏区覆盖整块时零拷贝直画，否则
  临时缓冲 `memcpy`；
- 鼠标移动/按下/抬起/双击/拖拽/滚轮、文本输入、编辑光标、Tab 焦点、按键按坐标或
  `active_frame` 转发到子页；
- JS 宿主回调 `frame_count` / `frame_id_at` / `frame_id_for_node` / `frame_same_origin` /
  `frame_eval` / `frame_post` / `parent_post` / `self_id` / `has_parent`；
- `page_tick()` 每帧最多排空 64 条跨帧消息，再递归子帧；子帧有变化时按 iframe 矩形
  置脏。**注意不要在这里 `js_take_dirty`**：它会清掉脏标记，稍后
  `rebuild_if_dirty()` 再取就取不到，消息里改的 DOM 不会重建。

`src/js_dom.cpp` / `js_dom.h`：
- 元素原型新增 `contentWindow` / `contentDocument` 访问器；同源时 `contentDocument`
  可用，跨域直接 `JS_NULL`；
- `contentWindow` 是一个稳定身份的轻量代理：`document`、`location`、`postMessage`、
  `eval`、`parent`、`top`、`frames`、`length`；`contentDocument` 代理 `title`、`body`、
  `documentElement`、`getElementById`、`querySelector`、`location`；
- 原生桥函数用 `JS_NewCFunctionMagic(..., JS_CFUNC_generic_magic, 0)` 注册，普通
  `JS_NewCFunction` 不能带 magic；
- 页面层双向消息队列通过 `__wgDeliverFrameMessage` 造 `MessageEvent('message')` 派发；
- **多引擎事件收口**：新增 `engine_for_ctx()`，`dispatch_js_event()` 在派发期间把
  `g_engine` 切到当前上下文，结束后恢复。子帧 `g.dispatchEvent` 若继续用父页
  `g_engine`，会跨 realm 调用直接 SIGSEGV（阶段49 实测 0xC0000005）。
- `js_deliver_frame_message()` 只在匿名 namespace 内定义会链接 undefined，最终拆成
  内部实现 + 外部导出包装。

`samples/embed_host/main.cpp`：
- 新增 `--selftest-frame`，父页 `srcdoc` 子帧里放整面点击区和按钮，向子窗口发
  `WM_MOUSEMOVE` / `WM_LBUTTONDOWN` / `WM_LBUTTONUP`，再经
  `contentDocument.getElementById('out').textContent` 回读子 DOM，必须得到
  `child-click`。

`tests/http_fixture.py` 新增：
- `/frame-page` + `/frame-child`：HTTP 同源子帧；
- `/frame-srcdoc`：`srcdoc` 内联子帧；
- `/frame-post-page` + `/frame-post-child`：父→子 ping、子→父 pong，父页写回
  `post-post-child-title`。

验收：
- `webglance_embed_host.exe --selftest-frame` 输出 `frame-rect=ok click=1
  child-out=child-click`、`frame-input=ab`，退出 0；
- `--selftest-input` / `--selftest-js` 不退化；
- `--capture-url /frame-page`：父页标题、子帧 420×200 浅蓝背景、`frame-child-body` 可见；
- `--capture-url /frame-srcdoc`：`srcdoc-child-body` 可见；
- `--capture-url /frame-post-page`：子帧 `post-child-got`、父页
  `post-parent-post-child-title` 同时可见；
- 本地 `_s49_frames2.html`：子帧 `got:ping` / `sent-pong`、父页 `pong:s49-child-title`。

边界：sandbox 属性语义、跨域 DOM 隔离、动态增删 iframe / 动态改 `src`、子帧独立滚动条
外观、`window.open` 的 WindowProxy 统一还没做；子帧目前与父页同进程、同 UI 线程。

体积：`webglance.exe` 15,243,278 字节、`webglance.dll` 14,225,422 字节；便携包
`webglance-0.1.0-win64.zip` **14,325,469 字节（13.66 MB）**，
SHA256 `9EEFD3BD54F70837AC2ED2BC75F17A4D36718BBD3D8E83827A5B6E5F3A849BA3`。
包内 `dist/embed/webglance_embed_host.exe --selftest-frame` 复验通过。

## 阶段50：iframe 边界收口

本阶段没有新增第三方依赖。改动集中在 `src/page.h`、`src/page_litehtml.cpp`、
`src/js_dom.h`、`src/js_dom.cpp` 与 `samples/embed_host/main.cpp`：

- `page_options` 新增 `disable_scripts` / `sandbox_present` / `sandbox_flags`，让
  sandbox 在建页时就生效，而不是等 `page_create_internal` 返回后再补；
- `parse_sandbox_flags()` 解析 `allow-scripts` / `allow-same-origin` / `allow-forms` /
  `allow-top-navigation(-by-user-activation)` / `allow-popups(-to-escape-sandbox)` /
  `allow-modals` / `allow-pointer-lock`；
- 无 `allow-scripts` 的子帧不建 JS 引擎；无 `allow-same-origin` 的子帧 origin 置
  `"null"`、`opaque_origin=1`，父页 `contentDocument` 恒 `null`，`contentWindow.eval`
  也返回 `undefined`；
- `sync_iframes()` 每轮 DOM 重建后扫描：新增/移除 iframe 建/销毁子 page，改
  `src`/`srcdoc`/`sandbox` 只换子 page，保留 `frame-id`；`load_iframes()` 保留为兼容包装；
- 子帧滚动条 12px overlay：按 `doc->height()-viewport` 判断，支持轨道点击跳转和拖动，
  父页在 `frame_at` 之前先命中滚动条；直接画和临时缓冲两条路径都已接；
- `window.open` 返回统一 WindowProxy：`closed` / `close()` / `focus()` / `blur()` /
  `postMessage()` / `location` / `opener`；sandbox 无 `allow-popups` 时返回 `null`；
- 关键修复：`js_eval_global_capture` 保存/恢复 `g_engine`。之前一次
  `contentWindow.eval` 会把全局指针留在子引擎，父页销毁时 SIGSEGV（`0xC0000005`）；
- `page_mouse_down` 的左键判断统一为 button 0（Win32 `WM_LBUTTONDOWN` 映射），
  之前写成 1 导致滚动条命中后仍落进子帧；
- 几何取证：`eval_rect` 返回中心点，新增原始 `left/top/width/height` 断言。

验收：
- `--selftest-frame`：`frame-geom=ok raw=20 20 400 300`、`frame-rect=ok click=1
  child-out=child-click`、`frame-input=ab`，退出 0；
- `--selftest-frame-dynamic`：`dynamic-create=one`、`dynamic-srcdoc=two`、
  `dynamic-remove=0|0`、`sandbox-opaque=null`、`sandbox-same-origin=same`、
  `sandbox-no-scripts=`、`sandbox-allow-scripts=ran`、
  `window-open-proxy=[object Object]|false`、`sandbox-no-popups=null`、
  `frame-scroll-y=1000`，退出 0；
- `--capture-url /frame-page`：父标题、子帧 420×200 浅蓝、`frame-child-body` 不退化；
- `_s50_scroll.html` 抓图：300×200 子帧右侧 overlay 滚动条可见。

边界：`allow-forms` / `allow-top-navigation` / `allow-modals` 只解析位，表单提交、
top 导航、原生弹窗本身尚未实现；`window.open` 的真实窗口仍是独立进程，跨进程拿不到
`closed` 信号，`opener`/跨窗口 `postMessage` 未接。

体积：`webglance.exe` 15,253,006 字节、`webglance.dll` 14,235,150 字节；便携包
`webglance-0.1.0-win64.zip` **14,334,594 字节（13.67 MB）**，
SHA256 `F2308C30B37CBA95240BB6CB3406245C40474CBAF9D523544E3377447573422B`。
包内 `dist/embed/webglance_embed_host.exe --selftest-frame` 与
`--selftest-frame-dynamic` 复验通过。

## 阶段51：共用 SLJIT JIT 后端

新增第三方：**SLJIT**，BSD-2-Clause，上游 `https://github.com/zherczeg/sljit.git`，
vendor 到 `deps/sljit/`，提交 `23d64b71b8f5fa51d774a01459770f7e1b68d371`（2026-11-07）。
选它是因为：C、无外部依赖、支持 x86-32/64 / ARM32/64 / RISC-V / MIPS / PPC，
PCRE2 的 `regexJIT` 就用它；源码只有 `sljitLir.c` 与少量头文件，适合做共用后端。

构建：
- `sljit`（STATIC，`deps/sljit/sljit_src/sljitLir.c`，C99）；
- `sljit_regex`（STATIC，`deps/sljit/regex_src/regexJIT.c`，链接 `sljit`，C99）；
- `src/jit/jit_common.cpp` / `jit_regex.cpp` / `jit_selector.cpp` 进入
  `WEBGLANCE_ENGINE_SOURCES`；`webglance_engine` / `webglance` / `webglance_embed`
  链接 `sljit sljit_regex`；
- **没有改 `deps/quickjs` 源码**。只对 `deps/quickjs/libregexp.c` 这份 TU 设置
  `COMPILE_DEFINITIONS "lre_compile=lre_compile_interp;lre_exec=lre_exec_interp"`，
  把解释器实现改名；`quickjs.c` 仍调用公共 `lre_compile` / `lre_exec`，由
  `src/jit/jit_regex.cpp` 包装后决定走 JIT 还是 `*_interp`。这是符号重命名，不是源码修改。

正则 JIT：
- 只接 `capture_count == 1`、8-bit、全 ASCII、长度 ≤4096；
- 拒绝 `IGNORECASE` / `MULTILINE` / `UNICODE` / named groups；
- 拒绝 `(?`、`\d/\w/\s/\b/\B/\n/\r/\t/\x/\u/\p`、backreference、数字转义、lazy quantifier；
- 非 DOTALL 的 `.`、`^` 非开头、`$` 非末尾、`$` 遇末尾 `\n/\r` 全部回退；
- `lre_compile` 记录 `bc_buf`、pattern、flags、bytecode 长度与 FNV-1a 指纹；`lre_exec`
  校验后命中 `regexJIT`，否则 `lre_exec_interp`；
- `g` / `y` 用 `cindex` + `REGEX_MATCH_BEGIN` 实现，结果加回 `cindex` 写 capture；
- 代码缓存 1024 条，超限整表清空。

选择器 JIT：
- `src/js_dom.cpp` 的 `css_find` / `css_matches` 先试 `src/jit/jit_selector.cpp`；
- 只编译单个 compound：`tag` / `*` / `#id` / `.class` / `tag.class` / `#id.class` / `.a.b`；
- 组合子、属性、伪类、转义、列表全部回退 Lexbor；
- 每个 selector 生成 `int (*)(const lxb_dom_node_t*)`，helper 读 Lexbor `local_name` / `id` / `class`；
- 按 selector 文本缓存 512 条，超限整表清空；
- 只加速 DOM API，不改 litehtml 的样式匹配 / 布局路径。

验证：
- `--selftest-js` 默认：`regex=8/7/32 selector=3/5/0 js=0/0/0`，`结果：全部通过`；
- `WEBGLANCE_JIT=0`：`regex=0/0/40 selector=0/0/0 js=0/0/0`，同一套断言全部通过；
- `--selftest-frame`：`frame-geom=ok raw=20 20 400 300`、`frame-rect=ok click=1 child-out=child-click`；
- `--selftest-frame-dynamic`：`dynamic-create=one`、`dynamic-srcdoc=two`、`dynamic-remove=0|0`、
  `sandbox-opaque=null`、`sandbox-same-origin=same`、`sandbox-no-scripts=`、`sandbox-allow-scripts=ran`、
  `window-open-proxy=[object Object]|false`、`sandbox-no-popups=null`、`frame-scroll-y=1000`；
- `--selftest-input`：`check input-text=ok`、`check input-button=ok`；
- HTTP `/frame-page`：`url-title=ok`、`url-href=ok`、`url-body=ok`、`url-image=ok`、`url-relative-fetch=ok`。

边界：JS baseline JIT 未接。QuickJS-ng 的 `JS_CallInternal` 是 `quickjs.c` 的 `static`，
公共 API 没有调用钩子；不改 `deps/` 就没有可靠入口。换 V8/Hermes 会吃掉包体预算。
正则 JIT 只覆盖安全子集，不处理捕获组 / Unicode / ignorecase / multiline；选择器 JIT
只加速 DOM API，没有 profiler 数据证明真实页面收益；缓存是整表清空，不是 LRU。

体积（阶段 53）：`webglance.exe` 15,511,054 字节、`webglance.dll` 14,489,102 字节；便携包
`webglance-0.1.0-win64.zip` **14,568,761 字节（13.89 MB）**，
SHA256 `8059ED7C227E80A91491F5E84511265F9A1B30AEBD0E88FC9087A3230CF1A2F6`。
包内已加入 `licenses/sljit-LICENSE.txt`。

## 阶段 52 追加：QuickJS JS JIT 钩子（R1.1）

QuickJS 仍是 `deps/quickjs/`、上游 `f265a18a`、MIT；只编 `dtoa.c / libregexp.c / libunicode.c / quickjs.c`。
阶段 52 放宽 R1，只改 `deps/quickjs/quickjs.c` 一个文件，做一次单点钩子：

- `JS_CallInternal` 完成 `sf / arg_buf / var_buf / stack_buf / sp / pc / ctx` 初始化之后、`restart:` 之前，
  调用 `wg_js_jit_try_run(&frame, &ret_val)`；
- 成功写 `ret_val` 并 `goto done`，复用 QuickJS 原有 `close_var_refs` 与 `local_buf..sp` 清理；
- 未接管或回退时把 `sp / pc` 重置到帧起点，继续解释器。

diff 已导出到 `patch/quickjs-js-jit-hook.patch`，可反向应用回退：

```powershell
git apply --reverse --check patch/quickjs-js-jit-hook.patch
git apply --reverse patch/quickjs-js-jit-hook.patch
```

JS JIT 默认关闭，`WEBGLANCE_JIT_JS=1` 显式开启；`WEBGLANCE_JIT=0` 仍可关闭全部 JIT。（阶段 53 已改为默认开启，`WEBGLANCE_JIT_JS=0` 关闭。）
`--selftest-js` 在进程内设置 `WEBGLANCE_JIT_JS=1`。

阶段 52 实测：

- `--selftest-js`：`regex=8/7/32 selector=3/5/0 js=6/355/62`，全部通过；
- `WEBGLANCE_JIT=0`：`regex=0/0/40 selector=0/0/0 js=0/0/0`，全部通过；
- 性能：同一 6M 次循环页，默认 `122 ms`，`WEBGLANCE_JIT_JS=1` 为 `318 ms`，因此默认不开启 JS JIT。

## 阶段 53 追加：QuickJS 非装箱数值 tier（P0～P4 收口）

QuickJS 依赖不变：`deps/quickjs/`、上游 `f265a18a`、MIT；SLJIT 仍是
`23d64b71b8f5fa51d774a01459770f7e1b68d371`、BSD-2-Clause。没有新增第三方依赖。

`src/jit/jit_js.cpp` 新增非装箱数值编译器：

- 表达式栈 / 局部 / 参数改为 raw `double`（`fstack` / `fvar` / `farg`），只在出口/回退装箱；
- 前 3 个局部常驻 `SLJIT_FR0..FR2`，其余在 `fvar` 内存；
- 入口 `wg_jsjit_numeric_enter` 一次性检查所有参数和已初始化局部是否为 number，NaN 也拒绝；
- 比较+分支融合；只使用 `SLJIT_ORDERED_LESS`，`> / <= / >=` 用交换操作数或 less 取反+无条件跳降级；
- `add_loc` / `inc_loc` / `dec_loc` 直接浮点运算，不再走 `wg_jsjit_add_loc`；
- 常量折叠：连续两个数值常量 + `add/sub/mul` 在编译期折成一个 push；
- 燃料 2,000,000，按 1024 次回边一批扣减；
- 默认只编译数值稳定函数；旧模板仅在 `WEBGLANCE_JIT_JS_TEMPLATE=1` 时启用，避免字符串/对象函数变慢。

阶段 53 实测：

- `--selftest-js`：`regex=8/7/32 selector=4/10/0 js=4/174/42`，全部通过；
- `WEBGLANCE_JIT=0`：`regex=0/0/40 selector=0/0/0 js=0/0/0`，全部通过；
- 性能：同一 6M 次循环页，JS JIT 关闭 `122–128 ms`，`WEBGLANCE_JIT_JS=1` 为 `16–20 ms`（约 6–7x），`sum=299997000000` 正确；
- 默认策略改为开启：不设置环境变量即启用 JS 数值 tier，`WEBGLANCE_JIT_JS=0` 单独关闭；
- 页面级 A/B（`benchmarks/jit_page_load.html`，5 次中位数）：关闭 138 ms / JS 126 ms，默认 48 ms / JS 38 ms，约 2.9x / 3.3x；
- 数值回归页 `_num1/_num1b/_num1s/_num_edge/_num_stress/_num_fold` 全部退出码 0。

## 阶段 54 追加：正则 ASCII 子集扩展

`src/jit/jit_regex.cpp` 继续不改 `deps/quickjs/libregexp.c`，只扩充 `build_jit_pattern` 的验证/改写层：

- `\d` / `\w` / `\s` 在类外改写成 `[0-9]` / `[A-Za-z0-9_]` / `[ \t\r\n\f\v]`，在类内改写成对应 class fragment；
- ASCII `IGNORECASE` 放开：类外字母、类内字母、范围均按 ASCII 大小写展开；
- `\n` / `\r` / `\t` / `\f` / `\v` 改写成真实控制字符；
- 收集改写后 pattern 的连续字面量前缀；非锚定用 `memchr` + `memcmp` 预过滤，锚定/sticky 只做一次 `memcmp`；
- `\s` 遇 8-bit NBSP（0xA0）回退解释器，保持 JS 空白语义；不修改 vendored `regexJIT.c`；
- 仍回退：捕获组、Unicode、multiline、named groups、`\b`/`\B`、`\x`/`\u`/`\p`、backreference、数字转义、`\D`/`\W`/`\S`、lazy quantifier。

阶段 54 实测：

- `--selftest-js`：`regex=27/25/2 selector=4/10/0 js=4/174/39`，全部通过；
- `WEBGLANCE_JIT=0`：`regex=0/0/57 selector=0/0/0 js=0/0/0`，全部通过；
- 正则扩展 A/B（`benchmarks/jit_regex_advanced_page.html`，5 次中位数，444000 字节、全不命中）：scan 375 → 7 ms（53.6x）、class 686 → 61 ms（11.3x）、i 184 → 11 ms（16.7x），合计 1245 → 79 ms（15.8x）；`n=0 m=0 k=40 len=444000` 一致。
- 体积（阶段 54）：`webglance.exe` 15,522,830 字节、`webglance.dll` 14,499,854 字节；便携包 14,577,227 字节（13.90 MB），SHA256 `7C18631166E8DFAE9532978DDB173595C3302ECF21AAA81D09723A806CA3EA99`。

## 阶段 55 追加：CSS 选择器全量扩展

第三方依赖不变：QuickJS 仍是 `deps/quickjs/`、上游 `f265a18a`、MIT；SLJIT 仍是
`23d64b71b8f5fa51d774a01459770f7e1b68d371`、BSD-2-Clause；WAMR 仍是 Fast Interp，没有新增依赖。

`src/jit/jit_selector.cpp`：

- 解析器支持后代 / `>` / `+` / `~`、顶层逗号列表、tag / `*` / `#id` / `.class`、属性 `[attr]` 及 `= ~= |= ^= $= *=`、`i`/`s` flag；
- 伪类支持 `:first-child` / `:last-child` / `:first-of-type` / `:last-of-type` / `:only-child` / `:only-of-type` / `:empty` / `:root` / `:not` / `:is` / `:where`，逻辑伪类可嵌套（深度上限 8）；
- 匹配改为右到左回溯，递归深度上限 64；祖先 BloomFilter（128 bit，FNV-1a）做后代快速否定；
- SLJIT compound 谓词内联 `node->type`，tag/id/class 合并为一次 `wg_jit_sel_core(node, core_desc*)`；
- document 级 id/tag/class 索引懒构建，DOM 代际 `g_generation` 失效；`querySelectorAll` 结果缓存（selector + root，≤8192 节点，上限 128 条）；
- 未支持语法回退 Lexbor，`js_engine` 按 selector 文本缓存 `lxb_css_selector_list_t*`（上限 64 条），引擎销毁时释放；
- 开关 `WEBGLANCE_JIT_SELECTOR=0` 单独关闭，默认开启。

阶段 55 实测：

- `--selftest-js`：`regex=27/25/2 selector=24/94/0 js=4/174/39`，`sel1`–`sel29` 全部通过；
- `WEBGLANCE_JIT=0`：同一套断言全部通过；
- 选择器链 A/B（`benchmarks/jit_selector_chain_page.html`，5 次中位数）：91 → 24 ms，约 3.79x，`n=0 m=421250` 一致；
- 正则/选择器同页 A/B（`benchmarks/jit_regex_selector_page.html`，5 次中位数）：正则 3423 → 2359 ms（1.45x），选择器 44 → 26 ms（1.69x），`n=240000 m=364000` 一致；
- 体积（阶段 55）：`webglance.exe` 15,574,542 字节、`webglance.dll` 14,500,030 字节；便携包 14,628,953 字节（13.95 MB），SHA256 `9C75CA8168DE2BF3256319CD2BF87E4D37C1D44E194C32EA7AA1B63FEA1A0C81`。

## 2026-11-30：8 个外部依赖全部 gitlink 化

`deps/` 下原先作为普通文件跟踪的 8 个外部依赖，已逐个注册成真正的 git submodule；
父仓库只保留 gitlink，GitHub 页面按 `路径 @ commit` 展示并跳到对应仓库。

| 路径 | 仓库 | 钉定 commit | 说明 |
| --- | --- | --- | --- |
| `deps/glanceasy` | `lyurongjian/glanceasy` | `59072582bdd2a476dbae9a4cf658055fdf272fd8` | BSD-3；核心渲染后端 |
| `deps/olive.c` | `tsoding/olive.c` | `e2a3edb585ea643717f4f0d7f927ee83c9ec472c` | MIT；原树 |
| `deps/litehtml` | `LyuRongjian/litehtml` | `c537e3285004714060d99688bb74c7c6c6fe02aa` | BSD-3；基于上游 `5ab33701`，fork 提交带本地 CSS/layout 扩展（22 文件，等价于原 `deps/patches/litehtml-local.patch`） |
| `deps/lexbor` | `lexbor/lexbor` | `775b995f972ecc40ae5871f8870150d8692eb00f` | Apache-2.0；原树 |
| `deps/clay` | `nicbarker/clay` | `e6cc36941ab2af5d81107617039d6f527a1c660b` | MIT；原树 |
| `deps/SDL3` | `libsdl-org/SDL` | `fff6448f523f01e705d771a9f0ae782982b71482` | Zlib；原树 |
| `deps/wamr` | `bytecodealliance/wasm-micro-runtime` | `25bd7eb63e828e4bd242cc9b38d260b4b31c6605` | Apache-2.0 WITH LLVM-exception；原树 |
| `deps/quickjs` | `LyuRongjian/quickjs` | `254a09da15121df0e6ca7e8f27b5961de73bd03e` | MIT；基于上游 `f265a18a`，fork 提交带 `performance.now` 5µs 栅格与 `build_backtrace` 空指针保护 |

`deps/litehtml` 与 `deps/quickjs` 必须用 fork（上游原树缺本地补丁，直接用原树会编译失败或丢补丁）；
其余 6 个指向上游原树。`deps/glanceasy` 为本项目配套仓库。

**依赖替换后的构建/WPT 验收**（2026-11-30）：

- Release 编译必须带 `-O2 -DNDEBUG`；若漏 `NDEBUG`，QuickJS 会在进程退出时命中
  `assert(list_empty(&rt->gc_obj_list))`，表现为 `0xC0000409`，不少页面会变成 `no_result`。
- `final50f`：143 文件 / 70,763 断言 / PASS 68,636 / FAIL 2,127 / M 90.59% / F127 / P96.99% /
  no_result 3 / timeout 0 / crash 0；`final50f_run2` 同数字。
- 与 `final50e` 逐文件对比：`DIFF_FILES=0`；两次 final50f 之间同样 `DIFF_FILES=0`。
- 二进制 `build\webglance_glanceasy.exe`：21,855,607 字节，SHA256
  `67A12EC3B1FA0A68FBBF9FB9005AF31DA971B61EF72E0FA44F948CBD541127D5`（重建 ID 不同，验收口径不变）。
- 2026-11-30 已把父仓库 `master` 推送到 `https://github.com/LyuRongjian/webglance`（public）；
  GitHub 页面上的 8 个 `deps/...` 已按 `路径 @ commit` 显示并跳转到对应仓库。

## 2026-11-30：依赖收口为 17 个 submodule + 7 个文件入库

第二轮收口把原先直接入库的 9 个依赖改成 submodule。判断标准不是“能不能找到 GitHub 仓库”，
而是“整棵上游树是否适合直接引用”：完整上游树优先 submodule；只取一个子目录、需要生成物、
或只有几个文件的依赖保留为文件入库。

| 路径 | 仓库 | 钉定 commit | 版本/说明 |
| --- | --- | --- | --- |
| `deps/mbedtls` | `LyuRongjian/mbedtls` | `70062838cc455ef5d163e9f181845344e0a4aa62` | v3.6.2 镜像；直接包含 `framework` 树，无嵌套子模块 |
| `deps/libpsl` | `LyuRongjian/libpsl` | `12f4b6108eea8c8cb68c215277848cd9f8e61b68` | 0.23.3 镜像；含生成的 `src/suffixes_dafsa.h` 与 PSL 数据 |
| `deps/libiconv` | `LyuRongjian/libiconv` | `66fcc4db8f1e45899fb7a1eda5fac94ec8067885` | 1.18 镜像；含 `config.h` / `iconv.h` / `localcharset_stub.c` |
| `deps/bearssl` | `LyuRongjian/bearssl` | `42529da671afeae1d29a8fd3a9544b28793c036d` | 0.6 镜像；只编 SHA-2 两个文件 |
| `deps/woff2` | `LyuRongjian/woff2` | `326f4f56ecb60a021fc81b363b89f15a289cadc8` | decoder-only 快照；Brotli 解码子集随仓库入库 |
| `deps/zlib` | `madler/zlib` | `99623ef7097352da7993ba614161fd6a311e046e` | v1.4；上游原树 |
| `deps/libdeflate` | `ebiggers/libdeflate` | `92e6a0db9fa848d742f9eb286c92afc60f2c3dda` | v1.26；上游原树 |
| `deps/simde` | `simd-everywhere/simde` | `71fd833d9666141edcd1d3c109a80e228303d8d7` | v0.8.2；上游原树 |
| `deps/ixwebsocket` | `machinezone/IXWebSocket` | `bf7ad53c02612643e1cf72e37c8749491798d33d` | v12.1.0；上游原树 |

仍然文件入库的 7 个：

- `stb` — 三个单头文件；
- `canvas_ity` — 两个文件；
- `miniaudio` — 单头文件；
- `nanosvg` — 三个文件；
- `portablegl` — 单头文件；
- `sqlite3` — amalgamation；
- `sljit` — 紧凑源码树，41 个文件，和 JIT 绑定。

`libpsl` 的 `include/libpsl.h` 现在由 CMake 从上游 `libpsl.h.in` 生成到
`build/libpsl_include/libpsl.h`，不再依赖未入库的生成文件；`src/suffixes_dafsa.h`
由镜像固定提供。构建仍不联网。

本轮构建：`build\webglance_glanceasy.exe` 21,819,790 字节，SHA256
`DB59FD1D44A29FA02E530A3B92DF8F6B02318396B855EF8B46582CEE87CEC14B`。

WPT 冻结子集单跑复核（2026-11-30 18:36，settle 20000，binary 与上同一 SHA256）：
143 个文件、70,763 条断言、PASS 68,636、FAIL 2,127、M 90.59%、F127、`no_result=3`、
`timeout=0`、`crash=0`，G1/G2/G3 全部通过。与迁移前 `wpt_accept_v1_final50f.json`
逐文件比较 **`DIFF_FILES=0`**，127 个全过文件集合一致；结果存
`build/_suites/wpt_accept_v1_deps_migration.json`。本轮是单跑，稳定性和迁移前双跑基线一致。

