# 项目规矩（硬约定）

> 这份文件是本项目的**红线**。改任何代码前先读一遍；和这份文件冲突的实现一律按这份文件改。
> 新规矩只能"追加"，不能悄悄推翻已有的；要推翻必须在这里写明"作废 X 条，理由"，并同步 `ARCHITECTURE.md`。

---

## R1 第三方库零侵入

- 不许修改 `deps/` 下任何源码，不许 fork 后改内联。
- 缺失的能力，只能在 `src/` 里写适配层补。
- 理由：一旦侵入第三方源码，上游更新就断了，回归风险无限放大（LVGL 那条路的教训）。
- 唯一例外：为编译通过的**最小补丁**（缺头文件、平台宏），必须以 `patch/` 目录单独存放并记录原因。

### R1.1 QuickJS JS JIT 钩子例外（阶段52 追加）

- 作废 R1 对 `deps/quickjs/quickjs.c` 的“零修改”适用范围，仅限 `JS_CallInternal`
  帧初始化之后的**单个 JIT 入口钩子**与所需的一个 `#include "jit_js.h"`。
- 钩子只允许发生在 `ctx = b->realm` 之后、`restart:` 之前；成功返回必须走原有
  `done:`，异常、generator、构造器调用必须继续走原有解释器路径。
- 除 `quickjs.c` 这一处外，`deps/quickjs` 其余文件仍然零修改；其他 `deps/` 组件
  仍然完全适用 R1。
- 该改动必须以 `patch/quickjs-js-jit-hook.patch` 单独存档，并在
  `deps/VERSIONS.md` 记录 diff 范围、回退方式和上游 commit。
- 理由：`JS_CallInternal` 是 `static`，公共 API 没有函数调用钩子；不侵入这一处
  就无法可靠接管 JS 字节码。例外范围刻意压到单点，回退时只需反向应用这一份 patch。

## R2 C / C++ 边界只有一处

- 主程序、渲染、事件循环全部保持**纯 C**。
- 只有 `src/page_litehtml.cpp`（阶段2 起含 `page_lexbor.cpp`）是 C++，因为 litehtml 是 C++ 库。
- 对外暴露的一切入口必须在 `extern "C"` 里，头文件用 `#ifdef __cplusplus` 包裹。
- 禁止把 litehtml / std::string / 任何 C++ 类型漏进 `.h` 给 C 用。

### R2.1 JIT 适配层（阶段51 追加）

- `src/jit/jit_common.cpp`、`jit_regex.cpp`、`jit_selector.cpp`、`jit_js.cpp` 是 R2 的唯一新增例外，只为机器码生成、缓存与 QuickJS/Lexbor 的 C++ 适配而存在。
- 对 C 侧只暴露 `src/jit/jit_common.h` 的 `extern "C"` 函数；`jit_selector.h` 只允许 C++ 的 `js_dom.cpp` 包含，不得进 `.c`。
- 这一层不得持有 `page_t`、不得进入主循环、不得把 C++ 类型放进公开 C ABI。
- 新增理由：SLJIT 的调用和缓存需要 `std::mutex` / `std::string` / `std::unordered_map`，硬写成 C 会把适配代码变成手写哈希表；例外范围限定在 `src/jit/`。

## R3 颜色字节序只转一次

- litehtml 的颜色是 `0xAABBGGRR`；olive.c 侧统一用 `0xRRGGBBAA`（或明确的分量）。
- **转换只允许发生在适配层入口的一个函数里**，其余任何地方出现第二种字节序都算 bug。
- 收到任何新颜色（外部 CSS、主题色、配置）都必须先过那个函数。

## R4 文字坐标是基线

- litehtml 的 `draw_text` 传的是**基线 y**。
- 绘制前必须 `y - ascent`；行高相关的所有计算只使用 `font_metrics` 的 `ascent / descent / height`，不许硬编码倍数。

## R5 裁剪必须落实

- litehtml 传进来的 `clip` 矩形是**必须遵守的**，不是建议。
- 绘制端每个 draw 调用都要先和 clip 求交；求交后为空直接跳过。
- 不许为了"先跑通"而忽略 clip——后期加滚动容器时会变成大坑。

## R6 分阶段交付，不许并行堆功能

- 严格按 `ROADMAP.md` 顺序：每阶段**先能跑、能验收**，才允许开下一阶段。
- 一个阶段内允许多次小迭代，但不许"顺手把 QuickJS 也接上"这种跨阶段偷跑。
- 理由：这套栈的失败模式是"很多层同时不对，无法定位"。阶段化是为了保住一个已知可用的基线。

## R7 依赖版本钉死，构建离线可跑

- 所有第三方源码放 `deps/<name>/`，**锁定版本**（在 `deps/VERSIONS.md` 记录来源、版本、获取日期）。
- 六个大件（litehtml / lexbor / quickjs / SDL3 / olive.c / clay）以 **git 子模块**引入，各自钉在一个具体提交上，工作区内容必须与上游该提交逐字节一致；`stb`（3 个头文件来自不同时间点、上游无单提交可凑齐）与 `canvas_ity`（单头文件、上游无独立仓库）仍以文件入库，理由写进 `deps/VERSIONS.md`。
- 禁用 `FetchContent` / `ExternalProject` / 任何构建期联网行为。
- 任何依赖必须能在断网状态下从零构建成功——这是可交付性的一部分。

## R8 依赖清单是封闭的

- 全栈只允许下列组件：SDL3、litehtml、olive.c、stb_truetype、stb_image、Lexbor、QuickJS、Clay。
- 想加新依赖（字体整形 HarfBuzz、压缩、网络 libcurl、图标库…）必须先在 `ROADMAP.md` 立项，写清体积代价和替代方案，再动手。
- 禁止因为"顺手"引入一个库。

## R9 帧缓冲只归 main.c 所有

- RGBA 帧缓冲由 `main.c` 分配、持有、释放；页面层只拿到指针往里画，不许自己 new/delete。
- `olive_image` 尺寸与窗口一致，**只在 resize 时重建**，不许每帧重建。
- 每帧开始必须清屏（透明或底色），不许依赖上一帧残留。

## R10 文字必须有缓存

- `stb_truetype` 必须做两件事：**字形图集（atlas）烘焙缓存** + **字体度量缓存**。
- 禁止逐字符 `stbtt_GetGlyphBitmap` 实时光栅——那样文字一多帧率就崩。
- 字体缺失时必须 fallback 到内置默认字体，不许白屏或崩溃。

## R11 内存所有权写清楚

- 谁创建谁释放；`*_create` 必须配 `*_destroy`。
- 每次 `create` 失败的返回路径必须显式处理（`NULL` 检查），不许"反正不会失败"。
- QuickJS（阶段3）与 DOM 的双向引用必须有明确的释放顺序，禁止靠 GC 兜底。

## R12 事件循环只有一个

- 只有 `main.c` 拥有主循环。
- 不许在渲染回调里开循环、不许在适配层阻塞等待。
- 定时器 / 动画帧（阶段3 起）统一挂在主循环上，用"下次唤醒时间"驱动，禁止 sleep 轮询。

## R13 日志与错误

- 关键失败（解析失败、字体加载失败、依赖缺失）必须打印到 stderr 并给出可操作提示（文件路径、期望值）。
- 不许 `catch` 之后静默继续——静默失败是这套自研栈最难查的 bug 来源。

## R14 性能底线

- 静止不动时**不许持续重绘**（阶段1 允许简单轮询，阶段2 起改为脏标记）。
- 单帧绘制回调数量超预期时必须先查 litehtml 是否重复布局，而不是先优化 olive.c。

## R15 代码与文档规范

- 目录结构、文件名按 `README.md` 的约定，不许新建平级的 `test2.cpp`、`new/`、`backup/`。
- 注释可以中文；**标识符用英文**，不许拼音命名。
- 平台相关代码集中在 `src/platform/`（阶段4 起），不许散落在业务代码里。
- 每个阶段的验收结果追加到 `ROADMAP.md` 的"验收记录"，写清楚**跑了什么、看到了什么**，不许只写"已完成"。

## R16 验收必须证明"走的是目标路径"

- 有回退路径的功能（如解析器 gumbo/lexbor、字体 fallback），验收只比对最终结果是不够的：**回退成功也会产出一样的结果**，这样的验收等于没验收。
- 必须让程序把实际走的分支打到日志（如 `[page] 解析器 = Lexbor（阶段2）`），并把这一行贴进验收记录。日志缺失视为验收未通过。

## R17 体积预算（15 MB 硬线）

- 单个 `webglance.exe` 的**上限是 15 MB**（2026-11-13 用户拍板；此前 3~5 MB 的旧口径作废）。
- 没超线就**继续往下做阶段**，不许为了省体积提前砍功能、提前关解析器回退路径、提前砍 SDL 子系统。
- 每次接入新依赖或新增较大模块（QuickJS、Clay、字形整形…），必须重新量一次体积并写进 `ARCHITECTURE.md` §6 的实测记录。
- **一旦超过 15 MB：立刻停下，把超出的数值与原因报给用户**，由用户决定放宽预算还是启动压缩方案；不许自行"顺手优化"、也不许悄悄超线继续做。

## R18 解析器契约（2026-11-13 用户拍板）

- **默认解析器是 Lexbor**（`src/main.c` 的 `parser = 1`）。任何页面默认都会执行内联 `<script>`，这是产品默认行为，不是可选项。
- **`--parser gumbo` 不执行脚本，是设计限制，不是缺陷。** 原因：gumbo 树由 litehtml 私有持有且不可变，JS 改不了它，该路径下 `p->lex == NULL`、JS 引擎根本不创建。它的定位是"布局/绘制对照 + 回退"，**不保证与 Lexbor 布局一致**（两者对畸形 HTML 的容错本来就不同）。谁把"gumbo 下点不动"当 bug 报上来，答案是这条规矩。
- **Lexbor 解析失败回退 gumbo 时，降级必须可见**：画面顶部画一条橙色提示条（"降级模式：Lexbor 解析失败，已回退 gumbo 解析器，脚本与事件不可用"），不能只在控制台留一行日志。否则使用者看到的是"能显示、点不动"，会误判成事件系统的 bug。
- 验证这条降级路径用 `WEBGLANCE_FORCE_FALLBACK=1`（仅调试用，强制走回退分支）；生产运行不要设这个环境变量。改降级相关代码必须用它截图验收（见 `build\fallback_banner.png`）。

## R19 局部重绘的等价性（2026-11-13 立）

- **局部重绘的结果必须与整屏重绘逐像素相同**，这是脏矩形唯一的验收口径。肉眼看"差不多"不算通过。
- 每次改动 `page_render_dirty`、脏区累积逻辑、滚动偏移、或任何绘制回调的坐标换算，都必须跑一次自检并记录结果：
  ```
  cd build
  .\webglance.exe --html ..\tests\events.html --selftest-dirty --width 900 --height 700
  ```
  期望输出 `与整屏重绘不一致 0 个`；不为 0 就是回归，先修再继续。
- **两层 clip 不许简化成一层**：ctx 裁剪栈用**视口坐标**，`document::draw()` 的 clip 用**文档坐标**。只留 ctx clip → litehtml 仍整屏遍历（省不了工作量）；只留 doc clip → 元素能画到脏区外（残影）。
- 滚动、resize、JS 改 DOM 后的整棵重建、窗口重新暴露，一律 `dirty_all` 整屏，不许为了省事给"局部"。

## R20 外壳与页面分层（2026-11-13 立，阶段5）

- **外壳（`ui_shell.*`）与页面层（`page.*`）互不认识**。外壳纯 C，不许 `#include` 任何 litehtml / DOM / JS 头；页面层不许知道有菜单条这回事。两棵树唯一的接触点是 `main.c` 里的三行顺序。
- **合成顺序不许反**：先 `page_invalidate_rect(外壳脏区)` → `page_render_dirty()` 让页面把被盖住那块重画干净 → 再 `ui_render()` 把外壳叠上去。反过来的症状是"菜单下面的页面内容是上一帧的残留"。
- **顶栏覆盖、不占布局**：顶栏 32px 直接盖在页面上，不改页面视口、不触发页面重排。页面仍然按窗口尺寸布局。这条保证"加外壳不会弄脏页面基线图"（`frame.png` 的 hash 从阶段1 到阶段5 一直是 `E4BD404D…2C0B3D`）。
- **点击不许依赖 Clay 的指针状态机**。实测 `CLAY_POINTER_DATA_RELEASED_THIS_FRAME` 晚一帧才报、且第一帧会凭空报一次。点击一律"按下记项、松开还在同一项才算"，用 `Clay_GetElementData(CLAY_IDI("MenuItem", i))` 记下来的矩形判定。
- **菜单开合按整窗记脏**。面板的高度/位置要等布局跑完才知道，与其做"帧末补脏区"的跨帧补偿（会让"渲染完就干净"的约定失效、脏区边界也不好对账），不如一次整屏。外壳的 hover / 状态文字仍然是局部脏区（顶栏那一条）。
- **外壳的 arena 和字体要抠**：`Clay_SetMaxElementCount(512)` + `Clay_SetMaxMeasureTextCacheWordCount(2048)`（默认 8192 会白占 5.5 MB）；字体只用 regular 并复用页面那份 `msyh.ttc`，不许为外壳另拉 `msyhbd.ttc`（16.10 MB）。
- 改外壳的命中/脏区/事件路由，必须跑 `--selftest-ui`（期望"结果：全部通过"，退出码 0），并核对 `--selftest-dirty` 仍 470 用例 0 不一致。

## R21 Clay 的三个语法坑（2026-11-13 立，血泪）

- **`CLAY_STRING` 只吃字面量**，没有 `CLAY_STRING_DYNAMIC`。动态文案要自己搓 `Clay_String{ .isStaticallyAllocated = false, .length, .chars }`，并且 `chars` 指向的缓冲必须活到 `Clay_EndLayout()` 之后（用静态数组，别用局部变量）。
- **`CLAY_ID` / `CLAY_ID_LOCAL` 只吃字面量**，不能拼运行时字符串。循环里生成的元素用 `CLAY_IDI("MenuItem", idx)`。
- **带逗号的宏不许直接塞进花括号初始化列表**：`.textColor = {dim ? CL_PANEL_DIM : CL_PANEL_TEXT, 255}` 展开后逗号把三元表达式变成了逗号运算符，颜色会被拆成 `{128, 33, 41, 255}`（看着像砖红色）。先把颜色算成 `Clay_Color` 变量，再放进声明里。

## R22 托盘与 SDL 消息循环隔离（2026-11-13 立，阶段5 收尾）

- **托盘必须自己一个线程 + 自己一个窗口过程**。`Shell_NotifyIcon` 的回调消息发给创建图标的那个 HWND，而 SDL3 的事件泵只转发它认识的消息，`WM_APP+n` 拿不到。不许把托盘硬塞进 SDL 的主循环，也不许去改 SDL 源码（R1）。
- **线程之间只走原子标志**：托盘线程写 `volatile LONG`（`InterlockedExchange`），主线程 `tray_poll()` 读并清零。不共享指针、不加锁、不回调进主线程（R12 的"事件循环只有一个"照旧成立——托盘线程没有自己的业务循环，只有 `GetMessage` 派发）。
- **显示/隐藏/退出都回到主线程做**：托盘只置标志，`SDL_ShowWindow / SDL_HideWindow / running = 0` 一律在 `main.c` 里执行。托盘线程不许直接调 SDL 或 `DestroyWindow`（那是 SDL 的窗口）。
- **窗口过程里必须先 `cbSize = sizeof(WNDCLASSEXW)`**：漏了 `RegisterClassExW` 直接返回 `ERROR_INVALID_PARAMETER(87)`，现象是"托盘自检 FAIL、日志里只有一行 RegisterClassEx 失败"（本轮真踩过）。
- **托盘要有自己的验收入口**：`--selftest-tray` 真注册一次再撤掉，退出码 0 才算通过。没有 explorer 的会话（部分远程/服务会话）注册不了，这时 `tray_init()` 必须降级成"没有托盘"继续跑，不许让窗口起不来。
- **弹菜单前必须自己抢前台**，否则"菜单看得见、点不动"：窗口隐藏或失焦时点菜单项，项会高亮但 `TrackPopupMenu` 返回 `cmd=0`（一项都没选中）。两个前提缺一不可——①托盘窗口必须"可见"：完全隐藏的窗口 `SetForegroundWindow` **一定失败**，所以它改成屏幕外 `-100,-100` 的 1x1 窗口 + `ShowWindow(SW_SHOWNOACTIVATE)`；②必须借前台线程的输入队列：`AttachThreadInput(my_tid, fg_tid, TRUE)` → `SetForegroundWindow` → `BringWindowToTop` → 解除 attach。日志只在**抢失败**时打一行，成功了不出声。
- **菜单锚点用 `GetCursorPos()`，失败才回落 `GetMessagePos()`**：托盘回调是 explorer 转发的，消息队列里的坐标可能是 `(0,0)`，实测菜单会整块弹到屏幕左上角。

## R23 布局前算不出来的位置：用"锚点校正重排"，别猜（2026-11-13 立，阶段5 收尾）

- 下拉面板要贴在"被点那一项"下面，但那一项在哪要等布局跑完才知道。**不许用上一帧位置硬凑**（首帧 / 换项 / resize 都会错位），也**不许做帧末跨帧补偿**（会让"渲染完就干净"失效，R20）。
- 正确做法：`ui_render` 里最多排两次版——先按当前锚点排一次，`Clay_GetElementData` 拿到本帧项矩形后，若锚点不一致就再排一次。十几个元素的布局很便宜，只在锚点变化时多跑一次。
- 锚点必须夹在窗口内（`panel_anchor_for()` 里 `x + panel_w > width - 4` 时往回夹），否则窄窗口下面板会被裁掉。
- 验收：`--selftest-ui` 必须断言"面板左边界 == 被点项左边界"，并且"换项后面板确实右移"（本轮 `文件 63 / 视图 105 / 关于 147`）。

## R24 输入归属按坐标现算，别靠"上一次 motion"（2026-11-13 立，统一测试）

- **滚轮归外壳还是归页面，必须由这个事件自带的坐标算**：`SDL_EVENT_MOUSE_WHEEL` 的 `e.wheel.mouse_x / mouse_y` 就是当前指针位置（`SDL_events.h:543-544`，已按 `scale_x / scale_y` 换算成窗口坐标），直接 `ui_hit_test(x, y)` 现算。
- **不许复用"上一次 motion 留下的 `over_ui`"**：程序化滚轮（`cu.scroll`、`SendInput`、自动化脚本）只发 wheel 不发 motion，指针压在顶栏/面板上也会把滚轮送去页面。症状是"滚轮压在面板上页面却滚了"，或者"第一次滚要先 hover 一下才有反应"——本轮真踩过。
- **`ui_hit_test()` 是只读判定**（内部复用 `ui_hit()`，**不改悬停状态**）。不许拿 `ui_pointer_move()` 去"顺手取坐标"，那会污染 hover 高亮和悬停脏区。
- **归属结算完就清零** `wheel_dy` 与"有坐标"标志，别把上一条事件的累积量带到下一条。

## R25 外壳只"报动作"，执行永远在主循环（2026-11-13 立，阶段6）

- 面板里的可点行（打开本地 HTML / 重新载入 / 退出）**只把"用户点了哪一项"记下来**，`ui_take_action()` 交出一个 `UI_ACTION_*`；真正读文件、建页面、退出进程一律由 `main.c` 执行。外壳不许 `#include` `page.h`，更不许自己调 `exit()`。
- **动作一次性**：`ui_take_action()` 读完即清零，不许一帧里对同一动作执行两次，也不许"没被取走就一直挂着"跨帧重复执行。
- **点完一行就收面板**，并且整窗脏——和菜单开合同一个口径（R20）。
- 行的命中沿用 R20 那条：按下记行号、松开还在同一行才算点了；行矩形来自 `Clay_GetElementData(CLAY_IDI("PanelRowItem", i))`，不许用 Clay 的 `RELEASED_THIS_FRAME`。
- 改面板行/动作，必须跑 `--selftest-ui`，断言"点每行各自只报对应的动作、且面板收起"。

## R26 关窗＝退到托盘；退出只有两条路（2026-11-13 立，阶段6）

- `SDL_EVENT_WINDOW_CLOSE_REQUESTED` → `SDL_HideWindow()`，**进程不许退**。真正退出只有：托盘菜单"退出 webglance"、`Ctrl+Q`（以及面板里的"退出"行，它和 `Ctrl+Q` 同一条路径）。
- **必须 `SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0")`**：SDL3 默认在"最后一个窗口关闭"时补发 `SDL_EVENT_QUIT`，隐藏窗口也算，症状是"点了 X 窗口没了、进程也退了、托盘图标一起消失"。本轮真踩过（日志里有 `关窗请求 → 隐藏到托盘`，进程却已经没了）。
- 快捷键只在窗口有焦点时有效（`SDL_EVENT_KEY_DOWN` 走窗口事件）；窗口隐藏后想退出只能用托盘。
- 关窗/唤回的复验要连同**进程仍在**一起看（`Get-Process webglance` 有 PID），只截一张"窗口不见了"的图证明不了退到托盘。

## R27 窗口标题的来源与限制（2026-11-13 立，阶段6）

- 标题来自**扫 HTML 源码里的 `<title>`**（`page_litehtml.cpp` 的 `extract_title()`），不借 DOM：Lexbor 与 gumbo 两条路径的树不一样，扫源码对两条路径都一样准，也不用把 DOM 指针借出来。
- **`<title>` 缺失时回落 `--title`，再回落 `"webglance"`**：页面没写标题不是错误，别拿空串去 `SDL_SetWindowTitle`（会变成标题栏空白）。
- ~~**已知限制：JS 后来改 `document.title` 不会跟随**~~ → **阶段15 已解除**：`document.title` 有了读写访问器（真源改成 DOM 里的 `<title>`，写走 `lexbor_node_set_text` 原地改），
  经 `js_host.set_title` 落到 `page::title`，主循环每帧比一次再 `SDL_SetWindowTitle`。细节见 R43。
  仍然**保留**的边界：`<title>` 缺失时 `document.title` 读回空串，写只落到标题缓存（本工程没有 createElement，不为它单开建节点路径）。
- 载入/重载/打开新文件之后必须重新 `apply_window_title()`——标题是页面属性，不是启动参数。

## R28 定时器归主循环推进，引擎自己不开循环（2026-11-13 立，阶段7）

- `setTimeout` / `requestAnimationFrame` **由 `main.c` 每帧调一次 `page_tick(page, SDL_GetTicks())` 推进**，JS 引擎里没有线程、没有自己的循环（R12「事件循环只有一个」照旧）。
- **同一帧里注册的定时器不许在本帧执行**：`js_timer` 带 `born_tick`，`js_tick` 开头 `tick_id++`，`take_due_timer()` 跳过 `born_tick == tick_id` 的项。没有这条，`requestAnimationFrame` 回调里再调 `requestAnimationFrame` 会自激——`due == now_rel`，while 循环一帧内反复取到同一个任务，实测 3 秒把 rAF 帧数刷到 8128、`setTimeout` 计数卡在 0（64/帧的预算全被 rAF 吃干）。
- **每帧执行上限 64 个回调**，rAF 优先于 setTimeout。预算用完就留到下一帧，不许一帧跑光（卡 UI）。
- `take_due_timer()` **取出即摘**，回调里再注册新定时器不会迭代器失效；`clearTimeout` / `cancelAnimationFrame` 只标记 `dead`，不立刻从队列删。
- 时钟基准取**首次 `js_tick` 的时刻**（`clock_base`），用相对毫秒；不许直接用 `SDL_GetTicks()` 的绝对值算 `due`（上电以来毫秒数会让 32 位比较溢出）。

## R29 重建只在 DOM 真的变了的时候发生（2026-11-13 立，阶段7）

- **只有 JS 改了 DOM（`js_take_dirty()` 为真）才整棵重建 litehtml 树**。滚动位置不是 DOM 变更，`element_set_scroll_top` 里**不许置 `g_dirty`**——置了就会每次滚动都重建整棵树，滚动直接掉帧（本轮踩过，注释已写在源码里）。
- **`rebuild_if_dirty()` 的顺序是"先 `render(width)`、再夹 `scroll_y`、最后同步 `cont->scroll_y`"**。刚建出来的 `document` 高度还是 0，先夹会把 `max_scroll` 算成 0，JS 刚设的 `scrollTop=400` 被打回 0（`--selftest-js` 里表现为"C 读页面滚动是 0、JS 读回是 400"）。滚动不影响布局，所以 render 之后再夹不用重排。
- `scroll` 事件派发要有 `scroll_depth < 2` 的递归保护：JS 在 scroll 回调里再改 `scrollTop` 时只挡一层，两个处理函数不许互相触发到爆栈。

## R30 页面重绘会盖掉外壳；重建会清掉悬停（2026-11-13 立，阶段7）

- **页面一重绘，外壳必须跟着重画**：`page_render_dirty()` 返回"画过"（`rc == 0`）时，`main.c` 必须把 `ui_need` 置 1 让 `ui_render()` 重跑一遍。合成顺序是页面垫底、外壳在上（R20），但页面整屏重绘会把顶栏和面板那几块像素一起涂掉，而外壳的脏标记早被 `ui_take_dirty()` 消费光了。症状：页面里有定时器在改 DOM 时，**面板点开一闪就没、看起来像"点不动"**（js_gap.html 每 250ms 改一次 DOM，实测就是这样）。
- **DOM 重建后必须按"最后的指针位置"重判一次悬停**：`page` 记 `last_mx/last_my/has_mouse`，`rebuild_if_dirty()` 里重建完调一次 `on_mouse_over(x, y+scroll_y, …)` 并重算 `over_node`。litehtml 的悬停状态挂在渲染树上，重建即清空；指针不动、没有新的 motion 事件，`:hover` 与手型光标就一直是死的。症状：**鼠标压在按钮上不变色、光标不变手型，但点击是好的**（本轮踩过）。
- 验收口径：`--selftest-js`（16 项）+ `--selftest-ui`（33 项）+ `--selftest-dirty`（470 用例 0 不一致）必须全过，并且窗口态要用 `tests\js_gap.html` 亲手点一遍（悬停变色 / 点击滚动 / 滚轮投 JS / removeEventListener / 顶栏面板）。

## R31 重建之后按快照 diff 只重画变了的盒子（2026-11-13 立，阶段8）

- **重建仍是整棵树**（litehtml 看不见 JS 改的 DOM，R29 照旧），但**重绘不许再整屏**：`rebuild_if_dirty()` 拿"上一次渲染后拍的快照"与"这次渲染后的新树"做 diff，只把变了的盒子的并集标脏；无变化时连重绘都省。
- **快照只能在 `render()` 之后拍**，不许在重建前拍。重建前 JS 已经把 DOM 改完了，新旧两侧的指纹都是"新"的，diff 恒为 0。第一版就是这么把自己绕进去的：点击后按钮底色明明变了，脏区算成"没变化"，`--selftest-dirty` 报 996 像素不一致。
- 指纹 `lexbor_node_signature()` 只混"该元素所有属性（名+值）+ **直属**文本子节点"。**不许把后代文本混进来**——混了的话改一个字就让所有祖先都进"变了"名单，脏区一路扩到整页。
- 盒子的绘制范围取**子树并集**（`grow_with_descendants`），不是元素自己的 `get_placement()`：定宽盒子里没换行的长文本会把字形画到自己盒子外面（events.html 实测漏 996 px）。
- **脏区四周各留 2 px**：文字的降部与抗锯齿会超出盒子一两个像素（events.html 的按钮下沿实测在脏区外多出 1 行 2 个像素）。
- 并集面积超过视口 60% 就**退回 `dirty_all`**：这种"页面整体重排"本来就没有局部可画，几十个小盒子的并集不比一次整屏便宜。
- diff 拿 **Lexbor 节点指针当 key**（两次重建之间指针不变），所以 `p->map` 必须每轮继续维护；`element_set_text` 与各属性 setter 要**先比再写**（值相同不写、不置脏），否则重建白跑一趟还是"没变化"。
- 日志必须限流：`DOM 重建 #N` 前 3 次逐条、之后每 64 次一条；`重绘 #N` 同理。阶段7 的"每次都一行"在定时器页上会刷到 1839 行。
- 验收：`--selftest-dirty` **473 用例 0 不一致**，`events.html` 与 `js_gap.html` 两个页面都要跑（`--width 900 --height 700` 是固定口径）。

## R32 读节点文本一律走 `lexbor_node_text()`，不许用 `lxb_dom_node_text_content()`（2026-11-13 立，阶段8 收尾）

- **`lxb_dom_node_text_content()` 不是零成本读取**：它在**文档自己的池**里新建一个文本节点、把子树文本拷进去、再返回指针（`deps/lexbor/source/lexbor/dom/interfaces/node.c` 元素分支与文本分支都是 `lxb_dom_document_create_text`）。这块内存归 DOM 所有，只有整份 Lexbor 文档销毁才回收。本项目的 DOM 要活到页面关闭（脚本与事件全靠它），于是**每读一次文本就漏一块**；叠在"每次改 DOM 就整棵重建"上，就是 `js_gap.html` 那种 +4 MB / 12 秒的线性增长。
- 一律改用 `mini_ele::lexbor_node_text(node, std::string&)`（`src\lexbor_bridge.cpp`）：文本/CDATA 节点直读 `lxb_dom_interface_character_data(node)->data.data/length`，元素节点递归收子树文本，**全程零分配**（只有 `out` 这一个是调用方自己的字符串）。
- 需要"文本长度"或"文本是否变了"的地方（`element_set_text` 先比再写、`lexbor_node_signature` 的指纹）也一样走它，别为了省一次拷贝回头去调 `text_content`——签字函数每帧都在跑，那里漏得最快。
- 症状对照：**纯 div 页面重建不涨内存，带文本的页面一路涨**；`--bench-only` 的增长量随元素数与文本长度线性。以后看到这种曲线，先查文本读取。
- 验收口径：`--bench-only 3000` 应在"前 200 次预热"之后平住（约 53~54 MB），`--churn 1200` 的 RSS 应在 55~56 MB 波动、无趋势；PiP 真窗口 220 秒工作集不许涨过 1 MB。


## R33 滚轮先问容器、再问整页；正数才是向下滚（2026-11-13 立，阶段9）

- **顺序不许反**：`page_wheel` 里先 `doc->on_scroll(...)`，返回非空就只脏"被滚容器"的盒子、不再调 `page_scroll`；返回空才落到整页滚动。反过来先滚整页，容器就永远轮不到——指针压在盒子里、页面却在动，这是最容易被当成"litehtml 不支持容器滚动"的假象。
- **符号**：`main` 主循环里 `wheel_dy += -(int)e.wheel.y * 60`，所以外壳内部一律 **正数 = 向下滚**，与 `page_scroll()` 的方向一致；传给 `document::on_scroll()` 的 `dy` 也是这个口径。在 `scroll_top = 0` 处传负数会被 `std::clamp` 夹住、`is_v_scrollable()` 返回 false，日志表现是"容器吃掉 N 次"但 `[page] 容器滚动` 一行都不打——**"什么都没滚"也会被算成"容器吃掉了"**，自检必须另记"容器没动"的次数。
- **坐标两套**：`on_scroll` 的 `x, y` 是**文档坐标**（`y + p->scroll_y`），`client_x, client_y` 是视口坐标；返回的 `scroll_box` 是文档坐标，并脏区前要 `y - p->scroll_y` 转回视口。
- **脏区**：容器盒子四周各 +2 px（与 R31 同口径），面积超过视口 60% 退 `dirty_all`；滚动后容器内元素整体位移，`p->over_node` 必须清掉（悬停要高亮到新位置下的元素）。
- **整棵重建不丢位置？只对 litehtml 自己的路子成立**：`rebuild_render_tree()` 里 `save_scroll_views` / `restore_scroll_views` 会按元素把 `scroll_view` 还回去，但那两个函数是 `document` 的私有实现，只活在它自己的重建流程里。本外壳走的是"Lexbor 常驻 DOM → 新建一棵 `document`"，**那条路不搬任何滚动位置**（阶段10 实测：监听器里改一个字就弹回顶部）。所以本项目的重建前必须自己搬，见 R34。
- **链式**：容器到底/到顶后 `on_scroll` 返回空，多出来的量自然交给整页——这与浏览器一致，是特性不是 bug；窗口态实测容器吃满后页面从 `0 px` 继续滚到 `1260 px`。

## R34 容器滚动的 JS 侧：事件不冒泡、写值先读再算增量、重建必须搬滚动位置（2026-11-13 立，阶段10）

- **`scroll` 不冒泡**：元素滚动的 `scroll` 事件只投给元素自己（`js_dispatch_scroll` 用 `dispatch_event(..., bubbles=false)`）。冒到 `document` 会让"监听整页滚动"的代码（吸顶头、滚动进度条）误判成整页在滚。整页滚动仍然是投给 `lexbor_document_node()`，那是**唯一**会让 document 收到 `scroll` 的路径。
- **拿元素不能靠 `document::on_scroll`**：它只返回 `scroll_box`、不返回元素，没节点就派发不了事件。改为 `root_render()->get_element_by_point(x, y + scroll_y, x, y, [delta]{ return ri->is_v_scrollable(delta); })` 取 `element::ptr`，再 `v_scroll(delta)` 看 `moved` 是否为 0——命中规则与 `on_scroll` 完全一致。
- **`element::v_scroll(0)` 不是读接口**：它返回"实际移动了多少"，传 0 恒返回 0。读当前位置必须走 `render_item::get_scroll_top/left()`（`scroll_view` 也只有相对滚动的 `v_scroll/h_scroll`，没有 setter）。
- **写绝对值 = 读 + 算增量**：`delta = value - cur`，再交给 `v_scroll/h_scroll` 让 litehtml 自己 clamp；`moved == 0` 说明到边界或这个元素根本不是 overflow 容器，按浏览器语义**静默夹取**（前 3 次打一条提示，别刷屏），并且**不派发 scroll**（值没变就没有事件）。
- **节点反查要精确**：`lexbor_element_for_node()` 只做等值匹配、不往父节点兜。兜到父节点会把"容器滚"算成"整页滚"。
- **重建必须搬容器滚动位置**：`scroll_state_save()` 在 `lexbor_build_document()` 之前遍历旧 `p->map` 记下非零 `(node, top, left)`；`scroll_state_restore()` 在新树 `render()` 之后、diff 之前按节点 `v_scroll/h_scroll` 搬回。节点指针跨重建不变（DOM 常驻），这就是钥匙。不做这一步的症状是"滚动条一碰就回弹"。
- **容器滚完要重拍快照**：`after_elem_scroll()` 标完脏区就 `snap_take()`。不重拍的话，下一次重建的 diff 会拿滚动前的旧坐标做基线，报"20 个盒子全动了"退成整屏重绘（阶段10 实测 `变化 21 / 864x1201`，修完是 `变化 1 / 864x17`）。
- **深度挡一层**：`scroll_depth < 2` 才派发/重建，防止监听器里再滚同一个容器把自己转进去。
- **自检的定时器基准**：新建页面后第一个 `page_tick` 的绝对时间会成为定时器基准，自检必须先 `page_tick(p, 0.0)` 钉住；否则 300 ms 定时器在 350 / 600 都不到期。
- **`extern "C"` 段内不许写 `extern "C" static int f();`**（本身非法）。阶段 10 的辅助函数定义在 `rebuild_if_dirty()` 之后（同段内），`page_create` 更早就用的钩子则在 `extern "C" {` 紧跟处声明。

## R35 元素几何：极限往返取上界、magic 排最后、脚本前必须先布局（2026-11-13 立，阶段11）

- **`scrollHeight` 不许猜，要问 clamp 本人**：`scroll_view::get_max_v_scroll/h_scroll` 存在但 `m_scroll_view` 是 `protected`、`render_item` 没 getter（R1 不许改库源码）。做法是"`v_scroll(1<<24)` 读回实际移动量 → 按相反方向 `v_scroll(-moved)` 滚回来"：两次调用严格互逆（`m_top` 精确回到原值），不标脏、不发事件、不拍快照。这样得到的上界与 litehtml 的 clamp **同源**，`scrollTop + clientHeight == scrollHeight` 在到底处必然成立。**不要**改成"遍历子节点求最大 bottom"——那是再造一套布局，随时会和 litehtml 的口径分歧。
- **取值顺序**：`clientWidth/Height` 与 `offsetWidth/Height` 都取 `render_item::pos()`（就是 `m_pos`，也是该元素 `scroll_view` 的视口）；`offsetLeft/Top` 取 `get_placement()`（文档坐标）。`overflow:hidden/visible` 没有 `scroll_view`，`scrollHeight` 只能交回盒子高度（已知近似，注释里标了）。
- **`JSCFunctionMagic` 的 `magic` 是最后一个参数**：`quickjs.h:468` 的 typedef 是 `(ctx, this_val, argc, argv, magic)`。按"第三个参数"写会拿到 `argc`，症状是**所有用 magic 选的字段都返回同一个值**（阶段11 实测：全变 200 / 全变 400）。注册时 `JS_NewCFunctionMagic(..., cproto, magic)`，函数签名照 typedef 抄。
- **有脚本的页面必须先 `render()` 再跑脚本**：浏览器里布局对 JS 是同步可见的，本外壳原来是"脚本先跑、最后 render"，内联脚本读几何全是 0（`tests\geometry.html` 第一版帧上就写着 `scrollHeight 0 px`）。`page_create` 现在在 `js_engine_create` 之后、`js_run_document_scripts` 之前布局一次。代价是打开文件多一次布局（一次性、非每帧），四张基线图逐字节未变可作证明。
- **文档滚动元素不进宿主钩子**：`documentElement / body` 的 `client*` 取引擎里的视口尺寸、`scrollHeight = 视口高 + host->scroll_max`、`scrollWidth` = 视口宽（整页无横向滚动）、`offsetLeft/Top` 恒 0——全在 JS 层算，`elem_metric` 只管普通元素（拿不到布局返回 -1，JS 按 0 交回）。
- **几何是"最近一次布局"的快照**：脚本改 DOM 后、重建之前读到的仍是旧值（本外壳不做事后重排）。要读新布局之前，先让重建发生（例如在 `setTimeout(…, 0)` 里读，或干脆等下一帧）。


## R36 键盘：翻译在外壳层、外壳优先且成对吞、注入的方向键其实是小键盘（2026-11-13 立，阶段12 第一片）

- **翻译在 `main.c`，页面层只认 DOM 名字**：`SDL_Keycode → key/keyCode` 的活由 `dom_key_name()` / `dom_key_from_sdl()` 干，`page_key()` 收的是 `"a"`、`"ArrowLeft"`、`"F3"` 这样的字符串。JS 侧一律不碰 SDL 类型——这条边界和鼠标那边（`page_mouse_*`）必须一样，否则以后换窗口后端会连累页面层。
- **SDL3 里字母数字的 keycode 就是 ASCII**（`SDLK_A == 'a'`），不要为 26 个字母再抄一张表；`keyCode` 给浏览器那套老编号（字母 65~90、数字 48~57、F1 = 112）。特殊键按 switch 列：Enter 13 / Esc 27 / Backspace 8 / Tab 9 / 空格 32 / Delete 46 / 方向 37~40 / Home 36 / End 35 / PageUp 33 / PageDown 34 / Insert 45 / Shift 16 / Control 17 / Alt 18。
- **翻不出来先信 scancode，别急着打 `Unidentified`**：`dom_key_from_sdl()` 在 keycode 翻不出时按 `SDL_SCANCODE_*` 再翻一次。**实测教训**：CU 的 `cu.press("down")` 送进来的是 `SDLK_KP_2`（`keycode 0x4000005a, scancode 90`）、`up` 是 `SDLK_KP_8`——SDL 如实报告小键盘数字，不是方向键。所以 ① 小键盘 0~9 必须映射成 `"0"`~`"9"`（浏览器同语义）；② 方向键的映射**没法用注入验证**，别再拿"注入按方向键报 Unidentified"当 bug 查。
- **外壳快捷键先于页面，而且 keydown/keyup 要成对吞**：F5 / Ctrl+O / Ctrl+Q 先判定、`handled` 掉，页面的 `preventDefault` 拦不住它们（与浏览器同侧）。被吞的 keycode 记进 `g_swallow[]`，keyup 时按值消掉——漏这一步的症状是页面收到**没有 keydown 的 keyup**（实测按 F5 后历史里留着 `↑F5`），任何"按键成对"的 JS 逻辑（按住加速、方向键连发）都会错乱。
- **没有焦点链之前，事件目标恒为 `document`**：`page::focus_node` 为空就投 `lexbor_document_node()`，所以挂在元素上的 `keydown` 监听器**一次都不会触发**。这是语义不是 bug，自检把它固定成断言（`#el` 保持 `el0`）；`[js] 已注册监听器 2 个` 证明监听器确实注册上了，断言不是空转。焦点链接上之后只写 `focus_node`，`page_key` 签名后来还是改了：阶段12 第二片为了让 Tab 知道自己有没有被 `preventDefault`，加了第 7 个形参 `int *prevented`（老调用点全部传 `NULL`）。
- **`dispatch_event()` 的新形参必须带默认值**：`const js_key_event *key = nullptr`，不传就是老路径。五张基线图逐字节未变是这条的证明；要是把它改成必填，所有鼠标/滚动调用点都会跟着改，一点好处也没有。
- **`preventDefault()` 暂时只是"记一笔"**：本外壳现在没有键盘默认行为（不插字、不移焦点、不提交表单），所以它的返回值没有可拦的东西。等 `input` / 焦点链落地后它才真正生效——别在这之前拿"调了 preventDefault 但页面行为没变"当缺陷报。


## R37 —— 焦点链（阶段12 第二片）

- **焦点状态只有一个**：`page::focus_node`。不要另存一份到 JS 层、也不要缓存在事件对象里；`activeElement` 必须每次问 `get_focus()`。
- **换焦点 = 指针先改、再派事件**：旧 `blur` → 新 `focus`，**都不冒泡**。顺序反了（先派事件再改指针）会让 `blur` 里读到的 `activeElement` 还是自己。
- **重入只改指针、不发事件**：`g_focus_depth` 非 0 时 `page_focus_set` 直接返回。不要在 `focus` 监听器里指望"又能收到一次 focus"。
- **Tab 的默认行为在 `page_key` 里**，不在 `main.c`：自检路径与窗口路径必须共用同一段逻辑（阶段9 的 `-120` 事故就是两条路径不一致）。
- **Tab 事件目标 = 按下之前的焦点元素**：浏览器如此（焦点在 keydown 派发完才挪），窗口读数里"keydown 目标 a、随后 activeElement b"是正确现象，不是 bug。
- **`element.blur()` 只对焦点元素有效**：对非焦点元素调它是空操作，别把它写成"随便清空焦点"。
- **包装对象必须有身份缓存**：`wrap_element()` 不许每次新建。删节点后（现在 JS 还没有 appendChild/removeChild，但将来会有）要保证缓存不留下悬空指针——现在的做法是"只缓存 parent 非空 + 每次 DOM 重建整批清"。
- **不做的事别当缺陷报**：没有 focus 环（引擎不画）、没有 `focusin/focusout`、不做 `tabindex` 正数排序、不跳过不可见元素、`:focus` 伪类不可用——这些都是本阶段明确划出去的。

---

## R38 —— 输入框的值与光标（阶段12 第三片）

- **值的真源只有 DOM**：`<input>` 的那个文本子节点。`element.value` 读写它，引擎里**不许**再存一份字符串副本（`edit_value` 只是进入编辑时的快照，用来判"值变过没有"，不参与读写）。
- **改文本要原地改，不许新建节点**：`lexbor_node_set_text()` 用 `lxb_dom_character_data_replace` 改 `data`；只有"没有文本子节点"时才 `create_text_node + append_child`（判 `LXB_DOM_EXCEPTION_OK`）。新建节点会重演阶段 8 的文档池膨胀。
- **`<input value>` 的初值在建树前搬进文本子节点**：`page_create` 里 `lexbor_init_input_values()`。不搬的话 litehtml 排的是空盒子，光标前缀量不出宽度。
- **光标是引擎补画的一条 2px 线，不闪**：`edit_caret` 只存**字节下标**，x/y 在绘制时用 `content box + text_width(前缀)` 现算。不闪的原因：闪烁要 500ms 定时器驱动重画，与"空闲不重绘"冲突（留给阶段 15）。
- **离开输入框必须把旧框标脏**：`edit_end()` 里先 `dirty_edit_box(p)` 再清 `edit_node`。否则 Tab 走后那条光标线留在屏幕上（窗口态实测撞到）。
- **程序化赋值不派 `input`**：`element.value = x` 只改 DOM + 标脏；`input` 只由真实按键动作发。浏览器也这样。
- **`change` 在离开且值变过时发一次，且在 `blur` 之前**：顺序错了，页面在 `change` 里读 `activeElement` 会读到新元素。
- **打字只认单字节 ASCII（`0x20..0x7E`）**，带 Ctrl/Alt/Meta 的组合不插字；下标按**字节**算。做 IME/Unicode 时这里要改成码点下标，别拿现在的实现当"已经支持中文"。
- **验收工具限制（别再绕第二次）**：`cu.type()` 是 Unicode 注入，SDL 只收 `TEXT_INPUT`、**收不到 `KEY_DOWN`**，测输入框必须用 `cu.press`；`cu.press("left"/"right"/"down"/"up")` 注入的是**小键盘**键（`SDLK_KP_4` 等），NumLock 开就是数字，本环境 `cu.press("numlock")` 不支持——**方向键在窗口态无法用 CU 验证**，只靠 `--selftest-js`。
- **小键盘的 range 判断是雷**：`SDLK_KP_1..KP_9` 是 `0x59~0x61`、`SDLK_KP_0` 是 `0x62`，**倒序**，`k >= SDLK_KP_0 && k <= SDLK_KP_9` 会把 1~9 全漏掉。小键盘一律走 `dom_key_from_keypad()` 的显式表，并按 `SDL_KMOD_NUM` 区分数字/方向键。

---

## R39 —— localStorage：格式归 JS 层、落盘归页面层（2026-11-13 立，阶段13 第一片）

- **`js_host` 只给"整份读 / 整份写"两个钩子**（`storage_read` / `storage_write`），**不许**往下漏 `getItem/setItem/removeItem/key`。键值对语义（缺失返回 `null`、非串转串、`key(n)` 顺序、`length`）只属于 JS 层；漏到页面层就会有两份语义，改一处忘一处。
- **序列化格式只写在 `js_dom.cpp` 的 `storage_*` 一段**，`storage_win.cpp` 不许知道"文件里是 k:/v: 行"这件事。换存储位置（改目录、换容器）只能改 `storage_win.cpp` 一个文件。
- **`key(n)` 按字典序，不是插入序**。内部是 `std::map`；浏览器是插入序，本工程**刻意不模仿**，写页面脚本时别假设"先 set 的排在前面"。
- **每次改动整份写盘**，不做防抖、不做增量。防抖要为"进程被杀前最后一次写"再设计一套 flush；库通常几十字节到几 KB，整份写更便宜。真要优化，先量再说。
- **写盘必须"临时文件 + 原子改名"**，不许直接覆盖库文件。崩在写一半时旧库要还在（窗口态/断电都可能撞到）。
- **上限 64 KB 按"序列化之后的总字节数"算，超了整条失败**，值不写入、不截一半。截一半会让页面读到一个"看起来合法、内容缺了一截"的值，比失败更难查。
- **坏文件不许让页面打不开**：文件头不认识 → 当空库；某行转义坏了 → 跳过该行；都只打一行日志。
- **`windows.h` 不许进 `page_litehtml.cpp`**：`mouse_event`（Win32 注入 API）与 `litehtml::mouse_event` 同名、`far`/`near`/`interface` 是空宏，`#undef` 只治标。Win32 依赖一律关进 `storage_win.cpp` 这种小 TU。
- **`%LOCALAPPDATA%\webglance\storage\<hash>.dat` 里 `<hash>` 是 `base_dir` 的 FNV-1a 64 位**：同目录页面共用一个库（不是浏览器那种"一个文件一个 origin"）。这是产品口径，不是实现细节——改它会**让所有页面已有的数据失联**，改之前想清楚迁移。
- **自检必须要"跨页面实例"那一条**：只在一个引擎里读回自己的值，证明不了落盘（可能只是读到了内存）。`k_storage_page2` 换一个 `page_create` 读同一个库，才是真证据。
- **写自检脚本时别让 C 和 JS 两层转义互踩**：C 字符串里的 `\n` 会先变成真换行，JS 那头就成了跨行未闭合字符串（`SyntaxError: unexpected end of string`）。要换行/反斜杠时用 `String.fromCharCode(10)` / `String.fromCharCode(92)` 拼。


---

## R40 —— fetch 是同步的，用它有边界（2026-11-14 立，阶段13 第二片）

- **`fetch()` 在调用里就把请求做完**，返回的是"已结算"的 Promise。这不是实现偷懒，是不开线程（R12）的代价。写页面时按"它会顿一下"来用。
- **不许在 `requestAnimationFrame` / `setTimeout` 循环里直接 fetch**。每帧一个同步请求 = 每帧卡一次网络；要轮询就用 `setTimeout` 串起来，并且**永远给 `timeoutMs`**（默认 10 秒，上限 60 秒）。
- **Promise 回调必须显式 drain**：`js_run_document_scripts` 与 `js_tick` 末尾各有一次 `JS_ExecutePendingJob` 循环（每帧 64 个上限）。新增任何"会 resolve Promise"的能力时，**不要再发明第二套 drain 入口**，就用这两个位置。
- **响应头解析不能"跳过第一行"**：只有首行以 `HTTP/` 开头才是状态行；本地文件响应没有状态行，跳过就把唯一的头吃掉了。
- **代理必须跟 WinINET/PAC**（`WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY`），不要用 `DEFAULT_PROXY` 打底。`DEFAULT_PROXY` 读 `netsh winhttp` 的机器级代理，和浏览器设置不是一回事；用错的表现是"TCP 能通、fetch 报 12029"。
- **请求体按字节发**（UTF-8 原样）。转成宽字符是发 UTF-16 字节流，服务器收到的东西全错；只有**头**需要宽字符。
- **`fetch` 依赖 `base_dir`**：相对路径与 `file:///x.json` 都按"HTML 所在目录"解析，`load_page()` 必须填 `opts.base_dir`（这一片补上的；顺带修了相对图片一直解析不出来的老问题）。
- **响应体上限 8 MB**：超了整个请求失败，不截断。本地文件同样是 8 MB。
- **别把 `fetch` 当浏览器完整的 fetch 用**：没有 AbortController、没有流式 body、没有 FormData/Blob、没有 cookie、没有缓存、没有重试。写页面时按这个范围来设计，不要指望它"以后会有"。
- **网络只走 `net_win.cpp`**：`windows.h` / `winhttp.h` 不进 `page_litehtml.cpp`（见 R39）；新增网络能力也放进那个 TU。

## R41 —— storage 事件的两条通路与四个不变量（2026-11-14 立，阶段13 第三片）

- **改库的那一方自己不收事件**。进程内广播第一件事是跳过 `src`；跨进程对差只对"值真的变了"的键派发。给谁补通路都别把这条弄丢，否则页面自己写一次就收到自己一条，脚本里的"对方改了 → 我刷新"逻辑会自激。
- **写完库必须立刻记"代"**（`storage_persist` 末尾重读 `storage_stamp`）。漏了这一步，下一次轮询会把自己的写当成"外面改的"：白派一轮事件，还把刚写的值再覆盖一遍（多进程下会来回跳）。
- **跨进程对差要"先算差、再应用"**。事件回调里可能写库，边遍历 map 边 `erase` 会踩迭代器（这是段错误的典型来源，不是"偶发"）。
- **派发给谁，就把 `g_engine` 临时切成谁**。`wrap_element`（包装对象缓存）、`listeners`、`doc_root_node()` 全都跟着这个全局指针；不切会把接收方的包装对象建到写方的缓存里，后面 `===` 判断和文本读取都会错位。
- **`storage_busy` 不许去掉**：监听器里再写库时不递归派发，等这一轮结束再算。去掉会出现"两个页面互相写 → 栈溢出"。
- **sessionStorage 不落盘、不跨页面、不派事件**。它每个引擎一份（一个窗口 = 一个标签页）。自检里"第二个页面实例读不到"是**正确行为**，别当 bug 去修。
- **两个库共用 64 KB 口径**：sessionStorage 也按"序列化字节"算，超限整条失败（静默 + stderr），不发明第二套配额。
- **`window.addEventListener` 是文档节点的别名**（本工程没有 Window 对象）。脚本里 `window.addEventListener('storage', fn)` 能用；但不要以为"window 与 document 是两套监听器"——它们是同一张表。
- **`clear()` 只发一条 `key = null` 的事件**（不是逐键刷屏）。这条和浏览器不同，写页面时按本工程的语义来。
- **`storage` 只走两个钩子**：`host.storage_ident`（同库身份）与 `host.storage_stamp`（代）。页面层不许把库路径塞进 JS 层；新增"同库判断"能力也只能加在 host 上。
## R42 —— canvas 2D 的边界与五个必踩坑（2026-11-14 立，阶段14）

- **R1 在这里仍然成立**：`deps\canvas_ity\canvas_ity.hpp` 是逐字节拷贝的上游单头，只 include、不改。
  想改光栅行为就先问"是不是该在 `canvas_host.cpp` 里适配"。这个头文件里塞了实现，改一行等于维护一个私有分支。
- **`CANVAS_ITY_IMPLEMENTATION` 只能在一个 TU 开**（`canvas_host.cpp`）。`js_dom.cpp` include 同一头但**不开宏**。
  两边都开 = `duplicate symbol`；两边都不开 = 一片 `undefined reference`。
- **`<canvas>` 必须 `display:block` + CSS 尺寸**。litehtml 没有 canvas 元素类，它退化成 inline 块盒：
  只写 `width/height` 属性、或只写 inline `style` 都不足以撑出盒子，结果是 0×0、贴图直接跳过
  （自检页第一版就是这么全零的）。写演示页时先给 `canvas { display:block; width:…; height:… }`。
- **元素的位置一律用 `get_placement()`，不要用 `render_item::pos()`**。`pos()` 对"没有内部盒子"的元素
  交回**上一个盒子的位置**（三块画布都拿到 `1,23`，全叠在一起）。`get_placement()` 是绝对文档坐标，
  和元素几何 API 的 `offsetLeft/offsetTop` 同源。
- **画 canvas 不许置 `g_dirty`**。那面旗子等于"整棵重建渲染树 + 全量快照 diff"；60 fps 的动画页
  会因为这一个赋值直接卡死。canvas 只走 `host->invalidate_node` → `dirty_union_view(盒子)`。
- **`page_tick` 里"重建返回 0"不等于"这一帧没事"**。canvas 脏区也会置 `p->dirty`，而
  `rebuild_if_dirty` 在 DOM 没变时返回 0。必须再判 `p->canvas_pending`，否则动画永远停在第一帧
  （这条是阶段14 最贵的 bug，症状是"截图两帧一样、日志里一次重绘都没有"）。
- **`canvas_pending` 要在两处 tail 都清**（`page_render` 与 `page_render_dirty` 两个分支），
  漏一处就是"多画一帧、下一帧空转"。
- **字体必须在 `getContext` 时当场落地**（`canvas_set_font_size(e, 10)`）。canvas_ity 没有内置字体，
  不设字体时 `measureText` 恒 0、`fillText` 什么都不画——看起来像"文字 API 坏了"，其实是默认状态没初始化。
- **字体候选表要中文优先**（`Deng.ttf` → `simhei.ttf` → `.ttc` → `segoeui/arial` 兜底）。
  按"英数好看"排在前面的结果是 canvas 里中文全是豆腐块。canvas_ity 只吃单 TTF 的 `glyf`，
  `ttc` 集合与字重都不支持。
- **像素字节序别再颠倒一次**：帧缓冲是 `0xAABBGGRR`（低字节是 R），`#E74C3C` 在帧缓冲里是
  `0x003C4CE7`。canvas 位图本身是 R,G,B,A 顺序的字节流，`render_blit_rgba` 负责换算——
  在 JS 侧读回 `231/76/60` 才是对的。
- **`getImageData` 是普通数组**，不是 `Uint8ClampedArray`；`drawImage` 的源只能是另一个 `<canvas>` 元素
  （没有 `Image`）。`create*Gradient` 一律返回 `null` + 一行 stderr，写页面时按这个范围设计。
## R43 —— 标题跟随与滚动位置恢复（2026-11-14 立，阶段15）

- **标题的真源是 DOM 里的 `<title>`，不是源码**。阶段6 的 `extract_title()` 只在载入时扫一遍，
  JS 后来改了就不同步（R27）。现在 `document.title` 有读写访问器：
  读 = `lexbor_node_text` + 去首尾空白；写 = `lexbor_node_set_text` **原地改文本子节点**。
- **改标题不许置 `g_dirty`**。`<title>` 不参与布局，置了等于"每改一次标题就整棵重建渲染树"。
  这条和 canvas 的 `invalidate_node` 是同一个道理：脏标记要按"有没有画面变化"给，不是按"DOM 动没动"给。
- **窗口标题由主循环每帧比对**，不是由 JS 直接调 SDL。理由两条：
  ① R2 —— 页面层不认识窗口；② 这样连"脚本跑完标题才定"的载入时序也一起覆盖，
  不会出现"先设了兜底标题、脚本跑完没人再设一次"的窗口。
- **截断要按 UTF-8 字符边界退**。`page::title` 只有 256 字节，抄超长标题时直接截会把中文劈成两半，
  标题栏出现乱码。`host_set_title()` 里往回退到字符起点（连续字节 `10xxxxxx` 不算起点）。
- **滚动位置只在"同一个文件重载"时恢复**。判断用 `strcmp(use, cur_path)`：
  F5 是同一份文档，位置保持；Ctrl+O 打开另一个文件必须从顶上开始，
  否则新页面会莫名其妙停在半截（这是"体验"层面的 bug，不是崩溃）。
- **恢复位置走 `page_scroll_to()`，不要自己写 `p->scroll_y = y`**。夹取、标脏（整屏）、
  给 JS 派发 `scroll`、清悬停状态都在 `page_scroll()` 里；绕过它就会出现
  "位置对了但画面没重画"或者"新文档更矮时停在文档外"。
- **位置要在 `page_destroy` 之前读**。`keep_scroll` 必须取自旧 page 还活着的时候，
  销毁之后再读是悬空指针。
## R44 —— 脏区与搬像素（2026-11-14 立，阶段15 第二片）

- **脏区最多 8 个矩形，互相碰到才合并**（2 px 容差）。容差不是美观问题：输入框里每敲一个字，
  光标条与文本各脏一条，容差 0 时它们永远不相交，一次输入就能用光 8 个槽。
- **槽满不许"退整屏"，也不许"并第一个"**。并进"并完面积增量最小"的那块——
  并第一个会让某块慢慢长成整屏，并最小的能拖更久。
- **脏区矩形只准由 `dirty_union_view()` 增加**，不许在别处直接写 `dirty_rects[i]`。
  唯一的例外是 blit：它把露出的一条塞进列表当第 1 块，因为那条不是"某个盒子变脏"，
  而是"这块缓冲区内容没了"。
- **搬像素是白名单**：`dirty_full && dirty_scroll`、上次真画过且缓冲尺寸一致、
  `|dy| < height - top_inset`、`!canvas_pending`，四条全中才搬，缺一条退回整屏。
  **搬错比不搬难查**——错位几十像素不会崩，只会被当成"渲染有点糊"。
- **滚动之后只要 DOM 真的变了，就必须撤掉 `dirty_scroll`**（`rebuild_if_dirty` 末尾）。
  这一条是踩出来的：`dirty_full` 会把后到的盒子丢掉，于是"搬 + 补条"永远补不上那块变化。
  js_gap.html 实测差了 1248 个像素。
- **顶栏那几行不许搬**（`top_inset`）。缓冲区里躺着 Clay 顶栏的像素；面板展开时整窗都不搬，
  因为面板像素也躺在里面。页面层只知道"顶部 N 行不是我的"，不打听"那是谁"。
- **露出的一条必须走同一套绘制逻辑**（塞进脏区列表），不许为它单开一条"重画一条边"的路径。
  两条路径迟早会在 clip、背景填充、画布贴图这些细节上分叉，而分叉出来的差异只有逐像素比对才看得见。
- **`--selftest-dirty` 的"顶栏没被动"断言必须包在 `if(走了 blit)` 里**。没搬就是整窗重画，
  顶栏当然会变——无条件断言会在短页面上制造一片假失败。
## R45 —— 多标签的四条硬约束 + 一条验收教训（2026-11-14 立，阶段15 第三片）

1. **"每页一份"的状态不许放文件级全局**。`g_dirty` 是活例子：多引擎下后台标签改自己的 DOM
   会把前台标签带脏。判据一句话——这个状态在"两个页面同时活着"时会不会互相污染？会，就进
   `js_engine` 或 `page`。
2. **意图旗子必须有唯一消费点，而且必须被真窗口验到**。`Ctrl+W` 只置了 `want_close_tab`、
   没人把它落成 `tab_close`，headless 全绿、真窗口按下去毫无反应。headless 测的是数据结构，
   不是输入路径；凡是"按键/拖拽/焦点"这类入口，窗口态实按一遍才算验过。
3. **Clay 的 ID 在循环体里必须用 `CLAY_IDI(name, i)`**。重复 ID 只打一条
   `[ui] Clay 错误(4)`，界面看起来照常能用，特别容易漏——真窗口截图一出现标签条就露出来了。
4. **"多引擎"不等于"全局改成当前指针"**。`g_engine` 仍是单例，约定是"谁在跑脚本谁就是它"。
   这条约定允许存在，但任何"跨引擎读全局"的代码都是 bug；`js_text_of` 回落 `doc_root_node()`
   就是现成例子，已改成只用 `engine->doc`。

验收教训：**OS 级拖拽（WM_DROPFILES / OLE）用合成鼠标事件验不出来**。CU 的 `cu.drag` 在 PiP
里把桌面图标拖进窗口，SDL 一条 `DROP_FILE` 都没收到。可验的替代是 `--test-drop <file>`：
自己 `SDL_PushEvent` 一条 `SDL_EVENT_DROP_FILE`，把"事件 → 抄路径 → 载入新标签"整段跑通。
真手拖仍需人做一次，别把这条当已验。
## R46 —— 自绘图标与"条带脏区"的五条（2026-11-14 立，阶段15 第四片）

1. **大缓冲放栈上，别放 `static`**。`static unsigned char rgba[256*256*4]` 会被 GCC 放进 `.data`
   （有初值区，strip 之后照样占文件），一条就把 exe 顶高 256 KB。判据：`size.exe` 看 `.data`；
   想确认"是不是 strip 没剥"，就拷一份 `strip --strip-all` 比大小，不变就是本来没符号。
   栈上放不下才考虑堆，`static` 是最后选项。
2. **ICO 里的 DIB 是自下而上，`biHeight = 2*size`**（含底下那条 1bpp AND 掩码）。按"自顶向下"算行号
   会读到别的颜色（这里是页眉蓝而不是页面白），而且不会崩、不会报错——只有取样断言会露出来。
   `CreateDIBSection` 那条路相反：`biHeight = -size` 才是自顶向下。
3. **脏区要"上一帧真画过"这个状态量**。`g_open` 收起后 `g_panel_*` 还是旧值（面板矩形得留着还页面），
   所以判断"要不要算面板那块"必须靠 `g_panel_drawn`，靠 `g_open` 会在收起那一帧把旧面板落下（残影）。
   同理 `ui_bottom()` 也得跟着换，否则条带只算到 32 px。
4. **先标脏，再切状态**。`toggle_panel()` 里 `ui_mark_chrome_band()` 必须在 `g_open = …` 之前——
   换面板（文件→视图）时旧面板那块只有切之前算得出来。
5. **`-LiteralPath` 不做通配**。`Get-ChildItem -LiteralPath .\x_*.png` 报"找不到路径"，要用 `-Path` 或 `-Filter`。
   踩过一次，误以为文件没生成。

验收教训（补第三条验收坑）：**托盘图标画得对不对，别指望截图**。PiP 里新图标落在通知区溢出区，
点 `^` 展开的浮层抓不到（连图标本身都没出现在截图里）。可验的替代是两段：① `--selftest-tray` 逐字段验
ICO 字节 + 建 HICON + `NIM_ADD`；② 把落盘的 `.ico` 用 GDI+ 读出来放大存图（`stage15d_tray_icon_render.png`）。
真机通知区长什么样，仍需人眼确认一次。

验收教训（补第二条交互坑）：**点菜单项要点在 item 矩形里**。真窗口客户区原点在屏幕 y≈168，
点 `y=168` 只落在客户区第 0 行（item 是 `(63,3)-(103,28)`），表现是"脏区日志有、面板不开"，
和"点击没送达"极像。排查这类"点了没反应"，先打一条 `[ui] up (x,y) idx=? press_item=?` 比坐标，
别先怀疑事件泵。

## R47 —— 文本输入的码点口径与 IME 四条（2026-11-14 立，阶段16 第一片）

1. **光标内部存字节，对外给码点**。`edit_caret` 是 `std::string` 的字节偏移（插入/删除最省事），
   但凡"挪一格 / 删一个"都必须走 `u8_prev` / `u8_next`，JS 的 `selectionStart` 也是码点下标。
   用字节做"一格"会让中文被切成半个字，且**不报错**——只是画面变成乱码，最容易误判成字体问题。
2. **`TEXT_INPUT` 是字符的唯一权威**。同一次按键 SDL 会同时给 `KEY_DOWN` 和 `TEXT_INPUT`（ASCII 也一样，
   本轮实测过）。所以按键路径只负责"插一次"，`page_text_input` 收到单字节 ASCII 时按忽略大小写比对
   `edit_key_char`：相同就吞掉、只有大小写不同就**就地替换**。大小写必须以 `TEXT_INPUT` 为准，
   按键路径给的永远是小写 key 名——这就是老的"Shift 打不出大写"的根因。
   `edit_key_char` 必须在 `page_tick` 开头清，过期标记会误吞下一条输入法字符。
3. **preedit 只画，不写 DOM**。写进去 JS 会在 `input` 里读到拼音，还得算"提交时替换哪一段"，
   外加 `composition*` 三个事件。现在 `page_text_editing` 只存 `edit_preedit`，`draw_edit_caret` 画
   （白底 / 深灰字 / 蓝下划线），`element.value` 永远只有已提交字符。
4. **别把"接好线"当成"能看见"**。真机上微软拼音走 TSF，`WM_IME_COMPOSITION` 那条路不来，
   日志里一条 `TEXT_EDITING` 都没有（SDL 源码里它由 `ImmGetCompositionStringW` 取组合串）。
   记这条的理由是：**不要因为收不到组合事件就以为是自己接错了**；接线照接，取证换手段。

验收教训（补第一条 IME 坑）：**`cu.type()` 与 `cu.press()` 走的是两条完全不同的通道**。
`cu.type` 是 Unicode 注入（`KEYEVENTF_UNICODE`），只产生 `TEXT_INPUT`，所以它能直接打中文；
`cu.press("x")` 是虚拟键，中文输入法模式下会被吃掉当拼音前缀（日志里连 `[ime]` 去重行都没有）。
想验"大小写 / 去重"用 `cu.press` + `key_down("shift")`；想验"中文进得来"用 `cu.type`。

验收教训（补第二条 IME 坑）：**组合态的像素证据可以离屏造**。真机拿不到 `TEXT_EDITING` 时，
用 `--ime-demo <组合串>`（Tab 进第一个输入框 + 直接 `page_text_editing`）出一张离屏帧，
读数里 `值` 不变、`input 事件：0 次` 就是"只画不写 DOM"的证据。这比在截图里找一行 7px 的下划线可靠。

## R48 —— 点击聚焦、度量口径与选区的五条（2026-11-14 立，阶段16 第二片）

1. **`get_placement()` 给的是内容盒，不许再补 `border + padding`**。本片最贵的 bug 就是这条：
   `edit_box_metrics` 把它当边框盒、又加了一遍边框与内边距，光标整体右偏 8 px 且**不报错**——
   症状是"光标飘在文字右边的空白里""选区块盖不住字"，肉眼很难判断是偏了还是字号问题。量法：
   打印 `box=(x,y,w,h)`、`border`、`padding`，再量正文 ink 的 x 起点（本机 `tests/input.html` 是 25–26），
   两者必须对得上。`input.png` 基线因此从 52,845 变 52,825，这是**修正不是回归**。

2. **选区像素顺序：先铺底色，再把选段同色重绘一遍**。`render_fill_rect` 是实色覆盖、没有 alpha 混合，
   只铺 `0xFFFFD4A8` 会让被选中的字整段消失。任何"底色 + 文字"的叠加（今后如果做搜索高亮、拼写波浪线）
   都要走这个顺序：底色 → 原色重绘。排障提示：`draw_edit_caret` 在一次 `--dump` 里会被调用**两次**
   （三处调用点各画一遍），别把"后一遍覆盖前一遍"当成根因——先确认字到底在不在那个矩形里。

3. **`selectionStart/End` 的 setter 只移光标，是已知偏差**。浏览器语义是"设起点后终点跟着变"，
   本项目收成 `set_sel(v, v)`（清选区、光标落到 v）；要真选区必须用 `setSelectionRange(s, e)`。
   JS 侧凡是写 `el.selectionStart = n` 指望"选中一段"的代码，在这里都会退化成"只移光标"，**不报错**。
   新绑定方法用**无 magic** 的 `JS_NewCFunction` 签名（带 magic 的那套在这里编译不过）。

4. **命中依赖"当前悬停元素"，自检点击前必须先 `page_mouse_move`**。`hit_node` 读的是 litehtml 的
   `get_over_element()`，只有 MOTION 会填它；离屏自检若直接点击，返回 `nullptr`、既聚焦不了也收不到 `click`。
   正确做法是**按真实事件序列**补一条 move（SDL 在真窗口里 MOTION 总在 BUTTON 之前），不是给自检开后门。
   另：`page_mouse_up` 的 click 判定要放宽成"按下/抬起命中同一个 `input_ancestor`"，
   否则 `mousedown` 进了 `edit_begin`、`mouseup` 命中子节点时 input 上**永远**收不到 click。

5. **验收页不许替被测代码做事**。阶段12/16 窗口态里"点一下输入框就能打字"一直是假象——
   `tests/text.html`、`tests/input.html` 页尾自己调了 `ti.focus()`，而 `page_mouse_down` 从没碰过焦点。
   凡是"页面脚本能绕过"的缺口，验收页必须留一条**什么都不预设、直接点**的路径（本片 `tests/select.html`
   首帧的 `setSelectionRange` 只用来出图，点选/拖选断言全走鼠标）。

验收教训：**`cu.drag` 只 warp 指针，不发 `SDL_EVENT_MOTION`**——真窗口里拖选验不出来（两次尝试，
`拖动次数` 从 1 涨到 7、选区恒 `0-0`）。同类坑还有 `cu.hotkey("shift", "left"/"end")` 会走**小键盘**路径
（`kp_map` 把 `KP_4` → `"4"`+ArrowLeft、`KP_1` → `"1"`+End），结果把 `4`/`1` 真插进输入框。
这两条都只能靠离屏自检覆盖，别在窗口态里反复试到手酸。

## R49 外链脚本：一条执行路径，三类跳过各有日志，异常先补 stack

1. **外链与内联必须是同一行 `JS_Eval(..., JS_EVAL_TYPE_GLOBAL)`**。给外链单独开 `JSContext`（图"隔离"）
   会让"外链定义的全局变量内联看不见"，与浏览器相反，而且 `var`/函数声明的提升语义会分叉。
2. **读文件走 `mini_ele_file_request(base_dir, …)`，不新写一个读取函数**。它已经处理 `file:///`、绝对路径、
   相对 `base_dir`、UTF-8 与错误文本；多一个入口就多一套错误口径（R2：接口只有一处）。
   相对路径的目录**只能**从 `host->page_url` 剥出来（`file:///C:/dir/` → `C:/dir`），
   不要新增 `host->page_dir`——`page_url` 已经是页面身份的唯一表示（`fetch` 相对路径、`storage` 散列都靠它）。
3. **三类跳过必须各留一条日志 + 末尾汇总计数**：`type="module"`（ESM 未接入）、`http(s)://`（网络脚本未定
   缓存/超时/顺序）、读不到的文件。**不许"当普通脚本硬跑"**：`import` 会抛 `SyntaxError`，看起来像页面写错了。
4. **JS 异常日志必须带 `stack`**（`js_exception_text()`）。只有 `message` 时你看到的是
   `TypeError: not a function`——没有主语、没有行列，探路 Vue 时就是这样原地打转；
   有 `stack` 才定位到 `vue.runtime.global.js` L10437 的 `doc.createElement("template")`。
5. **判定"能不能装别人的前端项目"，先拿真实产物撞一遍，别只看 API 清单**。Vue 3 UMD 157,924 字节内联就能跑
   （不需要构建工具），第一条死因是模块顶层 `document.createElement`——这是 `grep` 清单给不出的信息
   （清单只能告诉你"缺"，不能告诉你"它死在第几行、先死哪个"）。

## R50 DOM 绑定：只做库真要的 API，两处取舍写进代码注释，命中测试不信 hover 残留

1. **建节点的 API 按"库真需要的"顺序补，不按 W3C 目录补**。做法：先把目标库（本片是 Vue 3 UMD）的
   `nodeOps` 逐行读出来、列成清单，照单实现；没在清单里的（`querySelectorAll` / `classList` / `dataset` /
   `getComputedStyle`）**当场记进"没做"，不顺手实现**——顺手实现的 API 没人验收，两个月后自己都不知道它准不准。
2. **`document.createElement` 用 `lxb_dom_document_create_element`（非 NS 版）**，HTML 文档自动带 XHTML
   命名空间；tag 一律小写。真需要 NS（SVG / MathML）时再单开 `createElementNS`，不要在一个函数里判断。
3. **`<template>.content` 必须存旁表（`js_engine::fragments`），不许挂进文档树**：挂进去 litehtml 会把模板内容
   当正文渲染出来。所有"逻辑上存在、但排版不该看见"的子树都按这条处理。
4. **`removeChild` 只摘链、不 `destroy`**。JS 侧可能仍握着同一个 `lxb_dom_node_t*` 的包装（快照、闭包、vnode.el），
   销毁等于给未来埋一个必崩的悬空指针；代价是反复增删的内存在关页面时统一回收。**取舍写在代码注释里**，
   别让下一个人以为漏了 free。
5. **`innerHTML` 的解析不要自己写**：setter 用 `lxb_html_document_parse_fragment` + 逐个搬子节点 + 销毁片段
   （与官方 `inner_html_set` 同款），getter 递归序列化并转义 `& < >`。
6. **构造器占位用 `Symbol.hasInstance` 判定，不用字段冒充**。三个必备条件：`JS_CFUNC_constructor_magic`、
   手动补 `.prototype`、stub 签名带 magic 形参。`SVGElement` 恒假（让库走 HTML 分支）——这是**刻意的谎**，
   写在注释里。
7. **事件派发末尾要 drain 微任务**（`drain_jobs(engine, 64)`）。浏览器是 task 结束跑微任务；不 drain，
   `Promise.then` 型调度（Vue、React 的批处理）会晚一帧，"点了没反应"的错觉有一半来自这里。
8. **命中测试不许用 `get_over_element()` 当唯一依据**。它只在真 MOTION 时刷新：Warp 出来的点击、
   脚本刚建出来的节点一律落到 `BODY`。必须按坐标 `root_render()->get_element_by_point(x, y+scroll_y, …)` 取最深元素，
   再把 `get_over_element()` 当兜底。
9. **验收要"离屏读数 + 窗口态动作"两段都有**。本片离屏能证明 patch 落地，但"点 → handler → state → patch → 重绘"
   整条链只有真窗口能证明；反过来，窗口态看不出 `innerHTML` 往返的计数。

## R51 脚本通道：三条并存，module 一律排在 classic 之后，模块名用绝对路径

1. **classic / module / UMD 是三条通道，不是三选一**。用户口径"兼容性最好"= 三条都通：
   classic 当场执行（`JS_EVAL_TYPE_GLOBAL`）、`type="module"` deferred + 静态 import（`JS_EVAL_TYPE_MODULE`）、
   UMD·CJS 产物走"挂全局"那一支（不需要专门支持，只要 `window` 在）。
2. **执行顺序按浏览器的两趟来**：先全部 classic（文档顺序），再全部 module（仍文档顺序）。
   别按"文档里谁先出现谁先跑"——module 默认 deferred，一个写在 `<head>` 的 module 不许抢在 `<body>` 末尾的 classic 之前。
   顺序错了，混合页面（库用 module + 老插件用 classic）立刻翻车，而且症状极难归因。
3. **模块名 = 绝对路径（正斜杠）**。QuickJS 拿它当模块缓存键：绝对路径天然唯一，且从它出发能推出相对 import 的基准。
   内联 module 用 `base_dir + "/<inline-module-N>"`，N 递增防撞键。
4. **页面目录必须先绝对化**（`script_base_dir` 里 `_fullpath` 一步）。CLI 传相对 `--html` 时，`page_url` 剥壳后是相对目录，
   而 loader 会拿模块名直接读文件——不绝对化就是"模块读取失败：相对路径需要页面目录"。
   绝对化只做在脚本层，**不许顺手改页面层算 base_dir 的口径**（R2）。
5. **不支持的 specifier 一律抛中文 `ReferenceError`，不许静默**。裸模块名（没有 import map）、网络模块各一条，
   文案要写清"为什么不行 + 该改成什么"。静默失败 = 页面全白且零日志，是这类外壳最难查的故障形态。
6. **模块加载只做本地文件 + 静态 import**。网络模块要另立一片（缓存、超时、失败回退都得先定，同 R40 的取舍）。
   动态 `import()`、import attributes、顶层 `await`、CJS `require` 都不做——它们不在"能装别人前端项目"的最小集里。
7. **loader 流程照 `quickjs-libc.c` 的 `js_module_load`**：`JS_Eval(MODULE | COMPILE_ONLY)` → `JS_VALUE_GET_PTR` →
   `JS_FreeValue`。那句 `JS_FreeValue` 不是多余：模块已被引用计数持有，这里只丢句柄。
8. **文档里敢写"UMD"就要敢核对**：Vue 3 没有标准 UMD 产物，`vue.global.prod.js` 是 IIFE + 全局挂载。
   能力上没区别，但口径写错会让后来人对"这条通道验证过没有"产生误判。

## R52 查询与几何：选择器借 Lexbor，几何只有一个出口，行内 rect 的偏差要写在明处

1. **选择器自己写等于给自己埋雷**。`#id` / `.class` / `tag` 三件套之外的组合符、属性选择器、`:nth-child`、
   分组、转义，每错一处都是"某个组件悄悄选不到元素"——页面不白、也不报错，只是少了一块。
   Lexbor 的选择器实现已经在链接里（HTML 解析用它），直接用；代价是体积（+253,952 字节），
   但这笔钱买的是**语义正确**，不是功能点。
2. **`lxb_css_selectors_t` 与 `lxb_selectors_t` 是两个对象**：前者是解析中途的状态，后者才是匹配引擎。
   把前者递给 `lxb_selectors_find` 会得到一串 `cannot convert`，别以为是类型转换的问题，是拿错了东西。
3. **选择器列表一律 `lxb_css_selector_list_destroy(list)`**。`_destroy_memory` 会把 parser 的**内存池**一起销毁，
   而 `parser->memory` 不会置空 → 下一次查询踩野指针。这类崩溃在验收页上表现为"第一查没事、第二查炸"，最难归因。
4. **`match_node` 的返回码要认 `OK || STOP` 两种**。回调为了收手返回的 `LXB_STATUS_STOP` 会原样透出来，
   只认 `OK` 会让 `matches()` 永远 false（本片踩过，四处断言同时挂）。
5. **几何读数只有一个出口 `metric_of()`**。`clientWidth` 那一组访问器与 `getBoundingClientRect` 必须同源，
   否则改一处忘一处就会出现"offsetTop 说 100、rect.top 说 80"这种自相矛盾的读数。
6. **口径差异要写成数字，不许写成"略有偏差"**。本片两条：容器滚动时 `offsetTop` 跟着变（浏览器不变，
   但 rect 因此是对的，实测 -60 就是 -60）；行内元素 rect 按首个布局盒报宽（实测 `w=8`，
   点击落在 rect 右界外 1 px 仍命中）。含糊的"有偏差"等于没记录，下一个人还得重测一遍。
7. **命中测试不要信窗口矩形的估算**。行内小元素差 8~15 px 就点不中；用页面里一块纯色校准块反算
   `页面坐标 → 屏幕坐标` 的偏移（本片 `dx=610 dy=356`），点击才有据可依，也才能在文档里写"点的是哪个像素"。
8. **`querySelectorAll` 交数组不交 `NodeList`**（快照语义，与 `childNodes` 一致），
   代价是缺 `item()`；这一点写进 README 的"没做"，不要让人以为拿到了完整 NodeList。

## R53 属性家族：先问"在不在"再比值；视图必须活；Lexbor 的裸链接插入不许用来搬节点

1. **"没有这个属性"和"值是空串"是两件事**。拿"读出来的值等于要写的值 → 认为没变化"去省写入，
   会把 `setAttribute('hidden','')`、`toggleAttribute('hidden')` 全部吃掉——`<div hidden>` 这种布尔属性
   就是这么写的。判存在性只能用 `lxb_dom_element_attr_by_name`（本工程的 `has_attr`）。
2. **属性视图不许缓存**。`classList` / `dataset` 是 `class` / `data-*` 的**视图**，不是副本；
   页面随时会绕开视图直接写 `className` / `setAttribute`。缓存 token 列表的结果是"两边打架且不报错"。
   `dataset` 只有 Proxy 能做（键是动态的），用 `JS_NewProxy` + magic 分 trap，元素对象放 `func_data[0]`。
3. **`lxb_dom_node_insert_before` / `insert_child` 是裸链接**：只改指针，**不把 node 从旧父上摘下来**。
   搬"已经挂在树上或挂在解析容器里"的节点必须走 `lxb_dom_node_insert(parent, node, child, …)`
   （内部 `lxb_dom_node_adopt` 会先摘）。用裸链接的后果是旧容器还指着它 → `while(frag->first_child)`
   永不退出，表现为"进程 CPU 烧到底、没有窗口也没有 png"（第五片实撞，`outerHTML =` 死循环）。
4. **`lxb_html_document_parse_fragment` 返回的不是 DocumentFragment**，是"上下文元素"
   （`type = ELEMENT`，孩子挂在它下面）。当 fragment 递给会吃 fragment 的入口，插进去的是那个包装元素。
   想搬孩子就一个一个人搬（Lexbor 的 `inner_html_set` 也是这么做的），别指望"整吃"。
5. **搬节点的循环要有"没搬动就停"的出口**。指针有没有变是唯一可信的进展信号；
   靠"再试一次应该就好了"死等，最后只有 CPU 占用率能证明你错了。
6. **验收页里带副作用的调用只能算一次**。`t(name, cond, extra)` 这种写法下
   `t('…', el.toggleAttribute('x') === true, String(el.toggleAttribute('x')))` 会调两遍——
   一遍加上、一遍摘掉，于是断言"假失败"、代码被冤枉。结果先存变量。
7. **改了底层搬节点入口要连带修 `insertBefore` / `replaceChild`**。它们原来也走裸链接，
   `a.insertBefore(b, ref)` 会留下旧链（b 同时挂在两个父的链上）；Vue 的 patch 一旦移动节点就会踩。
   实测：`dom_core`（Vue 挂载页）在改完后与改前**同 SHA**，说明这条修正没有改变可见行为。

## R54 异步与观察者：检查点只有一个出口；账本不碰 JS；JSValue 的归属只许留一条线

1. **微任务只有一个出口**。`Promise.then`、`queueMicrotask`、观察者回调在浏览器里同属一个队列，
   所以本工程只留 `drain_microtasks(engine)`：每轮 `mut_flush` → 跑完当前批 → `drain_jobs`，
   没有进展且队列空才退出，上限 64 轮。**不许**在别处再散着调 `drain_jobs`——那会让"回调里排的回调"
   掉出同一批（E1 就是这么撞出来的）。
2. **改 DOM 的地方只记账，不回调**。观察者的"记账"必须是不碰 `JSValue` 的纯 C 结构
   （`mut_record` / `mut_target` / `mut_observer`），到检查点才打包成 JS 数组。
   在 `set_attr_string` 里直接调 JS 回调，等于让页面在自己改 DOM 的中途被自己打断。
3. **搬之前先存**。"老孩子 / 老父 / 老值 / fragment 的孩子列表"都要在动手前存下来，
   搬完用存下来的东西记账。顺序反了只能记到"结果"，`removedNodes`、`attributeOldValue` 就永远是空的。
4. **一个 observer 的选项按目标存，不按 observer 存**。`ob.observe(a,{attributes:true})` 之后再
   `ob.observe(b,{childList:true})`，第二套**不许**把第一套冲掉（B15 的真语义缺口）。
5. **JSValue 的归属只许一条线**。同一个值不许"对象属性一份 + C 字段一份"两边都 `JS_FreeValue`——
   double free 不会在当下报，它会在退出路径上崩（`-1073741819`）。这套的做法是：回调挂 `self` 的属性
   `__mocb`，C 只持 `self`；销毁时先 `ob->engine = nullptr` 再放 `self`，finalizer 只删 C 记账。
6. **回调前复核指针**。观察者回调里可能 `disconnect()` 自己，所以 `mut_flush` 调之前要问一句
   "这个指针还在 `engine->observers` 里吗"，别在悬空指针上解引用。
7. **`preventDefault` 认 `cancelable`**。不可取消的事件上它必须是空操作；旧派发路径（鼠标/键盘/滚动）
   要显式置 `cancelable = true`，否则阶段4 以来的点击行为会静默变化。
8. **验收页的断言要写"这一步能看到什么"，不是"下一步应该就好了"**。本轮四处假失败全来自这里：
   target 不在祖先链上、后面一次写入覆盖了"最后一条记录"、第二遍 `takeRecords` 中间夹了变更、
   观察者回调在下一轮 flush 才发。断言前先问清"此刻队列到哪一轮了"。

## R55 模块映射、命中与活属性：名字先查表；命中走视口钩子；模板内容在 Lexbor 的 content 片段里

1. **裸模块名只认 import map，不认网络**。`normalize` 遇到裸名先查 `engine->import_map`
   （精确键 → 最长前缀键），查到换成实际 spec 再按页面目录 `path_resolve`；查不到抛 `ReferenceError`，
   错误消息里必须写"该怎么填映射"。**不许**为了"能跑"去联网拉模块（R40 的口径仍是同步本地文件）。
2. **import map 在模块之前登记**。`<script type="importmap">` 只登记不执行；扫描时点在
   "分 classic/module 两趟之前"。顺序反了模块会先跑，裸名解析必然失败。
3. **`elementFromPoint` 走独立的 `hit_test` 钩子，不许复用 `hit_node()`**。后者带"命中不到退到 `el`"
   的鼠标兜底，会让空白处返回上一个事件目标而不是 `null`。钩子入参是**视口坐标**，
   页面滚动由宿主自己加（与 `getBoundingClientRect` 同口径）。
4. **活视图用 Proxy，别给快照**。`attributes` 必须是"每次读都问 DOM"的 NamedNodeMap：
   `length` 与数字下标走 trap，其余回落目标属性；下标与 `length` 只读。
   换实现要拿旧验收页压一遍——第五片 48 项 + 同 SHA 就是这条的回归证据。
5. **`<template>` 的内容在 `lxb_html_template_element_t::content`，不在元素下面**。
   要序列化/给 `.content`，先把解析产物的 content 片段登记进引擎旁表（`collect_template_fragments`）。
   **只扫解析产物**：JS 创建的节点不是那个类型，惰性硬 cast 会读到分配范围外的指针。
6. **注释正文读 `character_data.data`**。`lexbor_node_text()` 只认 `TEXT` / `CDATA`；
   拿它读注释会得到空串，序列化成 `<!---->`。
7. **要返回"传进来的那个对象"就别走缓存包装**。`wrap_element()` 只缓存挂在树上的节点，
   分离节点的包装身份不稳定；`insertAdjacentElement` 这类"返回入参"的 API 要 `JS_DupValue(ctx, argv[1])`，
   验收里的身份比较也别拿分离节点当基准。

## R56 第八片四件：import map 的值相对页面、符号键只能借 JS、cache 不许交同一个指针、tagName 大写

1. **import map 的值按文档 base URL 解析，不是按引用方模块目录**。解析 importmap 时就把值
   `path_forward(path_resolve(page_dir, value))` 折成绝对路径；scope 键同样折成绝对前缀（末尾补 `/`）。
   照"引用方目录"解会把 `scopes` 映射到子目录里的同名文件，症状是"模块读取失败"而不是语法错。
2. **`scopes` 先于顶层 `imports`**：按引用方模块 URL 做最长前缀匹配，命中只查该 scope；查不到才回落。
   顺序反了等于没写 scope（顶层永远能兜住）。
3. **`Symbol.iterator` 不许硬塞 C 属性 API**。QuickJS 的属性入口只吃 atom，符号键只能 `JS_Eval`
   一小段 `(function(p){p[Symbol.iterator]=p.values;})` 再 `JS_Call`；迭代器本体同理，写成固定 JS 工厂
   按引擎缓存（`iter_factory`），C 侧只填数组。**别**为迭代器造一个可变 cell 再 `JS_NewCFunctionData2`，
   那条路只会更绕。
4. **`normalize` 的返回值所有权在 QuickJS**。缓存只能存字符串，命中后仍 `js_malloc` 一份新的交出去；
   把同一个 `char*` 返回两次就是 double free（R54 那条的同类坑）。缓存键必须带**引用方**，
   相对 spec 与 scope 映射都依赖它。
5. **`tagName` 在 HTML 分支一律大写**（`element_get_tag` 抬 ASCII 小写）。改这一处要连带三件事：
   扫既有测试页的比较写法、改自检里 `ctx.canvas.tagName` 的期望、等 `createElementNS` 落地时再按
   命名空间分大小写。**不许**为了省事同时把 `nodeName` 改成小写——浏览器两个都是大写。
6. **`elementsFromPoint` 只按祖先链收，别假装有重叠栈**。`get_element_by_point` 只给最深元素；
   要重叠兄弟得另开入口或自己递归判盒，没做就在 README / ROADMAP 写清楚。
7. **`caretPositionFromPoint` 的退化分支要写在明处**。编辑框走 `edit_byte_at_x` 真映射（字节 → 码点）；
   非编辑元素给"首个子文本节点 + offset 0"，不许编一个看似合理的中间 offset。

## R57 第九片六条：网络 URL 不许进 do_file、URL 相对 import 不许进 path_resolve、非 2xx 不执行、网络模块名就是 URL、classList 先校验再动 DOM、几何退化要写边界

1. **`mini_ele_file_request` 只服本地路径**。它的 `do_file()` 直接 `fopen`，`http://…` 会被当成文件名。脚本与模块取字节一律走 `fetch_script_bytes`（内部按前缀分派到 WinHTTP / 本地文件），不要各自再调底层。
2. **非 2xx 不执行**。http(s) 脚本拿到 404/500 时只能记一行失败日志，绝不能把响应体当 JS 编译——否则 404 页的 HTML 会伪装成"语法错误"，把排查引到错误方向。
3. **引用方是 URL 时，相对 spec 先走 `url_resolve`**，再判断是不是 URL。顺序反了就会先被 `path_resolve` 把 `https://host/a/b.js` 切成 `https:/host/a`，拼出无效模块名。
4. **网络模块的模块名就是绝对 URL**。不要折成本地路径，也不要在外面套 `file://`；QuickJS 拿它当缓存键，必须与 `import` 里写的最终 URL 一致。
5. **`classList` 的 token 校验在动 DOM 之前整批做完**。空串 `SyntaxError`、含 ASCII 空白 `InvalidCharacterError`；`add("a b")` 必须抛错，不许按空格拆词（那是 `className +=` 的语义，不是 `classList.add` 的）。
6. **几何退化必须写进文档**。`getClientRects` 只给一个盒、`offsetParent` 只给最近祖先——这两条在 ROADMAP 的"边界"里，不要在别处当成"已完整支持"。

## R58 第十片六条：不支持的字段给空串、长度不用 `to_string()`、内联 `style` 优先、`pixel_t` 比较用 `.value()`、快照不是 live、`opacity`/`transform` 给渲染事实

1. **宿主只翻译真有 getter 的字段**。`font-family` / `font-weight` 在 litehtml 里是私有字段（R1 不碰库），宿主返回 -1、JS 给空串。**不要编默认值**：组件库拿空串会走保守分支，编假值会让它误判。
2. **`css_length` 的长度用 `val()` + `units()` 拼**。`to_string()` 是调试格式（`200.000000(px)`），浏览器口径是 `200px`；`is_predefined()` 给 `auto`，百分比给 `%`。
3. **内联 `style` 声明优先于宿主值**。本工程"脚本跑完才重建"，不这么做的话改完 `style` 立刻读会读到旧值；声明里的颜色必须归一成 `rgb(...)`，不然和宿主的颜色字符串格式不一致。
4. **`pixel_t` 是 `pixel_float_t`，比较不能直接对 `0`**。`line_height().computed_value` 这类值要用 `.value() <= 0.0f`，否则编译期一堆 `operator<=` 候选歧义。
5. **`getComputedStyle` 返回快照，不是 live 视图**。每次调用重新取值；跨帧持有并期待自动更新的行为在浏览器里有、这里没有，必须写进 ROADMAP 边界，不能口头当成等价。
6. **`opacity` / `transform` 是"不支持"的特例**：litehtml 不解析也不绘制，画面上就是 `1` / `none`，所以给真值而不是空串。除这两个之外，不支持就不许编值。
## R59（阶段17 第十一片）：Range 只认一种"谁在前"

`Range` 的边界比较只有 `range_cmp_point` 一个入口：路径分叉比兄弟下标、祖孙关系把祖先 offset 当"第几个孩子之前"。`toString` / `deleteContents` / `compareBoundaryPoints` / `containsNode` 一律复用它，不许在别处再写一套顺序判断——两套判断迟早会在"终点刚好落在下一个节点起点"这种边界上给出不同答案。

范围写 DOM 仍走既有口径：搬节点 `dom_insert`（先摘再插）、删节点 `lxb_dom_node_remove`（只摘链不销毁）、改字符数据 `lxb_dom_character_data_replace`，写完 `mark_dirty` + `mut_note`。`insertNode` 劈文本必须"写前缀 → 建后缀 → 插后缀 → 插新节点"，顺序错了 Range 的落点会指到刚被改写的那段里。

Selection 的 `window.getSelection()` 与 `document.getSelection()` 必须是同一个对象（引擎里缓存 `selection_obj`，销毁时释放）。选区高亮、元素级删除/克隆不做，写进 ROADMAP 边界，不要用"看起来像选中了"的假实现糊过去。

## R60（阶段17 第十二片）：布尔属性不能用 `get_attribute` 判存在

Lexbor 的布尔属性（`disabled` / `readonly` / `checked` / `hidden` / `selected`）在 DOM 里是"有属性名、`value == NULL`"，而 `lxb_dom_element_get_attribute` 对空值属性返回 NULL。**判存在必须走 `lxb_dom_element_attr_by_name`，取值走 `lxb_dom_attr_value`（空串合法）**；否则 `getAttribute('readonly')` 恒 `null`、`disabled` 过滤恒失效，`contenteditable=""` 这种空属性也会被当成没有。

编辑链的新类型只加进 `node_is_editable` 一个谓词；`node_is_input` 继续只管"表单元素"语义（`value` / `change`）。`readonly` / `disabled` 只阻止修改、不阻止聚焦与选中；`maxlength` 按码点算，且要先扣除将被替换的选区再比上限。多行只认 `\n`，不许假装知道 litehtml 的软换行位置。

## R61（阶段17 第十三片）：观察者不许用 rAF 轮询

`ResizeObserver` / `IntersectionObserver` 一律 `setTimeout(100)` 轮询，不许挂 `requestAnimationFrame`。rAF 的语义是"下一帧之前"，挂在观察者上就是逼页面每帧重绘——懒加载页会因此白烧 CPU。首帧最多晚 100 ms 是明码标价的代价，写进 ROADMAP 边界，不许口头当成"实时"。

`ResizeObserver` 只在宽高变化时交付（首轮用 -1 哨兵保证交付一次）；`IntersectionObserver` 只在 `isIntersecting` 或 ratio 变化超过 `1e-6` 时交付。`threshold` 只存不切段，`takeRecords` 恒空，这两条不许在文档里说成"完整实现"。

## R62（阶段17 第十四片）：Custom Elements 升级要保住元素方法

给自定义元素换原型时，`ctor.prototype` 的链必须包含真实元素原型（`Element / HTMLElement / SVGElement` 的 `prototype` 已经是 `define_element_class` 那份，不许再改回空对象）。**升级只做两件事：换原型 + 复制构造器自有字段**；不许为了"跑构造器"去重建节点或改 Lexbor 树，那会把用户的引用全部指丢。

生命周期只由包装后的 DOM 方法触发（`appendChild / insertBefore / replaceChild / removeChild / remove`、`setAttribute / removeAttribute`），不许在每个 DOM 入口各写一套。`isConnected` 用 C 访问器沿 parent 到文档节点，不许用"有没有 parentNode"糊。

Shadow DOM 的容器必须真的挂在宿主里（否则影子内容不参与布局），同时必须在 README/ROADMAP 写明"样式不封闭、slot 不投影、host.children 多一个容器"。**不许用"看起来像影子根"的纯对象假装完成**。

## R63（阶段17 第十六片）：DOM 包装对象必须一节点一对象

`wrap_element` 的缓存**不许再按"有没有 parent"过滤**。Vue 在挂载前会先建 detached 元素并保存
`vnode.el`，挂载后才通过 `children[0]` 再取一次；两次必须是同一个 JS 对象，否则
`Array.prototype.indexOf.call(children, vnode.el)` 返回 -1，Element Plus 的 `el-table-column`
就不会注册，表格只剩空壳。Lexbor 的 remove 只摘链不释放，节点内存随文档生命周期回收，
所以缓存 detached 节点不会变成悬空指针。

**第十七片收紧**：缓存也不许随渲染树重建清空。React 把 `__reactFiber$…` / `__reactProps$…`
直接挂在包装对象上；每次重建换一批新对象，点击时 React 找不到 fiber，事件静默不触发。
`page_litehtml.cpp` 的 `rebuild_if_dirty` 因此不再调用 `js_purge_wrappers`。

同理，`document` 不是元素，但必须是合法观察目标（`__miniDocument` 标记 → 文档根）、
必须有 `body` / `head` / `readyState` / `createElementNS`；元素的 `ownerDocument` 必须返回
**同一个** document 对象。库用这些 API 做 `instanceof` 与几何定位，缺一个就是整块渲染中止，
不是"少个边角"。

## R64（阶段17 第十八片）：框架属性必须按浏览器的反射语义实现

React 判断"这是不是文本输入框"读的是 `input.type`，判断"值有没有变"读的是
`Object.getOwnPropertyDescriptor(node.constructor.prototype,'value')`，判断"支不支持 input 事件"读的是
`'oninput' in document` 和 `typeof element.oninput === 'function'`。这些都不是可选角标：

- content attribute 要能反射成属性（`type`、`value`、`id` 等），`input.type` 缺省 `"text"`；
- 表单构造器的 `prototype` 必须挂着 value 访问器，`constructor` 指回 `HTMLElement`；
- 元素原型与 `document` 要有 `on<type>` 槽位，`setAttribute('on…', …)` 至少给出函数占位。

少一个，React 就把事件链降级或整条不接，表现是"点击有反应、输入没反应"。

## R65（阶段17 第十八片）：`parentElement` 不许用谎言换兼容

早期为了让 Element Plus 在 Teleport 完成前写 `dialogRef.parentElement.scrollTop`，给无父元素直接
返回 body。结果是 rc-portal 的 `if (!ele.parentElement) document.body.appendChild(ele)` 被绕过，
Ant Modal / Drawer / Tooltip 永远不挂载。正确做法是**真正把节点接到 body 再返回 body**：既给框架
非 null，也不破坏 portal 的"未挂载"判断。对 `this_element` 解不出的代理对象才回 body，父是
document 返回 null。

## R66（阶段17 第十八片）：CSS 简写与整段 `<style>` 要在桥层展开

Ant 用 `inset:0` 铺满 fixed 容器，litehtml 只认 `top/right/bottom/left`；不展开会让 Modal
留在页面底部、mask 宽 0。`<style>` 的整段 CSS 必须作为一个 `el_text` 交给 litehtml，不能走
`split_text` 切碎。任何新简写（`inset-block` / `inset-inline` 等）都要在 `src/lexbor_bridge.cpp`
统一展开后再渲染。

## R67（阶段17 第十八片）：语料级 shim 必须带"引擎欠账"一起记

允许在语料里加兼容覆盖，但不许把 shim 当修复：Ant Spin 的 `opacity:0` 白底、表格百分比列宽
右移、垂直表单 flex-column 压高，当前都只在 `tests\corpus\neact-admin\index.html` 里绕过。
每一条都要同步写进 `README.md` 与 `ROADMAP.md` 的"仍未解决"，否则下一片会误以为引擎已经支持。

## R68（阶段17 第十九片）：无 `content` 的伪元素不许生成盒子

litehtml 只要 `::before/::after` 选择器命中就建 `el_before`/`el_after`，不检查规则里有没有
`content`。Ant CSS-in-JS 大量出现 `[class^="ant-table"] ...::before{box-sizing:border-box}` 这类
规则，结果每个 tbody 行首多一个空单元格，正文整体右移一列。桥层必须先用
`strip_contentless_pseudo_css()` 剔除这类伪元素选择器；带 `content` 的规则保留。判断表格列错位时，
先检查行上有没有空的伪元素盒，不要先去改 `table_grid` 的列索引。

框架兼容覆盖（`opacity:0`、Ant 表单块级、`ant-col-*` 百分比）要放在 `ant_compat_css()` /
CSS 规范化里随引擎走，不许长期留在语料 `index.html`。语料里每删一条 shim，README 与 ROADMAP
要同步把"仍未解决"划掉；剩下的欠账（Modal 几何、`0<opacity<1`、Promise 拒绝噪音）必须继续列明。

## R69（阶段17 第二十片）：几何读取前要先同步布局

`getBoundingClientRect` / `offsetWidth` 不能读上一帧的树。JS 刚 append 的 portal 子树还没进
litehtml，直接读就是全 0；浏览器在读取时会同步布局。`host_elem_metric` 必须先
`rebuild_if_dirty(p)`，再反查 `render_item`。调试"弹窗里几何全 0"时先看读取时机，不要先怀疑
节点映射；映射缺失和重建滞后是两回事。

## R70（阶段17 第二十一片）：未处理 Promise 拒绝要等微任务跑完再报

QuickJS 的 `is_handled` 回调在 reject 当刻就给你 `false`，同一条 job 队列里挂上的 `.catch`
还没执行。按当刻打印会把框架内部"马上 catch"的校验拒绝全误报成未处理（Ant 的
`Async Validation Error` 就是这样刷屏的）。做法：reject 时按 promise 指针记录，`drain_jobs` 跑
完本轮后统一 flush；期间 `is_handled=true` 的记录按同一指针删掉。

## R71（阶段17 第二十二片）：动态 `<link>` 既要 `load`，也要真的应用样式

Vite 的 `__vitePreload` 先建 `<link rel=stylesheet>` 等它的 `load`，Promise 不结算就永远不
`import()`。所以 append link 后必须像浏览器一样派 `load`（本轮 job 跑完统一派，bubbles=false）。
但只派事件是半个浏览器：样式表没进文档，页面"有结构没排版"。`rel=stylesheet` 的 link 还要
读 href、按页面目录取 CSS 字节、生成 `<style>` 插进文档并置脏。两件事缺一，都会表现成
"首次路由卡住"或"登录页空白"，不要只修其中一半。

## R72（阶段17 第二十二片）：`href/rel/src` 是反射属性，不是普通 JS 字段

浏览器里 `link.rel = "stylesheet"` 等价于 `setAttribute("rel", ...)`，`img.src = ...` 同理。
引擎若只让赋值落到 JS 自有属性，C++ 侧 `getAttribute` 读到 null，append 时判不出
stylesheet、图片也不会加载。凡是浏览器规范里"反射内容属性"的字段，访问器必须读写 attribute，
不能只做 JS 字段。

## R73（阶段17 第二十二片）：加载与绘制的资源键必须同一口径

`load_image` 存的是 `resolve_url(src, baseurl)` 的完整路径，`draw_image` 若拿 litehtml 传的
原始 `src` 查表，键永远对不上：布局里图片占位正确（文档高度、盒子尺寸都对），但画的时候
一个像素都没有，日志也不报错，最容易误判成"解码失败"或"z-index 合成问题"。凡是有
"加载时建键、绘制时查键"的资源（图片、字体、CSS），两处必须共用同一个 resolve 函数；
先确认查表命中，再怀疑绘制。

## R74（阶段17 第二十三片）：同一模块换种写法 import，必须是同一份实例

QuickJS 的模块缓存键是**传给 loader 的原始字符串**。Vite 产物里同一份 `layout-*.js`
既会被 `__vitePreload` 用 `/static/js/layout-*.js` 预加载，又会被路由动态 import 用绝对
路径再要一次；两个键各编译一份，模块里的 `vue-router` 也跟着两份。`useRouter` 的注入
key 是 `Symbol()`，两份的 key 不是同一个，setup 里拿到 `undefined`，报
`cannot read property 'options' of undefined`。

loader 必须先把模块名规范成同一个绝对路径（站点根 + 页面目录 + `..` 折叠），再用
`js_engine::module_defs` 复用已经编译好的 `JSModuleDef`。判断"模块是不是被加载两次"，
直接看 `[mod] load` 同一路径出现几次，不要先去怀疑路由写错。

注意：修完重复加载后 `layout-*.js` 只加载一次，但 `#/welcome` 的 `useRouter()` 仍返回
undefined——那已经是另一个来源（setup 所处的 app / 注入上下文），不要因为加载次数正常
就认为注入链已经正确。

## R75（阶段17 第二十三片）：fragment 插入要自己搬孩子，别把容器交给 Lexbor

`insertBefore(parent, fragment, ref)` 不能写成 `lxb_dom_node_insert(parent, fragment, ref, false)`：
Lexbor 的节点插入不接受 DocumentFragment，实测直接 0xC0000005。按 DOM 语义逐个搬
`parent` 下的 `fragment->first_child`（`while(node->first_child) dom_insert(...)`），容器
本身不进树。

## R76（阶段17 第二十三片）：清空子节点要保住游离孩子的兄弟链

VueTippy 的 tooltip 内容是一个独立 Vue app；Tippy 重设内容会先 `innerHTML=""`，之后 app
卸载时 `removeFragment` 还要沿 `nextSibling` 从 start anchor 走到 end anchor。Lexbor 的
`lxb_dom_node_remove` 会把每个孩子单独摘链（next/prev 清空），游离 anchor 的链断了，
卸载循环就抛 `nextSibling of null`，把外层 layout 一起卸掉。

正确做法：把整批孩子 `parent = nullptr` 后一次性清空 `first_child/last_child`，**保留
孩子之间的 next/prev**。它们已经不在树上，渲染/查询看不到；只服务于这次卸载遍历。

## R77（阶段17 第二十三片）：headless app 的 provides 不是自动继承的

`vue-tippy` 遇到 VNode 内容会 `vue.createApp({name:"Tippy"...})` 建一个 headless app，只有
`vm = vue.getCurrentInstance()` 非空时才 `Object.assign(headlessApp._context, vm.appContext)`，
`provides` 才带过去。本次 `#/welcome` 里主 app 的 `useRouter` 正常，但 12 个 Tippy 实例的
`getCurrentInstance()` 为 null，headless app 的 `provides` 是空的，装进去的组件
`useRouter()` 就是 undefined。

判断这类"注入丢失"，先分清是 **provider 没注册**还是 **provider 没被复制**：在主 app 里
调用同一个 composable，能拿到就不是注册问题。另：这次喂进 headless app 的是组件函数
VNode，不是文本 VNode，说明 `content`/插槽解析也要一起查，不能只盯注入。

**反面验证同样重要**：把 `useTippy` 整个替换成 no-op 后，`#/welcome` 里仍有 3 次
`options.routes` 报错，说明 SidebarItem 的 `useNav` 在主 app 里也有注入失败，headless app
不是唯一来源。一个 `createApp` + 插槽函数 + headless app 的最小复现页（`tests/headless-slot.html`）
全部 vm=true、TIP HTML 正常，说明基础能力没坏，差异在真实组件树的上下文。

再往下打一层，出现自相矛盾：在 `Yx`（创建实例）里检查**每个**实例的 `appContext.provides`，
`NOBM` / `ROOTNOBM` 都**没有输出**，即创建时都含 `routerKey`；但 `Q3e`（`useRouter`）在运行时
报 `UR_UNDEF true true false`，同一个实例的 `appContext.provides` 里又没有。所以不是创建时
漏给，而是 **inject 执行时看到的 provides 对象/实例与创建时不同**。

身份比对结果更糟：`inject` 选的是 `r.parent.provides`（pid 1），实例自己的
`appContext.provides`（pid 2）里也**没有** `routerKey`，两个对象不同且都不含 key。说明
`appContext.provides` 在实例创建之后被替换或丢失，不是拷贝问题。

> **R78 已推翻这条的根因判断**：不是 inject 丢上下文，而是入口模块被执行了两遍、
> 建出两个 Vue 应用互相覆盖 `provides`。R77 保留作排查过程，结论以 R78 为准。

用全局捕获的根 `provides`（`window.__rp`）兜底试了一次：`options.routes` 报错清零，但
layout 立刻继续报 `path` / `meta` / `query` 未定义、`createVNode` 里 `gr.ce` 为 null、
`refs of null`，页面变成全白。**这说明丢的不是一个 key，而是整条组件上下文链在创建后失效**；
兜底只能把错误往后推，不能当修法。

## R78（阶段17 第二十四片）：入口模块只能求值一次，否则整条 provides 链会互相覆盖

`<script type="module">` 的入口若用 `JS_Eval(..., JS_EVAL_TYPE_MODULE)`，QuickJS 会
**编译并执行**；同一份源码第二次进入时再建一个 `JSModuleDef`，启动闭包跑两遍。表现不是
"少了一个 key"，而是第二个 `createApp` 把第一个的 `provides` 覆盖掉，`useRouter()` 在
运行时才变成 undefined，日志还会自相矛盾（创建时有 key、运行时没有）。

正确做法是 `JS_EVAL_FLAG_COMPILE_ONLY` 取 `JSModuleDef *`，按 loader 同口径的绝对路径
登记 `module_defs`，再 `JS_EvalFunction` 执行一次；入口名必须与 loader 归一化后的名字一致。

**判据**：日志里同一份入口模块出现两次 `[mod] load`，或两个 `createApp` 启动闭包；先查
入口求值路径，不要先去查 inject / provides。

## R79（阶段17 第二十四片）：litehtml 的 draw 分支可能是 no-op，几何正确不等于能画

`.el-menu-item`（`<a><li>` 结构里的 `LI`）有 placement、`skip=0`、在根路径上，但
`document::draw` 整支跳过它：父级 `A` 的背景能画，`LI` 的背景不画，后处理矩形能画，
对 `LI` 调 `draw()` 仍不画。**不要用"补一次 draw"修**，也不要改 litehtml 源码（R1）。

宿主层按 `ri->get_placement()` 补画是这类"明确支持子集"的正当解法；补画前先用
"A 能画 / LI 不能画 / 后处理能画"三组对照把范围钉死。

## R80（阶段17 第二十四片）：这套栈的像素通道是 ABGR，不是 ARGB

`0xFF | r<<16 | g<<8 | b` 会把 `#ECF5FF`（236,245,255）画成浅粉橙、把 `#409EFF`
画成橙色。正确编码是 `0xFF | b<<16 | g<<8 | r`。纯洋红/纯黄这类 R=G 或 B 对称的颜色
测不出通道序，必须用"三通道都不同"的颜色验证（本片用 Element Plus 选中态色）。

## R81（阶段17 第二十五片）：CSS 变量要在样式表进 litehtml 前展开，且只认第一次定义

Element Plus 的 `var(--el-color-primary)` / `var(--el-menu-bg-color)` 在 litehtml 里是非法值，
整条声明会被丢掉。做法是在 `import_css` 里先收集 `--name: value` 再展开 `var()`；
**同名变量只认第一次出现**，因为默认浅色档在前、`.dark` 覆盖在后，取最后一次会把深色
主题套到浅色页面。`var(--x, fallback)` 的 fallback 要保留，嵌套值靠多轮展开（上限 8 轮）。

## R82（阶段17 第二十五片）：Vue 的 `:style` 数组靠 `style[key]`，缺一个 camelCase 就整条丢

`patchStyle` 对普通属性写 `style.paddingTop = '81px'`。宿主只给 23 个预设属性装了
accessor 时，未列出的键会落成普通 JS 属性，DOM 的 `style` 属性仍是 `null`，
`computed paddingTop` 是 `0px`——看起来像"Vue 没写"，其实是宿主没接。补齐 camelCase →
hyphenated 的映射后，`getAttribute('style')` 与 computed 同时正确。

## R83（阶段17 第二十五片）：litehtml 的 fixed 包含块原点会落到静态父级

`.el-overlay` 声明 `position:fixed; top:0; right:0; bottom:0; left:0`，实测 rect 是
`1100x1000@244,551`，dialog 被推到 `779,775`（视口外）。上游对 fixed 的 right/bottom
不撑宽，原点也按静态父级算。明确支持子集里改成 `position:absolute; left:0; top:0;
width:100%; height:100%` 可把几何拉回 `0,0`；但绘制分支仍可能不画，几何正确不等于可见。

## R84（阶段17 第二十五片）：验证"临时出现"的 UI，抓图时刻必须落在它的存续窗口内

Element Plus 弹窗在 smoke 里只开约 1.1 秒：打开 → 空提交 → 填名 → 保存关闭。用
`--settle 2200` 抓图，正好落在保存关闭之后，截图上没有遮罩/对话框，于是被误判成
"litehtml 不画 fixed 子树"，绕了一大圈。正确做法是先用 MutationObserver 或 DOM 日志
确认目标元素此刻的 `display`/矩形，再选 `--settle`（本例 1500ms）。一张静默图不能反推
"引擎不画"；先证明元素当时可见，再谈绘制。

## R85（阶段17 第二十六片）：内联 SVG 要序列化成独立子树，`currentColor` 必须当场换成具体色

litehtml 的 `svg` 只是一个空元素，`path`/`d` 不会进绘制。正确路径是把 DOM 子树
序列化成一份独立 `<svg>`（保留 `viewBox`/`d`/`fill`/`stroke`/`transform`，跳过
class/id/style/aria/data），再交给 nanosvg 光栅化。`fill="currentColor"` 不能原样丢给
nanosvg（它不认识 CSS 变量），必须取元素 `css().get_color()` 换成 `#rrggbb`；`<use
href="#id">` 也要按 DOM id 展开，否则图标精灵只有一个空引用。

## R86（阶段17 第二十六片）：先证明它是"页面图标"，再贴；没有 render item 不能兜底成 16×16

登录页曾经在 `0,0` 和 `496,400` 各多出一枚小图标，后者在截图上是一面粉色小旗。它们
不是布局算错，而是两类不该按图标贴的 SVG：iconify 的 sprite 容器（挂 `body`、`0,0`）
和 `<img>` / `class="img"` 里的 fallback SVG。把"没有 render item 就按父级 placement
兜底成 16×16"当成通用规则，会把隐藏插图裁成一个小角贴到页面中间。顺序必须是：
先看 `display`/`visibility`，再按父元素 `body`/`img`/class `img` 排除，最后才谈位置。

## R87（阶段17 第二十七片）：补 XHR 不是补 API，是补 axios 的默认通道

axios 1.x 在浏览器里先看 `typeof XMLHttpRequest`；有 XHR 就走 XHR 适配器，没有才退到
fetch。只补 fetch 时后台页看起来能跑，但一行请求就停在"没有 XMLHttpRequest"上。
XHR 的 `send()` 在本引擎里是同步完成、事件在返回前派发；这与"同步请求"的既有口径一致，
也和 fetch 的 Promise 微任务不同。不要为了"更像浏览器"硬加定时器把事件推到下一帧：
axios 在 `send` 前已装好 `onloadend`，同步派发能正常结算；改成异步反而要再补一套
"事件队列和 tick 对齐"的状态。

## R88（阶段17 第二十八片）：Blob 先用文本承载，别假装它是真二进制

`Blob` 的 parts 在引擎里最终是 UTF-8 字符串；`size` 按 UTF-8 字节算，`text()` 直接返回。
这对 JSON/CSV/文本上传够用，但**不要**把 `new Blob([pngBytes])` 当真正的 PNG：字节经
`String()` 会丢高位，`arrayBuffer()` 也只是把文本重新编码回去。做图片预览/上传时，
要么走 data URL，要么先把二进制接到宿主（原生桥的文件读入），不要在这个近似层上加
"看起来能显示"的特判。

`FormData._encode()` 生成的是文本 multipart；`XHR.send(formData)` 只补 `Content-Type`，
不补每个 part 的二进制边界。文本字段与文本文件能过，真正的图片/视频上传不能宣称支持。

## R89（阶段17 第二十九片）：`--base-url` 只解析站点根路径

登录页第一版把**所有**相对 URL 都拼到 `--base-url` 上，结果 `platform-config.json`
（页面自身静态配置，`/platform-config.json` 开头带斜杠）被发到 API 服务；服务没起时
Promise 拒绝，整个登录页白屏。规则：只把 `url[0]=='/' && url[1]!='/'` 的**站点根路径**
拼到基准，`foo.json` / `./foo` / `file://` / `data:` 一律不动。页面静态资源走本地目录，
接口走 `--base-url`，两条路不能混。

## R90（阶段17 第三十片）：`render_image_load` 的回退只看扩展名，不猜格式

`stbi_load` 按**路径**读，`data:image/...` 和 `https://...` 都不是路径，失败信息会写成
`unknown image type` 或 `can't fopen`。文件型 SVG 的回退只用扩展名 `.svg` 判定一次，
不把每个失败图片都丢给 nanosvg 解析（会拖慢整页）。data URI 和远程图片要另走
"内存/网络字节 → `stbi_load_from_memory` / `nsvgParse`"的入口，混进文件路径回退里
只会让日志更难读。

## R91（阶段17 第三十一片）：base64 解码的累加器不能是 8 位

第一版用 `unsigned char acc = (acc << 6) | v`，每 6 位截掉高位，data URI 里的 PNG/SVG
都解出坏字节，表现是"节点在、图片不画、日志说加载失败"。规则：base64 用 32 位累加器，
按 `bits >= 8` 循环吐字节；nanosvg 的 `nsvgParse` 会改写输入缓冲区，同一个字符串不能
解析两次，内存 SVG 必须一次解析后直接 `nsvgRasterize`。

## R92（阶段17 第三十二片）：图片格式失败要分"没路径"和"不认识字节"

`stbi_load` 只认路径，`stbi_load_from_memory` 只认 stb 支持的格式；两者都失败时不要
直接写"图片加载失败"。顺序是：内存 stb → 开头/`hint` 判断 SVG 走 nanosvg → 其余交给
WIC（WebP/GIF 等系统编解码器）。WIC 的 COM 初始化用 `COINIT_MULTITHREADED`，
`RPC_E_CHANGED_MODE` 也继续用（线程上已有 STA），失败才退出。

## R93（阶段17 第三十三片）：原生能力只从 `__miniNative` 一个口进

JS 侧不直接摸 Win32：`__miniNative(method,a,b)` 是唯一同步出口，`window.miniEle` 只是
Promise 包装。未知 method 必须抛 TypeError，不能返回 `undefined`——否则调用方
`.then` 成功、实际什么都没发生，比报错更难查。原生入口全部放 `native_win.c`，
`windows.h`/`commdlg.h`/`shellapi.h` 不进 `js_dom.cpp`（R39 的同类纪律）。

## R94（阶段17 第三十四片）：打包脚本必须自带冒烟，不然坏包会直接发给用户

`tools\package.ps1` 复制完 exe/页面后先跑一次 `--dump` 冒烟，退出码非 0 就 throw，
不生成 zip；`Compress-Archive` 只压 `dist\*` 的内容，不把上一版包/日志压进去。
脚本里不写死用户目录：cmake 从 PATH 找、MinGW 从项目内 `codeblocks-...` 加，
找不到就报错，不静默用旧 exe。

## R95（阶段17 第三十五片）：Element Plus 的"0 高卡片"必须从 compat 样式修，不动上游

`el-card` 的 `display:flex;flex-direction:column` 在 litehtml 里自动高度恒为 0，
不要改 litehtml 的 flex 布局代码去赌回归；只在 `miniele-compat` 里对
`.el-card`/`.el-card__body` 做块级降级，并加 `tests\element_card.html` 守住。
输入框的 inset box-shadow 同理，换成 1px 实线边框。

## R96（阶段17 第三十六片）：文件输入只走 `data-mini-file` + `mini-file:///` 两条线

- 选中路径只写在元素 `data-mini-file` 上，不塞 JS 全局表；`files` 访问器按属性现造。
- `URL.createObjectURL` 返回 `mini-file:///` 本地路径，`resolve_url` 负责还原；
  不要返回 `blob:` 假 URL，图片加载器不认。
- `FileReader` 读路径必须走 `__miniReadFile`（C 侧读字节 + base64），不要用
  `String(file)` 或 `_text()`，那会把二进制变成 `[object Object]`。
- 无头测试用 `WEBGLANCE_FILE_PICK` 跳过对话框；生产代码不许依赖这个变量。

## R97（阶段17 第三十七片）：二进制 body 不许走 JS 字符串 → C 的编码转换

- `JS_ToCString` / `JS_ToCStringLen2(cesu8)` 都会编码：0x80–0xFF 变成两字节，
  PNG 的 `89 50 4e 47` 会变 `c2 89 50 4e 47`。二进制内容必须 base64 过桥。
- `FormData._encode` 统一返回 `{body,contentType,base64}`；XHR 透传标志，
  `__miniRequest` 第 6 参数为真时按 base64 解码。
- 普通文本 body 用 `JS_ToCStringLen` 保留 NUL，不要退回 `JS_ToCString`。
- 新增二进制路径必须用“文件段长度 + 魔数”双断言，不能只看 HTTP 200。

## R98（阶段17 第三十八片）：控制台只在“独占”时隐藏

- 判断依据是 `GetConsoleProcessList` 的进程数，不是 `--silent` 参数：
  `n <= 1` 才是双击启动，`n >= 2` 说明有 shell 在等输出，不能隐藏。
- 隐藏只动 `GetConsoleWindow()` 返回的窗口，不 FreeConsole，避免影响 stderr。
- `--version` 必须仍然能从 shell 读到，改动后要实测。

## R99（阶段17 第三十九片）：写盘必须先过保存对话框

- 不暴露裸 `writeFile(path, data)`：页面能任意指定路径就等于本地文件写入漏洞。
- 只允许 `saveFile(defaultName, base64)`：用户选完路径后 C 侧才写；写失败
  resolve `null`，不要返回成功。
- `readFile` 的相对路径按页面目录解析，读不到 resolve `null`，不要拿空串冒充。
- 原生桥新增方法必须同时补 `tests\native_bridge.html` 或独立页面断言。

## R100（阶段17 第四十片）：图片尺寸不能在 JS 层猜

- `naturalWidth/Height` 必须问页面层要原始尺寸，不要在 JS 里按 `src` 路径猜；
- 本地文件与 data URI 可以同步解码，http(s) 不得在属性读取里阻塞等网络，只查缓存；
- 页面层的活动页指针要在**脚本执行前**登记，否则脚本里第一次读永远是 0；
- 读不到尺寸时 `naturalWidth/Height = 0`、`complete = false`，不要伪造 1。

## R101（阶段17 第四十一片）：`Image` 必须是真元素

- `new Image()` 返回的必须是 `<img>` 元素（同一个包装路径），不要返回普通对象；
- `w/h` 两个参数只写 `width/height` 属性，不要顺手改布局；
- 构造函数挂全局的时机在 `install_web_api_shim` 之前，shim 里再补别名；
- 新增全局构造/API 后必须在本片测试里补一条"存在且可用"，不能只靠后台回归。

## R102（阶段17 第四十二片）：事件派发必须同时认 `on<type>` 属性

- 浏览器里 `el.onclick = fn` 与 `addEventListener` 是两条入口，派发时两条都要跑；
- 原来的 `dispatch_event` 没有 listeners 就 `continue`，导致 `img.onload` 永远死代码；
- 每个节点先跑监听器、再跑 `on<type>`；`on<type>` 是函数才调用，异常照监听器口径打印；
- `img.src` 的 load/error 只能按"同步可解的本地/data 图"判定，http(s) 不等网络。

## R103（阶段17 第四十三片）：剪贴板只做纯文本，且测试必须恢复

- `navigator.clipboard` 只承诺 `writeText/readText`，不要假装支持 `ClipboardItem`/图片；
- 剪贴板失败 resolve `false`，不要 reject 成"权限异常"骗调用方；
- 测试改剪贴板前先读旧文本，结束时写回；这是用户状态，不能测试完就丢；
- 原生剪贴板走 Win32，不要和 SDL 的剪贴板入口混用。

## R104（阶段17 第四十四片）：`accept` 只过滤对话框，不校验结果

- `<input accept>` 映射到 `lpstrFilter`，不要顺手拒绝用户选中的文件；
- `image/*` 这类子类型通配只能展开常见扩展名，必须留"所有文件"兜底；
- `lpstrFilter` 是多段 `'\0'` 字符串，段与段之间要保留结尾的 NUL，别用普通追加覆盖；
- 对话框过滤器要能被无头验证：把构造逻辑做成纯函数，测试不要弹窗。

## R105（阶段17 第四十五片）：拖入文件只投给上传区

- 不能"窗口任意位置一拖就选中第一个隐藏 input"；只认 `input[type=file]` 自己、
  它的子树、以及 class 带 upload/dropzone/dragger/file-drop 的容器；
- 拖入不弹原生对话框，路径直接走现有 `data-mini-file` → `files` → `FileReader` 链路；
- 落点不是上传区时必须回退原行为（HTML 开新标签），不能把普通拖拽吞掉；
- 坐标先跑一次 `page_mouse_move`，和鼠标 click 用同一套命中，别另写一套。

## R106（阶段17 第四十六片）：`execCommand` 只认 copy，无选区就 false

- 只实现 `copy`；`cut`/`paste`/富文本命令不要假装成功；
- 无选区时返回 false，不能悄悄复制整页；
- 写剪贴板前先让测试读旧文本、结束时恢复，和 R103 同一条；
- 输入框内部选区不在这个出口里，别把页面 Selection 和输入框选区混成一个。

## R107（阶段17 第四十七片）：同步网络只能补发 100% 进度

- `xhr.upload` 的事件顺序要像浏览器（loadstart/progress/load/loadend），但必须承认
  宿主是同步请求，不能伪造多次中间进度；
- `lengthComputable=true`、`loaded==total`，别给进度条一个永远 0% 的假事件；
- 失败路径也要有 `error` + `loadend`；
- 文档写清"一次 100%"，不要让人以为做了流式上传。

## R108（阶段17 第四十八片）：窗口控制走宿主回调，不把 SDL 拉进 js_dom

- `SDL_Window` 只允许在 `main.c` 持有；`native_win.c` 只保存函数指针并转发；
- 没有窗口（`--dump`）时返回 false/0，不抛错、不崩；
- 页面初始化脚本运行在 `page_create`，早于窗口创建，这个顺序限制必须写进文档；
- 新增窗口操作时先把 op 名、参数、返回值在 `bridge_window_op` 里对齐，再改 JS 出口。

## R109（阶段17 第四十九片）：多窗口一窗一进程，别假装 WindowProxy

- 子窗口是独立进程；`window.open` 返回 null，必须写清不能 close/postMessage/写 document；
- 空 URL、about:blank、hash 路由不拉进程；单父页硬上限 8 扇；
- 命令行拼 URL 前拒绝 `"`，尺寸夹取；子进程仍是同一个 exe；
- 如实记录"每个子进程各有一个托盘图标"这个副作用。

## R110（阶段17 第五十片）：demo seed 只进打包副本

- 不许改 `tests\corpus` 源 dist；seed 只注入 `build\dist\app\pure-admin\index.html`；
- 重复打包检测 `id="demo-seed"`，不能叠加多份；
- 写入必须 UTF-8 无 BOM；BOM 会破坏 `<!doctype>` 之前的位置；
- README 必须写清这是 mock 登录态，不是真实鉴权。

## R111（阶段17 第五十一片）：安装器只动自己的目录和 HKCU

- 不抢 `.html` 默认程序，不做文件关联，不写 HKLM；
- 安装目录已存在时只清空这一处，绝不按模式删别处；
- 卸载脚本用系统 `cmd.exe` 全路径，不用裸 `cmd`（本机 PATH 里可能没有）；
- 便携包里的 `install.ps1` 必须能自识别"源就是自己所在目录"；
- 没证书就不宣称签名；SmartScreen 提示要写进 README/边界。

## R112（阶段17 第五十二片）：布局改动先有基线

- 任何 flex/百分比/表格布局改动前，先在 `tests\layout_flex.html` 记录失败数字；
- 验收看 `getBoundingClientRect` 的数字，不看"看起来正常"；
- `--dump-text` 是布局诊断页的标准出口，避免靠截图认字；
- flex 容器自身 0×0 不是"没影响"，是 DOM 几何口径错误，组件库会据此判断可见性。

## 附：三条最容易破的规矩

1. **R1** —— 卡在 litehtml 某个行为不对时，第一反应往往是"改它源码一行就好"。不许。先判断是配置、适配器还是该换 API。
2. **R6** —— 阶段1 渲染通了会手痒想接 JS。忍住，先让文字和裁剪完全正确。
3. **R3 / R4** —— 颜色颠倒、文字偏上/偏下，是这套栈最高频的两个显性 bug，改颜色和写文字前回来对一遍。


## R113（阶段17 第五十三片）：flex 容器必须登记 render item

- `render_item_flex::init()` 不得直接 return，必须像 `render_item_block::init()`
  一样 `src_el()->add_render(shared_from_this())`；
- flex 容器自动高度必须显式写 `m_pos.height`，row 用最高行、column 用主轴总和；
- `gap` 的尺寸从容器可用主轴里扣，不能只挪子项位置；换行判断和行间 cross gap
  都要计入；
- DOM 几何统一按浏览器口径：`getBoundingClientRect` / `offsetLeft/Top` /
  `offsetWidth/Height` 是 border-box，`clientWidth/Height` 是 padding-box；
  不许再把 litehtml 的 content-box 直接交给 JS；
- 改几何口径后必须重跑 `query_geometry` G1/D1、`element_card` 和 Vue/React 语料。

## R114（阶段17 第五十三片续）：img.width / height 必须反射属性

- `img.width` / `img.height` 是 DOM 访问器，不是普通 JS 字段：读要给出布局值，
  写要落到 `width`/`height` 属性并触发重排；
- 非 `<img>` 元素没有属性时读 `width`/`height` 应返回 `undefined`，不要伪造 0；
- 改 `Element.prototype` 的通用属性前先确认不会覆盖组件自己挂的同名字段；
- 图片尺寸回归看 `tests\img_metrics.html` 的 17 项和 `tests\img_wh.html` 的 6 项，
  不只看 `naturalWidth`。

## R115（阶段17 第五十三片再续）：flex 容器不得把绝对子项当普通 item

- `get_lines()` / `calc_intrinsic_size()` 必须跳过 `position:absolute`、
  `position:fixed` 与 `display:none` 的子项，否则 `height:100%` 的绝对子项会先撑大
  行交叉轴，再把普通子项 stretch 成同样的假高度；
- 绝对子项仍要布局：在容器最终内容高度确定后单独 render，百分比高度以内容高度为
  基准，`height:auto` 不得被强制拉满；
- 回归必须包含 `tests\flex_abs.html`（6/0）和 pure-admin `#/welcome` 设置面板，
  不能只看普通 flex 行；

## R116（阶段17 第五十四片）：offsetLeft/Top 不得含 transform，且必须相对 offsetParent

- `offsetLeft`/`offsetTop` 是布局读数：相对**最近的定位祖先/body**外边框，元素自己的
  `transform: translate()` 位移不得加进去；`getBoundingClientRect` 才是含 transform 的
  视觉矩形。两者在 transform 元素上不相等是正常的，不能为了“对齐”把 rect 也改成
  offsetParent 相对坐标；
- 组件库常用 `selected.offsetLeft` 算滑块/游标位移（Element Plus segmented、Ant
  Design 的 tab ink bar），拿文档坐标会在面板滑动/滚动后把滑块推到视口外；
- transform 只做位置平移时，必须把视觉位移单独存字段，不要直接改 `m_pos` 后让所有
  几何读数一起漂移；
- 回归必须包含 `tests\transform_translate.html`（11/0）和 `tests\query_geometry.html`
  （24/0），并且要覆盖 class 里的 transform，不只看 inline style；
## R117（阶段17 第五十五片）：input.checked 与 color-scheme 按浏览器默认行为补齐

- `checked` / `defaultChecked` 是 `<input>` 的访问器，不是所有元素都能读的普通字段；
  其它标签读 `checked` 必须返回 `undefined`，不许伪造 `false`；
- `checked` 的写入要维护 radio 同组互斥：按 `name` 清掉其它同组项；属性赋值不派发
  `change`，只有 click/label 激活才派发 `input`+`change`；
- click 的默认动作必须在事件派发末尾执行，并且先看 `defaultPrevented`：被
  `preventDefault()` 的 click 不得切换 checkbox/radio，也不得转发 label；
- `label` 激活优先找内部第一个 `input`，没有再找 `for=` 指向的 input；不要把
  label 当成普通 div 只派发事件；
- `color-scheme: dark` 影响的是 UA 默认文字色，不是 CSS 变量。litehtml 里读到
  `dark` 时把**默认** `color` 设为白色，显式 `color` 必须仍然优先；没有
  `color-scheme` 的页面保持黑色；
- 不要用“检测 `.dark` class”代替 CSS 属性：项目可能用 `[data-theme=dark]`、
  `prefers-color-scheme` 或别的类名，解析 `color-scheme` 才是通用口径；
- 回归必须包含 `tests\label_activation.html`（10/0）和 `tests\color_scheme.html`
  （3/0），并重跑 pure-admin 深色主题的截图与计算色，不只看面板背景是否变黑。

## R118（阶段17 第五十六片）：兼容兜底不得硬编码主题色

- 桥层给第三方源码补绘制（`compat_draw_menu_items` 这类）时，颜色必须来自
  `element::css()` 的计算值，不能写死浅色主题的 `#ecf5ff`/`#409eff`；
- CSS 自定义属性已经支持动态级联，遇到“变量没生效”先写最小用例验证
  `tests\css_variables.html`，不要直接加硬编码兜底；
- 兜底只补 litehtml 确实不绘制的部分（背景/文本），不能绕过 litehtml 的样式结果；
- 改选中态颜色后必须同时拍浅色和深色两张图，并核对选中项计算背景/文字色，
  不能只看一张截图；
- 回归必须带 `tests\css_variables.html`（6/0），确认运行时 class 切换后子元素变量
  仍然更新。

## R119（阶段17 第五十七片）：filter 只做根级 grayscale / invert

- 根级 `filter: grayscale()` / `invert()` 是 pure-admin 灰色/色弱模式的唯一依赖，
  必须保持可用；其它 filter 函数不要在未验证前声称支持；
- 后处理只改 RGB，保留 alpha；像素格式仍是 `0xAABBGGRR`；
- 后处理放在页面内容（含 SVG 图标、canvas、光标）之后、原生横幅之前；
- 新增 filter 函数必须配像素取证（不能只断言 computed 字符串）；
- 非根元素 filter 不生效是已知边界，不要用桥层逐元素模拟，除非另有专门切片。

## R120（阶段17 第五十八片）：opacity 用有效透明度，不冒充组合成

- 绘制时用 `m_effective_opacity = 自身 opacity × 父元素有效透明度`，不要只乘自己的；
- 只对文字、纯色背景、边框乘 alpha；图片、SVG、canvas 未接入前必须在文档里写明，
  不能悄悄按不透明画；
- `getComputedStyle(el).opacity` 返回自身值，不返回有效值；
- 像素验收必须包含“父子各 50% 叠加”的样本，并明确它不是浏览器离屏组合成；
- 新增不透明覆盖（图片/图标）时，必须在 `tests/css_opacity.html` 增加对应像素样本。

## R121（阶段17 第五十九片）：图片类绘制必须走 layer.opacity

- `<img>`、背景图、内联 SVG、canvas 的透明度统一从 `background_layer.opacity`
  或元素 `get_effective_opacity()` 取，不要各自另算一套；
- 不改 `document_container::draw_image()` 的签名来传透明度；容器可见的只有
  `background_layer`；
- SVG/canvas 的 RGBA 缓冲区不要原地改 alpha（可能共享/缓存），在 blit 时乘；
- 菜单兜底绘制禁止再写死 `0xFF......`，背景/文字都要乘 CSS alpha × 有效透明度；
- 新增图片类绘制入口时，必须在 `tests/css_opacity_assets.html` 增加像素样本。

## R122（阶段17 第六十片）：阴影必须只画外侧，未知颜色必须跳过

- litehtml 只保存原始 `box-shadow` 字符串，解析和绘制在容器；`document_container`
  的 `draw_box_shadow()` 必须保持非纯虚默认 no-op，避免影响其他容器；
- 禁止用整块圆角矩形填充阴影：透明元素（tab、图标按钮）会把整块阴影漏出来，形成灰块；
  只画盒子外侧环带，blur 用多层近似；
- 颜色解析失败（`var(...)`、`currentColor`、未知关键字）必须整条跳过，绝不能回退成黑色；
- `inset`、多阴影不画；只取第一条外阴影；
- 任何阴影改动都要复跑 `tests/box_shadow.html`，并在 pure-admin 上确认激活 tab 与
  左下折叠按钮无灰块。
## R123（阶段17 第六十一片）：outline 不能参与布局

- `outline` / `outline-offset` 只保存原始字符串，容器 `draw_outline()` 默认 no-op；
- outline 在边框之后绘制，禁止修改盒模型、padding、border、滚动范围；
- 颜色未知（`var(...)`、`currentColor`、`auto`）整条跳过；`none`/`hidden` 不画；
- `outline-offset` 只接受 px；负值向盒内画；
- 行内盒暂不画 outline；`dashed`/`dotted` 当前按实线，新增样式前先在 `tests/outline.html`
  加样本。
## R124（阶段17 第六十二片）：object-fit 只改目标矩形，不改布局

- `object-fit` 只保存原始字符串，通过 `background_layer.object_fit` 传到容器；
- 布局阶段 `el_image` 的尺寸、盒模型、滚动范围不变；只在 `draw_image()` 里算目标矩形；
- 空串/未知值必须保持旧 fill 行为；`cover` 必须用 `clip_box` 裁剪，不能画到盒子外；
- 统一以内容盒居中；`object-position` 未实现前，不要按元素方向做隐式偏移；
- 新增 fit 值时在 `tests/object_fit.html` 加样本，并确认 `img_wh` 不回归。
## R125（阶段17 第六十三片）：object-position 只改目标矩形原点

- `object-position` 与 `object-fit` 同层：只保存原字符串，通过 `background_layer` 传给容器；
- 布局尺寸不变；只在 `draw_image()` 里对 `(w-dw)` / `(h-dh)` 剩余空间做偏移；
- 单值 `top/bottom` 只改 y，其余单值只改 x；两值遇到 `top left` 要交换；
- 未知关键词、`calc()`、空串一律回退居中，不得回退到左上或负偏移；
- 新增映射必须同时补 `kCssProps`（`style.objectPosition`）与 `k_computed_props`
  （`getComputedStyle().objectPosition`），只补一处会出现 `undefined`。
## R126（阶段17 第六十四片）：圆角裁切只改 alpha，不改 RGB

- 图片圆角只用 `rr_coverage` 的覆盖率乘 alpha，RGB 三通道保持采样结果；
- `MKE_RGBA(r,g,b,a)` 的 r 在最低字节，读回/重建颜色时不要按 RGB 高位顺序拆；
- 圆角几何按元素盒 `border_box` 算，图片目标矩形可以比盒子大（cover）；
- `corners` 全零必须退化为旧的方形 `render_draw_image`，保证无半径页面零回归；
- 只承诺 `<img>`；父容器 `overflow:hidden` 的圆角裁剪是另一条路径，不要混为一谈。
## R127（阶段17 第六十五片）：圆角裁剪必须在像素入口统一生效

- 裁剪栈每层保存“矩形 + 可选圆角几何”，不要只保留最顶层的圆角；
- `blend_px` 是所有绘制路径的唯一像素入口，圆角覆盖率必须在这里乘，不能只在某个
  draw_* 函数里做，否则文字/canvas/渐变会漏；
- 矩形边界仍由 `ctx_clip_bounds` 管，圆角只负责边界内的额外覆盖率；
- 嵌套圆角逐层相乘，不要尝试把两个圆角矩形布尔合并成一个；
- 四角全零的 `set_clip` 必须退化为普通矩形裁剪，保证无圆角页面零回归。## R128（阶段17 第六十六片）：字距和阴影必须走同一条文本路径

- `letter-spacing` 的宽度和绘制必须用同一个 `text_advance` 口径；宽度加了 spacing
  而绘制没加，会出现末尾空白/文字重叠；
- 阴影只取第一条，按 `(dx, dy)` 先画阴影再画正文；软阴影的 9 点权重之和要归一到
  1，别让整体文字被阴影染重；
- 解析阴影颜色遇到未知值回退 `currentColor`，不要直接丢弃整条声明；
- `document_container` 的新虚函数必须有默认实现，回退到旧 `text_width` / `draw_text`，
  避免未接线的容器编译不过或行为突变；
- 新增属性必须同时补 `kCssProps` 与 `k_computed_props`，只补一处会出现 `undefined`。

## R129（阶段17 第六十七片）：fixed 表格只改列宽计算，不改单元格布局

- `table-layout` 用 raw 字符串读，不要塞进关键字白名单；litehtml 的关键字解析有
  内部 `map`，缺项会直接 `map::at` 崩溃；
- fixed 分支只在 `fixed_layout && block_width && !is_auto && block_width > 0` 时启用，
  其余路径保持 auto，保证旧页面零回归；
- 列宽总和必须严格等于表宽：指定列/auto 列/比例分配之后，把取整误差补到最后一列；
- 单元格内容不得反向撑列；内容溢出交给 `overflow` / `text-overflow`；
- 不实现 `colspan` 的列宽重分摊，遇到跨列按首行宽度走。

## R130（阶段17 第六十八片）：后处理 filter/transform 必须按元素边界，不得重复位移

- `filter` 只按元素自身矩形做后处理，遍历深度从深到浅；根级 filter 仍是整页，
  不要把所有元素都当成根；
- 同一个元素只处理一次；父子都带 filter 时子先处理，父再处理，顺序不能反；
- `transform` 只改绘制偏移，不改布局位置；`offsetLeft/Top` 必须继续返回未平移的
  布局坐标，否则组件库算滑块会漂；
- 子元素的 `m_pos` 已经相对父级，父级平移后由 `get_placement()` 传导，禁止再手动
  平移子树，否则文字/图片会走两倍；
- 百分比 translate 以元素 border-box 为基准（`content_width()/content_height()`），
  不要把 margin 算进去；
- `color-scheme: light dark` 只在系统深色时改默认前景，`light` 必须保持黑字；
  不实现 `prefers-color-scheme` 媒体查询，组件库的 class 切换仍是主路径。