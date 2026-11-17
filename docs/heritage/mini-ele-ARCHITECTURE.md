# 架构设计

## 1. 一句话架构

```
HTML 文本
   │  ① 解析
   ▼
DOM 树（阶段1: litehtml 自带解析器 → 阶段2: Lexbor）
   │  ② 样式计算 + 布局（litehtml：盒模型、行内盒、margin 折叠）
   ▼
绘制指令（draw_rect / draw_rounded_rect / draw_text / draw_image / clip）
   │  ③ 光栅化（olive.c + stb_truetype → RGBA 帧缓冲）
   ▼
RGBA 像素
   │  ④ 上屏（SDL3 texture / surface）
   ▼
桌面窗口

JS（QuickJS）──⑤ 读写 DOM + 注册事件──▶ 标记脏节点 → 重排重绘
```

## 2. 为什么是这套组合

### 2.1 为什么需要 litehtml
HTML+CSS 写界面，真正难的不是"画矩形"，是**排版**：
- 块级 / 行内盒、行框、文字自动换行
- margin 折叠（margin collapse）
- BFC（块格式化上下文）
- 浮动、定位、层叠

LVGL 这类控件树框架里，这些**从底层数据结构就没有**，改源码补齐行内盒等于重造 litehtml（估算 1~2.5 万行侵入式改动）。litehtml 就是为这件事写好的轮子，直接用它，省掉整条最贵的活。

### 2.2 为什么是 olive.c 而不是 Skia / Blend2D / Cairo
litehtml 给绘制端的接口非常"朴素"：矩形、圆角矩形、边框、文字、图片、裁剪。**它极少吐出任意贝塞尔路径**（普通 UI 页面几乎不用自定义 path）。所以重型矢量引擎的能力用不上，却要付体积和编译代价。

| 候选 | 结论 | 原因 |
| --- | --- | --- |
| Skia | ❌ 排除 | GN+Python 编译地狱，静态链接几十 MB，和"轻量"目标对立 |
| Blend2D | ❌ 排除 | C++、带 JIT，体积与编译复杂度都超标 |
| Cairo | ❌ 排除 | 依赖 pixman，链长、体积大，API 偏老 |
| NanoVG | ❌ 排除 | GPU 路线，需要 GL 上下文；渐变/文字/阴影支持不足，对 HTML 页面坑多 |
| tiny-skia | ❌ 排除 | Rust，引入第二套工具链；文字支持弱 |
| **olive.c** | ✅ 采用 | 单头文件、纯 C、零依赖、直接输出 RGBA 缓冲，矩形/圆角/填充/裁剪原生支持 |

代价：**没有文字**，也**没有复杂特效**（box-shadow 模糊、filter、径向渐变）。
→ 文字用 `stb_truetype` 自己补；复杂特效列入 MVP 黑名单，后期需要再说。

### 2.3 为什么不改 LVGL
LVGL 想对齐标准 CSS，是**结构性改造**：
- 梯度1（只做块级布局）≈ 2000~5000 行内核改动，还要锁死版本、无法合并上游
- 梯度2（支持行内文字流）≈ 10000~25000 行，等于在 LVGL 里重造 litehtml
- 梯度3（margin 折叠 / BFC / 层叠上下文）≈ 3 万行以上，多人项目级别

而且 LVGL 所有自带控件都依赖原生布局逻辑，改底层要全量回归。
**结论：LVGL 一行源码都不改。** 如果将来要用它，只用它做 App 外壳（和 Clay 同一个位置），页面渲染管线保持独立。

### 2.4 Clay 的位置（很容易搞错）
Clay 是 immediate-mode UI，和 CSS 盒模型是两套东西，**硬耦合会非常痛苦**。

- ❌ Clay 不做页面布局
- ✅ Clay 只做 App 原生外壳：窗口菜单、托盘、设置面板、原生弹窗
- ✅ 两棵 UI 树（页面 vs 外壳）完全隔离，各自独立的绘制与命中测试
- 阶段5 落地时的分工：**菜单条与下拉面板用 Clay（`ui_shell.c`），托盘不用 Clay**——托盘是 Win32 系统对象（`Shell_NotifyIcon`），根本不是一块可以"排"的 UI。

### 2.5 为什么分阶段接入 Lexbor
直接拿 Lexbor DOM 去喂 litehtml，需要先写一层 DOM 适配器（litehtml 只认它自己的 `document_container` + 内部 dom 接口），这是历史放弃率最高的地方。

所以：
- **阶段1** 用 litehtml 自带 HTML 解析器，先验证"布局→绘制→上屏"整条管线
- **阶段2** 再把解析器换成 Lexbor，管线其余环节不动

风险被隔离在一个已知可用的基线之上，出问题时能立刻判断是"适配器写错了"还是"渲染本来就坏"。

**阶段2 实际怎么做的（已完成，结论留档）**
litehtml 的 `document::createFromString()` 本身就是三步：建 document → 把解析树的节点翻成 element（私有 `create_node`）→ `finalize_from_external_root()`。第一步和第三步是公开接口，只有第二步是私有的。所以桥接层不去碰 litehtml 内部，而是**照着 `create_node` 的规则，用自己的数据源（Lexbor DOM）重做第二步**：

| create_node 的规则 | 桥接层的对应实现 |
| --- | --- |
| 元素 → `create_element(tag, attrs)`，由它决定用 `el_para`/`el_image`/`el_style` 还是通用 `html_tag` | 元素 → `collect_attributes()` 收属性 → `document::create_element()` |
| 文本 → `container->split_text(on_word, on_space)` 产出 `el_text` / `el_space` | 文本 → 同样调 `split_text`，不自己造文本节点 |
| `<script>` 子树 `parseTextNode=false` | 标签名为 `script` 时整段不拆分 |
| 根元素取 `root_elements.back()` | 取文档节点的最后一个元素子节点 |
| 兼容模式影响 `html_tag::set_attr` | `compat_mode` → `document_mode`，且必须在 `create_element` 之前 `set_document_mode()` |

两条纪律：**Lexbor 的 DOM 翻完立刻 `lxb_html_document_destroy()`**（litehtml 侧不持有 Lexbor 指针，两套内存生命期不纠缠）；**桥接失败必须回退 gumbo 并打日志**（否则"出图一样"可能是因为根本没走桥接，验收就失去意义——阶段2 验收时专门用 `[page] 解析器 = …` 这行日志堵这个漏洞）。

CSS 解析与选择器**仍在 litehtml 内部**，Lexbor 只提供 DOM 树。所以 README 里"HTML 解析 + DOM"归 Lexbor、但"CSS 布局"仍归 litehtml，两者不重叠。

### 2.6 阶段3 的关键决策：谁持有可变 DOM

要让 `document.getElementById("x").style.color="red"` 生效，必须有一个**能被 JS 改的 DOM**。查 litehtml 源码的结论是它给不了这个：

| litehtml 的能力 | 事实（源码位置） | 后果 |
| --- | --- | --- |
| `document.h` 里的 getElementById | **不存在** | 元素查找得我们自己实现 |
| `html_tag::set_attr` | 只改属性，不重算样式（`html_tag.cpp:87-122`） | 改完 style 属性不会自动生效 |
| `html_tag::compute_styles()` | 会读 `get_attr("style")`（`html_tag.cpp:372-393`） | 重建元素时才会重新读 |
| `document::render()` | 只重跑布局，**不重建样式**（`document.cpp:521-570`） | 只 render 一遍改不动颜色 |
| `rebuild_render_tree()` / `update_styles()` | **私有**（`document.cpp:893-960`） | 外部调不到 |
| `append_children_from_string()` | 会 rebuild，但只处理子节点；空串会追 head/body 副本，`replace=true` 会清空整棵树 | 两不可用 |

于是定下架构：**Lexbor 是 canonical DOM（JS 只改它）**，JS 改完如果脏标记为真，就**整棵重建 litehtml 文档**再 `render()`。这是 litehtml 这种静态渲染器的标准做法，也把"改样式要不要重排"这类问题一次性绕开了——反正重建一次所有盒子都是新的。

代价：一次 DOM 变更 = 一次完整的 element 树重建 + 一次全量布局。对阶段3 的验收页（十几个节点）是毫秒级；将来接动画帧才需要增量更新，那属于阶段4 的立项内容。

配套的两个事实：
- `element::select_one/select_all(string)` 在 litehtml 里是**公开**的，所以 querySelector 本可以在 litehtml 层做；阶段3 自研实现只认 `#id` / `.class` / `tag`（够验收，复杂选择器会打日志并返回 null）。
- 一个 litehtml 文档**只能 `finalize_from_external_root()` 一次**，所以重建必须造新 document，不能复用旧的。

### 2.7 阶段4 的关键决策：命中测试、事件归属与文档滚动

阶段4 要同时解决三件事（点击回调、滚轮滚动、resize 重排），而 litehtml 只肯包办其中一小半。所以先把它**肯做**和**不肯做**的分清楚：

| 问题 | litehtml 给的 | 我们要补的 |
| --- | --- | --- |
| 命中了哪个元素 | `on_mouse_over / on_lbutton_down / on_lbutton_up(x, y, client_x, client_y, redraw_box)` 内部做矩形命中，`get_over_element()` 公开可取 | 无——直接用它的结果 |
| 悬停光标 | `document_container::set_cursor(const char*)` 给 CSS 光标名 | 主循环轮询 `page_cursor()` 换成 SDL 光标 |
| `click` 语义 | 没有（只有 down / up） | 自己拼：down 与 up 命中**同一个节点**才算 click |
| 文档级滚动 | 没有（`on_scroll` 只管 `overflow` 容器） | 自己存 `scroll_y`，自夹范围 |
| 元素 → JS 对象 | 没有（litehtml 无 id 查找接口） | 旁表 + 沿父链上溯 |
| 监听器存放 | 没有 | 按 **Lexbor 节点**存在 `js_engine` 里 |

由此定下三条坐标纪律，它们是阶段4 所有 bug 的来源：

1. **命中测试用文档坐标**：`hit_node()` 传 `(x, y + scroll_y)`，因为 litehtml 的盒坐标是文档坐标，而 SDL 给的是视口坐标。
2. **绘制回调减滚动偏移**：`draw_text`（基线 `pos.y - scroll_y + ascent`）、`draw_solid_fill`、`draw_borders`、三种渐变、`draw_list_marker`、`draw_image`、`set_clip` **全部**减 `scroll_y`。少改一处就会出现"某个元素跟着滚动、另一个不跟"的错位。
3. **`document::draw()` 的 clip 也是文档坐标**：`page_render` 必须传 `position(0, scroll_y, w, h)`。传 `(0,0,w,h)` 会让 y > 视口的元素被整体剔除——实测表现就是"滚一下下半屏全白，body 底色还在"。这一条写进 `ROADMAP.md` 的阶段4 踩坑记录，因为它最容易在"看起来没动渲染路径"的时候把人绕进去。

**为什么监听器存 Lexbor 节点而不是 litehtml 元素**：litehtml 那一侧每次 DOM 变更都要整棵重建（阶段3 的结论），元素指针会全部失效；Lexbor 树是 canonical，节点指针在 JS 改 DOM 期间一直有效。因此 `javascript` 侧的监听器和"按下过的节点"（`down_node`）都按 Lexbor 节点存，重建后只需清 `over_node`（那是 litehtml 元素，确实作废了），`down_node` 必须保留，否则按下时改了样式的按钮就点不响。

**事件改 DOM 后的处理**：与阶段3 一致——`js_take_dirty()` 取脏标记 → `rebuild_if_dirty()` 重建 litehtml 文档 + `render()` + 夹滚动。接在 move/leave/down/up 四个入口。代价是"一次事件一次全量重建"，验收页毫秒级，但动画帧仍然不能这么做。

**滚动策略**：`scroll_y ∈ [0, max(0, docHeight - viewHeight)]`，滚动后不重排（渲染树不动，只改绘制偏移），因此滚轮极便宜；只有 resize 才重排。

### 2.8 阶段4.5 的关键决策：脏矩形为什么要两层 clip

阶段4 之后每个鼠标事件都整屏重画。但桌面外壳的常态是"指针一直在动"，而 hover 换色只改一个 60x36 的按钮——整屏 630,000 px² 的重画量里 99.7% 是白画的。阶段4.5 把这笔开销砍掉。

**脏区怎么来**：litehtml 的四个鼠标入口 `on_mouse_over / on_lbutton_down / on_lbutton_up / on_mouse_leave` 都带一个 `redraw_box` 回调，参数是**文档坐标**的盒子，它会在悬停元素切换、按下/松开改样式时告诉我们"哪块要重画"。阶段4 里这个回调是空 lambda（直接丢弃），阶段4.5 把它接进 `struct page` 的脏区字段（**视口坐标**，`y -= scroll_y` 换算）。

**三种脏状态**（不是布尔）：

| 状态 | 含义 | 谁设 |
| --- | --- | --- |
| `dirty_full = 1` | 整屏重画 | 滚动 / resize / JS 改 DOM 后整棵重建 / 窗口重新暴露 |
| `dirty = 1` | 只画一个矩形 | 鼠标入口的 `redraw_box` |
| `dirty = 0` | 缓冲区内容仍然有效 | `page_render` / `page_render_dirty` 画完就清 |

滚动和 resize 必须整屏：所有元素坐标都变了，只补一块等于留残影。`rebuild_if_dirty` 同理——litehtml 文档是整棵重建的。

**两层 clip，缺一不可**（这是局部重绘唯一容易做错的地方）：

1. **ctx 裁剪栈（视口坐标）**：保证没有任何元素能画到脏区之外，缓冲区其余部分保留上一帧内容。
2. **`document::draw()` 的 clip（文档坐标）**：litehtml 用它自己跳过不在脏区里的盒子——局部重绘才是真的省了绘制，而不是"整屏画一遍再裁一刀"。
3. 脏矩形本身先用底色 `render_fill_rect` 清掉，避免上一帧的旧像素留在半透明/圆角边缘。

两个坐标系混用会同时出现两种病症：只给 ctx clip → litehtml 仍整屏遍历（省不到）；只给 doc clip → 元素能画到脏区外（残影）。

**motion 事件合并**：主循环把一帧内的 `SDL_EVENT_MOUSE_MOTION` 只留最后一个，本轮事件处理完再统一命中一次。移动是幂等的（只取决于最后位置），而 down/up/wheel/leave 有顺序语义，所以只有 motion 可以合。

**怎么证明它没画错**：不靠肉眼。`--selftest-dirty` 把同一状态下"脏区重绘"和"整屏重绘"分别画进两块缓冲，逐像素比：464 个悬停位置 + 3 次点击重建 + 3 次滚动 = **470 个用例全等**。这条自检也顺带成了阶段4 三条坐标纪律的回归守卫。

### 2.9 阶段5 的关键决策：外壳覆盖在页面上，谁先谁后

阶段5 把顶栏/菜单做进来以后，"两棵 UI 树"从口号变成了必须落地的顺序问题。

**顶栏是覆盖层，不占页面布局**：窗口仍然是 900x700，页面仍按 900x700 排，最上面 32px 被外壳盖住。这样加外壳**不会触发页面重排**，页面基线图也不可能被外壳弄脏（`frame.png` 从阶段1 到阶段5 一直是 `E4BD404D…2C0B3D`）。反面做法是"给页面让出 32px"：那会让每次改顶栏高度都变成一次全页面重排，而且文档高度、命中测试的 `y` 全部要跟着改。

**一帧的顺序不能反**（`main.c`）：

```
1. 事件：先 ui_pointer_move/down/up → 返回 1 表示外壳吃掉，页面收不到
2. ui_take_dirty() 拿到外壳脏区（视口坐标）
3. page_invalidate_rect(page, 外壳脏区)   ← 让页面把"被盖住那块"重画干净
4. page_render_dirty()                     ← 页面先垫底
5. ui_render(pixels, ...)                  ← 外壳再叠上去
6. 上屏
```

第 3 步是关键：外壳自己是"覆盖层"，它下面那块页面可能是上一帧内容（比如菜单盖住的地方滚动过）。所以外壳一脏，必须先把页面那块标脏，不能直接在外壳上画。

**点击判定不用 Clay 的指针状态机**：`CLAY_POINTER_DATA_RELEASED_THIS_FRAME` 实测晚一帧、且第一帧会凭空报一次（内部 `pointerDown` 的上一态初值），用它会出现"没点就弹面板"。改成布局跑完后用 `Clay_GetElementData(CLAY_IDI("MenuItem", i))` 记下每项的矩形，`down` 记 `press_item`、`up` 时"松开还在同一项"才算点击。Clay 只负责悬停高亮。

**脏区粒度**：外壳 hover / 状态文字只脏顶栏那一条（`0,0,w,32`）；**菜单开合整窗脏**——面板的尺寸位置要等布局跑完才知道，与其做跨帧补偿（会让"渲染完就干净"失效），不如一次整屏。外壳点击是低频操作，这笔开销可以接受。

**arena 与字体**：Clay 默认 8192 元素预留 5.5 MB，外壳只有十几个元素，`Clay_SetMaxElementCount(512)` 后 arena = 445,120 字节。字体只用 regular 并复用页面那份 `msyh.ttc`（`font_blob` 引用计数），不为外壳拉 16.10 MB 的 `msyhbd.ttc`。

**面板贴在哪：锚点校正重排**。面板位置属于布局，但"被点项在哪"要布局完才知道。`ui_render` 最多排两次：先按当前锚点排一次 → `Clay_GetElementData` 拿本帧项矩形 → 锚点不一致就再排一次（`panel_anchor_for()` 把锚点夹在窗口内）。只在首帧展开 / 换项 / resize 时多跑一次。没走 Clay 0.14 的 `CLAY_ATTACH_TO_ELEMENT_WITH_ID`，因为它的基准是项盒子**底边**，而项在 32px 顶栏里垂直居中（底边在 y≈29），要凑到顶栏下沿还得补一个同样是"布局后才知道"的偏移。

**托盘是第三个消息源，但不在 SDL 的循环里**。`Shell_NotifyIcon` 的回调消息只能发给我们自己的 HWND，SDL 的事件泵只转发它认识的消息。于是 `tray.c` 起一个线程：`RegisterClassExW` → `CreateWindowExW(WS_POPUP, 从不 ShowWindow)` → `NIM_ADD` → `GetMessageW`；主线程每帧 `tray_poll()` 三个原子量，拿到"显示 / 隐藏 / 退出"后再**在主线程**调 `SDL_ShowWindow / SDL_HideWindow / 结束循环`。托盘线程不碰 SDL、不碰帧缓冲（R22）。

**托盘菜单的两个 Win32 前提**（窗口态复核时踩出来的，写进 R22 补充条）：

- **窗口必须"可见"才抢得到前台**。完全隐藏的窗口调 `SetForegroundWindow` 一定失败，于是菜单项高亮、`TrackPopupMenu` 却返回 `cmd=0`——现象是"菜单看得见、点不动"。所以托盘窗口改成屏幕外 `-100,-100` 的 1x1 窗口 + `ShowWindow(SW_SHOWNOACTIVATE)`（不进任务栏、不抢焦点、但算"可见"）。
- **必须借前台线程的输入队列**：`AttachThreadInput(my_tid, fg_tid, TRUE)` → `SetForegroundWindow` → `BringWindowToTop` → 解除 attach。否则 Windows 直接拒绝把前台交给一个后台进程的窗口。
- **菜单锚点用 `GetCursorPos()`**：托盘回调是 explorer 转发进来的消息，`GetMessagePos()` 读的是队列里的坐标，实测可能是 `(0,0)`，菜单会整块弹到屏幕左上角；右键那一刻的光标位置才是图标位置。

顺带记一条**输入归属**的结论（R24）：`SDL_EVENT_MOUSE_WHEEL` 自带 `mouse_x / mouse_y`，滚轮归外壳还是归页面必须用它现算。原先靠"上一次 motion 留下的 `over_ui`"，一旦有只发滚轮不发 motion 的输入源（自动化脚本、`SendInput`、`cu.scroll`），压在顶栏上的滚轮会被送到页面。

### 2.10 阶段6 的关键决策：外壳报动作、主循环执行

阶段5 结束时面板里还是占位文案。阶段6 要让它真干活，最容易走歪的路是"外壳自己读文件、自己建页面、自己退出"——那样 `ui_shell.c` 立刻得认识 `page.h`，R20 的分层就破了。

**分层照旧，只加一根单向管道**：

```
面板行点击（ui_shell.c）
  → 记 g_pending_action = UI_ACTION_OPEN / RELOAD / QUIT
  → 收面板 + 整窗脏（和菜单开合同一口径）
main.c 每帧结算
  → ui_take_action() 取走（读完清零）
  → OPEN: 打开文件对话框 / RELOAD: 用 cur_path 重建 / QUIT: running = 0
```

外壳只知道"有三个动作"，不知道动作意味着什么；`page.h` 里也没有任何外壳的痕迹。动作是**一次性**的：取走即清零，不会一帧里执行两次，也不会因为某帧没结算而跨帧重复触发（R25）。

**"打开文件"必须两段式**。`SDL_ShowOpenFileDialog` 是异步的，回调发生在 SDL 的事件泵里，那时去销毁并重建页面会踩到"正在遍历事件队列"的时序里。所以回调只把路径写进静态缓冲 `g_pick_path[1024]`，真正的 `load_page()` 放在主循环里做。

**`load_page()` 抽出来是必须的**：启动、F5、Ctrl+O 三条路都走同一个"读文件 → `page_create` → 应用标题 → 标脏"的流程。三份拷贝一定会漂移（阶段4 就有过 `page_options` 两处不一致的隐患），所以宁可多一层函数。

**关窗的语义改成"隐藏"，代价是一条 hint**。`SDL_EVENT_WINDOW_CLOSE_REQUESTED` 里只 `SDL_HideWindow()`；但 SDL3 默认 `SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE = 1`，最后一个窗口关掉时会补发 `SDL_EVENT_QUIT`，于是"退到托盘"变成"进程退出"。必须在 `SDL_Init` 之前 `SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0")`（R26）。退出只留三个入口：托盘菜单、`Ctrl+Q`、面板里的"退出"行（后者和 `Ctrl+Q` 同一条路径）。

**标题扫源码，不借 DOM**。litehtml 没有 title 接口，Lexbor 与 gumbo 两棵树结构不同（gumbo 路径根本不给 DOM），所以 `extract_title()` 直接扫原始 HTML 文本：找第一个 `<title>`、跳过 `>`、压空白、解五个实体（`&amp; &lt; &gt; &quot; &#39;`）。对两条解析器路径都成立，且不需要把 DOM 借出来。**已知限制**：JS 里 `document.title = …` 不会同步到窗口标题（R27）。

**动作行的两个实现细节**（都是"看起来能用、实际不对"的那类）：

- **行底色必须不透明**。`render_fill_rect` 不做 alpha 混合，半透明的行底色会被画成黑块。悬停色用实色 `#EBEEF2`。
- **悬停高亮差一帧**。Clay 的 `Clay_OnHover` 回调与元素配置在同一帧里跑，回调里写的 `g_row_hover` 这一帧读不到自己刚写的值。所以高亮状态用 `g_row_hover_now / prev` 两个变量，绘制时读 `prev`——比"读不到就每帧都亮"干净。

### 2.11 阶段7 的关键决策：时间由主循环给，滚动位置靠三个函数指针过界

**JS 引擎依旧不开循环、不开线程**。`setTimeout` / `requestAnimationFrame` 只是引擎里的一个队列（`js_timer{id, due, fn, raf, dead, born_tick}`），推进它的是 `main.c` 每帧一次的 `page_tick(page, SDL_GetTicks())`。三条硬约束：

1. **同帧注册的任务不许同帧执行**（`born_tick == tick_id` 跳过）。否则 `requestAnimationFrame` 回调里再 `requestAnimationFrame` 会自激：`due` 就是 `now_rel`，一帧里反复取到同一个任务，实测 3 秒把 rAF 刷到 8128 帧、`setTimeout` 饿死。
2. **每帧上限 64 个回调，rAF 优先**。预算用完留到下一帧，不许一帧跑光。
3. **时钟用相对毫秒**（`clock_base` = 首次 tick 的时刻），不拿 `SDL_GetTicks()` 的绝对值当 `due`。

**JS 不认识 litehtml/olive**：滚动位置通过 `js_host` 的三个函数指针（`scroll_y` / `scroll_max` / `set_scroll_y`）拿到，`js_engine_create(doc, w, h, host)` 因此是 4 参。页面层回填 `host_scroll_y / host_scroll_max / host_set_scroll_y`，setter 夹取后走 `page_scroll(p, y - p->scroll_y)`。这条是 R20 分层在 JS 层的延伸：`js_dom.cpp` 里没有任何 `position`、`document`、`element` 类型。

**事件派发只有一个出口**：`dispatch_event(engine, target, type, x, y, button, delta_y, has_delta, prevented_out)`，公开的 `js_dispatch` / `js_dispatch_wheel` / `js_dispatch_simple` 都转调它。冒泡沿 Lexbor 父链走到 `doc_root_node()`，所以 `document.addEventListener` 就是"挂到冒泡终点"，不需要第二套路径。`preventDefault()` 的结果从 `prevented_out` 回给 `page_wheel()`，页面据此决定滚不滚（滚轮是唯一"JS 能拦住默认行为"的事件）。

**重建的两条顺序**：`rebuild_if_dirty()` 里 **先 `render(width)` → 再夹 `scroll_y` → 最后同步 `cont->scroll_y`**（刚建出来的 document 高度是 0，先夹会把 JS 设的 scrollTop 打回 0）；重建后**按最后的指针位置重判一次悬停**（litehtml 的 hover 挂在渲染树上，重建即清空，没有新 motion 就再也回不来）。两者都写进了 R29 / R30。

**合成顺序多了一条后果**：页面一整屏重绘就会把顶栏与面板的像素盖掉，所以 `page_render_dirty()` 返回"画过"时，主循环必须让 `ui_render()` 跟着重跑（R30）。这是阶段5 "页面垫底、外壳叠上"（2.9）在"页面自己在动"场景下的必然补丁。

### 2.12 阶段8 的关键决策：重建照旧整棵，重绘只看"哪里真的变了"

**能省的那一半是重绘，不是重建**。litehtml 看不见 JS 改过的 DOM（2.6），所以"重建"这一步没法省；但"重建完把整屏 630,000 像素重画一遍"完全没必要——页面上通常只有一两个盒子真的改了。阶段8 就是在重建之后插一层 **快照 diff**：

```
rebuild_if_dirty()
  ├─ 重建 litehtml 树 + render(width)      # 位置/尺寸全部重算（这步省不掉）
  ├─ dirty_from_diff(p)                    # 新树 vs 上一次渲染后拍的快照
  ├─ snap_take(p)                          # 把"这次画出来的样子"作为下一次的基线
  └─ return need                           # 0 = 连重绘都省（DOM 变了但画面没变）
```

**四条不能改的设计约束**：

1. **快照必须在上一次 `render()` 之后拍**。放在重建前拍，新旧两侧指纹都是"新"的，diff 恒为 0——画面上明明变了、脏区算成"没变化"，`--selftest-dirty` 立刻报 996 像素不一致。这是本轮第一个坑。
2. **指纹只混"自己 + 直属文本"**（`lexbor_node_signature()`：属性名+值 与直属文本子节点做 FNV-1a）。混进后代文本的话，改一个字的 `div` 会让所有祖先都"变了"，脏区一路扩到整页，等于白做。
3. **绘制范围取子树并集**（`grow_with_descendants()`）。`element::get_placement()` 是**内容盒**，定宽盒子里没换行的长文本会把字形画到盒子外面（events.html 实测漏 996 px）。同理四周要留 2 px：文字降部与抗锯齿会超出盒子一两像素（实测差异落在脏区下沿外一行、共 2 个像素）。
4. **比对 key 用 Lexbor 节点指针**（两次重建之间指针不变），所以 `p->map` 每轮都得继续维护；顺带把 `js_dom.cpp` 的 setter 改成"先比再写"，值没变就不置脏（否则重建白跑一趟）。

**兜底**：并集面积超过视口 60% 就退回 `dirty_all`（页面整体重排，局部没有意义）；`snap` 每轮重建后刷新，命中率靠"盒子 + 指纹"两个条件同时成立。

**代价与收益（900x700 实测）**：`js_gap.html` 每次重建的脏区从 630,000 px 降到 119x22 = 2,618 px（0.42%），窗口态实测 192~208x22（约 0.7%，因为文字宽度随计数位数变化）；日志从"每次一行"（1839 行）降到"前 3 次 + 每 64 次一行"（同长度运行 54 行）。

## 3. 模块职责边界
| 文件 | 语言 | 职责 | 不许做什么 |
| --- | --- | --- | --- |
| `src/main.c` | C | SDL 初始化、窗口、主循环、帧缓冲所有权、把像素上屏；鼠标/滚轮/离开事件按 `buf/win` 比例换算后投给页面层，按 `page_cursor()` 换 SDL 光标；**外壳动作的结算（Ctrl+O 对话框 / F5 重载 / Ctrl+Q 退出）、`load_page()` 统一建页、窗口标题设置、关窗退托盘** | 不许碰 litehtml / C++ 头文件 |
| `src/page.h` | C | 页面层的唯一对外契约（create/layout/render/destroy + 阶段4 的 move/leave/down/up/scroll/cursor + 阶段4.5 的 `page_render_dirty` / `page_invalidate` / 阶段6 的 `page_title`） | 不许暴露 litehtml 类型 |
| `src/page_litehtml.cpp` | C++ | 实现 `litehtml::document_container`，把 DOM→盒→绘制指令桥接出来；按 `opts->parser` 分派解析器、跑内联脚本、脏了重建渲染树；**命中测试、click 拼装、滚动偏移、光标字符串**都在这一层 | 不许直接调 SDL；不许做事件循环 |
| `src/lexbor_bridge.cpp` | C++ | Lexbor 解析 + DOM→litehtml element 树（`parse` 与 `build_document` 两步，后者可反复调）；同时填 `element_node_map` 旁表供事件反查；对外提供**零分配**的 `lexbor_node_text()` 读文本（**不许用 `lxb_dom_node_text_content()`，它会在文档池里新建节点**，见 R32 / §8.8.1） | 不许画像素；不许改 litehtml/lexbor 源码（R1）；不许让 litehtml 持有 Lexbor 指针 |
| `src/js_dom.cpp` | C++ | QuickJS 运行时 + `document` / `element` / `style` / `console` 绑定；持久化引擎、`addEventListener`、事件对象与冒泡、`js_take_dirty` 脏标记 | 不许画像素；不许持有 SDL；不许开自己的事件循环（R12）；不许持有 litehtml 元素指针 |
| `src/ui_shell.h/.c` | C | Clay 原生外壳：顶栏 32px、三个菜单项、三块下拉面板（贴被点项对齐）、右侧状态文字；面板可点行只**记动作**（`ui_take_action()`）；自己算布局（Clay）、自己画像素（render_olive）、自己命中、自己算脏区 | 不许 `#include` litehtml / lexbor / js_dom / page；不许改第三方源码（R1）；不许越权把整个页面标脏（只给 `page_invalidate_rect`）；**不许自己执行动作**（读文件 / 建页面 / 退出都在 `main.c`，R25） |
| `src/tray.h/.c` | C | Win32 托盘：独立线程 + 从不显示的 `WS_POPUP` 窗口 + `Shell_NotifyIcon`；菜单"显示窗口 / 隐藏窗口 / 退出"；与主线程只交换三个 `volatile LONG` 原子量 | 不许调 SDL（显示/隐藏/退出都由主线程执行）；不许碰 litehtml / 帧缓冲；不许在托盘线程里建业务循环 |
| `src/render_olive.c` | C | olive.c + stb_truetype + stb_image 的实际绘制 | 不许理解 DOM / 样式 |

关键：**C / C++ 边界只有 `page.h` 一个口子**，`extern "C"` 严密包裹，主程序保持纯 C。外壳是纯 C，与页面层在语言层面就没有耦合点。

## 4. 单帧数据流（阶段1）

```
main.c 主循环
  ├─ SDL_PollEvent（QUIT / RESIZE）
  ├─ page_layout(page, w, h)      # 尺寸变化时才重排
  ├─ page_render(page, &fb)       # 清屏 → litehtml 逐层 draw → 绘制回调落到 fb
  └─ SDL_UpdateTexture + RenderCopy + Present
```

重排策略：阶段1 只在启动和 resize 时重排；阶段3 引入脏标记（JS 改 DOM、动画帧）后改为按需重排。

**阶段3 的启动序列（`page_create`，`--parser lexbor`）**

```
lexbor_parse(html)                     # 建可变 DOM（canonical）
lexbor_build_document(lex, map)        # 第一次翻成 litehtml 树，顺便填 element↔node 旁表（失败则回退 gumbo）
js_engine_create(lex, w, h)            # 建 QuickJS 引擎（生命期 = page 生命期）
run_inline_scripts(lex, w, h)          # 跑内联 <script>，注册 addEventListener，返回脏标记
  └─ 脏 → lexbor_build_document(lex)   # 整棵重建（litehtml 无法局部更新样式）
js_take_dirty(js)                      # 消费掉启动期产生的脏标记，避免首帧多重建一次
doc->render(width, render_all)         # 布局（规矩 R5：先 render 再 draw）
```

`--parser gumbo` 走 `document::createFromString()`，没有可变 DOM，所以脚本被跳过并打印一行说明。

**解析器契约（R18，2026-11-13 用户拍板）**
- 默认 Lexbor（`parser = 1`）：页面默认执行内联脚本，这是产品行为，不是开关试出来的结果。
- `--parser gumbo` 定位固定为"布局/绘制对照 + 回退"：**不执行脚本是设计限制**（gumbo 树私有且不可变，JS 改不动；`p->lex == NULL`，引擎不创建），且**不保证与 Lexbor 布局一致**。
- **降级必须可见**：Lexbor 解析失败回退 gumbo 时，`page_create()` 置 `p->degraded = 1`，`page_render()` 末尾调 `draw_degraded_banner()` 在画面顶部画 30 px 橙色条 + 白字提示。提示条是覆盖层，在文档绘制之后画，不参与布局、不进命中测试、不随滚动移动；因此文档高度不受影响（index 仍 1651 px，`frame.png` hash 不变）。
- 验证路径：`MINI_ELE_FORCE_FALLBACK=1`（调试开关，强制走回退分支），产出 `build\fallback_banner.png`。真实环境里 Lexbor 几乎不会解析失败，不设这个开关就没有办法验收降级画面（R16）。

**阶段4 的事件流（`--parser lexbor`）**

```
SDL 事件（窗口坐标）
  └─ main.c 按 buf/win 比例换算成帧缓冲坐标
       ├─ MOTION      → page_mouse_move(x, y)
       │                  ├─ doc->on_mouse_over(x, y+scroll_y, …)   # 命中 + hover，返回是否重绘
       │                  ├─ hit_node() 反查 Lexbor 节点 → js_dispatch("mouseover"/"mouseout")
       │                  ├─ rebuild_if_dirty()                    # 事件改了 DOM → 整棵重建 + 重排
       │                  └─ page_cursor() → SDL_SetCursor
       ├─ BUTTON_DOWN → page_mouse_down  # mousedown，记 down_node（Lexbor 节点）
       ├─ BUTTON_UP   → page_mouse_up    # mouseup；down_node == 当前节点才补发 click（冒泡到父链）
       ├─ WHEEL       → page_scroll(-wheel.y * 60)  # 只改 scroll_y，夹在 [0, docH-viewH]
       └─ MOUSE_LEAVE → page_mouse_leave # mouseout + 清 over_node
任何一步返回 1 → dirty=1 → page_render → 上屏（返回 0 则不重绘，R14）
```

`page_render` 内部的绘制顺序没变，只是每个绘制回调多减了一个 `scroll_y`，并且 `document::draw()` 的 clip 传 `(0, scroll_y, w, h)`。

**阶段4.5 的事件流（只改了主循环与渲染入口）**

```
SDL_PollEvent 循环
  ├─ MOTION      → 只记住最后一个（motion_e / has_motion），出循环后统一 page_mouse_move
  ├─ BUTTON_DOWN / UP / WHEEL / MOUSE_LEAVE → 各自即时处理（顺序语义，不能合并）
  └─ RESIZED / PIXEL_SIZE_CHANGED / EXPOSED → page_invalidate（整屏脏）
出循环 → 最后一次 move 命中 → resize 检查 → 光标 → page_render_dirty
                                                  ├─ 返回 0：只重画脏区
                                                  └─ 返回 1：缓冲区仍然有效，连上屏都省了
```

`--dump` 走的 `page_render` 永远是整屏，所以离屏基线（`frame.png` hash / `events.png` 字节数）不受脏矩形影响。

**阶段5 的合成流（页面先垫底、外壳再叠）**

```
SDL_PollEvent 循环
  ├─ MOTION      → ui_pointer_move(x,y) 返回 1 → 外壳吃掉，并对页面 page_mouse_leave（清 hover）
  │                返回 0 → 照旧 page_mouse_move
  ├─ BUTTON_DOWN → ui_pointer_down 返回 1 → 吃掉（记 press_item；点面板外空白 = 关面板并吃掉）
  ├─ BUTTON_UP   → ui_pointer_up 返回 1 → 吃掉（"松开还在同一项"才 toggle 面板）
  └─ WHEEL       → 指针在 over_ui 上就整条忽略，否则 page_scroll
  托盘（另一条线程）→ tray_poll() → 显示 / 隐藏 / 退出 都在主线程执行
       ↓
ui_take_dirty(&x0,&y0,&x1,&y1) → page_invalidate_rect(page, x0,y0,w,h)   # 页面把被盖住那块标脏
       ↓
page_render_dirty()  →  ui_set_status(docH, scrollY, viewH) → ui_render(pixels,…)  →  上屏
```

外壳自己不知道页面存在：它只输出"这一块脏了"，由 `main` 转成 `page_invalidate_rect`。这也是为什么加外壳之后 `--selftest-dirty` 的 470 用例仍然全等。

## 5. 坐标与颜色约定（踩坑重灾区）

- **颜色字节序**：内部统一 `0xAABBGGRR`（olive.c 原生，低字节是 R），小端下内存字节序即 R,G,B,A，直接对应 SDL 的 `SDL_PIXELFORMAT_RGBA32`。litehtml 的 `web_color(r,g,b,a)` 转内部格式**只在 `page_litehtml.cpp` 的 `cvt_color()` 做一次**。
- **文字坐标**：litehtml 新版 `draw_text` 的 `position` 是**行盒顶边**（不是基线；win32_container 用 `DT_BOTTOM` 同理可证）。绘制前必须 `baseline = pos.y + ascent`，见规矩 R4。
- **裁剪**：litehtml 的 `set_clip / del_clip` 会被实际调用（`html_tag.cpp`、`render_item.cpp` 里都有），必须在绘制端落实裁剪，否则滚动容器会画出界。
- **日志编码**：源文件是 UTF-8，日志按 UTF-8 字节流输出；但 Windows 控制台默认代码页是 GBK(936)，不处理就会显示成乱码（实测 `[main] 文档高度 = 1651 px` 被显示成 `[main] 追踪 榬榚害 = 1651 px`）。`main.c` 的 `log_init_console()` 在进程启动时调一次 `SetConsoleOutputCP(CP_UTF8)`，因为三个 TU 的 `printf/fprintf` 共用同一个控制台，切一次就够。重定向到文件时不受影响（字节仍是 UTF-8）。
- **滚动偏移只加在三个地方**：命中测试加（`y + scroll_y`）、绘制回调减（`y - scroll_y`）、`document::draw()` 的 clip 用 `(0, scroll_y, w, h)`（**clip 是文档坐标**，不是屏幕坐标）。渲染树与盒坐标一律保持文档坐标系，别在某处偷偷改成视口坐标。
- **脏矩形的两套坐标（阶段4.5）**：`struct page` 里的 `dirty_x0..y1` 是**视口坐标**（`redraw_box` 给的文档盒子已减过 `scroll_y`）；传给 `document::draw()` 的 clip 是**文档坐标**（要加回 `scroll_y`）。ctx 裁剪栈用视口坐标。三者别混，混了就残影或白画。
- **调试开关（阶段4 新增）**：设环境变量 `MINI_ELE_TRACE_EVENT=1` 后，容器的 `on_mouse_event` 会打印 enter/leave 等命中回调（`[event] …`），用来判断"事件到底有没有到 litehtml"。另有三条常驻日志是验收依据（R16）：`[page] 视口变化 WxH，按新宽度重排后文档高度 = N px`、`[page] 事件处理改了 DOM，已按新 DOM 重建渲染树`、`[main] 光标 = pointer|default|text`。
- **调试开关**：设环境变量 `MINI_ELE_TRACE_FILL=1` 后，`draw_solid_fill` 会把每次实心填充的 `box` / `clip` / 颜色打到 stderr（`[fill] box=(x,y w x h) …`）。排查"某个底色只画了一半"这类问题时，先看这条日志判断是 litehtml 给的盒子不对，还是我们画得不对——阶段3 就靠它确认过：JS 设的底色盒子是 `(44,296 812x16)`，与最终像素包围盒完全一致。

## 6. 体积预算

**预算口径（2026-11-13 由用户拍板）**：单个 `mini-ele.exe` **上限 15 MB**。超过这个数才需要停下来讨论；没超就继续往下做阶段，不为省体积提前砍功能。

| 组件 | 预估静态增量 |
| --- | --- |
| SDL3（静态，裁剪掉不需要的子系统） | 1.5~2.5 MB |
| litehtml | 400~800 KB |
| olive.c | ~50 KB |
| stb_truetype + stb_image | ~150 KB |
| Lexbor（阶段2） | 300~600 KB |
| QuickJS（阶段3） | ~700 KB |
| **组件粗估合计** | **约 3~5 MB**（只是"库本身"的量级，不含静态 libstdc++ 与未裁剪的 SDL 子系统） |
| **预算上限（硬线）** | **15 MB** |

对照：Electron 安装包 100 MB+，运行时内存 200 MB+。

**实测（2026-11-13，阶段1）**：`mini-ele.exe` = **6.9 MB**（全静态、单文件、strip 后）。
- 未做任何裁剪时是 10.9 MB，加 `-ffunction-sections -fdata-sections -Wl,--gc-sections` + strip 后降到 6.9 MB。
- 与粗估差得多的原因：SDL3 默认把音频/手柄/摄像头/传感器等子系统全打进来（静态库 6.1 MB），静态 libstdc++ 也带来 2~3 MB。这部分不属"某阶段接入的新库"，而是基线成本，所以预算按 15 MB 算而不是按 3~5 MB 算。
- 若要继续往下压（**仅在触及 15 MB 时启动**，且需先立项）：关 `SDL_AUDIO / SDL_JOYSTICK / SDL_HAPTIC / SDL_SENSOR / SDL_CAMERA / SDL_VULKAN`，或改用 SDL 的 GDI 上屏路径避开 D3D 渲染栈。

**实测（2026-11-13，阶段2 接入 Lexbor 后）**：`mini-ele.exe` = **7.74 MB**（+0.82 MB）。
- Lexbor 静态库 3.83 MB（216 个 .c），`--gc-sections` 只保留了实际引用到的部分，最终净增 0.82 MB——落在上表"Lexbor 300~600 KB"的量级附近（略超，因为还要带上 tag/ns/url/encoding 等基础模块）。
- 结论：两条解析器并存（gumbo + lexbor）的代价约 0.8 MB，占预算 5%。阶段3 若确认不再需要 gumbo，可把 litehtml 的内置解析器关掉换回约 0.2~0.3 MB，但**在此之前不许关**——它是唯一的回退路径。

**实测（2026-11-13，阶段3 接入 QuickJS 后）**：`mini-ele.exe` = **8.96 MB**（9,393,678 字节，+1.22 MB）。
- `libquickjs.a` 本身 1.38 MB（只编了 `dtoa.c / libregexp.c / libunicode.c / quickjs.c` 四个文件），`--gc-sections` + strip 后净增 1.22 MB——比上表估的 700 KB 高 70%，主要落在 libregexp 与 unicode 表上。
- 累计：6.9（阶段1）→ 7.74（阶段2）→ 8.96（阶段3）。按当时 3~5 MB 的旧口径这条是"超标"，**现已按 15 MB 新口径判定为合格，余量 6.04 MB**。压缩手段（关 SDL 子系统、GDI 上屏、关 gumbo、小尺寸 QuickJS 配置）**降级为备选，仅当逼近 15 MB 时才拿出来用**。

**实测（2026-11-13，阶段4 事件/滚动之后）**：`mini-ele.exe` = **9,411,086 字节（8.96 MB）**，与阶段3 **完全持平**，占预算 62.7%，余量 **6.04 MB**。
- 阶段4 没有引入任何新依赖（命中测试用 litehtml 现成接口，事件与冒泡是 QuickJS 里加绑定，光标用 SDL 系统光标），新增代码约 700 行，`--gc-sections` + strip 后净增 17,408 字节（9,393,678 → 9,411,086），可忽略。
- 结论：**事件/滚动这一层的成本不在体积上，在"坐标要对齐"的心智负担上**。

**实测（2026-11-13，阶段4.5 脏矩形之后）**：`mini-ele.exe` = **9,417,230 字节（8.98 MB）**，比阶段4 多 4,608 字节（脏区字段 + `--selftest-dirty` 自检开关），可忽略。

**实测（2026-11-13，阶段5 接入 Clay 之后）**：`mini-ele.exe` = **9,608,206 字节（9.16 MB）**，比阶段4.5 多 190,976 字节（≈0.19 MB）。
- 这 0.19 MB 全部是 Clay 0.14 的布局代码（单头文件 `clay.h` 303,701 字节，编译进 `ui_shell.c` 的 TU），不含任何光栅化——它只产出绘制指令，真正画像素还是 olive.c。
- 占预算 61%，余量 **5.8 MB**。外壳还额外带来约 0.42 MB 的运行时 arena（见 §8），不影响硬线口径（硬线只算 exe 文件）。

**实测（2026-11-13，阶段5 收尾：面板对齐 + 托盘）**：`mini-ele.exe` = **9,613,838 字节（9.17 MB）**，比上一版多 5,632 字节。
- 面板对齐只是一次"多排一遍"的循环 + 一个只读访问器，几乎不占体积；托盘全部走系统 `shell32 / user32`（`Shell_NotifyIcon`、`TrackPopupMenu`），没有引入任何新库，净增就是几个导入项与几百行 C 代码。
- 占预算 61.2%，余量 **5.83 MB**。

**实测（2026-11-13，统一测试：滚轮归属 + 托盘抢前台）**：`mini-ele.exe` = **9,614,862 字节（9.17 MB）**，比阶段5 收尾多 **1,024 字节**。
- 两处修复都不引依赖：滚轮归属新增一个只读 `ui_hit_test()` + 三个局部变量；托盘抢前台用的是 `AttachThreadInput / SetForegroundWindow / BringWindowToTop`（都在 `user32` 里）。
- 诊断日志按"只在失败和选中项时打一行"收敛，体积差主要来自那几串中文字面量。
- 占预算 61.2%，余量 **5.82 MB**。

**实测（2026-11-13，阶段6：动作行 + 标题 + 关窗退托盘）**：`mini-ele.exe` = **9,623,054 字节（9.18 MB）**，比统一测试后多 **8,192 字节**。
- 三块新增内容：面板动作行（`UI_ACTION_*` / `ui_take_action` / `ui_panel_row_bounds` / 行矩形抓取 / 悬停上色）+ 顶栏 1px 分隔线；`page_title()`（扫 `<title>` 的 `extract_title()` + `title[256]`）；主循环接线（`load_page` / `apply_window_title` / `pick_file_cb` / `SDL_ShowOpenFileDialog` 与三个快捷键）。全部是我们自己的 C 代码，没有引入新依赖，也没有碰第三方源码（R1 未破）。
- 8,192 字节正好是一个 4 KB 文件对齐的整数倍，量级上属于"几个函数 + 若干中文字面量"，可忽略。
- 占预算 61.4%，余量 **5.81 MB**（15 MB 硬线未触及）。

**实测（2026-11-13，阶段7：JS 能力补齐）**：`mini-ele.exe` = **9,637,902 字节（9.19 MB）**，比阶段6 多 **14,848 字节**。
- 新增内容全在我们的代码里：定时器队列（`js_timer` + `take_due_timer` + `js_tick`）、document 级监听（挂 `doc_root_node()`）、`scrollTop/scrollLeft` 存取器与 `document.scrollingElement`、三个公开派发入口合并到 `dispatch_event()`、`js_host` 三个函数指针，以及 `page_wheel / page_tick / page_element_text`。零新依赖，未碰第三方源码（R1 未破）。
- 占预算 **61.5%**，余量 **5.70 MB**（15 MB 硬线未触及）。

**实测（2026-11-13，阶段8：快照 diff 局部重绘）**：`mini-ele.exe` = **9,645,070 字节（约 9.20 MB）**，比阶段7 多 **7,168 字节**。
- 新增内容：`page_snap` 快照表、`lexbor_node_signature()`（FNV-1a）、`grow_with_descendants()` / `dirty_from_diff()`、两个日志限流计数（`rebuild_count` / `repaint_count`），以及 `js_dom.cpp` 里六个 setter 的 `bool` 返回值改造。零新依赖，未碰第三方源码（R1 未破）。
- 占预算 **61.6%**，余量 **5.69 MB**（15 MB 硬线未触及）。

**实测（2026-11-13，阶段8 收尾：文本读取改零分配，修掉重建路径的内存增长）**：`mini-ele.exe` = **9,649,166 字节（约 9.20 MB）**，比阶段8 多 **4,096 字节**。
- 新增内容：`lexbor_node_text()`（零分配读文本，替换 9 处 `lxb_dom_node_text_content`）、`--churn N` / `--bench N` / `--bench-only N` 三个无窗口诊断入口，以及 `psapi` 链接（只为读工作集）。零新依赖，未碰第三方源码（R1 未破）。
- 占预算 **61.6%**，余量 **5.69 MB**（15 MB 硬线未触及）。

**实测（2026-11-13，阶段9：容器级滚动）**：`mini-ele.exe` = **9,651,726 字节（约 9.20 MB）**，比阶段8 收尾多 **2,560 字节**。
- 新增内容只有 `page_wheel` 里那段 `doc->on_scroll(...)` 调用、`scroll_box → 视口坐标` 的换算与并脏区、`struct page` 的 `scroll_count`，以及自检里第五段与"容器没动"计数。**没有新库、没有新源文件**，容器滚动本身用的是 litehtml 自带的 `scroll_view`。零第三方源码改动（R1 未破）。
- 占预算 **61.7%**，余量 **5.69 MB**（15 MB 硬线未触及）。

## 7. 功能白名单 / 黑名单（MVP）

✅ 必做（均已实现）：……**托盘图标（`Shell_NotifyIcon`，独立线程 + 隐藏窗口，菜单：显示 / 隐藏 / 退出）**、**重建后按快照 diff 只重画变了的盒子（快照在上次 render 后拍、指纹只混直属文本、绘制范围取子树并集、四周留 2 px、并集 > 视口 60% 退回整屏）**

⏳ 规划中（阶段8 之后）：`overflow` 容器级滚动（litehtml 的 `on_scroll` 尚未接入）、**真正的增量重排**（现在是整棵重建 + 局部重绘；重建本身的"每次约 5 KB 不回收"已在阶段8 收尾修掉——根因是 `lxb_dom_node_text_content()` 每次调用都往 DOM 池里留一块，见 §8.8.1，修完 PiP 真窗口 220 秒 / 4,288 次重建内存全平）、blit-scroll（滚动仍整屏重绘）

> 阶段7 已补齐并移出本清单：`scrollTop/scrollLeft` 读写、`wheel` 事件投 JS（含 `preventDefault`）、`setTimeout`/`clearTimeout`、`requestAnimationFrame`/`cancelAnimationFrame`、`removeEventListener`、`document.addEventListener`、`document.scrollingElement`。

❌ 暂不做（做了就增重、增复杂度）：box-shadow 模糊、filter、`dashed/dotted/double` 边框样式、重复渐变（repeating-*）之外的渐变花样、复杂 SVG、CSS mask、transform 3D、WebGL、Canvas2D、动画 transition、外链 `<script src>`（阶段3 只执行内联脚本，遇到 src 会跳并打日志）

黑名单里的项目不是永远不做，而是**默认不做；要加必须先在 `ROADMAP.md` 里立项，并写明体积/复杂度代价**。

## 8. 内存实测（2026-11-13，PiP 真窗口）

用户问"打开会占用多大内存"，实测数据留档。测量方法：PiP 里跑 `--html <页> --width 900 --height 700`，`Get-Process` 每 2 秒采样一次；离屏数据用 `--dump` 抓峰值工作集（离屏不初始化 SDL video，所以能隔离出"页面层"成本）。

### 8.1 改前（共享字体字节之前）

| 场景 | 工作集 | 私有 | 备注 |
| --- | --- | --- | --- |
| 窗口模式（events.html 900x700）常驻 | **72.09 MB** | **56.68 MB** | 13 线程 / 282 句柄；8 秒内 4 次采样**完全不变**，CPU 累计 0.16 s（静止几乎不耗 CPU，R14 达标） |
| 离屏 `--dump`（同页，无 SDL 窗口） | 峰值 53.96 MB | — | → SDL + D3D11 上屏 + 贴图约 **+18 MB** |
| 单字号 16px、无粗体的小页面（离屏） | 峰值 **35.24 MB** | — | 基线：代码 + 库 + 一份字体 |
| index.html 900x1700（多字号 + 粗体，离屏） | 峰值 **97.82 MB** | — | 4 份字体整读（regular 2 个字号 + bold 2 个字号） |

**根因（重要）：内存大头不是渲染，是"同一份字体被每个字号各整读一遍"。**
`render_font_load()` 每被调用一次就 `read_whole_file()` 读一遍 `C:/Windows/Fonts/msyh.ttc`——**18.79 MB**（粗体 `msyhbd.ttc` **16.10 MB**）。容器按 `(字号, 粗体)` 缓存字体（`font_for()` 的 key 是 `"%d:%d"`），所以**同名文件的每个新字号组合都多复制一份完整字体字节**。index 页 4 组合 = 约 70 MB 纯字体，占 97.82 MB 的大半。

### 8.2 改动（`src/render_olive.c`，已实施，不碰第三方源码）

进程级字体字节缓存：`font_blob { path, bytes, size, refs, next }` + 链表 `g_font_blobs`，`font_blob_acquire(path)` 命中则 `refs++`，否则读一次；`font_blob_release()` 递减，归零才 free。`struct render_font` 的 `unsigned char *ttf / size_t ttf_size` 换成 `font_blob *blob`，各字号仍各自持有 `stbtt_fontinfo` / 图集 / 字形缓存（`stbtt_InitFont` 对同一份字节调多次是安全的）。

- 日志（常驻，可据此确认走的是共享路径）：`[font] 载入字体字节 <path>（xx.xx MB，引用 1）` / `[font] 复用字体字节 <path>（引用 N，省下 xx.xx MB）`
- 所有失败路径（解析失败 / 图集分配失败）都 `font_blob_release`，不泄漏（R11）
- 单线程使用，不加锁（R12）

### 8.3 改后（实测）

| 场景 | 改前 | 改后 | 变化 |
| --- | --- | --- | --- |
| index.html 900x1700（离屏峰值，多字号+粗体） | 97.82 MB | **62 MB** | **−35.8 MB** |
| events.html 900x1700（离屏峰值） | 61.08 MB | **60.43 MB** | −0.65 |
| events.html 900x700（离屏峰值） | 53.96 MB | **53.22 MB** | −0.74 |
| index.html 900x700（窗口常驻） | 未测 | **72.76 MB**（私有 59.52） | 4 份字体 → 2 份 |
| events.html 900x700（窗口常驻） | 72.09 MB | **72.08 MB** | **基本不变** |

**回归**：`frame.png` 基线 hash 仍是 `E4BD404D14F039F68937CA418B8C46CCFFB7C7C91FAE449BFECA7AC7AD2C0B3D`，`events.png` 仍 57,739 字节；exe 9,411,086 → **9,412,622 字节**（+1,536，可忽略）。日志实测 index 出现"载入 msyh 18.79MB → 载入 msyhbd 16.10MB → 复用 msyh 引用2 → 复用 msyhbd 引用2"。

**为什么 events 页没降**：events 只有"正文 16px regular + 按钮 bold"两个组合，且它们**本来就是两个不同文件**（18.79 + 16.10 = 34.9 MB），从来就没有重复读。共享缓存消除的是"同文件多字号"的重复，这一类页面天然不受益。这也修正了 8.1 里"每多一个字号 +18.7 MB"的说法：那 18.7 MB 是**粗体文件**换来的，不是第二个字号。

### 8.4 现在这 72 MB 的构成（events 页为例）

| 成分 | 大小 | 能不能再砍 |
| --- | --- | --- |
| 字体文件本身（msyh.ttc 18.79 + msyhbd.ttc 16.10） | ~35 MB | 只能换更小的字体或做子集化，会改画面，需要用户点头 |
| 页面层（litehtml 文档树、Lexbor DOM、QuickJS 堆、光栅缓冲、图集） | ~18 MB | 图集 1024x1024/字体 1 MB，可做 LRU 回收字形 |
| SDL3 + D3D11 上屏 + 窗口后备缓冲 | ~19 MB | 受 SDL 内部实现限制，动不了 |

**对照 Electron**：空窗口进程树通常 150~300 MB。mini-ele 72 MB（多字号页也已从 ~110 降到 72.8），量级确实"轻"。但别拿"比 Electron 小"给 72 MB 找理由——真正能再往下走的只剩"换小字体 / 字体子集化"和 `CreateFileMapping` 内存映射（映射比堆更省常驻），两条都要用户拍板，因为前者改画面、后者改 IO 路径。

### 8.5 阶段5 之后（外壳那层花了多少）

| 场景 | 阶段4.5 | 阶段5（菜单条） | 阶段5 收尾（+ 面板对齐 + 托盘） | 统一测试后（滚轮/托盘修复） |
| --- | --- | --- | --- | --- |
| events.html 900x700（真窗口常驻） | 72.08 MB / 私有 56.54 / 13 线程 / 282 句柄 | 77.03 MB / 私有 58.53 / 13 线程 / 325 句柄 | **77.11 MB / 私有 58.69 / 13 线程 / 325 句柄** | **77.22 MB / 私有 58.57 / 峰值 77.96 MB** |

两处输入归属修复（`ui_hit_test()` + 托盘抢前台）没有新增常驻内存：前者是三个栈变量，后者只在弹菜单那一瞬间借用前台线程的输入队列，弹完就解除。

**这 ~2 MB 私有内存的构成**：

| 成分 | 大小 | 说明 |
| --- | --- | --- |
| Clay arena | **0.42 MB** | 默认 5,785,280 字节；`Clay_SetMaxElementCount(512)` + `Clay_SetMaxMeasureTextCacheWordCount(2048)` 后 445,120 字节 |
| 外壳字体 | **0** | 13px regular 走页面同一份 `msyh.ttc` 的 `font_blob`，日志里是"复用字体字节（引用 2）"。**如果外壳贪图好看用 bold，会平白多 16.10 MB** |
| 外壳逐帧绘制缓冲 | ~0.2 MB | `ui_render` 每帧 `render_create`/`render_destroy` 的裁剪栈与临时量，只在有脏区时才跑 |
| 托盘线程 | **+0.16 MB 私有 / +0.1 MB 工作集** | 一个线程栈（默认 1 MB 保留，实际只碰了几页）+ 一个不显示窗口 + 菜单资源，用完即还 |
| 其余差额 | — | 工作集比私有涨得多（+4.95 vs +1.99），是第一次触摸到的代码页/贴图页，属于一次性摊入，不是常驻增长 |

句柄从 282 → 325：外壳没有新增窗口/文件句柄，多出来的是 SDL 渲染与光标路径上的系统对象计数，量级可忽略。若要继续压，方向仍是 8.4 里那三条（字体子集化、图集 LRU、字体 mmap），用户已明确"内存先不动了"。

### 8.6 阶段6 之后（动作行与标题有没有额外开销）

| 场景 | 统一测试后（阶段5 末） | 阶段6（动作行 + 标题 + 关窗退托盘） |
| --- | --- | --- |
| events.html 900x700（真窗口常驻） | 77.22 MB / 私有 58.57 MB / 峰值 77.96 MB | **72.89 MB / 私有 58.02 MB**（连测三次一致） |

- 阶段6 没有新增任何常量级分配：动作行只是几个 `int`，标题是 `page` 里一段 256 字节的 `char[256]`，`g_pick_path` 是 1024 字节的静态缓冲（打开对话框时才写）。
- 工作集比阶段5 末低了约 4.3 MB，不是"优化了"，而是采样时窗口刚起、页面还没被反复滚动触摸过的差别；私有内存只差 0.55 MB。所以**不要把这次数字当成阶段6 的收益**，它只是一个同口径的对照点。
- 真要再往下压，方向仍是 8.4 的三条（字体子集化 / 图集 LRU / 字体 mmap）；用户已明确"内存先不动了"，本阶段不碰。

### 8.7 阶段7 之后（JS 能力补齐的开销）

| 场景 | 阶段6 末 | 阶段7（`index.html` 常驻） | 阶段7（`js_gap.html`，每 250ms 改 DOM） |
| --- | --- | --- | --- |
| 工作集 | 72.89 MB | **73.64 MB** | 80.98 MB |
| 私有 | 58.02 MB | **60.93 MB** | 69.19 MB |

- `index.html` 这一列才是同口径对照：**+0.75 MB 工作集 / +2.91 MB 私有**。增量来自定时器队列（几条 `js_timer`）、`js_host` 与 `scrollingElement` 的属性描述符，量级正常。
- `js_gap.html` 那 8 MB 不是泄漏，是"每 250ms 整棵重建 + 整屏重绘"的分配抖动：QuickJS 的临时对象、litehtml 新树、olive 临时面都在重建里进出，采样点只有一次、窗口也只跑了十几秒。**要判断它是不是稳定占位，得让页面空转十分钟再采样**——这一步本轮没做，别把 69.19 当成"阶段7 吃掉了 11 MB"。
- 体积 `9,623,054 → 9,637,902 字节`（+14,848，约 14.5 KB），全部来自新增的 JS 绑定代码（定时器队列、document 监听、scrollTop 存取器、`dispatch_event` 合并），无新依赖。

### 8.8 阶段8 之后（局部重绘省下了什么、内存那笔账查到了哪一步）

> §8.8 是**当时的记录**（只测量、未修，结论停在"与重建次数线性相关、≈5 KB/次"）。真正的根因与修法在 **§8.8.1**，两节连着看。

**重绘省下的是像素，不是分配**。`js_gap.html` 每次重建的脏区从整屏 630,000 px 降到 2,618 px（离屏 900x700 口径 119x22），窗口态 192~208x22（约 4,200~4,600 px，0.7%）。随之省掉的是 olive 的临时面、字形缓存查询与几十个 `draw_*` 调用，量级与脏区面积成正比。

**内存反而暴露了一个既有问题**（阶段8 只是把它量出来，没修；**修法与复测见 §8.8.1**）：

| 采样（工作集 / 私有） | js_gap.html（每帧改 DOM，持续重建） | raf_only.html（rAF 每帧回调，0 次重建） |
| --- | --- | --- |
| t0 | 85.08 / 73.50 MB | 71.25 / 56.35 MB |
| t0+12s | 99.73 / 87.83 MB | 71.26 / 56.35 MB |
| t0+24s | 105.46 / 93.57 MB | 71.26 / 56.35 MB |
| t0+36s | 109.60 / 97.71 MB | 71.26 / 56.35 MB |
| t0+48s | 113.53 / 101.66 MB | 71.26 / 56.35 MB |
| t0+60s | 117.35 / 105.53 MB | 71.21 / 56.26 MB |

- 左边线性上涨（约 +4 MB / 12 秒），右边 90 秒完全平——**涨的不是 rAF/定时器机制，而是"每重建一次"这条路径**（每帧一次重建 = 每帧一次没被回收的分配，量级 5 KB/次）。
- §8.7 那句"要空转十分钟再采样"本轮做到了前 3 分钟：结论是**不收敛**，阶段7 的 80.98 / 69.19 MB 只是短时单次采样。
- 修它的方向只能是"少重建"（真正的增量重排），或者查清 litehtml `document ↔ element ↔ render_item` 的持有环——后者属于 R1 不许改源码的范围。用户已说"内存先不动了"，所以本轮只记录不修。
- 体积 `9,637,902 → 9,645,070 字节`（+7,168，约 9.20 MB），新增内容为 `page_snap` 快照、`lexbor_node_signature`、`dirty_from_diff` 与日志限流字段，零新依赖。

#### 8.8.1 后续定位与修复：漏在 `lxb_dom_node_text_content()`（2026-11-13）

**结论先说**：不是 litehtml、不是 JS、不是我们自己的容器缓存，而是 **Lexbor 的一个 API 语义**——`lxb_dom_node_text_content(node, &len)` 不是"借给你一个指针"，而是**在文档自己的池里新建一个文本节点、把内容拷进去、再把指针给你**（`deps/lexbor/source/lexbor/dom/interfaces/node.c:1554 / 1595`）。这块内存归 DOM 所有，只有整份 Lexbor 文档销毁才回收。而本项目的 DOM 要活到页面关闭（JS/事件全靠它），于是**每读一次文本就留一块，重建一次按文本量留一批**。

**定位过程（每一步都是单变量对照，命令与日志都在 `build\`）**：

| 步骤 | 手段 | 结果 | 结论 |
| --- | --- | --- | --- |
| 1 | `--churn 1200`（无窗口推 tick，每 200 帧打 `JS=… RSS=…`） | JS 堆恒 0.11 MB，RSS 69.63 → 76.47 MB | 不是 JS 堆 |
| 2 | `MINI_ELE_NO_REBUILD=1`（拿掉脏标记但不重建） | 51.66 → 51.70 MB（平） | 增长在"重建"这条链 |
| 3 | `MINI_ELE_NO_DIFF=1`（照做重建，跳过 diff/快照） | 51.67 → 63.07 MB（照涨） | 不是阶段8 的快照/diff 代码 |
| 4 | `MINI_ELE_SKIP_RENDER=1`（只建树不 render） | 51.69 → 62.90 MB（照涨） | 不是 render，也不是绘制 |
| 5 | `--bench-only 1200`（脱离 JS，纯"建树+丢旧树"） | 49.29 → 60.20 MB，65 个元素 ≈ 9 KB/次；10 个元素 ≈ 2 KB/次 | 增长与元素数线性，约 130 B/元素 |
| 6 | weak_ptr 数文档、数元素 | 800 棵文档只剩 3 棵活；元素只剩当前那棵树 | 文档与元素都正常释放，不是持有环 |
| 7 | 全局 `operator new/delete` 计数 | 1200 次重建 C++ 存活字节恒 2.74 MB / 6294 块 | C++ 指针层零泄漏 |
| 8 | 65 个 div（无文本）vs 65 个 div（每行带文本） | 无文本 2000 次后平在 31.6 MB；有文本一路涨到 39.8 MB | 增长挂在**文本节点**上 |

第 8 步把范围压到"文本"之后，`lxb_dom_node_text_content` 的语义就是唯一解释：它每次调用都在文档池里留一块（元素节点是按整棵子树文本长度留）。

**修法（R1 内）**：不改 Lexbor 源码，改为**零分配直读**。新增 `mini_ele::lexbor_node_text(node, std::string&)`（`src\lexbor_bridge.cpp`），文本/CDATA 直接读 `lxb_dom_character_data_t::data`，元素节点递归收子树文本，全程不碰 `text_content`。替换的 9 处调用：`lexbor_bridge.cpp` 的文本/CDATA/注释建树三处与 `lexbor_node_signature`，`js_dom.cpp` 的 `element_get_text` / `element_set_text` / script 收集 / `js_text_of`。

**修完的实测（同一套口径）**：

| 口径 | 修前 | 修后 |
| --- | --- | --- |
| `--bench-only 1200`（js_gap，65 元素） | 49.29 → 60.20 MB | 49.35 → 53.83 MB（前 200 次预热后**平住**） |
| `--bench-only 6000` | 49.32 → **91.32 MB**（一直线性） | 未再涨（3000 次止于 53.8 MB） |
| `--bench 3000`（建树 + render） | — | 49.36 → 53.70 MB（平） |
| `--churn 1200`（真 JS 定时器 + 局部重绘） | 69.63 → 76.47 MB | 51.69 → 55.89 MB（55.2~55.9 波动，无趋势） |
| **PiP 真窗口 220 秒**（js_gap，实重建 4,288 次） | 85.08 → 117.35 MB（3 分钟，+4 MB/12s） | **78.19 → 78.48 MB**（WS）、私有 66.58 → 66.68 MB；两轮 12 次采样全平 |

窗口态那张同页同参数的实拍存在 `build\stage8_fix_pip_js_gap.png`（定时器 923 次、rAF 26,336 帧，画面还在动，说明重建一直在发生），窗口日志 `build\stage8_fix_window.log`（155 行，末行 `DOM 重建 #4288`）。

**顺带的结论**：`--bench-only` 那种"纯建树"口径本身也留着（`--bench N` / `--bench-only N`），以后怀疑"重建是不是又漏了"可以直接量，不必再起窗口。

**体积**：`9,645,070 → 9,649,166 字节`（+4,096，约 0.004 MB，仍是 9.20 MB 量级），增量来自 `lexbor_node_text` 与 `--churn` / `--bench` 诊断入口，零新依赖。

### 8.9 阶段9 之后（容器滚动接进来，脏区从 15% 的盒子算起）

**接法**：滚轮事件在 JS 的 `preventDefault` 之后**先交给 litehtml**——`document::on_scroll(dx, dy, x, y, client_x, client_y)` 从指针点往下找最内层"能吃掉这次滚动"的 `overflow: auto/scroll` 元素，改它自己的 `scroll_view`，返回 `std::vector<scroll_values>{dx, dy, scroll_box}`。外壳这边把每个 `scroll_box`（文档坐标）减 `p->scroll_y` 转回视口、四周各 +2 px，并入脏区；面积超过视口 60% 退 `dirty_all`。返回空才落 `page_scroll()`。

为什么这条成立——**只对 litehtml 自己的重建路子成立**：`rebuild_render_tree()`（`deps/litehtml/src/document.cpp:893`）在重建前 `save_scroll_views`、建完 `restore_scroll_views`，按元素把 `scroll_view` 还回去。那两个函数是 `document` 的私有实现，而本外壳走的是"Lexbor 常驻 DOM → 新建一棵 `document`"，**不经过它**——阶段10 实测到这一步：容器滚到 360，监听器里改一个字触发重建，位置直接归零、滚动条弹回顶部。补法见 §8.10。`render_item::draw` 里子元素坐标本来就减去 `get_scroll_left/top()`，裁剪也已经在 `overflow > visible` 时由 `set_clip` 做了，这部分不需要外壳参与。

| 口径（900x700 离屏） | 阶段8（整屏/一小块） | 阶段9 |
| --- | --- | --- |
| 容器滚动一次的重绘面积 | 630,000 px（整屏） | **94,976 px（27,127 424x224，容器盒子 420x220 + 2 px 边）≈ 15.1%** |
| `--selftest-dirty`（overflow.html） | — | 474 用例 / 不一致 0，容器吃掉 4 次、容器没动 0 次 |
| `--selftest-dirty`（events.html） | 473 / 0 | 477 用例 / 0（该页无容器，第五段退化成整页滚动） |

**滚轮方向这个坑**（唯一卡住半天的地方）：本项目 `wheel_dy += -(int)e.wheel.y * 60`，**正数 = 向下滚**。第一版自检传 `-120`，在 `scroll_top = 0` 处被 `std::clamp` 夹住，`scroll_view::is_v_scrollable()` 返回 false、`on_scroll` 返回空，日志表现是"容器吃掉 4 次"但 `[page] 容器滚动` 一行都没打——**空操作也被算成"吃掉了"**。定位用的是三段对照：容器元素在（`overflow=3`=auto）、`render_item` 子项 8 个、`ri->v_scroll(1000_px)` 能移动 228 px，说明 `scroll_view` 一直在、内容高度也算对了，差别只在符号。教训写进了 RULES R33，自检也补了一个"容器没动"计数。

**窗口态（PiP，`tests\overflow.html`，900x700，顶栏 `文档 2198 px`）**：

| 动作 | 结果 |
| --- | --- |
| 起窗 | 容器露第 1~4 行（`stage9_win_before.png`） |
| 指针压在容器里向下 12 格（≈720 px） | 容器滚到第 **14~17** 行，页面**一动不动**、顶栏 `滚动 0 px`（`stage9_win_after.png`） |
| 再滚 8 次（超出容器剩余 196 px） | 容器停在底，多出来的**链式滚整页**到 `1260 px`（与浏览器同行为，`stage9_win_bottom.png`） |
| 指针移到容器外滚 3 次 | 整页滚到 `1498 px` 到底，容器不再动（`stage9_win_page.png`） |

窗口日志 `stage9_window.log` 24 行：`容器滚动 #1~#4` 各带 `脏区 27,127 424x224`，链式段是 `重绘 900x700（整屏，原因：滚动）`。

**体积**：`9,649,166 → 9,651,726 字节`（+2,560），增量只有 `page_wheel` 里那一段 `on_scroll` 调用、脏区换算与 `scroll_count` 日志字段，零新依赖、零新文件（除 `tests\overflow.html` 这个演示页）。

**这一层没做的**：容器滚动不派发 `scroll` 事件给 JS（整页滚动同样没派）；元素级 `scrollTop / scrollLeft` 没绑定（JS 读不到、也设不了容器滚到哪）；横向只到 litehtml 支持的程度，本阶段只验了纵向。

### 8.10 阶段10 之后（容器滚动的 JS 侧：事件、读写、跨重建搬运）

**接线**：三处新增，全在 R1 内，第三方一行没动。

1. `lexbor_element_for_node(map, node)`——只做等值反查、不往父节点兜（兜上去会把"容器滚"算成"整页滚"）。
2. `js_host` 两个钩子：`elem_scroll`（读，非容器返回 -1）、`set_elem_scroll`（写绝对值）；`js_dispatch_scroll()` 走**不冒泡**的 `dispatch_event(..., bubbles=false)`。
3. `page_wheel` 从 `document::on_scroll` 换成 `root_render()->get_element_by_point(x, y + scroll_y, x, y, [delta]{ return ri->is_v_scrollable(delta); })` + `v_scroll(delta)`。换的理由很实际：`on_scroll` 只回 `scroll_box`、不回元素，拿不到节点就没法派发事件；`get_element_by_point` 是同一个谓词、同一条命中规则。

**读和写为什么不对称**：`litehtml::element` 只给"动作"（`v_scroll(dy)` 返回实际移动量），`scroll_view` 也没有 setter。所以读要绕到 `render_item::get_scroll_top/left()`（`get_render_item()` 拿到），写要自己算 `delta = value - cur` 再交给 `v_scroll/h_scroll` 让 litehtml clamp；`moved == 0` 时静默夹取、**不派发事件**（值没变就没有 `scroll`）。

**两个真 bug（都是本阶段才暴露的）**

- **整棵重建丢容器滚动位置**。修法：`struct page_scroll_state{ node, top, left }` + `scroll_state_save()`（`lexbor_build_document()` 之前遍历旧 `p->map`，只记非零的）/ `scroll_state_restore()`（新树 `render()` 之后、diff 之前按节点 `v_scroll/h_scroll` 搬回）。节点指针跨重建不变（DOM 常驻），这就是钥匙。不做的时候症状是"滚动条一碰就回弹"。
- **容器滚完没重拍快照 → 重绘退整屏**。`after_elem_scroll()` 标完脏区补一次 `snap_take()`（脏区马上会补上那块像素，此刻的树就是"即将画出来的样子"）。不补的话，监听器改一个字触发的重建，diff 会拿滚动前的坐标当基线，报 `变化 21 / 脏区 864x1201` 退整屏；补完是 `变化 1 / 脏区 864x17`（只重画那行读数）。

| 口径（900x700） | 阶段9 | 阶段10 |
| --- | --- | --- |
| 容器滚动一次的重绘面积 | 94,976 px（容器盒子 +2 px 边）≈ 15.1% | 同上（`27,111 424x224`，换页后容器位置不同） |
| 监听器改字触发的重建 | 不涉及 | `变化 1 / 864x17`（只那行字），此前是 21 个盒子 → 整屏 |
| `--selftest-js` | 16 项 | **31 项**（`OK 31 / FAIL 0`；新增 15 项：容器滚/事件/不冒泡/写读/写派发/hidden 无效/链式/按钮点击） |
| `--selftest-dirty`（4 页） | 3 页 477/474/477，0 不一致 | 4 页 477/477/474/474，**0 不一致** |
| exe | 9,651,726 | **9,660,430（+8,704）**，15 MB 线的 61.42% |

**窗口态（PiP，`tests\scroll_top.html`，900x700）**：起窗读数双 0（`容器 scrollTop = 0 px` / `document 收到 scroll 0 次`）→ 容器里连滚 8 格到 `300 px`、事件 1 次、**页面仍 `滚动 0 px`、document 仍 0**（`stage10_win_click.png` 里点按钮后行变成 `JS 写 scrollTop = 300，回读 300`）→ 继续滚到 `900 px`（20 行全露、事件 8 次、document 仍 0，`stage10_win_bottom.png`）→ 到底后链式滚整页（`滚动 180 px`），document 计数器这时才动（`document 收到 scroll 4 次`，`stage10_win_back.png`）。容器日志 `27,111 424x224`，重建日志 `变化 1 / 864x17`。

**这一层没做的**：`getBoundingClientRect` 还没做（`scrollHeight / clientHeight / offset*` 已在 §8.11 补上）；横向 `scrollLeft` 与纵向同构，但验收页只覆盖纵向。

### 8.11 阶段11 之后（元素几何：JS 自己算"还能滚多远"）

**为什么这层非得绕一下**：`scroll_view` 有 `get_max_v_scroll / get_max_h_scroll`（`scroll_view.h:32/36`），但 `render_item::m_scroll_view` 是 `protected`、没有 getter（`friend class document` 也帮不上），R1 又不许改库源码。可 `v_scroll/h_scroll` 本身就带 clamp 并返回"实际移动了多少"，于是**"滚到极远 → 读回移动量 → 按相反方向滚回来"**就是精确上界：两次调用严格互逆（`m_top` 回到原值），不标脏、不发事件、不拍快照，O(1)。这是本阶段唯一一处"用副作用当尺子"，注释里写清了为什么可以这么用。

**几何从哪来**：

| 字段 | 来源 | 口径 |
| --- | --- | --- |
| `clientWidth / clientHeight` | `render_item::pos()`（`m_pos`） | 就是这个元素自己的盒子；它也是该元素 `scroll_view` 的视口（`render_item.cpp:983` 的 `set(m_pos, child_size)`） |
| `scrollWidth / scrollHeight` | `client + scroll_max_of()` | 与 clamp 同源，所以**滚到底时 `scrollTop + clientHeight` 恰好等于 `scrollHeight`** |
| `offsetLeft / offsetTop` | `render_item::get_placement()` | 文档坐标（含祖先滚动，不含整页滚动） |
| `offsetWidth / offsetHeight` | `pos()` | 与 client 同值（不扣 border，属已知近似） |
| `documentElement / body` 的四个值 | JS 层自己算 | `client` = 引擎里的视口尺寸，`scrollHeight = 视口高 + host->scroll_max`，`scrollWidth` = 视口宽（整页无横向滚动），`offsetLeft/Top` 恒 0 |

**开页顺序改了（这个改动比几何本身更影响行为）**：原来 `page_create` 是"跑脚本 → 最后 `render()`"，内联脚本读几何全是 0（`tests\geometry.html` 第一版帧上就写着 `scrollHeight 0 px`）。现在 `js_engine_create` 之后、`js_run_document_scripts` 之前先 `doc->render()` 一次——浏览器里布局对 JS 是同步可见的，不补这条，几何 API 一上线就被绊住。代价是打开文件多一次布局（一次性，非每帧），四张基线图逐字节未变说明画面没动。

| 口径（900x700） | 阶段10 | 阶段11 |
| --- | --- | --- |
| `--selftest-js` | 31 项 | **38 项**（`OK 38 / FAIL 0`；新增 7 项：client/offset 尺寸、scrollHeight=600、offsetTop=0、hidden 的 scrollHeight=client、documentElement 300/≥1200、滚到底 `scrollTop == scrollHeight-clientHeight`） |
| `--selftest-dirty` | 4 页 477/477/474/474 | **5 页** 477/477/474/474/474，0 不一致 |
| 打开文件时的布局次数 | 1（有脚本改动时 2） | 2（静态页也多一次；`frame/events/js_gap/scroll_top` 四张图逐字节未变） |
| exe | 9,660,430 | **9,665,550（+5,120）**，15 MB 线的 61.45% |

**窗口态（PiP，`tests\geometry.html`，900x700）**：起窗 `容器 scrollHeight 1120 / clientHeight 220 / offsetTop 142`、`还能滚 900 px`、`页面 scrollHeight 1553 / clientHeight 700 / 还能滚 853` → 容器里滚 5 格到 `300`、**还能滚 600**、进度条约 1/3、页面仍 `0/853` → 点 `滚到一半` 得 `目标 450，回读 450，还能滚 450`、进度条正好一半 → 滚到底 `900 / 还能滚 0`、进度条满格、`scroll 事件 4 次`（`stage11_win_4.png`）→ 继续滚链式落到整页（顶栏 `滚动 360 px`，容器保持 `900/0`，`stage11_win_5.png`）→ 整页滚回顶部（`滚动 0 px`，容器仍 `900/0/4 次`，证明页面滚动 + 重建都没弄丢容器位置，`stage11_win_7.png`）。

**已知近似与缺口**：`overflow: hidden / visible` 的元素 `scrollHeight` 交回盒子高度（litehtml 只给 `auto/scroll` 建 `scroll_view`，内容尺寸没有公开接口）；`getBoundingClientRect` / `scrollIntoView` / `scrollTo({top})` 未做；读到的几何是**最近一次布局**的快照，脚本改 DOM 后未重建前读到的仍是旧值（本外壳不做事后重排）。




### 8.12 阶段12 第一片之后（键盘事件通道）

**这条通道的形状**：`SDL_EVENT_KEY_DOWN/KEY_UP`（`main.c` 主循环）→ `dom_key_from_sdl()` 翻成 DOM 的 `key` + `keyCode` → `page_key()` → `js_dispatch_key()` → `dispatch_event(..., key)`。翻译在**外壳层**做，页面层只认 DOM 名字；JS 侧不接触任何 SDL 类型，与鼠标那边（`page_mouse_*`）的边界同构。

| 口径（900x700） | 阶段11 | 阶段12 第一片 |
| --- | --- | --- |
| `--selftest-js` | 38 项 | **46 项**（`OK 46 / FAIL 0`；新增 8 项键盘断言） |
| `--selftest-dirty` | 5 页 477/477/474/474/474 | **6 页** 477/477/474/474/474/474，0 不一致 |
| 基线帧 | 5 张逐字节同阶段10 | **同样 5 张逐字节未变**（`dispatch_event` 的 `key` 是默认空形参，不传就完全走老路径） |
| exe | 9,665,550 | **9,670,158（+4,608）**，15 MB 线的 61.48% |

**事件对象上多了什么**：`key`（DOM 名，如 `"a"` / `"ArrowLeft"` / `"F3"`）、`keyCode` / `which`（老编号，如 65 / 37 / 114）、`shiftKey` / `ctrlKey` / `altKey` / `metaKey`、`repeat`。`mods` 是位掩码（1/2/4/8），由 `main.c` 从 `SDL_KMOD_*` 折出来——SDL 的 `SDL_KMOD_SHIFT` 本身就是"左右任一"，与 DOM 的布尔语义天然对齐。

**目标节点**：`page::focus_node`，为空时投 `lexbor_document_node()`。所以本阶段键**只到 document**：元素上的 `keydown` 监听器不会触发（自检把它固定成断言，不是缺陷）；等焦点链接上之后写这个字段就能改目标，`page_key` 的签名不用再动。

**外壳优先**：F5 / Ctrl+O / Ctrl+Q 在按键分支里先判定并 `handled` 掉，页面收不到 keydown；被吞掉的 keycode 记进 `g_swallow[8]`，keyup 时按值消掉——否则页面会收到不成对的 keyup（实测按 F5 后历史里留着 `↑F5`）。

**翻译的两条路**：字母/数字在 SDL3 里 keycode 就是 ASCII（`SDLK_A == 'a'`），不必列举；特殊键按 switch 表给 DOM 名与 keyCode；**翻不出来时按 `scancode` 兜底**（`SDL_SCANCODE_UP/DOWN/…`、`F1~F12`、`KP_ENTER`），仍翻不出来才 `"Unidentified"` 并打一行一次性日志。这条兜底是窗口验收逼出来的：CU 注入的"方向键"落到 `SDLK_KP_2 / KP_8`（小键盘数字），于是小键盘 0~9 也按浏览器语义映射成 `"0"`~`"9"`。

**没有默认行为可拦**：`preventDefault()` 在键盘事件上可以调用、也能被 JS 读到（自检覆盖），但本外壳目前没有任何"默认行为"（不插字、不移动焦点、不提交表单），所以它的效果是"记一笔"，等 `input` / 焦点链落地后才真正起作用。
## 8.13 焦点链（阶段12 第二片）

**状态归属**：焦点只有一个指针，存在 `page::focus_node`（`src/page_litehtml.cpp` 的 `page` 结构里，
阶段12 第一片就留了这个字段，当时没人写）。JS 侧**不持有**焦点状态，只通过两个宿主编排好的钩子问/请：

```c
struct js_host {
    ...
    lxb_dom_node_t *(*get_focus)(void *user);            /* 没有焦点返回 NULL */
    int             (*set_focus)(void *user, lxb_dom_node_t *node); /* NULL = 失焦；返回 1 表示真的变了 */
};
```

**为什么状态放在页面层**：焦点是"谁拿键盘"的全局状态，键盘事件目标、Tab 顺序、`activeElement` 三处都要读它；
放 JS 层会让"事件目标"和"activeElement"变成两份状态，迟早对不上。放页面层后 JS 层保持无状态（R2 同侧）。

**换焦点的时序**（`page_focus_set`）：

1. 指针先改（旧 → 新）
2. 旧元素派 `blur`（`dispatch_event(..., bubbles=false)`）
3. 新元素派 `focus`（同上，不冒泡）
4. 若监听器里又调了 `focus()`，`g_focus_depth` 挡住：重入那次只改指针、不再发事件

浏览器把这类重入排到事件循环里；本工程接受同步语义，用深度计数避免"blur 里 focus 别人"时事件套娃（R37 记一笔）。

**JS 层的三个出口**：

- `document.activeElement`：`get_focus()` 为空就交回 `body`（`body_element()`，本来就存在）。
- `element.focus()`：直接请宿主设焦点；返回值是 `undefined`（不返回 Promise）。
- `element.blur()`：先问 `get_focus()` 是不是自己，是才清空——对非焦点元素调 `blur()` 是空操作。

**包装对象身份缓存**：`wrap_element()` 原来每次新建对象，导致 `document.activeElement === document.body` 恒假。
现在引擎持 `unordered_map<lxb_dom_node_t*, JSValue> wrappers`，命中就 `JS_DupValue` 交回同一对象；
只缓存 `parent` 非空的节点（被拆下来的节点指针可能失效）；DOM 重建后 `js_purge_wrappers()` 整批释放。
代价是每个取过的节点多一份引用（数量级 = 页面元素数，几十个），换来的是与浏览器一致的 `===` 语义。

**Tab 步进在哪里做**：`page_key` 里。先派 keydown（目标 = 当前焦点元素，冒泡到 document），
再看 `prevented`：页面拦了就什么都不做，没拦就 `page_focus_step(p, shift)` 走一格。
放在页面层而不是 `main.c`，是为了让"自检路径"和"窗口路径"共用同一段逻辑——否则 Tab 只有在真窗口里才对，
自检测不到（阶段9 的 `-120` 夹取事故就是这种"两条路径不一致"的后果）。

**可 Tab 的判定**（`lexbor_collect_tabbables`，先序遍历 = 文档顺序）：

| 条件 | 结果 |
| --- | --- |
| 有 `tabindex` 且解析出的整数 >= 0 | 可 Tab（空串/非数字按 0） |
| 有 `tabindex="-1"` | 可 `focus()`，不进 Tab 顺序 |
| `a` 且带 `href` | 可 Tab |
| `button` / `input` / `select` / `textarea` | 可 Tab（本工程还没有这些元素的渲染支持，但 DOM 里写它们也照样进顺序） |
| 其他 | 不可 Tab（`focus()` 仍可显式设焦点——本工程不拦） |

不做 `tabindex` 正数的重排（浏览器里正数排在 0 前面），也不判"不可见元素跳过"——computed style 在 litehtml 侧，
拿不到（R37 记一笔）。

**不产生脏区**：换焦点本身不改布局、不重绘；脏区只来自页面在 `focus`/`blur` 里改的样式/DOM。
本阶段**没有 focus 环**（引擎不画），所以验收页用"focus 时改底色"来表现焦点——那是页面 JS 做的，不是引擎能力。

**验证途径**：`page_focus_id()`（测试用只读，取焦点元素 id）、`--selftest-js` 的 18 条新断言、
`tests/focus.html` 的窗口实按（Tab / Shift+Tab / 字母键 / Esc 各一拍）。
## 8.14 输入框的值、光标与编辑（阶段 12 第三片）

litehtml **没有表单元素类**（`deps\litehtml\src` 下没有 input/textarea/select 的实现），`<input>` 只是个普通块盒。
所以"输入框"这件事全部由外壳补：值存 DOM、光标由引擎补画一条线、按键按编辑动作改值。

**三层分工**：

| 层 | 干什么 | 不干什么 |
| --- | --- | --- |
| Lexbor / DOM | 值的唯一真源 = `<input>` 的那个文本子节点 | 不管光标、不管事件 |
| litehtml | 把值排成字、决定盒子位置与字体度量 | 不知道这是输入框 |
| 外壳（`page_litehtml.cpp`） | 编辑态指针、光标线、`input`/`change` 派发 | 不自己画字（不另做一套排版） |

**编辑态只有四个字段**（`page`）：

```cpp
lxb_dom_node_t *edit_node;    /* 正在编辑的输入框；nullptr = 没在编辑 */
std::string     edit_value;   /* 进入编辑时读下的副本（只为判"值变过没有"） */
int             edit_caret;   /* 光标字节下标，0..len */
int             edit_changed; /* 本段编辑里是否改过值 → 决定离开时发不发 change */
```

编辑态跟着焦点走：`page_focus_set` 里先 `edit_end(旧)` 再 `edit_begin(新)`；重入分支（`g_focus_depth > 0`）
只换指针、不发事件。

**按键的默认动作**放在 `page_key` 里（Tab 之后）：`down && !prevented && edit_node` 才走 `edit_apply_key()`。
这和 Tab 步进是同一个理由——自检路径与窗口路径共用一段逻辑，别让"只有真窗口才对"的东西再出现一次。

`edit_apply_key` 认这几种键：

| 键 | 动作 |
| --- | --- |
| `Backspace` | 删光标前一个字节（caret>0 才动） |
| `Delete` | 删光标后一个字节（caret<len 才动） |
| `ArrowLeft` / `ArrowRight` | 光标 ±1（不跨两端） |
| `Home` / `End` | 光标到 0 / len |
| 单字节 `0x20..0x7E` | 在光标处插入；`mods & (Ctrl|Alt|Meta)` 时不插 |

改过值就 `lexbor_node_set_text()` **原地**改文本节点（`lxb_dom_character_data_replace`，不新建节点），
再 `js_mark_dirty()` + 派 `input`（冒泡）；只移动光标则只把整个输入框标脏（旧光标那一位也在框内，一次擦干净最省事）。

**光标怎么画**（`edit_caret_rect` / `draw_edit_caret`）：文档坐标，`x = content box 左边界 + text_width(前缀, font)`，
`y = content box 上边界 + (行高 - font_metrics.height)/2`，宽 2 px、高 `font_metrics.height`。
绘制挂在 `doc->draw` 之后、`pop_clip` 之前（两条绘制路径都挂），所以光标一定在页面裁剪区里、一定压在文字上层。
**光标不闪**：闪烁要 500ms 定时器驱动重画，与"空闲不重绘"冲突，留到阶段 15。

**`change` 的时机**：`edit_end()` 里，若 `edit_changed` 就派 `change`，**在 `blur` 之前**（浏览器顺序：
value 变过 → 离开 → change 先进队列，blur 后到）。`edit_end` 还要把旧输入框 `dirty_edit_box()` 标脏，
否则那条 2 px 光标线会留在屏幕上（窗口态实测撞到过）。

**JS 侧四个访问器**（都带 `int magic` 形参，`JS_CFUNC_generic_magic`）：

| 属性 | 读 | 写 |
| --- | --- | --- |
| `element.value` | `host_get_value` → DOM 文本 | `host_set_value` → 改 DOM + 标脏 + 夹光标（**不派 input**） |
| `element.selectionStart` | 编辑态给 `edit_caret`；不在编辑态给 -1，JS 层按"值末尾"折算 | `host_set_caret`，非编辑框空操作 |
| `element.selectionEnd` | 本片无选区，与 start 相同 | 同上 |

**验证途径**：`--selftest-js` 的 17 条新断言（`k_input_page`）、`tests/input.html` 的离屏帧与窗口实按、
`--selftest-dirty` 的 input 页（474 用例 0 不一致）。

## 8.15 localStorage（阶段 13 第一片）

### 8.15.1 三段式

```
页面脚本  localStorage.setItem('k', 'v')
   │
   ▼
js_dom.cpp     std::map<std::string,std::string> storage
   │   ├─ 校验 64 KB（按序列化后字节数，整条失败）
   │   ├─ 序列化（mini-ele-storage 1 + k:/v: 行 + 三字符转义）
   │   ├─ 重设 length 属性
   │   └─ storage_write(text) ───────────────┐
   ▼                                         ▼
page_litehtml  host_storage_write(user, text, len)   ← 只递指针，不认识格式
   │
   ▼
storage_win.cpp  _wfopen(tmp) → fwrite → MoveFileExW(替换)
```

读的方向反过来：`js_engine_create` 里先 `storage_read` 一次，把整串文本交给 `storage_parse`，
解析失败就当空库（**坏文件不能拖垮页面**）。之后所有读都是内存里的 `std::map`，不再碰磁盘。

### 8.15.2 生命周期

| 时点 | 动作 |
| --- | --- |
| `page_create` | 用 `page_options.base_dir` 调 `mini_ele_storage_path()` 算出 `page::storage_path`（UTF-8） |
| `js_engine_create` | 建对象前先 `storage_read` + `storage_parse`；随后建 `localStorage` 对象、挂 `length`、挂 `global.localStorage` 与 `global.window` |
| 每次 `setItem` / `removeItem` / `clear` | 序列化 + 整份写 + 重设 `length` |
| `js_engine_destroy` | 释放 `storage_obj`（global 上那份是 dup，各自释放） |

`page` 上新字段只有一个：`std::string storage_path`。页面层不缓存库内容——**库的唯一住在内存里的副本在
`js_engine` 里**，页面层每次只是"按路径读/写字节"。所以不存在两份状态互相打架的问题。

### 8.15.3 为什么格式不放在页面层

页面层是 C++/Win32 的世界，JS 层是 QuickJS 的世界。把序列化放在页面层的直接后果是：
换存储位置（改成页面同级目录、改成 SQLite、改成注册表）时，得连"怎么转义、怎么写文件头"一起搬，
而这两件事其实跟"存在哪"完全无关。现在换位置只改 `storage_win.cpp` 一个函数。

同理，`js_host` 里**故意只放"整份读/整份写"两个函数指针**，而不是 `get/set/remove/key` 五个：
一旦把键值对语义漏给页面层，页面层就得知道"没有这个键返回 null、`key(n)` 按字典序"，
这些是 JS 层的事，漏下去就是两份语义。

### 8.15.4 失败模式

| 情况 | 行为 |
| --- | --- |
| 库文件不存在 | 空库，不报错（第一次运行就是这种） |
| 文件头不认识 / 转义坏了 | 打一行日志；坏文件当空库 / 坏行跳过，页面照常跑 |
| 写临时文件失败 / 改名失败 | 打一行日志，**旧库保持完整**（临时文件删掉）；内存里的改动仍在，本进程内读得到 |
| 路径算不出来（`base_dir` 超长等） | `storage_path` 为空，读写直接返回 0/失败 → 纯内存 `localStorage` |
| 序列化后超过 64 KB | 该条 `setItem` 整条失败，值不写入；不截断、不覆盖 |
| 库文件被别的进程同时写 | 最后写的赢（`MoveFileExW` 是原子替换），没有锁 |

### 8.15.5 体积与内存

- 代码：`storage_win.cpp` 约 4 KB 源码（三个函数），`js_dom.cpp` 里 storage 一段约 300 行；
  总增量 **+26,624 字节**（9,699,342 → 9,725,966）。
- 运行时：一个 `std::map` + 每页一个 `JSValue` 对象；库上限 64 KB，实际占用 = 序列化文本长度 + map 开销。
- 每次写盘 = 一次 `fwrite` + 一次改名，几十字节量级；没有定时器、没有后台线程，
  **不违反 R12（没有自己的循环）**。

## 8.16 fetch / WinHTTP（阶段 13 第二片）

### 8.16.1 调用链

```
页面脚本  fetch('data.json').then(r => r.json())
   │  ① js_fetch：解析 init（method/headers/body/timeoutMs）
   ▼
js_dom.cpp  g_engine->host.net_fetch(...)      ← **同步**，阻塞到响应回来或超时
   │
   ▼
page_litehtml  host_net_fetch：前缀是不是 http(s)？
   ├─ 是 ──► net_win.cpp  mini_ele_http_request（WinHTTP）
   └─ 否 ──► net_win.cpp  mini_ele_file_request（按 page->cont->base_dir 解析相对路径）
   │
   ▼  返回 malloc 的 body/headers + status
js_fetch：建 js_response（C++ 结构，挂在 JS 对象上，class "Response"）
   │  ② promise_with()：建 capability 并**立刻** resolve/reject
   ▼
返回 Promise → 回调进 QuickJS 的 job 队列
   │  ③ drain_jobs()：js_run_document_scripts / js_tick 末尾各跑一次（限 64 个）
   ▼
.then() 里的 DOM 改动 → js_mark_dirty → 下一帧重绘
```

### 8.16.2 为什么 Response 用 C++ 类而不是普通对象

响应体可能有几百 KB，做成 JS 字符串属性会让每次读 `.body` 都复制一份。挂在 JS 对象上的
`js_response` 只有一个，`text()` / `json()` / 属性访问都只读它；对象被 GC 时 finalizer 释放，
不需要页面层关心生命周期。`headers` 是**每次访问现构造**的轻量对象（内部捕获一份原始头字符串，
和 response 的生命周期解耦，避免闭包持有整个对象）。

### 8.16.3 内存与失败模式

| 情况 | 行为 |
| --- | --- |
| 响应体 > 8 MB | 请求失败（reject），不截断 |
| 连不上 / DNS / 超时 | reject，`message` 带 WinHTTP 错误码 |
| 本地文件不存在 | reject，`message` 带完整路径与 `GetLastError` |
| 相对路径但 `base_dir` 为空 | reject（"相对路径需要页面目录"） |
| Response 被 GC | finalizer 删 `js_response`，buffer 在 fetch 返回前就已拷进结构 |
| `headers.get` 找不到 | 返回 `null`（不是 `undefined`，也不是空串） |

`net_free` 是页面层提供的释放函数：`js_fetch` 拿到 body/headers 后**立即拷进 `js_response`**，
然后立刻还回去，所以 `js_response` 里不持有任何跨模块分配的指针。

### 8.16.4 代理与 TLS

- 代理：`WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY`（跟 WinINET/PAC，与浏览器一致），
  失败再退 `DEFAULT_PROXY`。**不能用 DEFAULT 打底**——它读 `netsh winhttp` 的机器级配置，
  和用户浏览器设置常常不一致（本机踩到：WinHTTP 指着一个死端口，所有 https 变 12029）。
- 重定向：`WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS`，由系统限制跳数。
- TLS：走系统证书链校验，不提供"忽略证书错误"的开关（本地外壳不给自己开后门）。
- 没有 keep-alive 复用：每次 fetch 一个 session，用完三个句柄全关。页面里连续 fetch 会重握一次，
  换来的是"没有全局连接状态要维护"。

### 8.16.5 体积账

- WinHTTP 静态链接：探针实测 **+512 字节**（21,504 → 22,016）。
- 整个功能（JS 层 400 余行 + page 两个钩子 + net_win.cpp 400 行）：**+38,400 字节**
  （9,725,966 → 9,764,366）。
- 运行时：一个 `js_response`（body 大小）+ 请求期间 WinHTTP 的 64 KB 读缓冲；
  没有常驻线程、没有连接池、没有缓存。

## 8.17 sessionStorage 与 storage 事件（阶段 13 第三片）

### 8.17.1 两个库共用一套回调，只有表不同

```
                  ┌─ g_engine->storage  ──► storage_persist()  ──► host.storage_write ──► storage_win.cpp
localStorage ◄────┤                            （整份落盘 + 原子改名 + 记"代"）
                  └─ 改完 → storage_broadcast  （进程内通知同库的别的引擎）
                  ┌─ g_engine->session   （只有内存，永不落盘）
sessionStorage ◄──┘  改完 → storage_refresh_length（不广播、不派事件）
```

- 五个方法两套实现（`storage_*` / `session_*`），C 里只差"取哪张 map"和"要不要落盘"。
  没有做成一个 `bool session` 形参的通用函数：两套的失败语义不同（会话库**没有** IO 失败这一支），
  合起来反而要在每个分支里判。
- `length` 不是 JS 访问器，是**每次改动后重设的属性**（`storage_refresh_length`）。两个对象各设各的，
  互不影响；清空、删除、覆盖都走同一个函数，不会出现"表变了 length 没变"。

### 8.17.2 `storage` 事件的派发路径

```
进程内（两个 page_t）：
  写方 setItem/removeItem/clear
     └► storage_broadcast(src, key, newv, clear_all)
          └ 遍历 g_engines：ident 相同、不是自己
               ├ 先改对方内存表（对方立刻能读到新值）
               ├ storage_refresh_length(o)
               └ storage_dispatch(o, key, old, new, area)
                    ├ g_engine ← o（临时切换，派完切回）
                    ├ 建事件对象（type/key/oldValue/newValue/url/storageArea/…）
                    └ 文档节点上 type == "storage" 的监听器逐个调用

跨进程（两个 exe）：
  js_tick（每 16 帧 ≈ 0.25 s）
     └► storage_poll_external(e)
          ├ st = host.storage_stamp()；0 或没变 → 返回（只一次 stat）
          ├ 变了：host.storage_read 整份读 → storage_parse → 与内存表逐键对差
          └ 逐条应用 + storage_dispatch（和进程内同一套派发）
```

不变量（破坏哪条都会"事件收不到"或"收到两遍"）：

1. **写方不收自己的事件**。`storage_broadcast` 第一件事就是跳过 `src`；跨进程那条也不会对
   自己刚写的键派事件（值相同 → 不算变化）。
2. **写完立刻记代**。`storage_persist` 末尾重读 `storage_stamp`；漏了这一步，下一次轮询会把自己
   的写当成"外面改的"，派一轮假事件并把值覆盖一遍。
3. **对差一定先算完再应用**。事件回调里可能写库，边遍历边改 map 会踩迭代器。
4. **派发时 `g_engine` 必须指向接收方**。包装对象缓存、监听器表、`doc_root_node()` 都跟着它。
5. **`storage_busy` 挡住重入**。监听器里再写库 → 不递归派发，等这一轮结束（浏览器也是这个效果）。

### 8.17.3 `window.addEventListener` 是文档节点的别名

本工程没有真正的 Window 对象（`window` 只是 global 的 dup）。`storage` 按规范派发在 window 上，
所以把 global 上的 `addEventListener` / `removeEventListener` 直接指向 `document_*` 那两个函数：
监听器仍然存在 `engine->listeners[文档节点]` 里，派发时也仍然挂在文档节点上。收益是脚本可以照浏览器写，
代价是"window 上的监听器"和"document 上的监听器"其实是同一批（本工程没有冒泡到 window 这一层，
两者本来就没区别）。

### 8.17.4 全表 vs 单条：`clear()` 的事件形态

浏览器里 `clear()` 会**逐键**发事件（key 是各自的键名）；本工程按"一次 clear 一条事件、key = null"处理。

| 操作 | 事件条数 | key | oldValue | newValue |
| --- | --- | --- | --- | --- |
| `setItem(k, v)`（值变了） | 1 | `k` | 旧值或 null | 新值 |
| `setItem(k, v)`（值没变） | 0 | — | — | — |
| `removeItem(k)`（键存在） | 1 | `k` | 旧值 | null |
| `clear()`（库非空） | 1 | null | null | null |
| 跨进程对差（多个键变） | 每个键 1 条 | 各自键名 | 本端旧值 | 对方新值 |

这条取舍写进 R41：**按"一次操作一条事件"实现**，语义比逐键更接近"发生了什么"，也省掉一次 clear
把几十个键刷成几十条事件的噪音。

### 8.17.5 失败模式

| 情况 | 行为 |
| --- | --- |
| sessionStorage 超 64 KB | `setItem` 静默失败 + 一行 stderr（和 localStorage 一致） |
| 没有库路径（`storage_path` 为空） | localStorage 只在内存里；`store_ident` 为空 → 不参与任何事件 |
| `storage_stamp` 拿不到（文件不存在） | 返回 0，轮询直接返回（没人写过） |
| 库文件损坏（头不对） | `storage_parse` 当空库；下一次对差会把所有键当"被删了" |
| 两个进程同时整份写 | 最后写入者赢；文件本身不会残缺（临时文件 + 改名） |
| 事件监听器抛异常 | 打一行 stderr，继续跑下一个监听器 |

### 8.17.6 体积与开销

- 本片 **+13,824 字节**（9,764,366 → 9,778,190，62.08% → 62.17%）。
- 运行时：sessionStorage 一张 map（最多 64 KB 字符串）；轮询每 0.25 秒一次 `GetFileAttributesExW`
  （一次 stat，不读文件），文件真的变了才整份读（≤ 64 KB）。
- 没有新线程、没有定时器对象、没有额外的 JS 对象图（只多两个 storage 对象）。

## 8.18 canvas 2D（阶段 14）

### 8.18.1 三个世界，一个接缝

```
js_dom.cpp        CanvasRenderingContext2D        ← JS 语义层（颜色解析、方法表、ctx 缓存）
   │  canvas_create / canvas_pixels / canvas_set_font_size
canvas_host.cpp   canvas_ity::canvas 实例 + registry（node → entry）
   │  一块 RGBA8 位图（unsigned char*，w*h*4）
page_litehtml.cpp draw_canvases()：doc->draw 之后逐块 render_blit_rgba
   │
render_olive.c    render_blit_rgba()：裁剪 + 双线性缩放 + alpha 混合
```

- canvas_ity **不知道页面存在**，只认"我的位图 + 我的状态"；olive.c **不知道 canvas 存在**，
  只收到一块位图。两边唯一耦合点是 `canvas_host.cpp` 里的一次 blit。
- 页面层拿元素的绝对位置靠 `ri->get_placement()`（文档坐标）。`pos()` 对没有内部盒子的元素会
  复用上一个盒子的位置，canvas 正好是这种元素（三块画布都拿到了 `1,23`）。
- 位图"懒读"：`canvas_entry` 带 `version` / `read_version`，`canvas_pixels()` 只在 version 变了才
  `get_image_data()`。一次没画过的画布，每帧贴的都是同一块缓存。

### 8.18.2 脏区：canvas 不走"重建渲染树"

| 事件 | 走哪条路 | 置哪个旗子 |
| --- | --- | --- |
| JS 改 DOM（setAttribute/textContent…） | `g_dirty` → `js_take_dirty` → 整树重建 + 快照 diff | `g_dirty` |
| 滚轮 / 滚动条 | `page_scroll` → 整屏重绘 | `dirty_full` |
| canvas 上画了一笔 | `canvas_changed` → `host->invalidate_node` → `dirty_union_view(画布盒子)` | **只有局部脏矩形** |

`canvas_changed` **刻意不置 `g_dirty`**：60 fps 的动画如果每次都重建渲染树，等于每帧做一次
全文档排版 + 快照 diff，页面会直接卡死。实测动画页的控制台是清一色
`[page] 重绘 #N 30,339 420x200（脏区）`，每 30 帧才出现一次 `DOM 重建`（那是页脚文本更新）。

`page_tick` 因此多了一条分支：`if(p->dirty) { int rebuilt = rebuild_if_dirty(p); if(rebuilt) return rebuilt; }`
——重建函数返回 0 说明 DOM 其实没变（脏矩形是画布画的），不能就此把这一帧饿掉，后面还要看
`canvas_pending`。

### 8.18.3 一层"待贴图"旗子：canvas_pending

```
canvas 画一笔 ──► host->invalidate_node ──► p->canvas_pending = 1 + dirty_union_view(盒子)
                                                    │
page_tick 返回 1 ───────────────────────────────────┘   （主循环据此知道"这一帧要重绘"）
                                                    │
page_render / page_render_dirty 末尾 ──► canvas_pending = 0
```

- 它和 `p->dirty` 是**两件事**：`dirty` 说"有没有区域要重画"，`canvas_pending` 说"没有 DOM 变化，
  但画布内容变了"。只有后者的帧也必须重绘，否则动画停在第一帧。
- 两处 tail 都要清（整屏分支与脏区分支），漏一处就会多画一帧、再多一帧空转。
- `page_create` 里 `getContext` 之后的首次绘制就已经置了它，所以**新建画布的第一帧 tick 就返回 1**，
  这不是异常。

### 8.18.4 上下文对象的身份

`js_engine` 里有 `canvas_ctxs`（`std::unordered_map<lxb_dom_node_t*, JSValue>`）：

- 同一个 `<canvas>` 反复 `getContext('2d')` 拿到**同一个对象**（`ctx === el.getContext('2d')` 为真）；
- 引擎销毁时一次性 `JS_FreeValue` 全部，再 `canvas_forget_document(doc)` 把位图也回收
  （`page_destroy` 末尾还兜了一次，防脚本没建 ctx 却建过 entry 的情况）。

### 8.18.5 字体：全局一份，按字号重复 set

- 字体文件是**进程级单份**（`load_font()` 里懒加载，`std::vector` 缓存字节），候选表按
  `Deng.ttf → simhei.ttf → simsun.ttc → msyh.ttc → segoeui.ttf → arial.ttf` 顺序试，
  用 `canvas_ity::canvas probe(4,4).set_font(data,bytes,size)` 验一下能不能真的吃进去。
- 每块画布各自持有 canvas_ity 实例，字号变了要**重新 `set_font` 一次同一份字节**
  （canvas_ity 的 `set_font` 有内部缓存，重复喂同一块内存不会重解析）。
- canvas_ity 只认单 TTF 的 `glyf`，**ttc 集合与字重都不支持**——所以候选表把两个 `.ttc` 排在后面。

### 8.18.6 本片边界

| 有 | 没有 |
| --- | --- |
| 矩形/路径/圆弧/贝塞尔/`arcTo`、填充与描边、`lineWidth`/`lineCap`/`lineJoin`、`globalAlpha` | 渐变、阴影、`globalCompositeOperation`、`Path2D`、`createPattern` |
| 变换栈、`clip`、`save/restore`（数值状态回滚） | `save/restore` 回滚 `fillStyle` 等字符串副本 |
| `fillText`/`strokeText`/`measureText`、`textAlign`/`textBaseline` | 字重、`font-style`、`letterSpacing` |
| `getImageData`/`putImageData`（普通数组）、`drawImage`（源只能是 canvas） | `Image`/`HTMLImageElement`、`toDataURL`、`imageSmoothingEnabled` |
| 位图 `width/height` 属性（缺省 300×150）、CSS 尺寸缩放 | 改属性重建位图、高 DPI 2× 位图 |

## 8.19 标题跟随与滚动位置恢复（阶段15 第一片）

### 8.19.1 数据流

```
document.title（JS 访问器）
    │  读：lexbor_node_text(<title>) + 去首尾空白
    │  写：lexbor_node_set_text（原地改文本子节点，不新建节点）
    ▼
js_host.set_title(user, text)        ← js_dom.cpp 调
    ▼
host_set_title()                     ← page_litehtml.cpp
    │  按 UTF-8 字符边界截断到 page::title[256]
    ▼
page_title()                         ← 纯读，无副作用
    ▼
main.c 每帧：strcmp(page_title, last_title) ≠ 0 → SDL_SetWindowTitle
```

之前这条链断在第一步：阶段6 只有 `extract_title()` 在载入时扫一次源码，
JS 改 `document.title` 不经过任何钩子（R27 的已知限制就是它）。

**为什么标题的比对放在主循环，而不是"改写就回调 SDL"**：
页面层不认识窗口（R2）。把它放在每帧一次的比对里，顺带覆盖了"脚本跑完标题才定"的载入时序——
载入那一刻 `page_title()` 可能还是空串，脚本跑完后第一帧就会自然对上。

### 8.19.2 为什么改标题不置 `g_dirty`

`g_dirty` 的语义是"DOM 结构/样式变了，需要重建 litehtml 渲染树"。`<title>` 不参与布局，
重建一次（整棵 litehtml 文档 + 全量快照 diff）换不来任何像素变化。
阶段14 的 canvas 也踩过同一类坑：`canvas_changed` 里如果置 `g_dirty`，60fps 的画布会把整页重排 60 次。

统一口径：**脏标记按"画面有没有变"给，不按"DOM 动没动"给**（R42 与 R43 各写了一遍）。

### 8.19.3 截断与 UTF-8

`page::title` 是 256 字节的定长缓冲，`host_set_title` 抄超长标题时会截断。
直接 `memcpy(cap)` 可能把中文劈成两半：被劈的尾字节 `10xxxxxx` 留在标题里，
`SDL_SetWindowTitle` 收到半截 UTF-8，Windows 标题栏就是乱码。

修法是"往回退到字符起点"：截断位置若落在 `10xxxxxx` 上就继续往回退，直到落在 `0xxxxxxx` / `11xxxxxx`
（也就是一个字符的首字节）。这段在 `host_set_title()` 里只有三行，但它决定了"长标题 + 中文"
这个组合不会出乱码。

### 8.19.4 滚动位置恢复为什么只在同一文件

| 触发 | 行为 | 理由 |
| --- | --- | --- |
| F5 / 菜单"重新载入"（同一路径） | `keep_scroll = page_scroll_y(old)` → `page_scroll_to(new, keep_scroll)` | 用户的重载意图是"内容刷新一下，位置别丢" |
| Ctrl+O 打开另一个文件 | `keep_scroll = 0` | 新文档停在前一页的滚动偏移上是纯粹的 bug 观感 |

判断用 `strcmp(use, cur_path)`：`use` 是这次要载入的路径（`g_pick_path` 或 `cur_path`），
`cur_path` 是旧页面的路径。读位置必须发生在 `page_destroy(page)` **之前**。

### 8.19.5 `page_scroll_to` 不写第二套夹取

```cpp
void page_scroll_to(page_t *p, int y)
{
    if(!p || !p->doc) return;
    if(y < 0) y = 0;
    page_scroll(p, y - p->scroll_y);  /* 已到位则返回 0，不白标脏 */
}
```

夹取（`[0, doc->height() - viewport]`）、整屏标脏（`dirty_all(p,"滚动")`）、
清悬停状态、给 JS 派发 `scroll`（带重入挡板）全在 `page_scroll()` 里。
新加一个"设绝对值"的入口如果自己写一份，迟早和那边走偏（阶段10 的容器滚动就是这么分裂出两个实现的）。

### 8.19.6 验收口径

| 项 | 值 |
| --- | --- |
| `--selftest-js` | **130 OK / 0 FAIL**（+8） |
| 八页 `--selftest-dirty` | 477 / 477 / 474×6，不一致 0 |
| 九张老基线 | SHA256 与阶段14 全同（标题/滚动改动零像素影响） |
| ui / tray | 33 / 1 通过 |
| PiP 窗口态 | 标题栏 `#1` 变化；`滚动 1080 px` 后 F5 仍是 1080 |
| 体积 | 9,919,502 → **9,926,158**（+6,656，63.11%） |

## 8.20 多矩形脏区与 blit-scroll（阶段15 第二片）

### 8.20.1 脏区从"一个 union"到"最多 8 个矩形"

阶段4.5 的脏区是一个矩形，所有变化都往里并。这在"点一下按钮"这种场景没问题，
但一屏里左右各变一次时，union 会把中间没变的一大片也重画。

现在的数据结构：

```
page::dirty_rects[8]  +  dirty_rect_count
```

- 新矩形进来先找"能并进去的"（相交或间距 ≤ 2 px），并了之后 `dirty_rect_compact()`
  反复合并到两两不再相交；
- 没有可并的且槽未满 → 追加；
- 8 槽全满 → 并进"并完面积增量最小"的那块（不是并第一个，否则某块会慢慢长成整屏）。

`page_render_dirty()` 逐矩形重画，每个矩形两层 clip：
`render_push_clip`（视口坐标，保证画不出界）+ `document::draw` 的 clip（文档坐标，让 litehtml
自己跳过不在这块里的盒子）。像素等价性由 `--selftest-dirty` 逐像素比对兜底。

### 8.20.2 blit-scroll 的准入条件

滚动时内容整体平移 dy，旧缓冲区里除了露出来的一条之外**全都有用**，这是唯一值得搬的场景。
但搬的代价是"一旦判断错就是错位"，所以准入条件是白名单式的（`page_render_dirty` 开头）：

| 条件 | 为什么 |
| --- | --- |
| `dirty_full && dirty_scroll` | 脏区纯粹来自整页滚动；混进 DOM 重建或 canvas 像素就不能搬 |
| `last_scroll_y >= 0` 且 `last_w/h` 与本次一致 | 上次真画过、还是同一块缓冲同一个视口，才谈得上"旧像素" |
| `|dy| < height - top_inset` | 位移没超过可见高；超过就退回整屏（分段搬的收益不值得那份复杂度） |
| `!canvas_pending` | 画布动画帧还没贴回，缓冲区里的画布区不可信 |

任何一条不满足 → 走原来的整屏/多矩形路径。**搬错比不搬难查**，这是刻意的保守。

### 8.20.3 搬法

`dy > 0`（内容上移，露出底部）：

```
memmove(pixels + top*stride, pixels + (top+dy)*stride, (h - top - dy) * stride * 4);
脏区 = {0, h-dy, w, h}
```

`dy < 0`（内容下移，露出顶部）：

```
memmove(pixels + (top-dy)*stride, pixels + top*stride, (h - top + dy) * stride * 4);
脏区 = {0, top, w, top-dy}
```

行在内存里连续、pitch 相同，所以一次 `memmove` 就够，不需要逐行。

**露出的一条不是另开一条重绘路径**，而是当成一个普通脏矩形塞进列表，交给 8.20.1 的逐矩形循环。
这样"搬 + 补"共用同一套绘制逻辑，像素口径天然一致。

### 8.20.4 顶栏 inset

缓冲区里不只是页面：Clay 顶栏（以及展开的面板）也画在同一块 pixels 上。
搬像素时若连顶栏行一起搬，顶栏就被搬进页面里去了。

- `main.c` 在 `ui_init` 之后 `page_set_top_inset(page, ui_bar_height())`；
- 每帧渲染前按 `ui_is_open()` 重设：面板展开时 inset = 整窗高 → 准入条件 `|dy| < 0` 永不成立 → 不搬；
- 页面层不需要知道"顶栏是什么"，只知道"顶部 N 行不是我的"（R2 的边界仍然干净）。

### 8.20.5 滚动 + DOM 变化：必须退回整屏

`page_scroll()` 里顺序是：改 scroll_y → `dirty_all_scroll()` → 派发 JS `scroll` → `rebuild_if_dirty()`。

JS 的 scroll 回调很可能改 DOM（改一行"当前滚动位置"读数就够）。这时：

- `dirty_scroll` 还立着，blit 会认为"只有滚动"；
- `dirty_from_diff()` 标出的盒子因为 `dirty_full` 已经立起来，在 `dirty_union_view()` 里被直接丢掉
  （老整屏路径不需要它们）；
- 结果：搬完像素，那块 DOM 变化永远不刷新。实测 js_gap.html 差 1248 个像素。

修法在 `rebuild_if_dirty()` 末尾：

```cpp
int need = dirty_from_diff(p);
snap_take(p);
if(need && p->dirty_scroll)      /* 滚动 + DOM 变化：blit 的前提没了 */
{
    p->dirty_scroll = 0;
    p->dirty_full   = 1;
}
return need;
```

也就是说：**"滚动"这个可搬标记只在"这一帧真的只有滚动"时活到渲染那一刻**。

### 8.20.6 验收

| 项 | 值 |
| --- | --- |
| `--selftest-dirty` | 九页 480/483/480×7，**不一致 0** |
| 多矩形 | 两远隔矩形 → 脏区个数 = 2（九页均成立），像素与整屏一致 |
| blit | events 3/4、blit.html 3/4 真搬（第 4 个为巨跳回退）；短页面 0/4 属正常 |
| 老基线 | `stage15b_chk_*.png` 九张 SHA256 与 `stage15_chk_*` 全同 |
| 其它自检 | js 130 OK / ui 通过 / tray 通过 |
| PiP | 滚五格 → `搬 60 px + 补条 60 px`、`搬 120 px + 补条 120 px`，`滚动 600 px` |
| 体积 | 9,926,158 → **9,937,934**（+11,776，63.18%） |

## 8.21 多标签与拖拽打开（阶段15 第三片）

### 8.21.1 多标签没有"多窗口化"：活动标签始终是三个变量

`main.c` 维护 `tab_slot tabs[TAB_MAX]`（`{ page*, html*, path[1024] }`），但窗口循环里那一百多处
`page_*(page, …)` 用的仍是 `page` / `html` / `cur_path` 三个老变量。切标签 = 把这三个重新指过去，于是：

- 页面相关的代码（键盘、滚轮、脏区、标题、canvas、输入光标）一行都不用改；
- 后台标签"活着但没被指到"，它自己的 scroll / dirty / canvas 状态全都保留；
- 只有活动标签的 `page_tick` 被推；后台标签的定时器不 tick，切回来靠 `js_take_dirty` 触发重建。

`tab_insert / tab_remove` 的语义（由 `--selftest-tabs` 逐条固化）：

| 调用 | 语义 |
| --- | --- |
| `tab_insert(tabs, &n, at, p, h, path)` | 在 `at` 前插入、后面顺移；`n >= TAB_MAX` 返回 0，调用方自己销毁这一页 |
| `tab_remove(tabs, &n, idx, active)` | 删空返回 -1（主循环补一张空白页）；删活动位返回同下标（指向原下一个）；删前面的位活动位左移 |
| `tab_slot_drop()` | 唯一销毁 `page_t` 与 `html` 缓冲的地方（退出时逐个调用） |

### 8.21.2 `g_dirty` 必须搬进 `js_engine`

`js_dom.cpp` 原本用一条文件级 `g_dirty` 记录"这次脚本改了 DOM"。单标签时没问题，多标签下就致命：
后台标签的定时器改的是**自己**的文档，却会把前台标签的 `js_take_dirty()` 带脏 —— 前台白重建一次；
反过来，前台真改了就未必轮得到自己。现在：

```
js_engine { … bool dirty; }
mark_dirty(js_engine*)          // 10 处 g_dirty = true 全改它
js_run_document_scripts(e)      // engine->dirty = false；返回值/日志读 engine->dirty
js_mark_dirty(e) / js_take_dirty(e)
```

同一批还修了 `js_text_of`：它在"没有节点 id"的分支回落 `doc_root_node()`（读全局 `g_engine`），
多标签下会读到别的文档。现在要求 `engine->doc` 存在，并直接用它的 `dom_document`。

### 8.21.3 标签条（`ui_shell.c`）

| 规则 | 取值 / 理由 |
| --- | --- |
| 出现条件 | `g_tab_count > 1` 才占高度：`ui_chrome_h() = UI_BAR_H + (count>1 ? UI_TAB_H : 0)`，`UI_TAB_H = 26`。单标签仍 32 px 顶栏，老截图不必重拍——刻意的兼容选择 |
| 宽度 | `g_tab_w = clamp((w - 12 - 24 - 4*(n-1)) / n, 96, 190)`：先压到 96，再压不下就是上限 6 的由来 |
| 关闭按钮 | **只画在活动标签上**。省掉"点 × 还是点标签"的命中歧义 |
| 命中 | 仍走 `ui_pointer_down/up` 自判矩形（不用 Clay 的 `RELEASED_THIS_FRAME`，见 R39）；先判 `×` 再判本体，点 `×` 不会同时报"切换标签" |
| 标题 | `tab_set_title()` 按 UTF-8 字边界截 8 字 + `…`，空标题填"标签 N"；`ui_set_tabs()` 逐字比对，变了才整窗记脏 |
| 配色 | 活动 56/63/76 + 底边 2px `#4A90E2`；非活动 38/42/49 + 字 150/158/170；条底 `#262A31`、底边 1px `#3A404A`；末尾 `+` 24 px |

### 8.21.4 事件泵只记意图

按键/鼠标不直接改标签表，只置 `want_new_tab / want_close_tab / want_cycle / drop_pending`，
真正的增删切在循环下半段一次执行（和阶段6"事件泵里不许重建页面"同一条规矩）。

`SDL_EVENT_DROP_FILE` 也一样：抄 `e.drop.data` 进 `drop_path` 后 `continue`，载入放在下半段。
标签满 6 个时，新建与拖入都退化成"替换当前标签"（拖入走 `g_pick_path` 的重载路径）。

### 8.21.5 三个真坑

1. **意图旗子必须有消费点**。`Ctrl+W` 只写了 `want_close_tab = 1`，没有任何地方把它落成 `tab_close`
   （`tab_close` 原本只从 `ui_take_tab_close()` 来）。headless 自检全绿也发现不了——它测 `tab_remove`
   不测键盘。真窗口第一次按 Ctrl+W 毫无反应才露出来。修法：

   ```c
   if(want_close_tab) { want_close_tab = 0; if(tab_count > 0) tab_close = tab_active; }
   ```

2. **Clay 的 ID 在循环里必须带下标**。每个标签都 `CLAY_ID("TabGap")` 会报
   `[ui] Clay 错误(4): An element with this ID was already declared`，改 `CLAY_IDI("TabGap", i)`。
   它不影响"看起来能用"，所以特别容易漏。

3. **`g_engine` 仍是单例**。多标签没有把它改成"当前引擎指针"，而是沿用"谁在跑脚本谁就是 `g_engine`"
   的既有约定（页面脚本执行期只有一个活动引擎）。可接受，但任何"跨引擎读全局"的代码都是 bug。

### 8.21.6 验收

| 项 | 值 |
| --- | --- |
| `--selftest-tabs`（新增） | 25 条全通过（`标签数 = 6 / 上限 6`） |
| `--selftest-ui` | 全部通过（新增 8 条标签条断言，含 `312A26` = `#262A31`、单标签回 32 px） |
| `--selftest-js` | 130 OK / 0 FAIL |
| `--selftest-dirty` | 九页 483/482/479×6/480，**不一致 0**（与第二片逐字相同） |
| 老基线 | 十张 `stage15c_chk_*.png` 与 `stage15_chk_*` / `stage15b_blit.png` SHA256 全同 |
| PiP | `Ctrl+T` 出标签条 → `Ctrl+Tab` 回第一页仍 `滚动 180 px` → `Ctrl+W` 后标签条消失；`--test-drop` 压 SDL 事件 → `拖入的文件已开成新标签（共 2 个）` |
| 体积 | 9,961,998 字节（63.34%） |

## 8.22 菜单条带脏区与自绘托盘图标（阶段15 第四片）

### 8.22.1 判据换了：不透明覆盖 + 上一帧的矩形

阶段5 写 `toggle_panel()` 时是三处整窗 `ui_mark_dirty(0,0,g_w,g_h)`，理由记在 §5："面板尺寸要等布局跑完才知道"。
其实**不需要**知道将来的尺寸，只需要知道**过去**的尺寸：

| 时机 | 需要重画的像素 | 为什么够 |
| --- | --- | --- |
| 展开 | 顶栏（含标签条），`0 … ui_chrome_h()` | 面板不透明，往下盖住的是上一帧仍干净的页面像素；页面不用重画 |
| 收起 | 顶栏 ∪ **上一帧面板矩形**（`g_panel_y0 … g_panel_y1+1`） | 面板消失后那块必须还给页面，而它上一帧量过 |
| 换面板（文件→视图） | 两块并集 | 先按旧状态算条带，再切 `g_open` |

于是新增两个东西：

```
static int g_panel_drawn;          // 上一帧**真画过**面板（g_open 收起后 g_panel_* 还是旧值，不能当判据）
ui_mark_chrome_band();             // bottom = ui_chrome_h()；若 g_panel_drawn 再取 g_panel_y1+1 更大者
ui_bottom();                       // 由 g_open >= 0 改成 g_panel_drawn
```

`toggle_panel()` 里顺序是**先** `ui_mark_chrome_band()` **再** `g_open = …`；`ui_render()` 末尾才把
`g_panel_drawn = (g_open >= 0)`。`ui_bottom()` 必须一起改，否则收起的那一帧 `g_open` 已经是 -1、
条带只能算出 32 px，旧面板那 100 px 永远还不了页面（下一帧就是残影）。

数字（整窗 900×700 = 630,000 px）：

| 动作 | 改前 | 改后 | 省 |
| --- | --- | --- | --- |
| 开面板 | 630,000 | 28,800（`0,0 900x32`） | -95.4% |
| 收面板 | 630,000 | 118,800（`0,0 900x132`） | -81.1% |

真窗口日志（`stage15d_pip6.log`）：`重绘 #3 0,0 900x32（脏区）` → `重绘 #4 0,0 900x132（脏区）`，
一条 `900x700（整屏）` 都没有。开面板那一帧甚至**没有页面重绘**（面板由外壳直接画在不透明覆盖上）。

边界：面板**被迫**重画时（页面整屏重绘、窗口尺寸变化、blit-scroll）仍按页面脏区走，不额外收紧 ——
"渲染完就干净"这条规矩没破，也就没有跨帧补账。

### 8.22.2 自绘 `.ico`：容器格式就三段

`tray_icon.c` 不碰 `windows.h`，只吐字节（`tray_icon_ico()`），`tray.c` 再把它变 `HICON`：

```
ICONDIR      6 字节   reserved=0, type=1, count=N
ICONDIRENTRY 16 字节/条 width,height(0 表示 256),colors=0,reserved=0,planes=1,bpp=32,
                     bytesInRes, imageOffset（首尾相接，最后一条 + 自身长度 = 文件长）
image        BITMAPINFOHEADER 40 字节（biHeight = 2*size，因为底下还有 1bpp 的 AND 掩码）
             32bpp BGRA 像素，**自下而上**（DIB 的老规矩）
             1bpp AND 掩码，行按 4 字节对齐（全 0 = 全不透明，alpha 由 BGRA 的 A 管）
```

`tray_make_icon()` 走的是同一套像素，只是换成 `CreateDIBSection` + `biHeight = -size`（自顶向下，
省一次翻转）+ `CreateBitmap` 全 0 掩码 + `CreateIconIndirect`。尺寸取 `SM_CXSMICON`（夹 16..48），
只在启动时建一次。

### 8.22.3 `static` 大数组会把 `.data` 顶起来

`ico_build()` 一开始写成 `static unsigned char rgba[256*256*4]`（想省一次分配）。构建出来 **10,265,102**
字节，比第三片多 303,104；`size.exe` 一看：`.data 262144`、`.bss` 只有 17,868 —— 静态缓冲被放进了有初值区，
strip 之后照样占文件。改成栈上 `rgba[64*64*4]`（顺手把尺寸上限 256 → 64，够 48 px 用了），
`tray_selftest_ico()` 的 `buf[24*1024]` 也挪到栈上 → 体积回到 **9,978,894**。

辨"是不是 strip 没剥"的土办法：拷一份 `strip --strip-all` 再比大小，不变就是本来没符号。

### 8.22.4 验收

| 项 | 值 |
| --- | --- |
| `--selftest-ui` | 全部通过（`开面板脏区 = (0,0)-(900,32)`、`收面板脏区 = (0,0)-(900,132)（原面板底边 132）`） |
| `--selftest-tray` | 通过（`ICO 容器 = 17542 字节`、4 张条目 + DIB 头全 OK、`48px 取样…= B247 G244 R242 A255`、HICON 16x16、`NIM_ADD 成功`） |
| `--selftest-js` / `--selftest-tabs` | 130 OK / 25 条全通过 |
| `--selftest-dirty` | 九页 483/482/479×6/480，**不一致 0** |
| 老基线 | 十张 `stage15d_chk_*.png` 与 `stage15c_chk_*` SHA256 全 SAME |
| PiP | `stage15d_win_open.png` / `stage15d_win_close.png` + 服务端日志两条条带；托盘图标样貌 `stage15d_tray_icon_render.png` |
| 体积 | 9,978,894 字节（63.44%），比第三片 +16,896 |
## 8.23 文本输入的码点口径与 IME 通道（阶段16 第一片）

### 8.23.1 双口径：内部字节，对外码点

`std::string` 的插入/删除按字节最省事，而"光标挪一格 / 删一个字符"必须按**码点**走，否则中文会被切成碎片。
于是定死两条：

| 层 | 口径 | 理由 |
| --- | --- | --- |
| `page::edit_caret` | **字节偏移** | 插入/删除直接 `std::string::insert/erase`，不用二次寻址 |
| `edit_apply_key` 的 ←/→/Backspace/Delete | **码点**（`u8_prev` / `u8_next`） | 一次跨一个字，不是一个字节 |
| JS 的 `selectionStart` / `setSelectionStart` | **码点下标** | 与宿主换算一次（`u8_cp_of_byte` / `u8_byte_of_cp`） |
| `SDL_SetTextInputArea` | 视口坐标（= 窗口坐标，顶栏是覆盖层） | 见 §2.9 |

六个辅助函数都在 `caret_clamp` 之后，纯 C 字符串、无分配：

```
u8_len(byte)      这一字节开头的码点占几字节（0x00..0x7F=1 / 0xC0..=2 / 0xE0..=3 / 0xF0..=4）
u8_next(p,n,i)    下一个码点起点（越界回 n）
u8_prev(p,n,i)    上一个码点起点（越界回 0）
u8_count(p,n)     码点个数
u8_cp_of_byte(p,n,b)  字节偏移 → 码点下标
u8_byte_of_cp(p,n,c)  码点下标 → 字节偏移（夹取）
```

**emoji 暴露的口径差**：`🙂` 是 1 个码点、4 个字节、2 个 UTF-16 码元。所以窗口里读到
`光标（码点）：6 / 值长度：7` —— 这个 1 就是"我们按码点、浏览器按码元"的差，是有意选的（见 §8.23.4 的取舍）。

### 8.23.2 两条通道，一次按键只落一个字符

SDL 3 对**普通 ASCII 键**也会同时投 `KEY_DOWN` 和 `TEXT_INPUT`（本轮实测：日志里逐键一条
`[ime] 按键给的是 'a'，TEXT_INPUT 给的是 'A'`）。若两边都插，`a` 会变成 `aa`；若只留 `TEXT_INPUT`，
按键路径的 `KeyZ` → `z` 映射、`Home/End`、`preventDefault` 全都要重做。所以保留两条，靠一个标记去重：

```
edit_apply_key('x')   → 插入 'x'，并记 edit_key_char = 'x'
page_text_input("x")  → 单字节 ASCII、忽略大小写与 edit_key_char 相等：
                        · 字符相同 → 吞掉（同一次按键只算一次）
                        · 只是大小写不同 → 就地替换（"Shift 打不出大写"就是这么修好的）
                      → 无论哪种，处理完都清 edit_key_char
page_tick()           → 每帧开头清 edit_key_char（过期标记会误吞下一条输入法字符）
```

多字节（中文 `汉`、`é`、emoji）永远不会命中这条去重分支（分支要求 `ins.size()==1`），直接插入。

`page_text_input` 一次调用的完整副作用链：`input_value → 插入 → edit_caret += ins.size() → 清 preedit →
lexbor_node_set_text → dirty_edit_box → js_mark_dirty → js_dispatch_simple("input") → rebuild_if_dirty`。
`host_set_value()`（JS 程序化赋值）走的仍是"改 DOM + 重建"，**不派 `input`** —— 计数断言 `i8` 守着这一条。

### 8.23.3 preedit：只画，不写 DOM

组合串若写进 DOM，会产生三个新问题：JS 在 `input` 里读到拼音、提交时要算"替换哪一段"、
`compositionstart/update/end` 三个事件都得造。所以 `page_text_editing()` **只存** `edit_preedit` +
`preedit_sel_start/len`，绘制在 `draw_edit_caret()` 里完成：

| 元素 | 颜色（帧缓冲 `0xAABBGGRR`） |
| --- | --- |
| 底 | 白 `0xFFFFFFFF` |
| 字 | `0xFF37291F`（#1F2937） |
| 下划线 | `0xFFE2904A`（#4A90E2） |

光标按 `preedit_sel_start` 偏移（组合串里的插入点在中间时不会画到末尾）。提交时 `page_text_input`
第一件事就是清 preedit；`edit_begin` / `edit_end` / `host_set_value` 也清。

### 8.23.4 真机实测：微软拼音只交"提交结果"

- 现象：切到微软拼音打 `zhong`，候选条（`1中 2种 3钟…`）正常弹出，`element.value` 一动不动，
  但日志里**一条 `TEXT_EDITING` 都没有**（`stage16a_pip2.log` 全文 15 行，只有一条 `[ime] 焦点进入…`）；
  空格提交候选后才由 `TEXT_INPUT` 落进 DOM。
- 原因：`SDL_SendEditingText()` 由 `SDL_windowskeyboard.c` 在 `WM_IME_COMPOSITION` 里调
  （`ImmGetCompositionStringW(GCS_COMPSTR)`）。微软拼音在现代 Windows 上走 **TSF**，IMM32 这一层拿不到组合串，
  SDL 的 Windows IME 支持就只剩"提交字符"那一半。
- 处理：**接线照接**（`TEXT_EDITING` → `page_text_editing`），但组合态的像素证据改用 `--ime-demo <串>`
  直接喂一条给页面层（`stage16a_preedit.png`：`你好ab` + 光标 + 带蓝下划线的 `zhong`，读数仍 `值：你好ab`、
  `input 事件：0 次`）。这样"代码路径 + 像素"都有证据，"真用户打拼音能不能看到我们画的组合串"记为已知缺口。

### 8.23.5 验收

| 项 | 值 |
| --- | --- |
| `--selftest-js` | 138 OK（+8）：中文插入 / 码点光标 5 / 逐码点退格 / ← 跨中文字符 / é / `selectionStart=2` 插 X / 未聚焦回退码点 2 / `i8` |
| `--selftest-ui` / `tabs` / `tray` | 49 / 22 / 14 全通过（`ICO 容器 = 17542 字节`） |
| `--selftest-dirty` | 九页 483/482/479×6/480，**不一致 0** |
| 老基线 | 十张 `stage16a_chk_*.png` 与 `stage15d_chk_*` SHA256 全 SAME |
| PiP | `stage16a_win_cn.png`（中文 6/6、input 2）、`stage16a_win_ascii.png`（大写 A + 单个 x、8/8、input 4）、`stage16a_win_emoji.png`（码点 6 / 长度 7）、`stage16a_win_emoji_del.png`（退格一次整颗消失 5/5） |
| 组合态 | `stage16a_pip_12.png`（候选条在、值不动）+ `stage16a_preedit.png`（离屏 preedit） |
| 体积 | 9,987,598 字节（9.52 MB / 63.5%），比第四片 +8,704 |

## 8.24 点击聚焦、点选落点与选区（阶段16 第二片）

### 8.24.1 焦点入口补齐：从两条变三条

阶段16 第一片结束时，`focus_node()` 只有两条入口（JS `element.focus()`、Tab 步进），`page_mouse_down`
压根不碰焦点——"点一下就能打字"是验收页自己调了 `ti.focus()` 的假象。本片补上第三条：

```
page_mouse_down(x, y)
  ├─ on_lbutton_down + hit_node（litehtml 的 get_over_element，见 8.24.5）
  ├─ 命中节点或其任意祖先里有 <input class="input"> → page_focus_set(p, that_input)
  │    └─ edit_begin(box) → edit_caret = edit_byte_at_x(x)（最近字符边界），清 edit_sel_anchor
  ├─ 没命中输入框 → page_focus_set(p, nullptr)（失焦，光标线随 edit_end 一起没）
  └─ 派 mousedown
```

时序与浏览器对齐的两点：
- **失焦发生在 `mousedown`，不是 `mouseup`**（老代码只在别处点击时什么都不做，光标会赖着不走）；
- `page_mouse_up` 的 click 判定原来要求"按下与抬起的 `hit_node` 是同一个指针"，但 `mousedown` 会进
  `edit_begin`、`mouseup` 会命中同一个 input 的**不同子节点**，于是 input 上永远收不到 `click`。
  改成"节点不同但 `input_ancestor` 相同也算同一次点击"。

### 8.24.2 父节点查找为什么要过 Lexbor 桥

`page_mouse_down` 拿到的命中结果是 litehtml 的 `element::ptr`，要往上找 `<input>` 就得沿 DOM 走。
但 `page_litehtml.cpp` 里 `lxb_dom_node` 是**不完整类型**（只前向声明），写不了 `node->parent`。
按 R1 不改库，所以在 `lexbor_bridge` 里加一个两层的小函数：

```c
lxb_dom_node_t *lexbor_node_parent(lxb_dom_node_t *node);   /* node ? node->parent : nullptr */
```

.h 里只放前向声明，实现放在能看见完整类型的 `.cpp` 里——这是本项目处理"不透明句柄"的固定套路，
和 `lexbor_node_text()`（§8.8.1）同一类。

### 8.24.3 度量契约：`get_placement()` 是内容盒

`edit_box_metrics` 出一个 `edit_metrics`（内容盒坐标 + 行高 + 字形高 + 基线），全部绘制与命中换算都只认它：

| 字段 | 来源 | 备注 |
| --- | --- | --- |
| `content_x` | `box.x` | **`get_placement()` 给的就是内容盒**，不要再加 `border + padding` |
| `content_h` | `box.height` | 同上 |
| `text_y` | `box.y + (content_h - fh)/2` | 单行居中，`fh` 取字形高度 |
| `caret_h` | `fh` | 光标线高 |

**这条错的代价**：第一版把 `get_placement()` 当边框盒，又补了一遍 `border(1) + padding(8/4)`，
光标整体右偏 8 px（`tests/input.html` 里光标飘在文字末尾右侧 7 px）、`tests/select.html` 的选区块
整段落在 `ef` 右边的空白里。实测 `box=(25,80,320,30)`、`border=1`、`padding=8/4`，而文字笔位在 x≈25–26，
把口径改对后蓝块 x=74..84 正好盖住 `ef`（正文 ink 26..86）。

### 8.24.4 选区的状态与绘制顺序

**状态**只有两个量：`edit_caret`（活动端，字节）与 `edit_sel_anchor`（锚点，字节；`-1` = 没有选区）。
`edit_sel_range()` 把两端排序成一个 `[lo, hi)` 字节区间——绘制、删除、JS 读值都用它，
所以"从右往左拖"和"从左往右拖"是同一份代码。

| 操作 | 行为 |
| --- | --- |
| `Shift + ←/→/Home/End` | 活动端移动，锚点**不动**（第一次按 Shift 时锚点 = 当前光标） |
| 不带 Shift 的 ←/→/Home/End | 先清选区；若原本有选区，`←` 落到选区**左端**、`→` 落到**右端**（浏览器行为） |
| `Ctrl+A` | 锚点 = 0、光标 = 全文。**必须在 `mods & (2\|4\|8)` 闸门之前判断**，否则 Ctrl 一按就被当"不处理" |
| 任意字符插入 / `Backspace` / `Delete` | 先删整段选区（`Backspace` 有选区时不再"多删一格"） |
| 点击（`mousedown`） | 清锚点，光标落到点击位置 |
| `edit_begin` / `edit_end` / JS `host_set_value` | 清锚点（值整个换了，旧区间没有意义） |

**绘制顺序（关键，别改）**：

```
draw_edit_selection():  render_fill_rect(底色 0xFFFFD4A8)   ← #A8D4FF，帧缓冲 0xAABBGGRR
                        render_draw_text(选段, 0xFF37291F)  ← 同色重绘一遍
draw_edit_caret():      光标线（2px，正文色）
```

`render_fill_rect` 是**实色覆盖、没有 alpha 混合**（`render_olive.c` 那条路径直接写像素），
所以底色一铺，被盖住的字就整段消失。离屏实测：只铺底时选中的 `ef` 是一片纯蓝；
补上"同色重绘"之后，`stage16b_select_zoom.png` 里 `ef` 在浅蓝底上清晰可读。

**为什么选这个颜色**：`#A8D4FF` 与正文 `#1F2937` 的亮度差够大（同色重绘后仍然能读），
而又比浏览器默认的 `#3390FF` 淡——在 900×700 的离屏帧里不会抢走读数列的注意力。

### 8.24.5 命中依赖"当前悬停元素"（自检为什么要先 move）

`hit_node()` 用的是 litehtml 的 `document::get_over_element()`——它由最近一次 `on_mouse_over`
（即 `page_mouse_move`）填。真窗口里 SDL 的 MOTION 总在 BUTTON 之前，所以点击永远有悬停元素；
**离屏自检没有 MOTION**，于是第一次点击 `hit_node` 返回 `nullptr`、既聚焦不了也收不到 click。
修法不是"给自检开后门"，而是在自检里**按真实事件序列**每次点击前先 `page_mouse_move`（28 条断言里
每个点击用例都带这一步）。

### 8.24.6 JS 侧映射与已知偏差

| JS | 实现 | 口径 |
| --- | --- | --- |
| `selectionStart` / `selectionEnd` getter | `host_get_sel` → `page_sel_cp` | 码点；未聚焦时两端都返回 `-1` |
| `selectionStart` / `selectionEnd` setter | `host_set_sel(v, v)` | **只移光标**（浏览器是"终点跟着走"），这是有意的化简 |
| `setSelectionRange(s, e)` | `host_set_sel(s, e)` | 负值夹到 0、超长夹到码点数；顺序反了自动排序 |
| `select()` | `host_set_sel(0, 码点数)` | 等价 `Ctrl+A` |
| `page_mouse_drag(x, y)` | 左键压着时每次 MOTION：锚点若空就取当前光标，活动端 = `edit_byte_at_x(x)`，变了返回 1 | 主循环据此 `dirty = 1` |

注册这两个新方法时踩过一条：`JS_NewCFunction` 要**无 magic 的签名**（`JSCFunction *`，`argc` 上限 4），
带 `magic` 的那套宏在这里编译不过（QuickJS-ng 的 `JS_CFUNC_DEF` 用另一条路径）。

### 8.24.7 验收

| 项 | 值 |
| --- | --- |
| `--selftest-js` | **166 OK**（+28）：点击聚焦 / 三种落点 / `Shift` 扩选 `[4,6]` / `Ctrl+A` / 打字替换 / 删整段 / 拖动 / 拖回塌掉 / 点框外失焦 |
| `--selftest-ui` / `tabs` / `tray` | 49 / 22 / 通过（`ICO 容器 = 17542 字节`） |
| `--selftest-dirty` | 九页 483/482/479×6/480，**不一致 0** |
| 老基线 | 十张 `stage16b_chk_*.png`：九张与 `stage15d_chk_*` SHA 全 SAME；`input` DIFF 52,845 → **52,825**（§8.24.3 的口径修正） |
| 离屏 | `stage16b_select.png` 71,689（选区 6-8 盖住 `ef`、字可见）、`stage16b_select_zoom.png` 3,961（3× 放大核对） |
| PiP | 点左端=0 / 点中段=2 / `Ctrl+A`=0-8 全蓝底 / 点框外失焦（读数回落末尾 8）；`cu.drag` 反证（`拖动次数 7` 而选区恒 `0-0`） |
| 体积 | 9,998,862 字节（9.54 MB / 63.6%） |

## 8.25 阶段17 第一片：外链脚本的加载位置与诊断

### 8.25.1 一条脚本的三种来源，只有一条执行路径

`collect_scripts()` 现在收集的是 `script_block{code, src, external, module}`。内联脚本仍在收集时就地读文本
（`lexbor_node_text()`，零分配，见 §8.8.1 的教训）；外链脚本**不**在收集阶段读文件——收集是纯 DOM 遍历，
读 IO 放到执行阶段，避免"遍历时失败"污染 DOM 遍历的错误口径。

执行阶段只有**一行 `JS_Eval`**：

```
JS_Eval(ctx, code, len, script.external ? script.src : "<script>", JS_EVAL_TYPE_GLOBAL)
```

好处是外链与内联的语义天然一致：同一个全局对象、同样的 `JS_EVAL_TYPE_GLOBAL`（`var` 进全局、函数声明提升）、
同样的异常处理、同样的 `drain_jobs()` 收尾。**不要**给外链单独开一个 `JSContext`——那会让"外链定义的全局变量
内联看不见"，与浏览器行为相反。

### 8.25.2 相对路径怎么落到文件：借 `host->page_url`，不新开一个 "page_dir" 概念

`page_litehtml.cpp` 已经把 `opts->base_dir` 拼成 `page_url = "file:///C:/dir/"`（L1226），并挂在
`js_host.page_url`（L1133）上。于是 `script_base_dir()` 只做一件事：剥 `file:///` 前缀、去掉尾斜杠 →
`C:/dir`，再交给 `mini_ele_file_request(base_dir, src, …)`。

**为什么不新加 `host->page_dir`**：`page_url` 是"页面身份"的唯一表示（`fetch` 的相对路径、`storage` 的落盘散列、
窗口标题都用它）；再引一个"目录"就多一处可能与它不一致的来源。代价是这里要做两次字符串剥皮——一次性、
无分配压力（每页脚本数是个位数）。

### 8.25.3 三类"跳过"必须各有各的日志

| 情形 | 判定 | 日志 | 为什么不做 |
|---|---|---|---|
| `type="module"` | `type` 大小写不敏感等于 `module` | `跳过 type="module" 脚本（ESM 尚未接入）` | 硬跑会在 `import` 行抛 `SyntaxError`，看起来像页面写错了；ESM 需要模块图、加载器回调（QuickJS 的 `JS_SetModuleLoaderFunc`）、循环依赖处理，是独立一片 |
| `http(s)://` | `src` 前缀匹配 | `跳过网络脚本（只支持本地 <script src>）` | 网络脚本要定缓存、超时、执行顺序、失败回退；现在混进来等于把 `fetch` 的同步阻塞问题带进脚本加载 |
| 读不到 | `mini_ele_file_request` 返回非 0 | `外链脚本读取失败（x.js）：fetch：打不开本地文件 …（错误 2）` | —— |

末尾统一打 `跳过 N 段脚本（module / 网络地址 / 读取失败，原因见上）`：一条汇总 + 逐条明细，既不刷屏也不吞事。

### 8.25.4 异常诊断：`stack` 比 `message` 重要一个数量级

`js_to_string()` 只给 `TypeError: not a function`——没有主语、没有位置。`js_exception_text()` 补的是
QuickJS 错误对象自带的 `stack`（`at <anonymous> (<script>:9:15854)`），规则：

- `stack` 里已含 `message` 就整段用 `stack`（浏览器与 QuickJS 都是这个格式），否则 `message + "\n" + stack`；
- 只改**日志文本**，不改执行语义、不改返回值、不影响 `--selftest-js` 的任何断言；
- 非对象异常（`throw "x"`）直接回落 `js_to_string`。

这条是"逐个补 API"的基础设施：探路 Vue 时正是靠它才把死因定位到 `vue.runtime.global.js` L10437
的 `doc.createElement("template")`（模块顶层常量），而不是停在"Vue 挂了"。

### 8.25.5 验收

| 项 | 值 |
| --- | --- |
| 外链 / 内联 / 子目录 / 顺序 | `tests\script_src.html`：`外链 1：2 + 3 = 5` + `内联脚本读到：外链一设的全局变量`；探路页 `lib/a.js` 亦通过 |
| 跳过分支 | module / 网络 / 缺失文件 三条日志各一，末尾汇总 `跳过 1 段脚本` |
| 回归 | `--selftest-js` 166 / ui 49 / tabs 22 / tray 通过；九页 dirty 483/482/479×6/480 全 0；十张基线 SHA 全 SAME |
| 体积 | 9,998,862 → **10,002,446**（+3,584） |

## 8.26 阶段17 第二片：DOM 核心 API（节点工厂 / template 旁表 / 构造器占位 / 按坐标命中）

### 8.26.1 节点全是"真节点"，不是影子树

`document.createElement / createTextNode / createComment` 直接调 Lexbor 的
`lxb_dom_document_create_element(doc, name, len, nullptr)` / `create_text_node` / `create_comment`。
三件事值得写下来：

- **用不是 NS 的那个函数**：`lxb_dom_document_create_element` 对 HTML 文档会自动带 XHTML 命名空间，
  与浏览器 `document.createElement` 的行为一致；真要做 SVG 分支才需要 `create_element_ns`。
- **tag 统一小写**：litehtml 的选择器匹配按标签名字面比，`"DIV"` 与 `"div"` 不能混着来。
- **改完只立脏**：节点建好、挂好、摘好，本片**不新写渲染管线**，仍旧走"`js_mark_dirty` → 按 DOM 重建渲染树 →
  快照 diff 只重画变了的盒子"那条老链路（§8.8 / §8.9）。这也是体积只 +16,896 字节的原因。

### 8.26.2 `<template>.content` 用旁表，不挂树

`js_engine` 新增：

```cpp
std::unordered_map<lxb_dom_node_t*, lxb_dom_node_t*> fragments;   // <template> 元素 → 它的 content 片段
```

为什么不能把 content 片段挂进文档树：litehtml 会把文档树里的一切当正文排版，模板内容会**被渲染出来**。
所以 `<template>` 元素在 DOM 里是空的，`content` 指向一个**游离的** `DOCUMENT_FRAGMENT`；
`element.innerHTML` 的 setter 遇到 `<template>` 时目标自动换成它的 content 片段。
Vue 的 `templateContainer.innerHTML = html` + `.content` 走的正是这条路。

### 8.26.3 插入 / 移除：两条语义

- **`appendChild` / `insertBefore` 是同一份实现**：child 为 `DOCUMENT_FRAGMENT` 时**逐个搬子节点**
  （Vue 的 `insertStaticContent` 与 `normalizeContainer` 都依赖"搬过去之后 fragment 空了"），
  否则 `lxb_dom_node_insert_before(ref, node)` / `lxb_dom_node_insert_child(parent, node)`。
  `insertBefore(parent, node, null)` 等价于 append，这条按浏览器语义实现，省得库自己分支。
- **`removeChild` 只摘链、不 `destroy`**：JS 侧完全可能还握着同一个 `lxb_dom_node_t*` 的包装对象
  （`childNodes` 快照、闭包里的引用、Vue 的 vnode.el），销毁会让指针悬空——那是一个**必崩**的 bug，
  而"反复增删的内存留到关页面"只是**慢一点的内存增长**。取轻的。代码里有注释，`RULES.md` R50 记了这条取舍。

### 8.26.4 `innerHTML`：读写都不自己解析

- **setter**：先清空目标（template 则清它的 content 片段，同样"移除不销毁"），再
  `lxb_html_document_parse_fragment(g_engine->doc, context_el, html, len)`，把返回 node 的**子节点逐个**
  `append_child` 搬进目标，最后 `lxb_dom_node_destroy(fragment)` —— 与官方
  `lxb_html_element_inner_html_set`（`html/interfaces/element.c` L37-64）一模一样，不另写一套解析。
- **getter**：递归序列化（`<tag 属性…>` + 文本按 `& < >` 转义 + `<!--注释-->`），够 Vue 与常见库用；
  `outerHTML` 本片没做。

### 8.26.5 构造器占位：为什么是"假构造器真判定"

Vue 里有两处裸引用 `SVGElement`（L4283、L12151）与一处 `HTMLElement`（L2906，有 `typeof` 守卫），
所以这七个名字必须在全局**存在且 `instanceof` 说得出话**：`Element / HTMLElement / SVGElement / Node /
Text / Comment / DocumentFragment`。

做法：每个名字注册成一个 C 函数构造器，真值判定靠 `Symbol.hasInstance` 钩子：

- `JS_ATOM_Symbol_hasInstance` 在 `quickjs.h` 里**没有导出**，只能从运行时的 `Symbol` 对象取
  `Symbol.hasInstance` 再 `JS_ValueToAtom` 拿原子；
- 元素类（`Element / HTMLElement`）→ 真；（`SVGElement`）→ **恒假**，让库走 HTML 分支；
  `Text / Comment / DocumentFragment` 按 `nodeType`（3 / 8 / 11）判；`Node` 全真；
- 三个连环坑（顺序就是踩到的顺序）：
  1. 构造器必须是 `JS_CFUNC_constructor_magic`——用普通 `JS_NewCFunction` 注册的，`class X extends HTMLElement`
     会抛 `parent class must be constructor`；
  2. C 函数**没有 `.prototype` 属性**，要手动 `JS_SetPropertyStr(fn, "prototype", JS_NewObject(ctx))`，
     否则下一次抛 `parent prototype must be an object or null`；
  3. `dom_ctor_stub` 的签名必须带 magic 形参，否则与 `JS_CFUNC_constructor_magic` 的函数指针类型对不上。

### 8.26.6 事件派发末尾 drain 微任务

浏览器是"每个 task 结束后把微任务队列跑空"。Vue 的调度器正是 `Promise.then(flushJobs)`：
事件里改了 `state`，patch 要等微任务。本片在 `dispatch_event` 末尾加了一次 `drain_jobs(engine, 64)`，
所以"点一下 → 列表立刻多一行"能在**同一帧**落地；不加就要等下一帧，窗口态看上去像"点不动"。

### 8.26.7 命中测试：从"hover 残留"改成"按坐标取最深"

`hit_node()` 原来只吃 `doc->get_over_element()`。这个值**只在真鼠标移动（MOTION）时刷新**，
于是：自动化 `Warp` 出来的点击（CU 的 `click` 就是 warp + down/up）、脚本刚建出来还没经过 hover 的节点，
命中的永远是 `BODY`（`tests\click_probe.html` 的 `mousedown target=BODY` 就是这么来的）。

改成按坐标自己取：

```cpp
litehtml::element::ptr el = p->doc->root_render()->get_element_by_point(x, y + scroll_y, x, y, nullptr);
```

这正是 litehtml 自己在 `on_mouse_over`（`document.cpp` L687）用的同一个 API，所以命中结果与"真 hover"
完全一致，唯一区别是**不再依赖上一次 hover 是否发生过**。取不到再回落传入的 element（保持旧行为兜底）。

### 8.26.8 验收

| 项 | 值 |
| --- | --- |
| Vue 3.5.13 IIFE（global）构建 | 求值 + 挂载成功；`[dom_core] 版本 = 3.5.13` |
| 纯 DOM API | `子节点 5｜innerHTML 59→16｜template 1` |
| 状态驱动 patch | `Vue patch 后 6 个 <li>：?/乙/丙/丁/戊/?` |
| 离屏图 | `build\stage17b_dom_core.png` 51,349（900×780） |
| 窗口态 | 3 次加 + 1 次删 → 4 → 7 → 6 项、`已点 4 次`、文档 340→397→378 px |
| 命中旁证 | `mousedown/mouseup/click target=BUTTON#b`；`重绘 #2 14,94 592x17（脏区）` |
| 回归 | `--selftest-js` 166 / ui 49 / tabs 22 / tray 通过；九页 dirty 全 0；十张基线 SHA 全 SAME |
| 体积 | 10,002,446 → **10,019,342**（+16,896，63.7%） |

## 8.27 阶段17 第三片：ESM（`type="module"` + 静态 `import`）

### 8.27.1 三条通道，以及"兼容性最好"到底指什么

用户给的口径是"按照兼容性最好的实现"。这句话被落成三条**并存**的通道，而不是挑选一条：

| 通道 | 语义 | 本工程怎么走 |
|---|---|---|
| classic `<script>` | 全局作用域、文档解析到就执行、错误即抛 | 阶段17 第一片：按文档顺序当场 `JS_Eval(GLOBAL)` |
| `<script type="module">` | 严格模式、**deferred**、静态 `import`、独立模块作用域 | 本片：`JS_Eval(MODULE)` + `JS_SetModuleLoaderFunc` |
| UMD / CJS 产物 | 浏览器里走"挂全局"那一支（`window.Vue = …`） | 第二片已实测：Vue 的 IIFE/global 构建就是这样进来的 |

一处口径纠正：**Vue 3 没有真正的 UMD 产物**。`vue.global.prod.js` 是 IIFE + 全局挂载（标准 UMD 是 Vue 2 的产物形态）。
能力上没差别——IIFE 那支本来就靠全局对象进来——但文档里写"UMD"是错的，第二片起改成"IIFE（global）构建"。

CJS 的 `require` 不做：浏览器里没有它，前端产物也是 bundler 把它改写成 import 或内联，不是运行时去读。

### 8.27.2 模块名为什么用"绝对路径"

QuickJS 用模块名（`module_name`）当**模块缓存的键**，同名即同一模块。所以模块名必须满足两条：全局唯一、
且从它出发能推出"相对 import 该解析到哪里"。绝对路径一次满足两条，不需要维护一张 name → path 的映射：

- 外链模块：`path_resolve(base_dir, src)`（`./vendor/vue.esm-browser.prod.js` → `C:/…/tests/vendor/vue.esm-browser.prod.js`）；
- 内联模块：`base_dir + "/<inline-module-N>"`（N 递增，保证多条内联模块不撞键）。

代价是页面目录必须是绝对路径，见 8.27.5。

### 8.27.3 normalize 与 loader

```cpp
static char* mini_ele_module_normalize(JSContext*, const char* base, const char* spec, void* opaque);
static JSModuleDef* mini_ele_module_load(JSContext*, const char* module_name, void* opaque);
JS_SetModuleLoaderFunc(engine->rt, mini_ele_module_normalize, mini_ele_module_load, engine);
```

- **normalize**：`base` 是引用方模块的绝对路径，取其目录作为基准；裸模块名 → `ReferenceError`（"没有 import map"）；
  网络 specifier → `ReferenceError`（"只读本地文件"）；其余 `path_resolve` 成绝对路径后 `js_malloc` 返回。
  两条拒绝都不是"静默失败"——静默会变成"页面全白、控制台一行日志都没有"，那是这类外壳最难查的故障。
- **loader**：走 `mini_ele_file_request("", abspath, …)`（`net_win.cpp` 认盘符绝对路径），
  然后 `JS_Eval(…, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY)` → `JS_VALUE_GET_PTR` → `JS_FreeValue`。
  这条流程与 `quickjs-libc.c` L886-952 的 `js_module_load` 完全一致（注释"the module is already referenced,
  so we must free it"说的就是这个句柄）。

### 8.27.4 两趟执行：classic 先、module 后

浏览器里 `type="module"` 默认是 deferred：文档解析完才执行，且**全部**排在经典脚本之后（组内仍按文档顺序）。
所以 `js_run_document_scripts` 从"一趟顺序执行"改成"先分组、再两趟"：

```cpp
for (const auto& script : scripts) (script.module ? modules : classic).push_back(&script);
for (pass in {classic, modules}) for (script in list) { …读源码 / JS_Eval(对应 type)… }
```

不这么分的话，一个写在 `<head>` 里的 module 会抢在 `<body>` 末尾的 classic 之前跑，与浏览器相反——
"Vue（module）+ 一个老式插件（classic）"这种混合页面立刻翻车。

汇总行相应改成 `执行了 N 段脚本（classic a / module b，其中外链 c）`，异常日志按 `模块 / 脚本` 前缀区分。

### 8.27.5 页面目录必须绝对化

CLI 传 `--html ..\tests\esm_vue.html` 时，`page_url` 就是 `file:///../tests/`，剥壳后是**相对**目录。
第一阶段（外链 classic）无所谓——`mini_ele_file_request(base_dir, src)` 本来就在相对目录下工作；但 ESM 不行：
模块名必须绝对（8.27.2），而 loader 收到的名字会直接去读文件。

处理只加在 `script_base_dir` 一处：相对目录用 `_fullpath` 折成绝对、再统一正斜杠。
**没有改页面层算 `base_dir` 的口径**——页面身份只在一处定义（R2），脚本层自己收拾干净。

### 8.27.6 失败路径（每条都有实测输出）

| 场景 | 输出 |
|---|---|
| `import { createApp } from 'vue'` | `ReferenceError: 裸模块名「vue」暂不支持（没有 import map）：请写成 ./xxx.js 或绝对路径` |
| `import … from './vendor/nope.js'` | `ReferenceError: 模块读取失败（C:/…/tests/vendor/nope.js）：fetch：打不开本地文件 …（错误 2）` |
| `import … from 'https://…'` | `ReferenceError: 网络模块暂不支持（只读本地文件）：https://…` |
| 某个模块失败后 | 其余 classic 与其它模块照常执行（每条脚本一次独立 eval，失败不外溢） |

### 8.27.7 验收

| 项 | 值 |
| --- | --- |
| ESM 求值 + 挂载 | `[esm] module 脚本开始（classic 的全局 = 经典脚本先跑）` |
| 静态 import（含链式） | `sum(2,3) = 5｜tag = esm_lib.js｜deep = 42`（`deep` 来自第二层 `esm_lib2.js`） |
| 状态驱动 patch | `patch 后 li 数 = 3`（`push` + `nextTick` 后从 `innerHTML` 数 `<li>`） |
| 离屏图 | `stage17c_esm.png` 35,171（900×520）、`stage17c_esm_fail.png` 36,723（900×300） |
| 窗口态 | `stage17c_win_esm.png`（620×420，文档 223 px，画面与离屏一致） |
| 前两片复跑 | `stage17c_dom_core.png` / `stage17c_script_src.png` 与旧图**同 SHA** |
| 回归 | `--selftest-js` 166 / ui 49 / tabs 22 / tray 通过；九页 dirty 全 0；十张基线 SHA 全 SAME |
| 体积 | 10,019,342 → **10,029,070**（+9,728，63.8%） |

## 8.28 阶段17 第四片：查询与几何（Lexbor 选择器引擎 + `getBoundingClientRect`）

### 8.28.1 为什么直接借 Lexbor，而不是自己写

原来 `document.querySelector` 只认三种形状（`#id` / `.class` / `tag`），遇到空格、`>`、`[` 就打印一行
`querySelector 暂不支持复杂选择器` 然后返回 null。第三种形状以外的选择器全都不认，
这对"装别人前端项目"是硬伤：组件的边角代码里到处是 `el.querySelector('.a > .b')`。

查了一下，**Lexbor 自带完整的选择器实现，而且已经编在现有的 `liblexbor_static.a` 里**：

```
nm liblexbor_static.a | grep -E "lxb_css_parser_init|lxb_css_selectors_parse|lxb_selectors_find|lxb_selectors_match_node"
→ 全部是 T（已定义）
```

也就是说这块能力**零新依赖、零第三方源码改动**（R1 不动第三方）就能用：Lexbor 本来就是本工程的 HTML 解析器，
它的 CSS 子目录只是没被引用而已。代价是体积（见 §8.28.4），但换来的是浏览器级的选择器语义。

### 8.28.2 两个对象别混：`lxb_css_selectors_t` vs `lxb_selectors_t`

这是本片唯一一处"先撞墙才看懂"的地方：

| 名字 | 是什么 | 谁用 |
|---|---|---|
| `parser->selectors`（`lxb_css_selectors_t*`） | CSS **解析**过程中的状态（list/parent/combinator…） | `lxb_css_selectors_parse` 内部 |
| `lxb_selectors_t*` | **匹配**引擎（拿选择器列表去树里找节点） | `lxb_selectors_find` / `lxb_selectors_match_node` |

把 `parser->selectors` 递给 `lxb_selectors_find` 的后果是四处 `cannot convert 'lxb_css_selectors_t*' to 'lxb_selectors_t*'`。
所以引擎上挂两个懒建成员：`css_parser`（`lxb_css_parser_t*`）与 `css_matcher`（`lxb_selectors_t*`），
类型写成 `void*` 让 `js_engine` 结构不必认识 Lexbor 的 CSS 头。

释放顺序也有讲究：

```c
lxb_css_parser_selectors_destroy(parser);   /* 必须先 */
lxb_css_parser_destroy(parser, true);       /* 它不碰选择器模块 */
lxb_selectors_destroy(matcher, true);       /* 另一份对象，单独放 */
```

### 8.28.3 选择器列表的释放：`_destroy` 而不是 `_destroy_memory`

`lxb_css_selectors_parse` 返回的 list 挂在 **parser 自己的内存池**（`parser->memory`，第一次 parse 才建、之后复用）。
所以每次查完要用：

```c
lxb_css_selector_list_destroy(list);   /* 节点还给池子，池子留着复用 */
```

**不能用** `lxb_css_selector_list_destroy_memory(list)`：它内部是
`lxb_css_memory_destroy(list->memory, true)`，会把 parser 记着的那块池子一起销毁，而 `parser->memory`
不会被置空——下一次查询就踩着已释放的内存跑。这一条比 API 文档写得清楚多了，是本片最容易埋雷的地方。

### 8.28.4 一次查询的完整路径

```
querySelectorAll(sel)
  → css_parser_for(engine)        懒建 parser + 初始化选择器模块
  → css_matcher_for(engine)       懒建匹配引擎
  → lxb_css_selectors_parse(parser, sel)     解析失败 → stderr 一行 + 空结果
  → lxb_selectors_find(matcher, root, list, cb, &hits)
        · 默认不含 root（对上 element.querySelectorAll 的语义）
        · stop_after>0 时回调返回 LXB_STATUS_STOP 让引擎收手（querySelector 用 1）
        · 回调里 wrap_element() 把节点变成 JS 对象，攒进 std::vector
  → lxb_css_selector_list_destroy(list)
  → nodes_to_array(ctx, hits)     结果是**数组**（快照语义，与 childNodes 一致）
```

`matches` / `closest` 走 `lxb_selectors_match_node`（只判一个节点，不扫子树），`closest` 从自己沿 `parent`
往上走、走到 `#document` 停。注意：**回调返回 `LXB_STATUS_STOP` 之后，`match_node` 的返回码也是 STOP**，
所以判成功要认 `OK || STOP` 两种，只认 `OK` 会让 `matches` 永远返回 false（本片踩过一次）。

### 8.28.5 几何：一个出口，两种口径

新增 `metric_of(node, which)` 当几何读数的**唯一出口**：

- 文档滚动元素（`documentElement` / `body` / `scrollingElement`）：按**视口 + `scroll_max`** 算，
  `offsetLeft/offsetTop` 恒 0；
- 普通元素：问宿主 `host->elem_metric()`（页面层 `host_elem_metric` → `lexbor_element_for_node` →
  `ri->pos().width/height`、`ri->get_placement().x/.y`），拿不到布局返回 -1、JS 层按 0。

`clientWidth/Height`、`scrollWidth/Height`、`offsetLeft/Top/Width/Height` 这一组访问器与
`getBoundingClientRect()` 全部改走它——以前是各算一遍，改一处忘一处就会两套数字打架。

`getBoundingClientRect()` = `offsetLeft/offsetTop` − 页面 `scroll_y`，字段给齐
`x/y/left/top/width/height/right/bottom`。`scrollIntoView(center?)` 落地为 `host->set_scroll_y`
（默认顶对齐、传 `true` 垂直居中、负数夹 0、超出 `scroll_max` 由页面层夹）。

### 8.28.6 两处实测口径差异（不是 bug，是"说清楚"）

1. **容器滚动时 `offsetTop` 会跟着变**。浏览器里 `offsetTop` 是布局位置、不随容器滚动改变；
   本工程的 `offsetTop` 是"当前视觉位置"。副作用是 **`getBoundingClientRect` 反而因此是对的**
   （实测容器滚 60 px，子元素 `rect.top` 107 → 47，正好 -60）。
2. **行内元素的 rect 比可见框窄**。同一个行内 `<button>` 报 `left=60 w=8 h=11`，
   而点击落在 `x=68`（rect 右界之外 1 px）仍然命中——因为 rect 取的是"首个布局盒"，
   而命中走的是布局树本身。结论：**点击准，但拿 rect 当可视框用的调用方会偏**。
   要修得返回多框外接（`getClientRects()` 那一族），列入下一片。

### 8.28.7 验收

| 项 | 值 |
| --- | --- |
| 选择器断言 | 17 项全过（组合符 / 属性 / `:nth-child` / `:last-child` / 相邻 / 分组 / 元素内查询不含根 / `matches` 真与假 / `closest` 两个） |
| 几何断言 | 24 项断言 0 失败；`rect: left=24 top=262 w=852 h=13 right=876 bottom=275`；滚 200 后 `rect.top=62`、`offsetTop` 仍 262 |
| `scrollIntoView` | `scrollTop 200 → 285`（目标 304 被 `scroll_max` 285 夹住，文档 985 px / 视口 700） |
| 容器滚动口径 | 子元素 `rect.top` 107 → 47（对），`offsetTop` 392 → 332（跟随，与浏览器口径不同） |
| 行内小按钮命中 | 校准块反算坐标（`dx=610 dy=356`），点 `(68,103)` 中 #1、`(64,120.5)` 中 #2，日志 `[hit] 行内小按钮 #n 被点中` |
| 离屏图 | `stage17d_query_geo.png` 63,636（900×700）、`stage17d_inline_hit_off.png` 18,355（700×320） |
| 窗口态 | `stage17d_win_hit_{0,1,2}.png`（700×320，文档 199 px）+ `qg_click.log` |
| 前三片复跑 | `stage17d_dom_core/script_src/esm.png` 与 `stage17c_*` 全同 SHA |
| 回归 | `--selftest-js` 166 / ui 49 / tabs 22 / tray 通过；十页 dirty 483/482/479×7/480 全 0；十张基线 SHA 全 SAME |
| 体积 | 10,029,070 → **10,283,022**（+253,952，65.4%，余量 5.19 MB） |

## 8.29 阶段17 第五片：属性家族（`classList` / `dataset` / `attributes` / `outerHTML` / `insertAdjacentHTML`）

### 8.29.1 这个片子的重点不是"多几个 API"

`classList` / `dataset` / `outerHTML` 这些名字本身都简单，难的是**两条语义上的分界线**：

1. **"没有这个属性"和"属性值是空串"必须分开**。本工程从阶段8 起用"读出来的值等于要写的值 → 认为没变化"
   来省一次 DOM 写入，而读不到的属性返回的也是 `""`，于是 `setAttribute('hidden', '')` /
   `toggleAttribute('hidden')` 从来没生效过（`<div hidden>` 这类布尔属性正是这么写的）。
   修法：`has_attr()` 用 `lxb_dom_element_attr_by_name` 单独判存在性，
   `set_attr_string` 变成"先问在不在，再比值"。
2. **属性视图必须是"活"的**。`classList` / `dataset` 缓存一份 token 列表会让两边打架：
   页面写 `el.className = 'x'` 或 `el.setAttribute('data-a', 1)` 绕开视图改，缓存的那份就过期了。
   所以二者一律**当场读写 `class` / `data-*` 属性**，不做任何缓存。

### 8.29.2 三块实现

| 块 | 关键点 |
| --- | --- |
| `classList`（`DOMTokenList`） | 独立 JS 类 `g_classlist_class`，方法 `item/add/remove/toggle/replace/contains` + `length`/`value`/`toString`；每次调用都从 `class` 属性拆一遍 token，改完再拼回去（`set_attr_string`） |
| `dataset` | `JS_NewProxy(ctx, target, handler)`。一个 handler 用 magic 区分 `get`/`set`/`has`/`deleteProperty`/`ownKeys`/`getOwnPropertyDescriptor` 六个 trap；元素对象放在 `func_data[0]`（`JS_NewCFunctionData2` 会 `js_dup` 复制，外面可以自由释放原值）。键名在驼峰与 `data-kebab` 之间双向转换 |
| `attributes` / `getAttributeNames` | 返回**快照数组**（`{name, nodeName, localName, value, specified}`），与 `childNodes` 的口径一致；没有 NamedNodeMap 的 `getNamedItem` 一族 |
| `outerHTML` 读 | 统一走 `serialize_element()`：void 元素不写尾标签、属性值转义 `& " < >`、`<template>` 序列化它的 content 子节点 |
| `outerHTML` 写 / `insertAdjacentHTML` | 都靠同一对底层函数搬节点，见 §8.29.3 |

### 8.29.3 Lexbor 的插入 API 有两层，别把裸链接当"会迁移"的插入用

这一片最大的事故是 `outerHTML = ...` **直接卡死**（CPU 烧到 64 s、没有 png、无栈可看）。
二分到 `tests\m2.html` 之后加临时打印，看到的是 `insert 1..N: child=<同一个指针>`——
`while(fragment->first_child) lxb_dom_node_insert_before(node, fragment->first_child)` 永远不退出。

两层 API 的差别就在这里：

| 入口 | 语义 | 会不会先把 node 从旧父上摘下来 |
| --- | --- | --- |
| `lxb_dom_node_insert_before(to, node)` / `lxb_dom_node_insert_child(to, node)` | **裸链接**：只改 `prev/next/parent` | **不会**（`dom\interfaces\node.c:405`、`:424`） |
| `lxb_dom_node_insert(parent, node, child, suppress)`（`append_child` / `replace_child` / `pre_insert` 都走它） | 规范语义的插入 | 会，先 `lxb_dom_node_adopt` |

第二个认知错误跟着来：**`lxb_html_document_parse_fragment` 返回的不是 DocumentFragment**，
而是"上下文元素"（`type = ELEMENT`，解析出来的孩子挂在它下面）。
Lexbor 自己的 `inner_html_set` 就是 `while(node->first_child) { remove(child); insert_child(root, child); }`
再 `destroy(node)`。把它当 fragment 递给会吃 fragment 的入口，插进去的是**那个包装元素本身**
（实测 `container type=1`，`node->prev` 变成 container）。

落地成两个函数，全工程搬节点统一走它们：

```
dom_insert(parent, node, ref)            // = lxb_dom_node_insert(parent, node, ref, false)
dom_move_children(container, parent, ref) // 一次搬一个；搬完 container->first_child 没变就立刻 break
```

`outerHTML` 写、`insertAdjacentHTML` 四个位置全部改走 `dom_move_children`；
同时把原有的 `insertBefore` / `replaceChild` 也改成 `dom_insert`——原来的裸链接下
`a.insertBefore(b, ref)` 会**留下旧链**（b 同时挂在两个父的链上），Vue 的 patch 移动节点迟早踩到。
`dom_move_children` 里那句"没搬动就 break"是刻意留的：防的正是"插入失败还在原地死等"这类二次事故。

### 8.29.4 验收

| 项 | 值 |
| --- | --- |
| `tests\attrs.html` | **48 项断言 0 失败**（属性 13 / classList+dataset 20 / outerHTML+insertAdjacent 15，累计打印） |
| 属性存在性 | `data-e=""` → `""`；`nope` → `null`；`attributes.length=6`；`toggleAttribute('hidden')` 真/假往返都对 |
| classList 活视图 | `add/remove/toggle/replace/value` 全对；改 `className='r s'` 后 `classList.contains('r')` 立刻为真 |
| dataset Proxy | 读/写/`in`/`delete`/`Object.keys` 全对；写 `dataset.fooBar` 落到 `data-foo-bar` |
| outerHTML | 读（含 `a&quot;b&amp;c` 转义）、写（换掉自己、新元素在、旧元素没了）都对 |
| insertAdjacent | 四个位置逐个验 `firstChild`/`lastChild`/`nextSibling`；`beforeend` 文本；非法位置不插不炸 |
| 离屏图 | `stage17e_attrs.png` 46,996（900×700，文档 436 px） |
| 前四片复跑 | `stage17e_dom_core` 51,349 / `script_src` 34,257 / `esm` 35,171 / `query_geo` 63,636，与 `stage17b/17a/17c/17d` 全同 SHA |
| 回归 | `--selftest-js` 166 / ui 49 / tabs 22 / tray（`ICO 17542`）；十页 dirty 483/482/479×7/480 全 0；十张基线 SHA 全 SAME |
| 体积 | 10,283,022 → **10,305,038**（+22,016，65.5%，余量 5.17 MB） |

### 8.29.5 边界

- `attributes` 是快照数组，不是 NamedNodeMap（无 `getNamedItem`/`setNamedItem`/`removeNamedItem`）；
- `classList` 每次访问新建对象（`el.classList === el.classList` 为假，未缓存身份）；`add` 不校验 token 合法性；
- `dataset` 不拦"直接写 `data-foo` 这种带前缀的键"；
- `insertAdjacentElement` 未做；`<template>` 的 `outerHTML` 序列化口径未逐条验收；
- `outerHTML` 在**没有父元素**时的退化路径只保证"不炸"，不保证严格语义；
- `classList` 的 `entries/keys/values/forEach` 未做。

## 8.30 阶段17 第六片：异步与观察者（`queueMicrotask` / `MutationObserver` / `CustomEvent`）

### 8.30.1 为什么"检查点"是这一片的骨架

浏览器里 `Promise.then`、`queueMicrotask`、`MutationObserver` 回调**同属微任务队列**，一次宏任务结束后
按入队顺序清空。本工程原来只有一个 `drain_jobs(engine,budget)`（循环 `JS_ExecutePendingJob`），
散落在三个地方各调一次——那只够"Promise 能跑"，不够"回调里排的回调也算同一批"。

这一片把出口收敛成一个：`drain_microtasks(engine)`。

```
每轮：mut_flush()（把观察者 pending 打包发出去）→ 跑完当前 microtasks 批 → drain_jobs(engine, 64)
退出：这一轮没有任何进展（没发观察者回调、没跑微任务、没跑 job）且队列空
上限：64 轮（防"微任务里再排微任务"无限套娃把主循环饿死）
```

调用点只有三个（脚本执行完 / `dispatch_event` 末尾 / `js_tick` 末尾），原来调 `drain_jobs` 的位置全部换成它。

### 8.30.2 变异账本：改 DOM 的地方只记账，不回调

观察者不能"改一下 DOM 就同步调 JS"——浏览器是记下来、到检查点统一发，否则页面会在自己改 DOM 的
中途被自己的回调打断。所以账本是**纯 C 结构**，全程不碰 `JSValue`：

- `mut_record`：一个"发生了什么"（`kind` = 子节点列表 / 属性 / 字符数据，`target`，
  `added[]`、`removed[]`、`attr_name`、`old_value`、`has_old`）；
- `mut_target`：**一个观察者盯的一个节点 + 它自己的那套选项**（`child_list / attributes / char_data / subtree / old_value`）；
- `mut_observer`：`engine`、`self`、`targets`、`active`、`pending`。

记账入口 `mut_note_nodes(e,target,added,removed,attr,old,kind)` 做三件事：按 `node_in_subtree` 判命中、
按**命中的那个 target 自己的开关**判类型、按"有人要 oldValue"决定 `has_old`。一次 DOM 操作可以同时
带 added 与 removed（`replaceChild`、`innerHTML =`），规范是**一条记录带两个列表**，所以入口收的是数组。

挂点（11 处）：`set_attr_string`、`remove_attr_string`、`element_insert_before`、`element_remove_child`、
`element_replace_child`、`element_set_inner_html`、`element_set_text`、`element_set_node_value`、
`element_set_outer_html`、`insert_adjacent`（`insertAdjacentHTML` / `insertAdjacentText` 共用）。
共同套路是**搬之前先把"老孩子/老父/老值"存下来**，搬完再用存下来的东西记账——顺序反了就只能记到"结果"。

### 8.30.3 所有权：一条线，宁可少持一个引用

最初 C 同时持 `callback` 与 `self`，销毁时两边都放，finalizer 又放一遍 → **double free**，
进程在退出路径上崩（exit `-1073741819`）。落地后的规则：

- 回调放在 `self` 的属性 `__mocb` 上，**由 JS 对象自己持有**；
- C 只持 `self` 一个强引（保证对象不被回收）；
- `js_engine_destroy`：`ob->engine = nullptr`（finalizer 别再回头改 `observers` 表）→ `JS_FreeValue(self)`
  → refcount 归零 → finalizer 只 `delete ob`。

同一片里另一处"试探"：`mut_flush` 回调前对观察者指针做"还在表里"复核，因为回调里 `disconnect()`
会把自己从 `engine->observers` 里摘掉，之后再解引用就是悬空。

### 8.30.4 事件对象与取消语义

`Event` / `CustomEvent` 是普通对象（不是 JSClass）：`new_event_object()` 造壳，`event_constructor`
读 `argv[1]` 的 `detail` / `bubbles` / `cancelable`，`Event` 与 `CustomEvent` **注册同一个函数**
（`JS_NewCFunction2(...,JS_CFUNC_constructor,0)`——`JS_NewCFunction` 造的是 generic，`new` 用不了）。

派发 `dispatch_js_event` 的要点：

- 复位 `stop` / `prevented`，并**按事件自己的 `cancelable`** 设 `engine->cancelable`；
- 沿 `node->parent` 只对 `bubbles` 为真时向上走；
- 每调一个监听器前把 `defaultPrevented` 刷一遍（监听器之间互看）；
- `engine->stop` 一旦置起，**同节点剩余监听器也不调**；
- 末尾 `drain_microtasks` + 回写 `defaultPrevented`，返回 `!prevented`。

`preventDefault` 现在认 `cancelable`：不可取消的事件上它是空操作。旧派发路径（鼠标/键盘/滚动）
显式置 `engine->cancelable = true`，所以阶段4 以来的点击/滚动行为一字未变（十张基线全 SAME 就是证据）。

### 8.30.5 验收

| 项 | 值 |
| --- | --- |
| `tests\async_observe.html` | **37 项断言 0 失败**（A 微任务 5 / B 观察者 16 / C 事件 13 / D+E+F 3） |
| 离屏图 | `stage17f_async.png` 151,064（900×700，文档 407 px） |
| 第五片复跑 | `stage17f_attrs.png` 46,996 与 `stage17e_attrs.png` 同 SHA；`attrs.html` 48/0 |
| 回归 | `--selftest-js` 166 / ui 49 / tabs 22 / tray 通过；十页 dirty 483/482/479×7/480 全 0；十张基线 SHA 全 SAME |
| 体积 | 10,305,038 → **10,328,590**（+23,552，65.7%，余量 ≈ 5.15 MB） |

### 8.30.6 边界（如实记录）

- `stopPropagation` / `prevented` 是**引擎级全局旗**，不是事件路径栈：监听器里再 `dispatchEvent`
  会把外层的旗清掉；
- `MutationObserver` 只收元素目标，`observe(document)` 不支持；
- `queueMicrotask` 传非函数静默忽略（浏览器抛 `TypeError`）；
- observer 的 `self` 由 C 强引，页面丢掉引用也要等引擎销毁才回收（未接 `WeakRef`）；
- 检查点 64 轮上限：极端套娃会带着剩余队列回主循环，下一 tick 继续；
- 分离节点（`parent` 为空）不在包装缓存里，`event.target === 那个变量` 对分离节点不保证成立
  （第二片写下的既有限制，本片未改）。

## 8.31 阶段17 第七片：模块映射、命中、滚动与 NamedNodeMap

这一片一次补四个口子：动态 `import()` + import map、`document.elementFromPoint` + `window` 滚动、
`attributes` 升成 NamedNodeMap、`insertAdjacentElement` + 页面 `<template>` 序列化验收。
没有新依赖，第三方源码零改动（R1 未破）。

### 8.31.1 动态 import 本来就能跑，缺的是"名字"

QuickJS 的 `js_dynamic_import_job` 在没有 `rt->dynamic_import` 回调时**回退到 `JS_LoadModuleInternal`**，
也就是本工程在 `js_engine_create` 里装的 `mini_ele_module_normalize` + `mini_ele_module_load`。
所以 `import("./x.js")` 从第三片起就有可用的执行路径，这一片没有另造加载器，只补了两件：

1. `<script type="importmap">` 的解析与登记（`js_engine::import_map`）；
2. `normalize` 对裸模块名的处理：先查表（精确键 → 最长前缀键 `"pkg/"`），查到换成实际 spec 再 `path_resolve`；
   查不到才抛 `ReferenceError`，错误消息里直接写出该怎么填映射。

时序与浏览器一致：importmap 在文档顺序里收集，但**在分 classic/module 两趟之前一次性登记**——
本工程模块本来就在第二趟执行，等价于"模块永远在 importmap 之后"。

### 8.31.2 命中是一条视口钩子，不是 DOM 查询

`elementFromPoint` 不能复用 `hit_node()`：后者带"命中不到退到事件目标 `el`"的兜底（鼠标事件需要），
而 `elementFromPoint` 点在空白处必须交回 `null`。于是 `js_host` 新增

```c
lxb_dom_node_t *(*hit_test)(void *user, int x, int y);   /* x/y 是视口坐标 */
```

页面层 `host_hit_test()` 与 `hit_node()` 同口径：`root_render()` 之后
`get_element_by_point(x, y + scroll_y, x, y, nullptr)`，再 `lexbor_node_for_element` 换回 DOM 节点。
"宿主自己加页面滚动"这条约定与 `getBoundingClientRect` 的视口口径一致，所以页面里
`document.elementFromPoint(r.left + 5, r.top + 5)` 拿到的就是 `r` 对应的元素（滚动前后都成立）。

### 8.31.3 NamedNodeMap：Proxy 换掉快照数组

第五片的 `attributes` 是快照数组（`for` / `.length` / `[i].name` 够用），但组件库真正写的是
`getNamedItem` / `removeNamedItem` 一族，还要求"拿到 map 之后再改 DOM，`length` 跟着变"。

- 用 `JS_NewProxy`，`func_data[0]` 是所属元素对象；
- 六个 trap：`get` 拦 `length` 与数字下标，其它回落目标属性（方法就挂在 target 上）；
  `ownKeys` 给"下标 + length"；`getOwnPropertyDescriptor` 给只读描述符；
  `set`/`deleteProperty` 对下标与 `length` 一律拒绝（浏览器里它们只读）；
- 四个方法带 magic（`item / getNamedItem / removeNamedItem / setNamedItem`），全部**当场读 DOM**；
- `removeNamedItem` 走 `remove_attr_string` 并 `mark_dirty`，所以它同时是一条变异记录（观察者看得到）。

换成 Proxy 后，第五片验收页 48 项断言一条没坏、`stage17g_attrs.png` 与 `stage17e_attrs.png` **同 SHA**
——"按下标遍历"的老写法仍然成立。

### 8.31.4 window 滚动：读走 getter，动走 magic

`window` 是 `global` 的别名（`window === globalThis` 在本工程成立），所以：

- `scrollY` / `pageYOffset` 用 `JS_DefinePropertyGetSet` 挂 getter，每次读都问宿主 `scroll_y`；
- `scrollX` / `pageXOffset` 恒 0（本工程没有横向页面滚动）；
- `scrollTo` / `scrollBy` 是 `JS_CFUNC_generic_magic`（magic 0/1），同时收 `(x, y)` 与 `{top: …}`；
  负值夹到 0，`scrollBy` 先加当前值，最终都落到 `host->set_scroll_y`（夹取、标脏、发 `scroll` 仍在页面层）。

### 8.31.5 模板与注释：两个"一直存在但从没生效"的 bug

1. **页面里的 `<template>` 是空壳。** Lexbor 按规范把模板孩子放进
   `lxb_html_template_element_t::content`（不在元素下面），而本工程旁表只给 JS `createElement('template')` 填过。
   `serialize_element()` 的分支早就写好了，却因为 `template_content_of()` 查不到而永远走空。
   修法：`collect_template_fragments()` 在 `js_engine_create` 里扫一遍解析产物，把 `content` 登记进旁表。
   **只扫解析产物、不做惰性 cast**：JS 创建的节点不是 `lxb_html_template_element_t`，
   硬 cast 会读到分配范围外的指针。
2. **注释序列化是空的。** `lexbor_node_text()` 只处理 `TEXT` / `CDATA`，注释正文在
   `character_data.data`；拿它读注释得到空串，`<!-- c -->` 变成 `<!---->`。改成直接读字段。

### 8.31.6 `insertAdjacentElement` 的返回值

浏览器返回**传进去的那个对象**（`el.insertAdjacentElement(where, x) === x`）。
本工程 `wrap_element()` 只缓存"还挂在树上"的节点（分离节点指针可能失效，第二片起就有的边界），
所以对一个刚 `createElement` 还没入树的元素，`wrap_element` 会另造一个对象。
修法：函数末尾 `return JS_DupValue(ctx, argv[1]);`。搬动本身仍走 `dom_insert`（先摘再插），
旧父记 removed、新父记 added；祖先搬进后代给 `null`（不抛 `DOMException`）。

### 8.31.7 验收

| 项 | 值 |
| --- | --- |
| `tests\modern_api.html` | **39 项断言 0 失败**（A 命中 3 / B 滚动 7 / C map 11 / D 插入 7 / E 模板 5 / F 模块 5 / G 汇总 1） |
| 离屏图 | `stage17g_api.png` 120,346（900×700，文档 2165 px） |
| 第五片复跑 | `stage17g_attrs.png` 46,996 与 `stage17e_attrs.png` 同 SHA；`attrs.html` 48/0 |
| 第三片复跑 | `stage17g_esm.png` 35,171 与 `stage17e_esm.png` 同 SHA |
| 回归 | `--selftest-js` 166 / ui 49 / tabs 22 / tray 通过；十页 dirty 483/482/479×7/480 全 0；十张基线 SHA 全 SAME |
| 体积 | 10,328,590 → **10,339,342**（+10,752，65.7%，余量 ≈ 5.14 MB） |

### 8.31.8 边界（如实记录）

- import map 只认 `imports`，`scopes` / `integrity` 未做；外链 importmap（`src`）规范禁止，这里只跳过并打日志；
- 映射值不能还是裸名；网络模块、`import attributes`、顶层 `await` 仍未做；
- `elementsFromPoint` / `caretPositionFromPoint` 未做；
- `scrollX` 恒 0，横向参数收了不产生效果；
- `tagName` 仍返回小写，`nodeName` 是大写（浏览器 HTML 文档的 `tagName` 是大写）；
- `insertAdjacentElement` 非法位置 / 无父 / 祖先搬家一律 `null`，不抛 `DOMException`；
- NamedNodeMap 的 `setNamedItem` 收普通对象（`{name, value}`），不是真 Attr 节点；
- 分离节点的包装身份仍不稳定（`insertAdjacentElement` 的返回值已绕开这条，其它入口未变）。
## 8.32 阶段17 第八片：命中栈、caret 落点、classList 迭代、tagName 大小写、import scopes

第七片把"现代 API"补到能跑组件库的门口，但同一族里还留了四个口子。第八片一次补齐，用户口径
"全做，全做完再停下来"；仍然零第三方改动（R1）。

### 8.32.1 `elementsFromPoint` 为什么只按祖先链收

`document.elementFromPoint` 的宿主实现是"渲染树取最深元素"（`host_hit_test` → `get_element_by_point`），
它只交回**一个**元素。浏览器 `elementsFromPoint` 返回的是同一点上从深到浅的**全部元素**，其中
同一父下的重叠兄弟（两个绝对定位块盖在一起）也在里面。

本工程没有现成的"按点收集"入口（litehtml 的 `get_element_by_point` 内部会一路往下选，但不对外给栈）。
可行且成本可控的实现是：拿最深元素，顺 `parentNode` 往上收——祖先盒子必然包含该点，所以顺序天然是
"深 → 浅"，`html`/`body` 在后。代价是**不返回重叠兄弟**，这条写进 README / ROADMAP 的边界。
若要补全，需要 litehtml 开一个收集入口，或者我们自己按 `root_render()` 递归判盒（等于再写一遍命中）。

点在空白处给**空数组**（不是 `null`）：与浏览器一致，也避免调用方写 `?.`。

### 8.32.2 `caretPositionFromPoint`：编辑框走真映射，其余退化

浏览器这个 API 要给"离点击点最近的字符边界"。本工程只有编辑框有字符级宽度账：
`edit_byte_at_x()`（阶段16 第二片为"点进输入框定光标"写的）按每个前缀宽度取最近边界，O(n²) 但单行框
最多几十字，量级可接受。于是加了一个宿主钩子：

```c
int (*caret_at_x)(void *user, lxb_dom_node_t *node, int x, int *byte_offset);
```

`host_caret_at_x` 直接转调 `edit_byte_at_x`；JS 侧拿到**字节下标**后再用 `utf8_cp_count()` 折成**码点下标**，
与 `selectionStart` / `selectionEnd` 同一口径（浏览器给 UTF-16 码元，这是全工程一致的既有取舍）。

非编辑元素没有逐字宽度可反查，退化为"该元素下第一个文本节点 + offset 0"。这比编一个假的中间 offset
诚实：调用方若真要做 contenteditable，需要的是 `Range` / `caretRangeFromPoint`，那是下一片的事。

### 8.32.3 classList 迭代：为什么迭代器写在 JS 里

`DOMTokenList` 要支持 `keys()` / `values()` / `entries()` / `forEach()`，而且返回的必须是**真迭代器**
（有 `next()`，且 `[Symbol.iterator]` 指向自己），否则 `for-of` 与 `[...list]` 都用不了。

QuickJS 的 C 属性 API 只吃 `JSAtom`，而 `Symbol.iterator` 是符号值，`JS_DefinePropertyValue` 那类入口
不存在（`JS_ValueToAtom` 对符号也不成立）。两条可行路：

1. 迭代器状态（`i`）放 C 结构里，用 `JS_NewCFunctionData2` 携带——但 `next` 需要改状态，data 里的
   JSValue 不能当可变整数用，要额外造一个 cell 对象，反而更绕；
2. 把迭代器写成**一段固定 JS**，C 侧只负责把数组填好，交 `JS_Call(factory, arr)`。

选 2：`js_engine::iter_factory` 按引擎缓存一份（`(function(a){var i=0;return {next:…,[Symbol.iterator]:…};})`），
`keys/values/entries` 各自造数组（keys 是数字下标、entries 是 `[i, token]` 二元数组），包成迭代器返回。
`[Symbol.iterator]` 本身在 proto 建好后用 `(function(p){p[Symbol.iterator]=p.values;})` 挂上去——
符号键只能借 JS 挂，这也是本工程第一次在 C 里 eval 一小段"基础设施 JS"。

`forEach(cb, thisArg)` 走 C 循环：每轮造 `(value, index, list)` 三个参数 `JS_Call`，回调抛异常就把异常
原样交回（不吞）。语义与浏览器一致：回调返回什么不影响遍历，改 class 会让下一轮读到新 token
（每次 `class_tokens()` 现读 `class` 属性）。

### 8.32.4 `tagName` 大写：一处改动，三条连带

`element_get_tag()` 以前直接回 `lxb_dom_element_local_name`（小写）。浏览器在 HTML 文档里给大写
（`nodeName` 也是大写），组件库常用 `tagName === "DIV"` 做判断，所以这一片对齐。

连带三件事：

1. **既有测试页扫描**：所有 `tests\*.html` 只 `modern_api.html` 用了 `.tagName`，且要么 `toUpperCase()`、
   要么只判 `typeof`，没有依赖小写的断言；
2. **自检里有一条真断言**：`--selftest-js` 的 canvas 组断 `ctx.canvas.tagName === "canvas"`，改成 `"CANVAS"`；
3. **SVG 分支**：`createElementNS` 还没做，元素全按 HTML 命名空间处理，所以统一大写是安全的；等
   SVG / MathML 落地时再按命名空间分大小写。

### 8.32.5 import map 的两个补充：`scopes` 与值相对谁

第七片只读 `imports`，值原样存、交给 `path_resolve(dir, spec)`。第八片补 `scopes` 时撞出一个**真语义错误**：

- **import map 的值是相对文档 base URL 解析的**，不是相对引用方模块。第七片在顶层 `imports` 上碰巧没暴露
  （页面模块的 `base` 为空，`dir` 回落页面目录），一旦 scope 映射由子目录模块消费，`"./modern_mod.js"`
  就被解析成 `tests/sub/modern_mod.js`（读不到）。
- 修法：解析 import map 时就把**所有值**按页面目录折成绝对路径（`path_forward(path_resolve(page_dir, value))`）；
  scope 键同样折成绝对前缀（末尾补 `/`）。

`scopes` 匹配：取引用方模块 URL（`module_base_name`，已是绝对路径）与各 scope 前缀做"最长前缀"，
命中后只查该 scope 的 imports；查不到再回落顶层 `imports`。这符合浏览器"scope 优先、顶层兜底"的顺序。

### 8.32.6 归一化缓存的所有权坑

QuickJS 的 `normalize` 返回值由运行时释放，**同一个 `char*` 不能交两次**（第二次就是 double free）。
所以缓存只能存"最终绝对路径字符串"，每次命中仍 `js_malloc` 一份新的交出去：

```cpp
const std::string cache_key = base + "\n" + spec;
auto cached = engine->module_cache.find(cache_key);
if(cached != engine->module_cache.end()) return dup_abs(cached->second);
```

键必须带**引用方**：相对 spec（`./x.js`）与裸名经 scopes 映射后的结果都依赖引用方目录，只按 spec 缓存是错的。
代价是跨引用方的重复计算仍在；这是正确性优先的选择，写进边界。

### 8.32.7 验收

| 项 | 值 |
| --- | --- |
| `tests\modern_api2.html` | **26 项断言 0 失败**（A 命中栈 5 / B caret 5 / C classList 6 / D tagName 3 / E 模块 6 / G 汇总 1） |
| 离屏图 | `stage17h_api.png` 131,570（900×700，文档 669 px） |
| 子目录模块 | `tests\sub\scope_parent.js` 的 `import "scoped"` 由 `scopes["./sub/"]` 命中 |
| 自检 | `--selftest-js` 166 / ui 49 / tabs 22 / tray 通过（ICO 17542） |
| 十页 dirty | 483/482/479×7/480，全 `不一致 0`；十张 `stage17h_chk_*` 与 `stage16b_chk_*` SHA 全 SAME |
| 复跑 | `attrs.html` 48/0 且图同 SHA；`esm_vue.html` 35,171 同 SHA |
| 体积 | 10,339,342 → **10,356,238**（+16,896，65.8%，余量 ≈ 5.12 MB） |

### 8.32.8 边界（如实记录）

- `elementsFromPoint` 只按祖先链收，**不返回同点重叠的兄弟元素**；
- `caretPositionFromPoint` 非编辑元素退化"首个子文本节点 + offset 0"，没有逐字宽度反查；
- classList token 合法性未校验（`add("")`、`add("a b")` 不抛 `DOMException`）；
- import map 未做 `integrity`、外链 importmap（规范禁止，跳过并记账）、网络模块；
- 模块缓存键含引用方，不做跨引用方的 spec 级缓存；
- `tagName` 只在 HTML 分支大写；`createElementNS` 仍未做。
## 8.33 阶段17 第九片：网络脚本 / 网络模块 / classList 错误语义 / 几何退化

### 8.33.1 取字节只有一条"分派"层

`js_dom.cpp` 里的 `fetch_script_bytes(base_dir, url, …)` 是脚本与模块的唯一取字节入口：

- `http://` / `https://` 前缀 → `mini_ele_http_request`（WinHTTP，15 s 超时）；
- 其余 → `mini_ele_file_request`（相对 `base_dir` 的本地文件）。

**不要**把网络 URL 交给 `mini_ele_file_request`：它的 `do_file()` 只做 `fopen`，会把 `http://…` 当文件名，错误信息还会误导成"文件不存在"。

对 http(s) 多一道"状态码闸"：非 2xx 一律当失败、不执行脚本。浏览器的 `<script src>` 也是这个口径；少了这道闸，404 响应的 HTML 正文会被当 JS 编译，日志里只剩一行语法错误，排查时完全看不出是"资源没取到"。

### 8.33.2 网络模块的模块名就是 URL

QuickJS 拿 `module_name` 当模块缓存的键。本地模块用绝对路径，网络模块用**绝对 URL**：

- `import "https://host/a.js"` → normalize 直接返回该 URL（缓存键仍是 `引用方\n原始 spec`）；
- 引用方是 URL、spec 是相对写法（`./b.js` / `../c.js` / `/d.js`）→ `url_resolve(base, spec)` 折成绝对 URL；
- 裸名（`import "vue"`）仍走 import map：先按引用方 URL 查 `scopes`，命中就换成映射值再继续。

`url_resolve` 是**最小实现**：只拆 `origin` + `path`，折叠 `.` / `..` / 重复斜杠，不处理 query / fragment，也不做百分号解码。够模块解析用；不要拿它当通用 URL 库。

### 8.33.3 模块内相对 import 不能复用路径那套

`path_resolve` 假设输入是文件系统路径：`path_dirname("https://host/a/b.js")` 会切出 `https:/host/a`，拼出来的名字既不是 URL 也不是路径。因此 normalize 的第一分支必须是：

```cpp
if(spec_is_url(base)) spec = url_resolve(base, spec);
```

再判断 spec 是不是 URL。顺序反过来就会先被 `path_resolve` 弄坏。

### 8.33.4 DOMException 的替身

QuickJS 没有 `DOMException` 类。`throw_dom_exception(ctx, name, message)` 用 `JS_NewError` + 覆盖 `name` / `message` 拼出同形状对象，再 `JS_Throw` 交回。`classList` 的校验规则（与浏览器一致）：

| 情况 | 错误名 |
| --- | --- |
| token 为空串 | `SyntaxError` |
| token 含 ASCII 空白（空格 / `\t` / `\n` / `\f` / `\r`） | `InvalidCharacterError` |

校验在**动 DOM 之前**整批做完（`add("a","b c")` 不会出现"a 加进去了、b c 抛了"的半截状态）。

### 8.33.5 几何两件的退化口径

- `getClientRects()`：litehtml 的盒模型不给"每个行内盒"的分解，退化成**单元素数组**（元素自己的 bounding rect）。组件库最常见的用法（`rects.length === 0` 判"不渲染"、取 `rects[0]` 量尺寸）都能过；逐行框、跨行文本的多矩形拿不到。
- `offsetParent`：litehtml 不向宿主暴露定位链，退化成"最近的祖先元素"，根元素给 `null`。`position: fixed` 的 `null` 语义、`position: relative` 祖先的选取都没有——组件库若用它算绝对坐标，结果会偏。

两条都写进 ROADMAP 的"边界"，不是待修 bug，是当前信息量下的最优近似。
## 8.34 阶段17 第十片：`getComputedStyle`（2026-11-15）

### 8.34.1 分工：JS 层管"能立刻看见"，宿主管"真计算出来的"

链路是 `getComputedStyle(el)` → JS 层逐字段取值 → 宿主 `js_host.computed_style` → `host_computed_style` → litehtml `css_properties`。

为什么不能只走宿主：本工程的布局是"脚本跑完 → 按 DOM 重建渲染树"，脚本中途改 `style` 时 litehtml 里还是旧值；浏览器的 `getComputedStyle` 是"一改就看得见"。所以 JS 层**先查元素的 `style` 属性**，有声明就用声明值（颜色归一成 `rgb(...)`），没有才问宿主。这条不是缓存优化，是语义对齐。

### 8.34.2 字段与取值口径

- 枚举：`style_display` 21 项、`element_position` 4 项（无 `sticky`）、`overflow` 6 项（`no_display` / `no_content` 归成 `hidden`）、`visibility` 3 项、`text_align` 4 项，全部用 `switch` 显式翻译，不用整数下标拼字符串。
- 颜色：`web_color{red, green, blue, alpha}`；`alpha == 255` → `rgb(r, g, b)`，否则 `rgba(r, g, b, α/255)`。`background-color` 取 `css.get_bg().m_color`。
- 长度：`css_length::to_string()` 是调试格式（`200.000000(px)`），不能用；改按 `val()` + `units()` 拼，`is_predefined()` 给 `auto`。
- `width` / `height`：先读 `render_item::width()/height()`（布局后的像素），为 0 才回落 `css_width/css_height`。
- `line-height`：`css.line_height().computed_value` 是 `pixel_t`（`pixel_float_t`），比较要 `.value()`，输出 `px`；<= 0 给 `normal`。
- `opacity` / `transform`：litehtml 不解析不绘制，渲染事实 = `1` / `none`。

### 8.34.3 不支持字段的处理

`font-family` / `font-weight` 在 litehtml 里是私有字段、没有 getter，R1 不允许改库；宿主返回 -1，JS 给空串。**不编默认值**：组件库拿空串会走保守分支（"不是 none / 不是某个字体"），编一个假值反而会让它误判。`opacity` / `transform` 是例外——"不支持"在画面上的事实就是初始值，所以给真值。

### 8.34.4 快照，不是 live

每次调用新建对象并当场取值。浏览器的 `CSSStyleDeclaration` 是 live 视图；本工程如果做 live，就得在每次属性读时重新问宿主，成本高且 `style` 未重建时仍不准。快照语义覆盖组件库的常见用法（挂载时读一次、过渡前后各读一次），跨帧持有并期待自动更新的场景写进 ROADMAP 边界。

`cssText` / `length` / `item()` 挂空实现，是为了让"探测这几个字段"的库不炸；它们不提供真实内容。

### 8.34.5 验收与体积

`tests\computed_api.html` 28 项（宿主 19 + 快照 2 + 无内联 1 + 纯样式表 4 + 不支持项 2），`build\stage17j_computed.png` 900×700。十页 dirty、十张基线、attrs / ESM / api7 / api8 / net 全部与上一片同 SHA；`--selftest-js` 166 / 0。体积 +4,608 字节（10,361,870 → 10,366,478，65.9%），零第三方改动。
## 8.35 阶段17 第十一片：Range / Selection

### 8.35.1 一个 Range 就是四个字段

`js_range { start; start_off; end; end_off; }`，没有"文档"字段：节点自己带 `owner_document` 与祖先链，比较边界时临时拉路径即可。偏移口径沿用已有的 `selectionStart`——字符数据按**码点**、元素容器按**子节点下标**，所以同一套 `u8` 换算只在 JS 边界做一次。`Range` 对象在 QuickJS 里是 `g_range_class` 的 opaque 指针，finalizer 只 `delete` 那块结构，不碰 DOM（节点归 Lexbor 文档）。

### 8.35.2 边界比较是唯一的地基

`range_cmp_point(a, ao, b, bo)`：各自从根拉到节点，找第一个分叉；分叉处比兄弟下标。若一条路径是另一条的前缀（祖孙关系），把祖先的 offset 当作"第几个孩子之前"再比。`toString`、`deleteContents`、`compareBoundaryPoints`、`containsNode` 全部复用这一个函数——这是本片最值得守住的一条：**不要在别处再写第二种"谁在前"的判断**。

文本抽取沿起点所在的那棵树收集文本节点（`range_collect_text`），每个节点按 `range_text_segment` 求"落在区间里的那一段"（起点节点从 `start_off` 起、终点节点到 `end_off` 止，其余整段），再按码点切片拼接。区间外的节点在 `range_cmp_point` 上一旦越界就 `break`，所以整棵文档不会白扫。

### 8.35.3 写 DOM 复用既有安全口径

`insertNode` 要把文本节点在光标处劈开：先 `range_set_char_data` 写前缀，再 `create_text_node` 建后缀、`dom_insert` 插入（**先摘再插**，不用裸链接）；`deleteContents` 对整段被选中的文本节点调 `lxb_dom_node_remove`（只摘链不销毁），写字符数据走 `lxb_dom_character_data_replace`。每次写完 `mark_dirty` 并 `mut_note`，MutationObserver 与重建链路都当普通 DOM 改动处理，不需要新钩子。

### 8.35.4 Selection 是引擎里的一个槽位

`js_engine` 存 `selection + has_selection + selection_obj`。`window.getSelection()` / `document.getSelection()` 首次调用建对象、之后返回 dup（**单例身份**与浏览器一致），对象 opaque 指回引擎；引擎销毁时 `JS_FreeValue` 那个缓存值。Selection 的 anchor 恒等于 start、focus 恒等于 end——没有方向，也没有 `extend`；`rangeCount` 只会是 0 或 1。

### 8.35.5 明确不做的两件

**选区高亮**：litehtml 的文本是整段盒绘制，没有逐字符盒可查，画不出任意 DOM 选区；输入框内的选区仍由 `page_litehtml.cpp` 用前缀宽度自己画。**元素级删除/克隆**：`deleteContents / cloneContents / extractContents` 只搬文本节点，区间里的元素子树原地不动；`surroundContents` 是近似实现。两条都写进 ROADMAP 边界，等以后有行内盒或子树搬运需求再补。

## 8.36 阶段17 第十二片：contenteditable / 表单约束

### 8.36.1 编辑链的入口收敛到 `node_is_editable`

`page_litehtml.cpp` 的编辑逻辑原本只认 `<input>`。本片把入口改成两层：`node_is_input`（`input` + `textarea`，用于 `value` / `change` 这类"表单元素"语义）与 `node_is_contenteditable`（空属性 / `true` / `plaintext-only`），再合成 `node_is_editable`。`input_ancestor`、`page_focus_set`、`edit_begin` 全部走后者——**新增可编辑元素类型只改这一个谓词**，光标、选区、拖选、IME 都不用动。

### 8.36.2 多行只认硬换行

`line_start_of / line_end_of / line_column_of / line_at_column / line_move_vertical` 都以 `\n` 为唯一分行依据，不试图反推 litehtml 的软换行位置（拿不到）。由此得到三条可预期行为：Enter 插 `\n`；↑/↓ 到相邻硬换行的同码点列；Home/End 到当前硬换行首尾。`edit_box_metrics` 在多行时把首行贴内容盒顶部（单行仍垂直居中），`edit_caret_rect` 用"光标前 `\n` 的个数 × 行高"算 y。

### 8.36.3 约束检查集中在 `edit_readonly / edit_over_max`

`disabled` 与 `readonly` 都阻止修改（光标仍可进、可选中）；`maxlength` 按码点计。两个入口都要查：`edit_apply_key` 的打字/退格/Enter 分支，以及 `page_text_input` 的 IME/粘贴通道。`edit_over_max(val, del, add)` 先把"将被删掉的码点数"扣掉再比上限，所以"全选后粘贴"能过、而"顶到上限再打一个字"被拒。`change` 只对 input/textarea 派发，contenteditable 与浏览器一样只发 `input`。

### 8.36.4 布尔属性在 Lexbor 里是"有名字、无值"

`lxb_dom_attr_t::value == NULL` 对布尔属性是正常表示，`lxb_dom_element_get_attribute` 于是返回 NULL，旧 `lexbor_node_attr` 把它判成"属性不存在"。本片改成 `lxb_dom_element_attr_by_name` 判存在、`lxb_dom_attr_value` 取值（空串合法）。这一条不只修 `readonly`：`disabled` 过滤、`checked`、`hidden` 以及所有 `getAttribute` 的布尔语义都跟着对齐。**以后新增属性读取不要再用 `get_attribute` 的返回值判存在。**

### 8.36.5 剪贴板与点选留在外壳

页面层不认识 SDL，所以 `Ctrl+C/V` 在主循环：`Ctrl+C` 拿 `page_sel_text` 写 `SDL_SetClipboardText`，`Ctrl+V` 读 `SDL_GetClipboardText` 交给 `page_text_input`。单行输入框在 `page_text_input` 里丢掉 `\r\n`（浏览器粘贴多行到 input 也是这个行为）。双击/三击由 `page_mouse_down_clicks` 处理，点击次数来自 SDL `clicks`；词边界按 ASCII 字母数字/下划线/非 ASCII 连续段切。

### 8.36.6 边界

密码框圆点、textarea 软换行视觉断行、富文本行内标签保留、`tabIndex` 写入、页面级 Selection 剪贴板都还没做，写进 ROADMAP 边界。contenteditable 目前是**纯文本编辑器**：每次输入整体重写元素文本，内部 `<span>` 会被抹平——这是"先能编辑"与"保留结构"之间的有意取舍。

## 8.37 阶段17 第十三片：`ResizeObserver` / `IntersectionObserver`

### 8.37.1 为什么不是 C 注册表

两个观察者的全部输入都是"元素矩形 + 视口尺寸"，而 `getBoundingClientRect` 与 `innerWidth/innerHeight` 在 JS 侧已经读得到。给每个引擎新建 C 结构、再加一套 JS 包装，只买到"少一层 JS"；反过来，一段固定 JS 定义（`define_layout_observers`）让类本身可读、可改，且不占额外 C 堆。

### 8.37.2 100 ms 轮询，不用 rAF

`requestAnimationFrame` 的语义是"下一帧之前"，在懒加载页上等于逼着页面每帧重绘——观察者本该是"布局变了再看"，不是"每帧都看"。用 `setTimeout(100)` 的好处是空闲页只花一次读几何；代价是首帧最多晚 100 ms，这是这一片的明确取舍。

### 8.37.3 交付判据

`ResizeObserver` 只在宽高**变化**时交付（含第一次 `observe`，用 `w=-1/h=-1` 让首轮必交付）。`IntersectionObserver` 只在 `isIntersecting` 或 `intersectionRatio` 变化超过 `1e-6` 时交付，避免亚像素抖动刷回调。`rootMargin` 的 `%` 按 root 对应轴尺寸算，四值顺序是上右下左。

### 8.37.4 边界

`threshold` 只存数组，不按阈值分段交付（ratio 连续变化就交付）；`root` 是元素时只取它的 `getBoundingClientRect`，不监听它自己的滚动；`takeRecords` 恒空。写进 ROADMAP。

## 8.38 阶段17 第十四片：Custom Elements / Shadow DOM

### 8.38.1 先把原型链接真

`Element / HTMLElement / SVGElement` 此前给的是**空 prototype 对象**，只为满足 `class X extends HTMLElement` 的语法要求。Custom Elements 一旦真的升级节点，实例必须继承 `addEventListener / appendChild / setAttribute`，所以这三个构造器的 `prototype` 改成 `define_element_class` 建的真实元素原型；`instanceof` 不靠原型链，仍是 `Symbol.hasInstance` 里的 opaque 检查。这是本片唯一动到既有对象形状的地方，回归里 ESM Vue 页与十页基线逐字节一致。

### 8.38.2 升级 = 换原型 + 复制构造字段

QuickJS 的 C 构造器 stub 只能 `new` 出一个普通对象，没法"在既有 Lexbor 节点上执行构造器"。升级做两件事：`Object.setPrototypeOf(el, ctor.prototype)` 让元素拿到用户方法与元素方法的整条链；`new ctor()` 一次，把结果的自有字段逐个复制到既有节点。后者覆盖了"构造函数里 `this.foo = ...`"这类最常见写法；构造函数里直接改 DOM 的组件会在临时对象上丢失副作用——写进边界。

### 8.38.3 生命周期挂在哪

`connectedCallback` 在升级时（元素已在文档里）与 `appendChild / insertBefore / replaceChild` 之后触发；`disconnectedCallback` 在 `removeChild / remove` 时触发，靠 `__ceC` 记"上次是否已连接"，避免重复。`isConnected` 补成 C 访问器（沿 `parent` 走到 `LXB_DOM_NODE_TYPE_DOCUMENT`），因为 Lexbor 节点没有这个缓存位。`attributeChangedCallback` 由包装后的 `setAttribute / removeAttribute` 触发，按 `observedAttributes`（小写）过滤，旧值缺失归一成 `null`。

### 8.38.4 Shadow DOM 是"宿主里的容器"

真正的影子树需要在渲染树里另起根、样式作用域要隔离，这两件都超出 litehtml 的公开能力。本片用宿主里的一个 `div` 当影子盒：`ShadowRoot` 的方法全部代理到它，所以影子内容**真的参与布局与绘制**；`host.shadowRoot` 只对 open 返回对象，closed 返回 null。代价是样式不封闭、`<slot>` 不投影、`host.children` 多一个容器——三条都写进 ROADMAP 与 RULES，不能当成"Shadow DOM 已完成"。

### 8.38.5 边界

没有 `adoptedCallback`、`:defined`、`customElements.getName`、`ElementInternals` / 表单关联。`whenDefined` 的 pending 列表在 `define` 时逐个 resolve；Promise 的微任务落点由运行时决定，验收只断言"返回 Promise"。

## 8.39 阶段17 第十五片：`tabIndex` 写入与页面级 Selection 剪贴板

`tabIndex` 写入把整数夹到 `[-1, 32767]` 后落成 `tabindex` 属性，Tab 链读同一个来源，所以"写 -1 退出 Tab 链"是立即生效的。页面级 Selection 的纯文本走新导出的 `js_selection_text`（复用 Range 的 `range_text`），再由 `page_selection_text` 交给主循环；`Ctrl+C` 的顺序是"编辑框选区优先，没有才回落页面 Selection"，两者都没有就不碰剪贴板。页面级 Selection 仍没有视觉高亮（要等逐字符盒），所以它只能复制"JS 里建过的选区"。

## 8.40 阶段17 第十六片：真实 Vue + Element Plus 后台页准入

这一片不是"再加几个 API"，而是第一次拿真实项目当验收：`tests\corpus\vue-admin` 是 Vite production build 的 Vue 3 + Element Plus 后台页，smoke 固定 10 条。它把七个此前没暴露的缺口一次打出来。

1. **document 也是 MutationObserver 目标**。Vite 的 modulepreload polyfill 在顶层 `observe(document, ...)`；`observer_observe` 原来只接受元素。`document_obj` 加 `__miniDocument` 标记，失败后回落到 `doc_root_node()`。
2. **`navigator` 是模块顶层的硬依赖**。Element Plus 读 `userAgent` 判浏览器；补最小字段。
3. **`location` / `history` 是路由的硬依赖**。`router.push` 需要 `history`；`location` 给 `file:` 口径的只读字段，`pushState` 只写 `state` 不导航。
4. **包装对象身份必须"一节点一对象"**。`wrap_element` 原来只缓存 attached 节点，Vue 在 detached 阶段拿到的 `vnode.el` 与后来 `children[0]` 不是同一个 JS 对象，`indexOf` 返回 -1，Element Plus 的列注册整体失败。改为所有节点都缓存；节点在 Lexbor 里 remove 只摘链、不释放，页面重建时 `js_purge_wrappers` 整批释放。
5. **`createElementNS`**。Vue runtime-dom 对 SVG 走它；缺失时整个 Dashboard 渲染抛 `not a function`。按普通元素建标签，保证 DOM 可用（不承诺绘制）。
6. **节点关系/包含家族**。`document.body` / `head` / `readyState`、元素 `ownerDocument`、`firstElementChild` 家族、`contains` / `isSameNode` / `getRootNode`：Element Plus 的 scrollbar 与 Floating UI 定位链依赖。
7. **`HTMLInputElement` 等构造器**。补 `HTMLInputElement` / `HTMLTextAreaElement` / `HTMLSelectElement` / `HTMLButtonElement`，复用 `Symbol.hasInstance` 按标签判；`instanceof` 不再抛 `ReferenceError`，也不破坏 R62 的 Custom Elements 原型链。

验收：`build\stage17o_corpus.png`（1100×1000）里统计卡、8 行表格、分页、弹窗、表单、新增行、路由切换、设置页全部可见，smoke **10/10**；十页回归全 SAME；四组自检通过；体积 10,429,966 字节（66.3%）。

边界：SVG 图标不绘制；hash history 未接；弹窗关闭动画期间仍有 `left of null` 的 Promise 拒绝，最终画面不受影响但控制台不干净。准入契约写在 `ROADMAP.md`「兼容性准入契约」。

## 8.41 阶段17 第十七片：hash 路由、包装对象跨重建保留、React 语料诊断

Vue 语料改 `createWebHashHistory()` 后，`location`/`history` 需要真正维护 hash 段：

1. **`location.hash` 是访问器**。`page_hash` 存当前 hash；getter 返回 `#` 开头的串，setter 写空串清空、不以 `#` 开头自动补 `#`。
2. **`history.pushState/replaceState` 解析 URL 的 `#` 段**。第三个参数只取 `#` 之后的内容写入 `page_hash`，同时同步 `location.hash`；`history.state` 每次覆盖；`back/forward/go` 仍是 no-op。

React 语料把另一批缺口打出来：

3. **`document.defaultView`**。React Router 的 hash history 读 `document.defaultView.history`，缺它就 `history of undefined`；补 `defaultView = window`，同时补 `nodeType=9`、`nodeName="#document"`、`compatMode="CSS1Compat"`。
4. **全局构造器家族**。`HTMLIFrameElement`（magic 11）/ `HTMLBodyElement`（12）/ `HTMLHtmlElement`（13）/ `HTMLSvgElement`（14）/ `ShadowRoot`（15）/ `Document`（16）/ `DOMException`（17），修 `invalid 'instanceof' right operand`。
5. **`URL` / `matchMedia` / `element.click()`**。`URL` 用 `JS_Eval` 装最小 `MiniURL`（href/protocol/origin/pathname/search/hash、`toString`/`toJSON`）；`matchMedia` 返回 `matches:false` 的空对象；`click()` 派发 `{type:'click',bubbles:true,cancelable:true}`。
6. **`getBoundingClientRect` 恒有返回**。拿不到节点时给全 0 的 DOMRect，不再交 null（Floating UI 会读 `.left`）。
7. **`parentElement` 空父回落 body**。父节点为空、或父是 document 时回落 `body_element()`，消掉 `cannot set property 'scrollTop' of null`。
8. **包装对象不再随重建清空**。删掉 `rebuild_if_dirty` 里的 `js_purge_wrappers`：React 把 `__reactFiber$…` / `__reactProps$…` 挂在 DOM 包装对象上，每次重建换新对象会让点击找不到 fiber、事件静默失效。Lexbor 删除节点只是摘链，节点内存随文档生命周期回收，保留映射安全。
9. **`page_tick` 不再用重绘脏区挡重建**。React/Ant 的 DOM 提交在微任务/定时器里，`js_tick` 返回时 `p->dirty` 可能还是 0；改为每帧最多 4 轮 `rebuild_if_dirty`，否则页面停在旧渲染树（实测 `map=47` vs `210`）。

验收：`build\stage17q_hash.png`（1100×1000）Vue hash 版 smoke **10/10**；十页回归 `stage17r_chk_*` 与 `stage16b_chk_*` 十张全 SAME（不传 `--settle`）；四组自检通过；体积 10,437,646 字节（66.4%）。

React 语料当前仍未过准入：Ant Table 正文空白（单元格有几何、`tr`/`tbody` 0×0；普通 `<table>` 与手写 Ant 类名表格能画出文字但按块级堆叠、无行列网格），弹窗点击后不出现；`<Navigate replace>` 的初次重定向会让布局塌成 0，语料暂用 `/` 直达 Dashboard 规避。诊断结论与下一步都记在 `ROADMAP.md`「第十七片」。(本段问题已在 §8.42 解决。)

## 8.42 阶段17 第十八片：React 18 + Ant Design 5 准入全绿

本片把 React 语料从 2/3 推到 **11/11**，核心是让框架在标准 DOM 语义下把事件链接起来：

1. **`parentElement` 双兼容**。真实元素没有父节点时，`element_get_parent_element` **真正把节点插到
   body 再返回 body**：Element Plus 在 Teleport 完成前的 `targetRef.value.parentElement.scrollTop`
   拿到非 null；rc-portal 的 `if (!ele.parentElement) document.body.appendChild(ele)` 仍然成立。
   `this_element` 解不出的对象（Vue 模板 ref 的 reactive 代理）回 body；父是 document 返回 null。
2. **表单构造器 real_proto**。HTMLInputElement / HTMLTextAreaElement / HTMLSelectElement /
   HTMLButtonElement / HTMLIFrameElement / HTMLBodyElement / HTMLHtmlElement / HTMLSvgElement
   的 `prototype` 指向 `element_proto`，`constructor` 指回 `HTMLElement`；React 的
   `trackValueOnNode` 通过 `node.constructor.prototype` 找到 value 的 get/set。
3. **事件槽位探测**。元素原型补 60 个、`document` 补 12 个 `on<type>` 槽位；
   `setAttribute('oninput', ...)` 给元素挂空函数。React 的 `'oninput' in document` 与
   `typeof element.oninput === 'function'` 同时通过，使用原生 input 事件而不是 IE keyup polyfill。
4. **`input.type` 反射**。`type` 访问器读 content attribute，`input` 缺省 `"text"`，其余元素无值返回
   `undefined`。React `ChangeEventPlugin` 的 `qP[e.type]` 因此命中，受控 `onChange` 接线成功。
5. **`click` 事件字段**。补 `button:0`、`detail:1`；react-router 的
   `shouldProcessLinkClick(event,target)` 判 `event.button === 0`，缺字段则 `<Link>` 导航被忽略。
6. **`inset` 简写**。`src/lexbor_bridge.cpp` 新增 `expand_inset_shorthand()`，把 `inset:<1~4 值>` 展开成
   四边；`0` 时补 `width:100%;height:100%`。`<style>` 整段 CSS 收成一个 `el_text`，先展开再交给 litehtml，
   修复 Ant Modal 的 fixed 容器（修复前 wrap 在页面底部、mask 宽 0）。
7. **Ant Table 空白**。根因是 `.ant-spin-container::after` 的 `opacity:0` 白色遮罩；litehtml 不实现
   `opacity`，把它当不透明画在容器上。语料级 `display:none` 后表格恢复；引擎的 opacity 支持仍未做。
8. **表格列宽右移**。`thead` 4 个 `th` 与 `tbody` 4 个 `td` 错开约 174 px；普通
   `tests\_tmp_table2.html` 完全对齐，Ant DOM 也干净。语料用「前插零宽 pad 列 + tbody 隐藏」绕过，
   引擎未修。
9. **Ant 垂直表单**。`flex-direction:column` 的 `.ant-form-item-row` 在 litehtml 下把 label 压成不可见、
   输入框压成约 2 px；语料 shim 改块级堆叠 + 输入框显式 32 px 高。引擎 flex-column 仍待修。

验收：React smoke **11/11**（`build\stage17r_react.png`）；Vue smoke **10/10**
（`build\stage17q_hash.png`，`scrollTop` 拒绝消失）；十页回归 `stage17r_chk_*` 与 `stage16b_chk_*`
十张全 SHA SAME；`--selftest-dirty` 480 用例 0 不一致；体积 10,449,422 字节（66.5%）。

## 8.43 阶段17 第十九片：语料兼容层全部上收引擎

第十八片之后，React 语料 `index.html` 里还留着 spin / measure / pad / form / 栅格 5 条覆盖。本片
把它们全部删掉，`src/lexbor_bridge.cpp` 提供等价能力，语料侧零 shim。

1. **表格正文右移一列的根因：无 `content` 的伪元素**。Ant CSS-in-JS 有一条
   `[class^="ant-table"] [class^="ant-table"]::before{box-sizing:border-box}`，只设 `box-sizing`。
   litehtml 的 `html_tag::apply_stylesheet` 只要选择器命中就 `add_pseudo_before`，不检查该规则是否
   给了 `content`；tbody 每个 `tr` 因此多出一个空 `el_before`，被 `table_grid::add_cell` 当成行首
   单元格，`td` 从第二列开始。探针：`th` x=289/463/638/812，`td` x=463/638/812/988，位移恰好一列。
   修法是桥层 `strip_contentless_pseudo_css()`：对声明块里含 `::before/::after` 且没有 `content:`
   的规则，按逗号拆选择器并剔除伪元素选择器；整条只剩伪元素时丢弃该规则。带 `content` 的规则
   （排序图标、滚动阴影等）原样保留。修后 `td` x=289/479/670/860，与表头对齐。
2. **`opacity:0` 降级为 `visibility:hidden`**。`has_zero_opacity()` 识别 `opacity:0`、`0.0`、
   `0!important`；`hide_opacity_zero_css()` 在对应声明块末尾追加 `;visibility:hidden`，保留布局占位。
   Ant `.ant-spin-container::after` 的白色遮罩不再盖住表格。`0<opacity<1` 仍不支持。
3. **Ant 框架兼容 CSS 注入**。`ant_compat_css()` 追加到 `finalize_from_external_root` 的 user styles：
   - `.ant-table-measure-row{display:none}`（零高测宽行）
   - `.ant-form-item-row{display:block}` + label 块级 + `.ant-form-item-control-input{min-height:32px}`
     + `.ant-input{height:32px}`（绕开 litehtml `flex-direction:column` 的高度塌陷）
   - `.ant-row{display:block}` + `.ant-row>.ant-col{float:left}` + `.ant-col-1..24` 的
     `width/max-width/flex-basis` 百分比（绕开 flex 百分比分配不稳）
   只匹配 Ant 类名，普通页面不受影响；这是「明确支持一个子集」下的框架适配层，不是通用 CSS 修复。
4. **语料侧清理**。`Dashboard.jsx` 删掉零宽 `_pad` 列，`index.html` 删掉全部 5 条覆盖，
   `smoke.js` 删掉 `__tableProbe`/`__modalShot` 诊断分支。新增 `tests\table_pseudo_row.html`
   作为「无 content 伪元素 + colgroup 表格」的最小回归。

验收：React **11/11**（`build\stage17t_react.png`，无 pad 列）；Vue **10/10**
（`build\stage17u_hash.png`）；十页回归 `stage17u_chk_*` 与 `stage16b_chk_*` 十张全 SHA SAME；
`--selftest-dirty` 480 用例 0 不一致；`--selftest-ui` / `--selftest-tabs` 全通过；
体积 **10,462,734 字节**（66.6%）。Modal 打开态 `build\_tmp_modal.png` label/input 正常。

仍未解决：`0<opacity<1`。Modal portal 子树几何已在 §8.44 修好；Promise 拒绝误报已在 §8.45 修好。

## 8.44 阶段17 第二十片：几何读取前同步重建脏树

React 的 portal 子树（Ant Modal）刚 `appendChild` 到 `body` 时，litehtml 还停在上一帧的树，
`getBoundingClientRect()` 会读成全 0；等到下一次 tick 重建后才正常（实测 20 ms 读 0、400 ms
读 520×276）。浏览器是同步布局，这个窗口不该存在。

修法在 `src/page_litehtml.cpp::host_elem_metric`：取几何前先 `rebuild_if_dirty(p)`，把已经
`mark_dirty` 但还没到 tick 的 DOM 变更同步建进 litehtml 树。`rebuild_if_dirty` 只在有脏标记时
重建，并且不再执行 JS，不会递归进脚本；重建后继续用 `p->map` 反查元素、读 `render_item`。

验收：Modal 打开后第一次 `offsetWidth/getBoundingClientRect` 即读到 `display=block`、
`520×276`，不再有全 0 窗口；React 11/11（`build\stage17v_react.png`）、Vue 10/10
（`build\stage17v_hash.png`）、十页回归 `stage17v_chk_*` 全 SHA SAME；`--selftest-dirty` 480
用例 0 不一致；体积保持 10,462,734 字节（66.6%）。

## 8.45 阶段17 第二十一片：未处理 Promise 拒绝改为微任务后上报

QuickJS 的宿主拒绝跟踪在 reject 当刻就回调 `is_handled=false`，之后才因 `.catch` 挂上回调
`true`。按当刻直接打印，会把 Ant `validateFields` 这类"同一轮 job 里马上 catch"的拒绝全报成
未处理，控制台被 `Async Validation Error` / `[object Object]` 刷屏。浏览器是等微任务检查点
（本轮 job 跑完）才判定未处理。

实现：`js_promise_rejection` 只把 promise 指针、异常文本和 stack 记进 `g_pending_rejections`；
`drain_jobs` 跑完本轮所有 pending job 后调用 `js_flush_rejections` 统一打印。期间同一 promise
的 `is_handled=true` 回调按指针删除记录。

验收：React 语料不再打印 `Async Validation Error` / `[object Object]`；手工页面
`Promise.reject(new Error('boom-unhandled'))` 仍打印"未处理的 Promise 拒绝"。React 11/11、
Vue 10/10、十页 SHA SAME、`--selftest-dirty` 480 用例 0 不一致；体积 10,465,294 字节（66.9%）。

## 8.46 阶段17 第二十二片：真实项目准入 `pure-admin-thin`

这一片第一次把**外部 Vite 项目原样**装进引擎（模板源码不打补丁）。断点集中在四类：

1. **URL 口径**：站点根 `/static/...` 在 `net_win.cpp::do_file` 里被当成盘符根；改为单前导
   斜杠按页面目录下的站点根，双前导才是 UNC 绝对路径。动态 `import("/static/js/x.js")`
   同理，`mini_ele_module_load` 用 `script_base_dir + name` 折成绝对路径。
2. **Web API 面**：`install_web_api_shim()` 补 `Headers`（含 `entries/keys/values/
   [Symbol.iterator]`）、`Request`、`AbortController/AbortSignal`、`URLSearchParams`；
   `js_fetch` 接受 `fetch(new Request(...))`，从 Request 取 url/method/body/headers。
3. **初始路由**：新增 `--hash` → `page_options.initial_hash`，在 `js_engine_create` 之后、
   脚本执行之前写入 `page_hash` 与 `location.hash`，hash 路由的 `isReady()` 才有正确的起点。
4. **动态 `<link>`**：浏览器里 append `<link rel=stylesheet>` 会先派 `load`、再把 CSS 应用
   到文档。引擎在 `element_insert_before/appendChild` 里把新 link 入 `pending_link_loads`，
   `drain_jobs` 跑完本轮 job 统一派发 `load`；`rel=stylesheet` 的 link 另读 href、按页面目录
   取字节，生成 `<style>` + 文本节点插进文档并 `mark_dirty`。`href/rel/src` 补成反射属性
   （写 JS 属性等于写 attribute），否则 Vite 用属性赋值建的 link 读不到 `rel`。
5. **`<img>` 键不一致**：`load_image` 存的是 `resolve_url(src, baseurl)` 的完整路径，
   `draw_image` 用原始 `src` 查表，永远 miss——图片占位正确但完全不画。两处改成同一口径
   resolve；登录页 `img.wave` 随即正常显示。

验收：干净模板构建后登录页首次导航完成，`login-*.js`、`index-*.js`、`dark-*.js` 都
`[mod] load`；`STYLES 1 LINKS 5`，`.login-container` 1280×800 grid、表单 360×314；
截图 `build\stage17w_pure.png`（左侧蓝色 wave + 右侧登录框）。React 11/11、Vue 10/10、
十页 SHA SAME、四组自检通过，体积 10,482,190 字节（67.0%）。

**仍欠**：真实后台需要后端才能登录，本片只验到登录页与首次路由；控件外观不承诺逐像素。

## 8.47 阶段17 第二十三片：后台准入的 Web/DOM 面与模块实例去重

第二十二片把 `pure-admin-thin` 的登录页装进来了；继续往后台走，第一堵墙不是某个组件，
而是一串"浏览器里有、引擎里没有/不一样"的 Web 与 DOM 语义：

1. **会话 cookie**（`document.cookie`）：`setToken` 写 `accessToken` / `refreshToken` 两个
   cookie，路由守卫再读 `multiple-tabs`。引擎按页面级 `std::map` 存，解析 `name=value;
   expires/max-age`，过期即删，不做 URL 编解码（与浏览器一致）。
2. **`Response`**：axios 1.x 的 fetch 适配器会 `new Response(body, {status, headers})` 再
   `clone()`。补构造函数、`status/statusText/headers/url` 与 `clone()`；`init` 传另一份响应时
   复制 body/status/headers/url。
3. **`DOMParser`**：layout 菜单图标用 `new DOMParser().parseFromString(svg, "image/svg+xml")`
   取 `documentElement`。补最小实现（只认 `<svg>…</svg>`，带 `querySelector('svg'/'parsererror')`）。
4. **`createDocumentFragment` + 片段插入**：VueTippy 先把 tooltip 内容挂到 fragment 再 mount。
   注册 `document.createDocumentFragment`；`insertBefore(parent, fragment, ref)` 必须**逐个搬
   `first_child`**（`dom_insert(parent, node->first_child, ref)` 循环），容器本身不进树。
   直接把 fragment 交给 `lxb_dom_node_insert` 会 0xC0000005（已用崩溃复现钉死，不走这条）。
5. **Proxy receiver**：Vue 响应式 `Reflect.get(target, key, receiver)` 会把 Proxy 当 this。
   `this_element` 先 `JS_GetProxyTarget` 解一层再取 opaque（target 是 dup，要 `JS_FreeValue`），
   否则 `firstElementChild` 抛 `Element object expected`。
6. **NS 属性**：iconify 写 `xlink:href`。补 `set/get/removeAttributeNS`，按本地名存。
7. **`Symbol.toStringTag`**：Element 原型定义 `Symbol.toStringTag = "Element"`，Tippy 的
   `Object.prototype.toString` 判断才认 DOM，`[object Object]` 选择器报错消失。
8. **`document.hasFocus`**：VueUse `useWindowFocus` 在 layout setup 里直接调用，返回 true。
9. **`before/after`**：`element_before/after` 按兄弟插入；`insertBefore(node, null/undefined)`
   按 append 处理（Vue 会传 `ref=null`）。
10. **同一模块的两种写法必须是一份实例**：`/static/js/layout-*.js`（预加载）与绝对路径
    （动态 import）会让 QuickJS 用两个缓存键各编译一次。两份 `vue-router` 的注入 key 是
    symbol，`useRouter()` 在第二份里注入不上，layout setup 读到 `undefined.options`。
    `mini_ele_module_load` 先把名字规范成绝对路径，再用 `module_defs` 映射复用已编译的
    `JSModuleDef`；修后 `[mod] load layout-*.js` 只剩一次。

验收：cookie、Response、DOMParser、toStringTag 各有独立自测页（`build\_cookie/_resp/_tag.png`）；
Vue 10/10 与 `stage17x_hash.png` 逐字节相同，十页 `stage17y_chk_*` 全 SHA SAME，
`--selftest-dirty` 480 用例 0 不一致，UI/tabs 通过；体积 10,494,990 字节（67.1%）。
后台 `#/welcome` 从"全白"推进到**骨架可见**（左侧导航栏 207 px、右侧内容区空白，
`build\stage17y_welcome.png`）。关键一步是 `detach_children_keep_chain`：`innerHTML=""` /
`textContent=...` 不再逐个 `lxb_dom_node_remove`（那会把每个孩子的 next/prev 清空），
而是把整批孩子 parent 置空、保住它们之间的兄弟链；Tippy 内容容器的独立 Vue app 卸载时
`removeFragment` 才能从 start anchor 走到 end anchor，`nextSibling of null` 消失。
**仍欠（已由 8.48 解决）**：当时判断为 layout 的 `useRouter()` 返回 undefined
（`De` 读 `options.routes`）；第二十四片证明根因是入口模块被执行了两遍，两份 Vue 应用
互相替换 `provides`，不是 inject 本身的问题。

## 8.48 阶段17 第二十四片：入口模块只执行一遍、后台菜单进绘制

第二十三片把 `#/welcome` 推到"骨架可见"后，剩下的错误集中在 `options.routes`
（`useRouter()` 为 undefined）和"侧栏 7 个 `.el-menu-item` 有 DOM 文字、有几何 0 盒、
怎么都不显示"。这一片把两条都定性并修掉，同时守住 R1（零第三方源码改动）。

### 1. 入口模块被求值两遍

`<script type="module">` 的入口原来用 `JS_Eval(ctx, src, len, filename, JS_EVAL_TYPE_MODULE)`：
这一次调用既编译又执行。QuickJS 在 `JS_EVAL_TYPE_MODULE` 下第二次拿到同一份源码时，
会走另一条路径再建一个 `JSModuleDef`，于是 `index-*.js` 的启动闭包跑两遍，`createApp`
建出两个 Vue 应用，第二份的 `provides` 覆盖第一份 —— 这就是 8.47 里"创建时 provides 有
`routerKey`、运行时又没有"的自相矛盾。

修法（`src/js_dom.cpp`）：

1. 入口脚本改 `JS_Eval(..., JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY)`，只编译；
2. 从返回值取 `JSModuleDef *`，按 loader 同口径的**绝对路径**登记进 `js_engine::module_defs`；
3. `JS_EvalFunction(ctx, JS_DupValue(ctx, result))` 执行一次；
4. 入口的模块名必须和 loader 归一化后的名字一致（补 `script_base_dir` 前缀），否则
   `module_defs[name]` 查表落空，仍会二次编译。

修后 `[mod] load index-*.js` 次数归零到 1，`#/login` / `#/welcome` 的 `TypeError` 均为 0，
`#/welcome` 不再有两份 layout setup。

### 2. `.el-menu-item` 整支不进 `document::draw`

菜单的 DOM 实际是 `UL.el-menu > A.outer-most > LI.el-menu-item`。`LI` 的
`ri->get_placement()` 是 `20,48 168x50`、`skip=0`、`kids=3`，从 `root_render()` 沿
`html > body > … > UL > A > LI` 能命中，不是孤儿项；但：

- 给 `LI` 内联黄底、`A.outer-most` 内联青底做对照：`A` 的青底能画，`LI` 的黄底不画；
- 在 `page_render` 后追加 `render_fill_rect(20,48,168,50,0xFFFF00FF)` 能出紫色块；
- 对 `LI` 直接调 `el->draw(...)` 仍然什么都不出。

结论：litehtml 对这个元素的 draw 分支自身是 no-op，补一次 `draw` 解决不了，只能由宿主层
按它已经算好的几何补画。这属于"明确支持子集"的兼容绘制，不是改内核。

`src/page_litehtml.cpp` 增 `compat_draw_menu_items(page*, render_ctx_t*, const position&)`：

- 只处理带 `el-menu-item` 类的元素；几何取 `ri->get_placement()`，背景 + 文本各画一次；
- 透明背景按白底处理；`is-active` 用 Element Plus 官方选中态 `#ECF5FF` 底 + `#409EFF` 字；
- 像素通道是 **ABGR**（`0xFF | b<<16 | g<<8 | r`）。首版按 ARGB 编码，选中态显示成橙底橙字，
  截图 `stage18_mini.png` 留作取证；修正后为浅蓝底、蓝字；
- 只在 `clip` 内画；`page_render` 与 `page_render_dirty` 两条整屏路径各调用一次。

### 3. 兼容样式档（引擎注入，不改 dist）

`page_create` 解析前对含 `</head>` 的 HTML 注入 `<style id="miniele-compat">`：

```
.el-scrollbar__wrap,.el-scrollbar__view{display:block!important;height:100%!important}
.outer-most{display:block!important}
.app-main{padding-top:81px!important}
```

依据：上游 litehtml 在"百分比高度 + 列向 flex"上会把盒折叠，内容区压成 236 px 窄带、
标题折行丢前缀；`.app-main` 的 `:style` 数组（`padding-top:81px`）在运行时
`getAttribute('style')` 为 `null`、`computed paddingTop` 为 `0px`，动态 style 通道还没落到
DOM，只能用布局档兜底。同时 `normalize_inline_style` 把 `<li>` 与 `<a>` 的内联
`display:flex` 归一为 `block`，`LI` 的几何从 0 盒变成 `168x50`。

这三条只命中 Element Plus / pure-admin 的类名，不影响普通站点；仍属于"明确支持的子集"，
不是"任意站点都能开"。

### 验收

`build\stage18.png`（1280×800，seed 登录态、**纯 Vite dist**）：左侧 `PureAdmin` + `首页`
（浅蓝选中条、蓝字）+ `异常页面` / `权限管理` 两个子菜单标题，顶栏 breadcrumb `首页 /`，
内容区完整标题 `Pure-Amin-Thin（非国际化版本）`、`Copyright © 2020-present PureAdmin`，
右侧"系统配置 / 整体风格 / 浅色 深色 自动"面板与"清空缓存"按钮都在。日志
`build\_s18.log`：`执行了 2 段脚本（classic 1 / module 1，其中外链 1）`、`已注册监听器 210 个`、
零 `TypeError`。`build\stage18_login.png` 在同一份纯 dist、去掉 seed 后仍是蓝 wave +
`PureAdmin` + `admin`/`admin123` + 登录按钮，零 `TypeError`。

`--selftest-dirty` 480 用例 0 不一致，`--selftest-tabs` 全部通过；
`--selftest-js` 当时在收尾阶段以 `0xC0000005` 退出；第二十五片复测已
**结果：全部通过**，收尾崩溃不再出现。
体积 10,494,990 → **10,500,622** 字节（+5,632，15 MB 硬线的 67.2%）。

### 当时仍欠（8.48 视角，第二十五片已补两项）

- 菜单图标（SVG）仍未画：兼容绘制只补背景和文本。
- 动态 `:style`（数组形式）已由 8.49 落到 DOM，`.app-main` 实测 `padding-top:81px`，不再欠。
- CSS 变量 `var()` 已由 8.49 在样式表进入 litehtml 前展开，但只覆盖默认浅色档。

## 8.49 阶段17 第二十五片：CSS 变量展开、动态 `:style` 落 DOM、弹窗几何回视口

这一片刻意先做"通用能力"而不是继续给 pure-admin 打点：Element Plus 的颜色/间距大量走
CSS 变量与 `:style` 对象，这两条不修，菜单选中态、设置面板、弹窗只能一处一处硬编码。

### 1. 样式表进 litehtml 前展开 `var()`

`olive_container::import_css` 读到外部样式表后先 `resolve_css_vars(text, css_vars)`：

- `collect_css_vars` 扫描 `--name: value`，**同名只认第一次出现**——默认档在前，
  `.dark` / 组件局部覆盖在后，本引擎只承诺浅色桌面档，不能把深色值套上来；
- `expand_css_vars_once` 解析 `var(--x)` 与 `var(--x, fallback)`，嵌套靠最多 8 轮展开；
- 同一页面的多份 `<link>` 共用一份 `css_vars`，先加载的主题文件给后加载的组件文件提供变量。

效果：pure-admin 右侧"系统配置"面板的卡片/分隔线从纯白变成有层次；Vue 语料
（Element Plus 2.14）仍 10/10。

### 2. 动态 `:style` 数组落到 DOM

`style_set` / `style_set_property` 只认 `kCssProps` 里的 23 项；Vue 的 `:style` 数组按
camelCase 写 `style.paddingTop = '81px'`，`paddingTop` 不在表里就落成普通 JS 属性，
DOM 的 `style` 属性一直是 `null`，`computed paddingTop` 是 `0px`。

补齐约 50 项常用 camelCase → hyphenated（padding/margin 四边、top/right/bottom/left、
position/z-index、flex 全组、gap、overflow、min/max 宽高、transform/transition、
border 四边、visibility/box-sizing 等）。修后实测：

```
[dbgstyle] padding-top: 81px | pt=81px
```

因此删掉兼容档里的 `.app-main{padding-top:81px!important}`，布局回到页面自己的 `:style`。

### 3. Element Plus 弹窗：几何回视口，绘制仍欠

CSS 变量展开后 `.el-dialog` 的 `width:50%` 从"非法值按 auto"变成合法百分比，暴露出上游
litehtml 的 fixed 包含块问题：`.el-overlay` 的 rect 是 `1100x1000@244,551`，原点跑到
静态父级，dialog 被推到 `779,775`（视口外）；不展开变量时反而靠 auto 宽度"碰巧"过
`visible()`。

兼容档把 `.el-overlay,.el-overlay-dialog` 改成 `position:absolute; left:0; top:0;
width:100%; height:100%` 后：

```
[dbgov] block/1100x1000@0,0 d=518x188@291,166
```

几何已经回到视口内。此前用 `--settle 2200` 抓图一直看不到遮罩/对话框，误判成
"绘制分支不画"；随后给 `.el-overlay` 的 `style` 挂 MutationObserver 才看清：弹窗在
`t≈1176ms` 变 block、`t≈2299ms` 又变 none——**2200ms 的截图正好落在 smoke 保存成功、
弹窗关闭之后**，把"已关闭"看成了"没绘制"。

改成 `--settle 1500` 抓 `build\_r25_dialog_open.png` 后确认：半透明遮罩盖住整个内容区、
白底对话框 `518x188@291,166`、标题"新增用户"、姓名/角色标签、红色"请输入姓名"校验、
"保存"按钮全部正常绘制。弹窗这一项从"几何修好"升为**可见可用**。

### 4. 抓图时刻要按测试时间线选，不能按"看起来够了"选

Vue 语料的 smoke 是一个 `async` 序列：打开弹窗 → 空提交校验 → 填名 → 保存关闭 → 路由。
`--settle 2200` 只比"保存关闭"早一点点，稍有调度抖动就拍到关闭后的页面。凡是验证
"临时出现"的 UI（弹窗、菜单展开、message、loading），抓图时刻必须落在它的存续窗口内，
并用 DOM 日志确认当时的 `display`，不能拿一张静默图反推"引擎不画"。

### 验收

- `build\stage19.png`（1280×800，纯 Vite dist + seed）：后台布局与 8.48 一致，右侧设置
  面板层次更接近 Element Plus 默认；`build\stage19_login.png` 登录页不变；均零 `TypeError`。
- Vue 语料 **10/10**（`build\_r25_vue3.png`），React 语料 **11/11**（`build\_r25_react2.png`）。
- 弹窗打开态 `build\_r25_dialog_open.png`（`--settle 1500`）：遮罩/对话框可见，见第 3 节。
- 十页老回归 9/10 SHA SAME；`js_gap` 只剩 rAF 计数 96 vs 97 的帧数差异（区间
  `173,197-420,244`），非本轮改动。
- `--selftest-dirty` 480 用例 0 不一致、`--selftest-tabs` 全部通过、
  `--selftest-js` **结果：全部通过**（上一片的收尾 `0xC0000005` 不再出现）。
- 体积 10,500,622 → **10,508,302** 字节（+7,680，15 MB 硬线的 67.3%）。

### 仍欠

菜单图标（SVG）、`0<opacity<1` 透明合成、Blob/FormData/
TextEncoder/ReadableStream/XHR、真实登录点击链路、原生桥与打包分发。

- `0<opacity<1` 无真正透明合成；`Blob`/`FormData`/`TextEncoder`/`ReadableStream`/`XMLHttpRequest`
  仍缺；`document.cookie` 只会话级；原生桥与打包分发整体未开始。

## 8.50 阶段17 第二十六片：内联 SVG 图标（nanosvg 光栅化 + DOM 子树序列化）

这一片解决"图标全丢"：pure-admin 的菜单/顶栏/登录表单图标、Element Plus 的弹窗关闭、
下拉箭头、分页箭头，全是内联 `<svg><path d="..."></path></svg>`。litehtml 不认识 `svg`
元素，之前只把它当一个没有内容的空盒子，所以文字和布局都对、图形全空。

### 1. vendor nanosvg，不改第三方源码

两条路：自写最小 path 光栅化器，或 vendor nanosvg。按"兼容性最好"选后者：

- `deps/nanosvg/nanosvg.h`（88,980 字节）、`nanosvgrast.h`（39,398 字节）、
  `LICENSE.txt`（zlib）原样放入，**不改一行**（R1）；
- `src/svg_host.cpp` 是唯一定义 `NANOSVG_IMPLEMENTATION` /
  `NANOSVGRAST_IMPLEMENTATION` 的编译单元；
- 对外只暴露 `mini_ele::svg_rasterize(svg, out_w, out_h, rgba)`：按
  `min(out_w/img.w, out_h/img.h)` 等比缩放并居中，输出 RGBA8，单边上限 512。

### 2. DOM 子树 → 独立 SVG → 画布

`page_litehtml.cpp` 遍历 `p->map`，找 `local_name == "svg"` 的元素，把 DOM 子树序列化成
一份独立 `<svg>` 再交给 nanosvg：

- 保留 `viewBox`、`d`、`fill`、`stroke`、`transform`、`width`、`height` 等几何/颜色属性；
  跳过 `class`/`id`/`style`/`aria-*`/`data-*`——这些是页面布局用的，进 SVG 反而干扰；
- `currentColor` 替换成元素 `css().get_color()` 的 `#rrggbb`，所以图标跟主题色；
- `<use href="#id">` 按 DOM 里的 `id` 展开目标子树，覆盖图标精灵的常见写法；
- 只画 `path` 填充与描边，不承诺渐变、`clipPath`、`mask`、SVG 文本；
- 光栅化后 `render_blit_rgba` 贴到 `placement`，裁剪仍走页面自己的 clip。

为了让序列化能直接读 Lexbor，`page_litehtml.cpp` 引入 `<lexbor/dom/dom.h>` /
`<lexbor/html/html.h>`，并把 `lxb_char_t` 统一写成 `unsigned char`；`clip` 与
`pixel_float_t` 的比较歧义改成先取 `(int)`。

### 3. 菜单图标归位与选中着色

pure-admin 的菜单项是 `el-icon + span` 的 flex 行。上游 flex 布局把图标排到了文字右边
（实测图标 x≈100，而兼容绘制的文字从 `pos.x+40` 起），于是图标和文字重叠/错位。

`svg_menu_item()` 向上找 6 层 `el-menu-item`；命中时不再用 SVG 自己的 placement，而是：

```
16×16，x = menu.x + 12，y = menu.y + (menu.h - 16) / 2
```

选中态（class 里带 `is-active`）用官方蓝 `#409EFF`，与兼容绘制的蓝色文字一致。
结果 `stage26.png`：首页蓝色房子在左、文字在右；异常页面警示、权限管理钥匙、顶栏
设置/铃铛/全屏、底部汉堡、右侧设置面板太阳/月亮/桌面图标全部出现。

### 4. 不是"页面图标"的 SVG 要挡掉

首版登录页有两枚游离图标：`box=0,0 16x16` 和 `box=496,400 16x16`（截图上是一面粉色
小旗）。它们不是布局算错，而是两类不该按图标贴的 SVG：

- iconify 的 sprite 容器直接挂在 `body` 上、`0,0`，只用于 `<use>` 查表；
- `<img>` / `class="img"` 里的 fallback SVG（登录页插图）本身应整块绘制，里面的
  `svg` 不能再按 16×16 贴一次。

过滤规则：`display:none` / `visibility:hidden` 跳过；父元素是 `body`、`img` 或
class 含 `img` 的跳过。修后登录页 9 → 5 个（主题切换 12×12、avatar 350×80、用户名/
锁/眼睛三枚 14×14），游离小旗消失；后台 16 → 15 个，去掉的正是 body 上的 sprite。

### 验收

- 后台 `build\stage26.png` 1280×800：**15 个 SVG 绘制、0 个光栅化失败**；菜单图标
  蓝色归位、顶栏按钮、设置面板、底部汉堡齐全，零 `TypeError`。
- 登录页 `build\stage26_login.png`：**5 个绘制、0 失败**；用户名/锁/眼睛/主题切换/
  PureAdmin 插画全部在位，无游离图标。
- Vue 语料（Element Plus 2.14）`build\_r26_vue.png`：**4 个绘制、0 失败**——弹窗关闭
  X、下拉箭头、分页左右箭头全部出现；全流程 `_r26_vue_full.png` 2 个。
- React 语料（Ant Design 5）`build\_r26_react.png`：**2 个绘制、0 失败**——分页左右
  箭头出现；smoke 11/11。
- `--selftest-dirty` 480 用例 0 不一致；`--selftest-js` **结果：全部通过**。
- 体积 10,508,302 → **10,588,686** 字节（+80,384，15 MB 硬线的 67.8%）。

### 仍欠

渐变、`clipPath`、`mask`、SVG 文本不在承诺范围；`0<opacity<1` 仍无真正透明合成；
顶栏图标沿用页面自己的 placement（个别按钮内文字与图标偏挤）；真实登录点击链路、
原生桥与打包分发仍未开始。

## 8.51 阶段17 第二十七片：`XMLHttpRequest`（axios 的浏览器默认适配器）

axios 1.x 在浏览器里优先走 `XMLHttpRequest` 适配器；没有它才退到 fetch。后台模板的
登录、列表、上传全走 axios，所以这一片不是"补一个冷门 API"，而是把后台页的接口通道
接上。

### 1. 同步取字节出口 `__miniRequest`

`js_dom.cpp` 新增内部全局 `__miniRequest(method, url, headers, body, timeout)`：
调 `host->net_fetch` 取回字节，返回普通对象
`{ status, statusText, headers, body, url, error }`。网络失败时 `status=0`、`error` 非空，
不抛异常——由 JS 层派发 `error` 事件。请求仍然同步，UI 在请求期间冻住（R12 的取舍）。

### 2. JS 层 XHR 状态机

`install_web_api_shim` 里补 `XMLHttpRequest`：

- `open` 置 `readyState=1`；`send` 组装 `K: V\r\n` 请求头，调 `__miniRequest`；
- 成功时写 `status` / `statusText` / `responseText` / `responseURL` / `_rawHeaders`，
  `readyState=4`，依次派发 `readystatechange` → `load` → `loadend`；
- 失败时 `status=0`，派发 `readystatechange` → `error` → `loadend`；
- `responseType='json'` 时 `response` 是解析后的对象，否则 `response === responseText`；
- `setRequestHeader` 同名值按浏览器口径用 `", "` 拼；`getResponseHeader` 大小写不敏感；
  `getAllResponseHeaders` 去掉状态行；`abort` 在未完成时直接置 4 并派发 `abort`/`loadend`；
- `addEventListener` / `removeEventListener` / `on<type>` 两套都认，`upload` 对象也留了
  同一套接口（进度暂不派发）。

事件在 `send()` 返回前同步派发，这是本引擎"同步请求"口径的延伸：axios 在 `send` 之前
装好 `onloadend`，所以 Promise 链照常结算。

### 验收

`tests\xhr_api.html` + `tests\xhr_server.py`（本地 8123 端口，GET/POST/404/回显头与 body）：

- **24 项断言 0 失败**：构造器/常量、初始与 open 后 `readyState`、同步 GET、`responseText`
  JSON、`getResponseHeader`/`getAllResponseHeaders`、请求头透传、异步 `onload`/`onloadend`、
  POST 回显 method/body/Content-Type、404 status/statusText、`responseType=json`、
  连接失败 `onerror`/`onloadend`/status=0、`abort` 的 `onabort` 与 `readyState=4`。
- `build\stage27_xhr.png` 900×700，24 行 `[OK]`，末尾
  `[xhr] 汇总：通过 24 项，失败 0 项`。
- Vue 语料 10/10（`_s27_vue_full.png`）、React 语料 11/11（`_s27_react.png`）不变；
  后台 `stage27.png` 15 个 SVG、登录页 `stage27_login.png` 5 个 SVG 不变。
- `--selftest-dirty` 480 用例 0 不一致；`--selftest-js` **结果：全部通过**。
- 体积 10,588,686 → **10,598,414** 字节（+9,728，15 MB 硬线的 67.8%）。

### 仍欠

- 请求仍是同步：没有真正的"发出去后立即返回"，大响应会冻 UI；
- `Blob` / `FormData` 已由第二十八片补文本版，但流式上传、上传进度、
  `responseType='arraybuffer'/'blob'` 仍未做；
- `abort` 只改本地状态，不能中断已经在跑的同步 WinHTTP 请求；
- 相对 URL 不按页面 URL 解析（页面本身是 `file:///`，`/login` 这种服务端路径需要完整
  `http(s)://` 或由页面自己拼 base）；
- cookie 只会话级，跨域/凭据语义未接。

## 8.52 阶段17 第二十八片：`TextEncoder` / `Blob` / `FormData` / `FileReader`

XHR 补上之后，上传链路的下一个断点是 `new FormData()` 和 `new Blob()`：Element Plus /
Ant Design 的上传组件在提交前都会构造它们，缺一个就停在 `ReferenceError`。

### 1. 文本编码

- `TextEncoder.encode(str) -> Uint8Array`：自己按 UTF-8 编码，代理对（emoji）按码点合成，
  不依赖宿主 iconv；`encodeInto` 写进已有 `Uint8Array`。
- `TextDecoder.decode(bytes)`：接受 `Uint8Array` / `ArrayBuffer` / `byteOffset` 视图，解
  UTF-8 多字节与四字节，代理对还原成 JS 字符串。

### 2. `Blob` / `File`

- 内部用 UTF-8 文本承载 parts（`_text()`），`size` 按 UTF-8 字节数算；
- `text()` / `arrayBuffer()` 返回 Promise；`slice(start,end,type)` 取子串并保留 type；
- `File` 继承 `Blob`，补 `name` / `lastModified`；`stream()` 明确抛"暂不支持"。

### 3. `FormData`

`append` / `set` / `get` / `getAll` / `has` / `delete` / `forEach` / `entries` / `keys` /
`values` / `Symbol.iterator` 全部实现；`_encode()` 生成 multipart 文本与
`multipart/form-data; boundary=...`，文本字段和 `File`/`Blob` 都按 `Content-Disposition`
拼进去。`XMLHttpRequest.send(formData)` 检测 `_encode()`，自动补 `Content-Type` 后发送。

### 4. `FileReader` / Base64

- `readAsText` / `readAsDataURL` / `readAsArrayBuffer`，同步完成并派发
  `loadstart → load → loadend`；`on<type>` 与 `addEventListener` 都认。
- `btoa` / `atob` 补上，供 data URL、下载链接、图片预览使用；`btoa` 按 Latin-1 口径，
  非 ASCII 先经 `utf8Encode` 再转字节串。

### 验收

`tests\data_api.html`：**29 项断言 0 失败**（`build\_s28_data.png` 900×1050）：

- UTF-8 `A中` 编码 4 字节、`E4B8AD` 还原"中"、往返；
- Blob text/size/type/slice、File 继承/name/lastModified；
- FormData append/get/getAll/has/set 去重/delete、编码含字段名与值、boundary 头；
- FileReader text/onload/onloadend/data URL、btoa/atob 往返；
- XHR 发送 FormData：status 200、服务端收到 `mini-ele` 字段与 multipart boundary。

回归：Vue 10/10（`_s28_vue_full.png`）、React 11/11（`_s28_react.png`）；后台
`_s28_admin.png` 15 个 SVG、登录 `_s28_login.png` 5 个不变；`--selftest-dirty` 480 用例
0 不一致、`--selftest-js` **全部通过**；体积 10,598,414 → **10,610,190** 字节（+11,776，
67.9%）。

### 仍欠

- Blob 是"文本承载"的近似：真正的 JPEG/PNG 二进制经 `String()` 会丢字节，
  `arrayBuffer()` 也只是把文本重新编码；`<input type=file>` / 拖拽文件句柄未接；
- 没有 `URL.createObjectURL` / `revokeObjectURL`、`ReadableStream`、`Blob.stream`；
- FormData 只支持文本和文本文件，不做多段二进制、进度、`filename*` 编码；
- FileReader 同步完成，没有 `progress` / `abort` 的真实取消。

## 8.53 阶段17 第二十九片：`--base-url` 与真实登录链路

### 1. 为什么需要请求基准

页面一直用 `file:///.../dist/index.html` 打开，axios 的 `/login`、`/get-async-routes`
按浏览器规则会解析成 `file:///login`，永远到不了后端。这里加一个**只影响 fetch/XHR**
的请求基准，不动脚本/图片的本地加载：

- `page_options.request_base` 从 `--base-url` 传入，`page` 里保存并去掉尾斜杠；
- `host_net_fetch` 只把**站点根路径**（`url[0] == '/'` 且不是 `//`）拼到基准上，
  例如 `/login` → `http://127.0.0.1:8123/login`；
- `platform-config.json` 这种页面自身相对资源仍走 `file:///` 页面目录，避免把静态配置
  误发到 API 服务（实测这个先后顺序会把登录页整页打白）。

### 2. 真实登录验收

`tests\login_smoke.py`：备份 `dist/index.html` → 注入一次性 `keydown Enter`（登录页
`useEventListener(document, "keydown")` 本来就把 Enter 当提交）→ 起 `tests\xhr_server.py`
（`/login`、`/get-async-routes`、`/platform-config.json`、`/refresh-token` mock）→
跑 `mini-ele.exe --base-url http://127.0.0.1:8123 --hash "#/login" --settle 12000` →
恢复原文件。

结果 `build\_s29_login.png` 1280×800：登录页按 Enter 后 axios 的 XHR 请求 `/login`
成功，`initRouter()` 调 `/get-async-routes`，路由跳到欢迎页；截图是后台布局
（左侧菜单、顶部栏、欢迎文案），**15 个 SVG 0 失败**。这说明：
`form submit → axios → XHR → WinHTTP → mock 响应 → token/路由 → 欢迎页` 整条链路已通。

`tests\base_url_api.html`：**6 项断言 0 失败**（`build\_s29_base.png`）——XHR 根路径
`/xhr`、第二个根路径、fetch 根路径、路径落点、请求头透传。页面自身相对资源不受影响。

### 3. 仍欠

- 只有 mock 服务：真实后端的 CORS、cookie、鉴权头、错误码语义未验；
- 页面仍是 `file:///`，`location.origin` 不是 http，依赖 origin 的库仍会看到 `file://`；
- 远程图片（`https://avatars.githubusercontent.com/...`）仍不能加载；文件型
  `<img src="logo.svg">` 已由第三十片补上。

## 8.54 阶段17 第三十片：文件型 `<img src="*.svg">`

内联 `<svg>` 早就能画，但 `<img src="logo.svg">` 走的是 `render_image_load` 的
`stbi_load`，stb_image 不认 SVG，日志是 `unknown image type`，pure-admin 左上角 logo 一直缺。

### 1. 宿主入口

`svg_host.cpp` 新增 `extern "C" int mini_ele_svg_rasterize_file(path, max_w, max_h,
out_rgba, out_w, out_h)`：`nsvgParseFromFile` 读 viewBox，自然尺寸超过 512 时等比缩到
512 内，输出 RGBA8，由调用方 `free()`。`render_olive.c` 声明这个 C 入口。

### 2. 图片加载回退

`render_image_load` 先走 `stbi_load`；失败且扩展名是 `.svg` 时调上面的 C 入口，把返回的
RGBA 装进 `render_image_t`。`render_image_free` 的 `stbi_image_free` 就是 `free`，
不需要新释放路径。

### 验收

- `tests\svg_image.html`：2 项断言 0 失败（`build\_s30_svgimg.png` 500×300），
  `corpus/pure-admin-thin/dist/logo.svg` 以 64×64 绘制，日志无 `[image] 加载失败`；
- 后台 `build\_s30_admin.png` 1280×800：左上角蓝色水滴 logo 出现，15 个 SVG 图标不变；
- 体积 10,612,238 → **10,613,774** 字节（+1,536，15 MB 硬线的 67.9%）。

### 仍欠

- `data:image/...` 已由第三十一片补上；`https://...` 远程图片仍 `can't fopen`；
  SVG 里的渐变/clipPath/mask/文本仍不承诺。

## 8.55 阶段17 第三十一片：`data:image/...` 内存图片

`<img>` 的 data URI 不是路径，`stbi_load` 一律 `can't fopen`；pure-admin 欢迎页头像就是
`data:image/jpeg;base64,...`（实际字节是 WebP），一直缺。

### 1. 内存图片入口

- `render_image_load_memory(bytes, len, hint)`：先 `stbi_load_from_memory`；失败且
  hint 含 `svg` 或开头 600 字节出现 `<svg>` 时，走
  `mini_ele_svg_rasterize_memory`（nanosvg 单次解析，输出 RGBA8）。
- `svg_host.cpp` 新增上述 C 入口，和文件版一样限幅 512。

### 2. data URI 解码

`page_litehtml.cpp` 的 `image_from_url` 识别 `data:`：

- `;base64` 走标准 base64（32 位累加器，按 8 位吐出，不能拿 `unsigned char` 直接左移 6）；
- 非 base64 走 `%XX` 百分号解码；
- `images` 表仍按完整 data URL 作 key，`get_image_size` / `draw_image` 口径一致。

### 验收

- `tests\data_image.html`：data SVG（40×40 圆）与 data PNG（1×1 红）都以 48×48 绘制，
  2 项断言 0 失败（`build\_s31_dataimg.png` 500×300），日志无图片加载失败；
- 后台 `_s31_admin.png` 1280×800：15 个 SVG 图标不变；欢迎页头像（WebP 字节）仍失败；
- 登录 smoke 仍通过（`_s29_login.png` 被重写，15 SVG 0 失败）。
- 体积 10,613,774 → **10,619,406** 字节（+5,632，15 MB 硬线的 68.0%）。

### 仍欠

- data URI 里的 **WebP** 由第三十二片用 WIC 补上；`https://...` 远程图片也在该片接上。

## 8.56 阶段17 第三十二片：WIC 解码 WebP + 远程图片

欢迎页头像的 data URI 标签写 `image/jpeg`，实际字节是 `RIFF....WEBP`；stb_image 不认，
日志一直是"加载失败"。另外 3 张 `https://xiaoxian521.github.io/.../smile*.svg` 也一直
`can't fopen`。

### 1. WIC 兜底

新增 `src/image_win.c`（纯 C，自己隔离 windows.h/wincodec.h）：

- `mini_ele_wic_decode(bytes, len, &rgba, &w, &h)`：`CoCreateInstance(WICImagingFactory)`
  → `IWICStream::InitializeFromMemory` → `CreateDecoderFromStream` → `GetFrame(0)` →
  `CreateFormatConverter` 转 `GUID_WICPixelFormat32bppRGBA` → `CopyPixels`；
- `render_image_load_memory` 在 stb 失败、且不是 SVG 时调它；PNG/JPEG/WebP/GIF/BMP
  都走同一条内存入口；
- 链接 `windowscodecs ole32`，不引入新第三方库。

### 2. 远程图片

`image_from_url` 识别 `http://` / `https://`：`mini_ele_http_request` GET（5 秒超时）→
2xx 时把响应体交给 `render_image_load_memory`（SVG 自动走 nanosvg，WebP 走 WIC）→
`mini_ele_bytes_free`。失败只返回 nullptr，不影响布局。

### 验收

- `tests\webp_image.html`：远程 `gstatic.com/webp/gallery/1.webp` 96×96 绘制，2/0
  （`build\_s32_webp.png` 500×300）；
- `tests\remote_image.html`：远程 `smile1.svg` 96×96 绘制，2/0（`_s32_remoteimg.png`）；
- 后台 `_s32_remote.png` 1280×800：3 张远程 smile SVG 与 data URI 头像的加载失败日志
  全部消失，15 个 SVG 图标不变；
- data PNG/SVG、文件 SVG、登录 smoke 均回归通过；
- 体积 10,619,406 → **10,621,966** 字节（+2,560，15 MB 硬线的 68.0%）。

### 仍欠

- 远程图片**每张同步阻塞**，没有缓存/并发/重试；同一 URL 只靠 `images` 表去重；
- 没有 `Cookie` / `Referer` / 自定义请求头，防盗链图片会失败；
- WIC 依赖系统已装对应编解码器（WebP 在 Win10 1809+ 一般可用）。

## 8.57 阶段17 第三十三片：原生桥 `miniEle`

### 1. 出口

`js_dom.cpp` 新增 `js_mini_native`（全局 `__miniNative(method, a, b)`），JS shim
`install_web_api_shim` 把它包成带 Promise 的 `window.miniEle`：

```
miniEle.invoke(method, a, b) -> Promise
miniEle.openFile(defaultName) / saveFile(defaultName) / notify(title, body)
miniEle.openExternal(url)
miniEle.platform            // "windows"
miniEle.version             // "0.1.0"
```

`invoke` 用 `try { Promise.resolve(__miniNative(...)) } catch { Promise.reject(e) }`；
不认识的 method 抛 TypeError，由 Promise 变成 reject，不静默返回 undefined。

### 2. 系统实现

`src/native_win.c`（隔离 windows.h / commdlg.h / shellapi.h）：

- 文件对话框：`GetOpenFileNameW` / `GetSaveFileNameW`（`OFN_NOCHANGEDIR`，UTF-8 往返）；
- 通知：`tray_notify` → `Shell_NotifyIconW(NIM_MODIFY, NIF_INFO)`，托盘没起来返回 0；
- 打开外部：`ShellExecuteW(L"open", url)`；
- platform / version 常量。

### 验收

`tests\native_bridge.html`：10 项断言 0 失败（`build\_s33_native.png` 600×400），
含 `invoke('version')` resolve、未知方法 reject；`miniEle.platform === "windows"`。

体积 10,621,966 → **10,625,550** 字节（+3,584，15 MB 硬线的 68.0%）。

### 仍欠

- 文件对话框是**阻塞**的，打开期间 UI 不重绘；打开/保存只返回路径，不读文件内容；
- 通知依赖托盘已初始化；没有多窗口、窗口控制（最小化/最大化/置顶）、剪贴板、托盘菜单扩展；
- 只有 Windows 实现，没有 macOS/Linux 分支。

## 8.58 阶段17 第三十四片：Windows 便携包与 `--version`

### 1. 便携包

`tools\package.ps1`（PowerShell，`-SkipBuild` 可跳过构建）：

```
build\dist\mini-ele.exe
build\dist\index.html              # 默认页，双击 exe 即加载
build\dist\app\pure-admin\...      # pure-admin-thin dist 演示
build\dist\server\xhr_server.py    # mock 登录/路由服务
build\dist\README.txt / VERSION.txt
build\mini-ele-0.1.0-win64.zip
```

脚本先 `cmake --build`（cmake 从 PATH 找，找不到退到 `C:\Program Files\CMake\bin`；
MinGW 只从项目内 `codeblocks-...` 加 PATH，不依赖用户目录），再复制产物；打包前用
`--html index.html --dump smoke.png` 冒烟，失败即停；成功后 `Compress-Archive`。

### 2. `--version`

`main.c` 新增 `--version`，打印 `mini-ele 0.1.0`，与 `miniEle.version` 一致，
不初始化 SDL/窗口。

### 验收

- `build\dist\mini-ele.exe --version` → `mini-ele 0.1.0`；
- 包内 `app\pure-admin\index.html` 1280×800 后台布局、5 个登录页 SVG 0 失败；
- 包内 `server\xhr_server.py` + `--base-url` 登录页正常；
- 压缩包 `build\mini-ele-0.1.0-win64.zip` 5,058,809 字节（约 4.82 MB）；
- exe 10,624,526 字节（15 MB 硬线的 68.0%）。

### 仍欠

- 仍是**控制台子系统**，双击会带一个黑框；没有 `-mwindows`/WinMain 分支；
- 没有安装器、开始菜单/文件关联、代码签名、自动更新；
- 包里的 pure-admin 是**未 seed**版本，直接开 `#/welcome` 会回登录页，需 mock 或先 seed。

## 8.59 阶段17 第三十五片：Element Plus 卡片/输入框的实际页面修正

第三十四片打包后拿 pure-admin 真实页面复查，发现两个上游 litehtml 的洞：

1. `el-card` 是 `display:flex; flex-direction:column`，litehtml 对这个组合算不出自动高度，
   `.el-card`/`.el-card__body` 实测都是 `1046x0`，页面只剩 header 一行；
2. `el-input__wrapper`/`el-select__wrapper` 的边框是 `box-shadow: 0 0 0 1px ... inset`，
   litehtml 不画 inset 阴影，登录框/下拉框变成没有框的白块。

`page_litehtml.cpp` 的 `miniele-compat` 样式补三条：

```
.el-card{display:block!important}
.el-card__body{display:block!important;height:auto!important}
.el-input__wrapper,.el-select__wrapper,.el-textarea__inner{
  box-shadow:none!important;border:1px solid #dcdfe6!important}
```

只命中 Element Plus 的类名，不影响普通站点；卡片内部仍是块级布局，弹窗遮罩规则不变。

验收：

- `tests\element_card.html` 3/0：卡片自动高度、body 高度、输入框 1px 边框；
- `#/permission/page/index`（真实路由，不是 `#/permission/page`）1280×800：卡片、
  “当前角色：admin”、带边框下拉框都出现，18 个 SVG 0 失败；
- `#/error/404` 1280×800：404 文案、返回首页、异常菜单子项正常，17 个 SVG 0 失败；
- 登录 smoke 仍通过（15 SVG），登录页输入框现在有边框；
- 重打便携包 5,058,889 字节；exe 10,625,038 字节（68.0%）。

仍欠：`el-card` 只是块级降级，不是 flex 自动高度的通用修复；嵌套子菜单“按钮权限”
的缩进仍偏左（25px，预期 58px）；`getComputedStyle().borderTopStyle` 在 QuickJS
shim 里返回 `undefined`，测试只断言宽度。

## 8.60 阶段17 第三十六片：`<input type=file>` 与本地 object URL

### 1. 选择文件

`element_click` 检测 `input[type=file]`：先看测试钩子 `MINI_ELE_FILE_PICK`（避免
无头测试弹窗），否则调 `mini_ele_open_file_dialog`；选中后把绝对路径写到
`data-mini-file`，同步派发 `input` + `change`。Element Plus 的上传按钮就是
`input.click()`，所以它的 `on-change` 能收到。

### 2. files 与 File

`element_get_files` 读 `data-mini-file`，现场构造一个 File 对象：`name`（basename）、
`path`、`type`（按扩展名推 MIME）、`size`（`mini_ele_file_size` 读 Win32 文件属性）、
`lastModified`（恒 0）。不是真的 FileList，只满足 `length` / `[0]` / 字段读取。

### 3. object URL 与预览

`URL.createObjectURL(file)` 返回 `mini-file:///C:/...`（反斜杠转正斜杠），
`revokeObjectURL` 空操作。`resolve_url` 认这个前缀，还原成本地路径后走
`render_image_load`，所以 `.svg` / PNG / WebP 预览都能显示。

### 4. FileReader

`FileReader._read` 遇到 `blob.path` 时调 `__miniReadFile(path)` 拿 base64：
`readAsDataURL` 拼 `data:<type>;base64,...`；`readAsArrayBuffer` 用 `atob` 还原
`Uint8Array`；`readAsText` 走 `atob`（二进制文本不保证 UTF-8 解码）。

### 验收

`tests\file_input.html` 7/0：files 长度、文件名、MIME、大小、object URL 前缀、
预览 `img.src`、FileReader data URL；截图里 64×64 logo 正常显示。
原生桥 10/0、Element 卡片 3/0、登录 smoke 15 SVG 均无回归。
重打便携包 5,061,676 字节，包内登录页 5 SVG。

### 明确不做

- 不支持 `multiple`、`accept` 过滤、拖拽文件；
- 文件对话框仍是阻塞调用；
- **没有真正的二进制上传**：FormData 目前按文本拼 multipart，File 对象会被
  `String()` 成 `[object Object]`；上传文件要等下一片改二进制 body。











## 8.61 阶段17 第三十七片：二进制 multipart 上传

### 1. 问题

`FormData.append("file", input.files[0])` 之后 XHR POST，服务端收到的文件字节
必须与磁盘一致。第一版把文件内容直接塞进 JS 字符串，再交给 `JS_ToCString`：
PNG 开头 `89 50 4e 47` 变成 `c2 89 50 4e 47`，1270 字节的文件段涨到 1853。
`JS_ToCStringLen2(..., cesu8=true)` 也不行：CESU-8 仍是编码，BMP 字符照样按
UTF-8 规则展开，0x80–0xFF 还是两字节。

### 2. 做法：body 走 base64，C 侧解码

- `FormData._encode` 返回 `{ body: btoa(multipart), contentType, base64: true }`；
  `btoa` 把 0..255 的 code unit 编成 ASCII，JS 字符串这一层不再有二进制。
- `XMLHttpRequest.send` 把 `enc.base64` 透传给 `__miniRequest` 的第 6 个参数。
- `js_mini_request` 在 `body_base64` 时按 base64 解码成 `std::string`，再交给
  `net_fetch`；`net_fetch` 本来就按 `body_len` 发送，WinHTTP 能发 NUL 字节。
- `FormData._encode` 的文件分支读 `e.value.path`，用 `atob(__miniReadFile(path))`
  拿原始字节；`Content-Type` 仍按扩展名推。
- `js_to_string` 改成 `JS_ToCStringLen`（保留 NUL），普通 JSON body 不再被
  第一个 0 截断；二进制 body 不再走它。
- `fetch` 的 `init.body` 也识别 `_encode`：取 body/contentType/base64，缺
  Content-Type 时自动补，base64 解码后走同一 `net_fetch`。
- `<input multiple>` 走 `mini_ele_open_file_dialog_multi`（OFN_ALLOWMULTISELECT），
  目录 + 文件名拼成绝对路径、`\n` 分隔写回 `data-mini-file`；`files` 访问器按
  `\n` 切分逐个现造 File。测试钩子用 `|` 分隔多条路径。

### 3. 验收

- `tests\upload_server.py` 起 127.0.0.1:8124，`POST /upload` 保存原始 body，
  按 boundary 解析文件段长度，返回 `{"ok":true,"len":N,"fileLen":M}`。
- `tests\file_upload.html` 6/0：XHR + fetch 两条路径，HTTP 200、服务端收到、
  文件字节数一致。
- `tests\file_multiple.html` 5/0：`files.length`、两个文件名、两个 size、两个
  object URL 前缀。
- 用 `pure-admin-thin\dist\favicon.ico`（1270 字节）实测：multipart 文件段
  1270 字节，头 `89 50 4e 47`，与磁盘逐字节一致。
- 回归：file_input 7/0、Element 卡片 3/0、原生桥 10/0、登录 smoke 15 SVG、
  `#/permission/page/index` 18 SVG 0 失败。exe 10,636,814 字节（68.1%），
  便携包 5,064,598 字节。

### 4. 边界

- `fetch` 已接 `FormData._encode`（同步取字节 + Promise 包装），但没有流式上传；
- 没有上传进度事件（`xhr.upload.onprogress` 仍不触发）；
- `accept` 过滤、拖拽文件未接；
- 请求体上限沿用 `net_win` 的 8 MB 口径。
## 8.62 阶段17 第三十八片：双击启动不带控制台黑框

`mini-ele.exe` 是控制台子系统，从资源管理器双击会先弹一个黑框。`log_init_console`
里用 `GetConsoleProcessList` 判断：控制台里只有自己一个进程（`n <= 1`）就是
双击启动，`ShowWindow(GetConsoleWindow(), SW_HIDE)` 隐藏；从 PowerShell/cmd
启动时 `n >= 2`，保留控制台和 stdout。

验收：`& .\build\mini-ele.exe --version` 仍输出 `mini-ele 0.1.0`；双击隐藏
黑框这一步只做了代码路径判断，没有在桌面上做人工视觉复核（记录在此，未标为
已验证）。exe 10,636,814 字节（68.1%），便携包 5,064,761 字节。
## 8.63 阶段17 第三十九片：原生桥 readFile / saveFile 内容

### 1. 接口

```
miniEle.readFile(path)                -> Promise<base64>
miniEle.saveFile(defaultName, base64) -> Promise<path|null>   // 第二参数可选
```

- `readFile` 走 `mini_ele_file_request`，相对路径按页面目录解析，结果 base64；
  读不到 resolve `null`（不是空串，调用方能区分）。
- `saveFile` 先弹保存对话框，用户选完路径后若第二个参数非空才写盘；写失败
  resolve `null`。
- 不提供裸 `writeFile`：不经过保存对话框就让页面覆盖任意路径，等于开一个
  本地文件写入漏洞。

### 2. 系统实现

- `readFile` 复用 `do_file`（`_wfopen` + 二进制读）；
- `saveFile` 新增 `mini_ele_write_file`（`CreateFileW(CREATE_ALWAYS)` +
  `WriteFile`，UTF-8 路径转 UTF-16），只从保存对话框拿到路径后调用。

### 3. 验收

`tests\native_file.html` **3/0**：`readFile` 非 null、读回是 HTML、含页面标题。
exe 10,638,350 字节（68.1%），便携包 5,065,102 字节。

### 4. 边界

- `openFile` 仍只返回路径；内容要再调 `readFile`；
- `saveFile` 的写盘路径未在无头测试里点选（会弹对话框），只验证了 readFile；
- 没有目录选择、没有多文件保存。
## 8.64 阶段17 第四十片：`img.naturalWidth / naturalHeight / complete`

### 1. 出口

`Element.prototype` 新增三个只读访问器（`js_dom.cpp`）：

```
img.naturalWidth   // 原始像素宽；读不到 0
img.naturalHeight  // 原始像素高；读不到 0
img.complete       // 读到了才算 true
```

只认当前页面容器里已解码/可同步解码的图片：本地文件与 `data:` 当场解码并进缓存，
`http(s)` 只查已经加载过的缓存，不在属性读取里等网络。

### 2. 实现

- `page.h` 新增 `page_active_image_size(src, &w, &h)`；
- `page_litehtml.cpp` 的 `olive_container::intrinsic_size` 按 `resolve_url` 解析后查
  `images`，本地/data 图走 `image_from_url` 再按 `render_image_width/height` 回尺寸；
- `g_active_page` 在 `page_create` 选项落地后立刻登记（脚本执行前），`page_destroy` 清空；
- `js_dom` 的 getter 从 `src` 属性取原值交给页面层，不自己猜相对路径。

### 3. 验收

`tests\img_metrics.html` **7/0**：SVG 32×32、缺图 0/`complete=false`、
data URI 1×1；后台 `#/permission/page/index` 18 SVG 0 失败，登录 smoke 15 SVG。
exe 10,638,862 字节（68.1%），便携包 5,065,424 字节。

### 4. 边界

- `naturalWidth` 读的是图片文件本身的尺寸，不是布局后的 `img.width`；
- 远程图片若还没被布局加载过，第一次读返回 0（不同步等网络）；
- 没有 `onload/onerror` 事件；`Image()` 构造函数仍未提供。
## 8.65 阶段17 第四十一片：`new Image(w, h)`

### 1. 出口

全局 `Image` 构造函数，返回真正的 `<img>` 元素；前两个参数写 `width` / `height`
属性：

```
new Image() / new Image(w, h) -> HTMLImageElement
```

之前没有这个构造函数，后台里"上传前预览/预加载"的 `new Image()` 在第一行就
`ReferenceError`，整段回调不执行。

### 2. 实现

- `image_constructor` 复用 `document_create_element("img")`，走同一条元素包装路径；
- `width` / `height` 只写属性（跟浏览器构造函数的两个参数一致），布局仍由 CSS 决定；
- 在 `js_engine_create` 挂到全局对象，排在 `install_web_api_shim` 之前。

### 3. 验收

`tests\img_metrics.html` **8/0**（新增 `new Image(1,1)` + `tagName === "IMG"`）；
后台 `#/permission/page/index` 18 SVG，登录 smoke 15 SVG。
exe 10,639,886 字节（68.1%），便携包 5,065,912 字节。

### 4. 边界

- 没有 `onload/onerror` 事件：图片解码是同步的，事件暂不派发；
- `img.width/height` 仍不是布局值（只读属性会拿到属性字符串）；
- 不做 `Image.prototype` 定制。
## 8.66 阶段17 第四十二片：`img.onload / onerror` 与 `on<type>` 槽位

### 1. 出口

- `img.onload / img.onerror` 现在会被事件派发调用；`addEventListener` 仍照旧；
- 所有元素原型上的 `on<type>` 槽位（onclick / oninput / onload…）都走同一条：
  派发时先跑 `addEventListener` 监听器，再跑当前节点的 `on<type>` 属性；
- `img.src` 写入时同步判定：本地文件/data URI 解得出尺寸派 `load`，非 http(s)
  且解不出派 `error`；http(s) 不在属性写入里等网络，也不贸然报 error。

### 2. 实现

- `dispatch_event` 的节点循环不再"没有 listeners 就跳过"，每个节点都取
  `on<type>` 属性，是函数就 `JS_Call`，异常按监听器同口径打印；
- `element_set_reflected_attr` 的 `src` 分支查 `page_active_image_size` 后派发。

### 3. 验收

`tests\img_metrics.html` **11/0**：`onload` 触发、触发后 `naturalWidth=32`、
缺图 `onerror` 触发；后台 `#/permission/page/index` 18 SVG，登录 smoke 15 SVG。
exe 10,640,910 字节（68.1%），便携包 5,066,980 字节。

### 4. 边界

- `onload` 是**同步**派发（本地图当场解码），不是浏览器那种下一个 task；
- 远程图第一次读 `naturalWidth` 仍是 0，`load` 事件也不会补派；
- 同时注册 `addEventListener('load')` 与 `onload` 会各调一次（浏览器同语义）。
## 8.67 阶段17 第四十三片：`navigator.clipboard`（纯文本）

### 1. 出口

```
navigator.clipboard.writeText(text) -> Promise<boolean>
navigator.clipboard.readText()       -> Promise<string>
```

后台的"复制到剪贴板"按钮普遍用这套；之前 `navigator.clipboard` 不存在，点复制
直接 TypeError。只做纯文本，不做 ClipboardItem / 图片 / 富文本。

### 2. 实现

- `native_win.c`：`mini_ele_clipboard_set`（`OpenClipboard` + `EmptyClipboard` +
  `SetClipboardData(CF_UNICODETEXT)`，UTF-8 ↔ UTF-16）、`mini_ele_clipboard_get`
  （`GetClipboardData(CF_UNICODETEXT)` 拷回 UTF-8）；
- `js_dom.cpp`：`__miniClipboard(op, arg)` 同步出口；JS shim 包成 Promise，
  `write` 返回布尔、`read` 返回字符串（读不到空串）；
- 不经过 SDL 剪贴板，避免和主窗口/系统抢锁。

### 3. 验收

`tests\clipboard.html` **4/0**：存在性、`writeText` resolve true、`readText` 回读一致、
恢复测试前的剪贴板文本。exe 10,642,958 字节（68.1%），便携包 5,067,888 字节。

### 4. 边界

- 只支持纯文本；`writeText` 失败 resolve `false`，不是 reject；
- 没有权限提示；同一进程/页面可直接读写；
- 测试会临时覆盖剪贴板，结束时恢复原文本（原内容是图片等非文本格式时，恢复会丢格式）。
## 8.68 阶段17 第四十四片：`<input type=file accept>` 对话框过滤

### 1. 出口

- `input.accept` 有值时，原生打开对话框按它设 `OPENFILENAMEW.lpstrFilter`；
  第一组是"可选"，第二个"所有文件"兜底；返回路径语义不变；
- `multiple` 的多选对话框走同一套过滤；
- `accept` 为空时回退 `所有文件 /*.*`，和旧入口一致；
- `miniEle.openFile/saveFile` 仍走无 accept 的旧入口，不传页面属性。

### 2. 实现

- `native_win.c` 新增 `build_accept_filter`：
  - `image/*`、`video/*`、`audio/*`、`text/*` 展开常见扩展名；
  - `text/plain -> *.txt`、`text/csv -> *.csv`、`application/json -> *.json`、
    `application/pdf -> *.pdf`、`application/zip -> *.zip`、`image/svg+xml -> *.svg`；
  - `.png` / `image/png` / `application/pdf` 取扩展名；`*.png` 原样保留；
  - `wseg` 按 `'\0'` 拼多段，避免段间被覆盖；
- `element_click` 读 `input.accept`，单选/多选分别调
  `mini_ele_open_file_dialog_accept` / `mini_ele_open_file_dialog_multi_accept`；
- 测试钩子 `MINI_ELE_FILE_PICK` 优先，不弹对话框，不影响过滤串单测。

### 3. 验收

- `tests\accept_filter.c` 8/0：`image/*,.pdf,application/pdf,text/plain,image/png`、
  空 accept、`.svg, image/webp`、`audio/*` 的过滤串；不弹任何窗口；
- `tests\file_input.html` 用 `MINI_ELE_FILE_PICK` 回归 **7/0**（文件名/MIME/大小/预览/data URL）；
- exe 10,647,566 字节（68.1%），便携包 5,070,309 字节。

### 4. 边界

- 只影响对话框展示的过滤器，不校验用户最终选择的文件；
- 没做无头点选真实对话框的视觉复核；过滤串由纯函数单测覆盖；
- `accept` 的子类型通配（如 `image/*`）只能列常见扩展名，冷门格式仍需"所有文件"。
## 8.69 阶段17 第四十五片：把文件拖到上传区

### 1. 出口

- 窗口收到 `SDL_EVENT_DROP_FILE` 后，先按落点命中页面：
  - 落点是 `<input type=file>` 本身 → 直接把路径写进 `data-mini-file`；
  - 落点在 class 含 `upload` / `dropzone` / `dragger` / `file-drop` 的容器里 →
    在这个容器子树里找 `input[type=file]`；
  - 找到就补 `input` + `change`，`input.files` 照旧按路径现造 File；
- 落点不是上传区时，保留原行为：HTML 文件开新标签；
- 拖入不会自动弹原生文件对话框，直接使用拖进来的路径。

### 2. 实现

- `js_dom.cpp` 新增 `js_drop_file`：不是直接写文件，只是把 path 挂到 input 上，
  再走现有 `files`/`FileReader` 路径；目标 search 只下探子树 + 认上传容器祖先，
  避免"拖到窗口任意处就选中第一个隐藏 input"；
- `page_litehtml.cpp` 新增 `page_drop_file`：先走一次 `page_mouse_move` 拿到和鼠标
  完全同口径的 `over_node`，再交给 `js_drop_file`，最后 `rebuild_if_dirty`；
- `main.c` 的 drop 事件存了 `drop.x/drop.y`，按 HiDPI 换算到帧缓冲坐标；
  `--test-drop` 在 `--dump` 路径也会把文件喂给 `page_drop_file(1,1)`，便于无头验收。

### 3. 验收

`tests\file_drop.html` **1/1**：dropzone 里收到 `logo.svg`，显示
`image/svg+xml / 706`。`file_input.html` 7/0、`img_metrics.html` 11/0 无回归。
exe 10,651,150 字节（68.2%），便携包 5,073,547 字节。

### 4. 边界

- 只处理单文件；SDL 一次给一条 `SDL_EVENT_DROP_FILE`，多文件拖入没合并；
- 没有 `dragenter/dragover/dragleave/drop` 这一套 DOM 事件，也没有拖拽高亮；
- 上传容器靠 class 名识别；自定义 class 的容器拖不进去，会回退"HTML 开新标签"；
- 真机从资源管理器拖拽未做桌面视觉复核，`--test-drop` 覆盖的是事件到上传控件的链路。
## 8.70 阶段17 第四十六片：`document.execCommand('copy')`

### 1. 出口

- `document.execCommand('copy')` 复制**页面选区**文本到剪贴板，成功返回 `true`；
- 没有选区返回 `false`，不回退到复制整页；
- 其他命令（`cut` / `paste` / `bold`…）返回 `false`，不假装支持。

### 2. 实现

- `js_selection_text` 取页面 Selection 的纯文本（与 `getSelection().toString()` 同源）；
- 交给 `mini_ele_clipboard_set`（Win32 `CF_UNICODETEXT`）；
- 注册在 `document.execCommand`，位于 `document` 方法表里。

### 3. 验收

`tests\execcommand.html` **4/0**：函数存在、`copy` 返回 true、剪贴板含选中文本、
恢复原剪贴板。exe 10,651,662 字节（68.2%），便携包 5,074,380 字节。

### 4. 边界

- 只做页面选区，不做输入框内部选区复制（输入框选区仍可 Ctrl+C）；
- 不改 `contenteditable` 的富文本剪贴板，只写纯文本；
- `cut` / `paste` 没实现。
## 8.71 阶段17 第四十七片：`xhr.upload` 进度事件

### 1. 出口

- `XMLHttpRequest.send` 会按顺序触发 `upload` 的 `loadstart` → `progress` →
  `load` → `loadend`（失败时 `loadstart` → `error` → `loadend`）；
- `progress` 的 `lengthComputable = true`，`loaded == total`；
- 同时支持 `xhr.upload.onprogress` 与 `xhr.upload.addEventListener('progress', fn)`，
  也支持 `onloadstart/onload/onerror/onloadend` 属性。

### 2. 实现

- `upload` 对象补 `_emit`：属性处理器 + `upload:<type>` 监听列表；
- 宿主网络层是同步请求，没有真实字节流，因此 `progress` 只在请求完成后发一次
  100%；总数取请求体的字符长度。

### 3. 验收

`tests\file_upload.html` **9/0**：原 6 项 + `progress` 触发、`loaded > 0`、
`upload.onload` 触发。exe 10,652,686 字节（68.2%），便携包 5,074,633 字节。

### 4. 边界

- 不是流式进度：不会出现 0%…50%…100% 的多次回调，只有完成时一次 100%；
- `loaded/total` 是字符数，不是严格字节数；对进度条百分比没有影响；
- 同步请求期间 UI 仍然阻塞，进度事件只能在请求结束后补发。
## 8.72 阶段17 第四十八片：原生桥窗口控制

### 1. 出口

`miniEle` 新增 13 个窗口方法，全部是 Promise：

- `windowMinimize()` / `windowMaximize()` / `windowRestore()` / `windowFocus()`
- `windowFullscreen(true|false)` / `windowClose()`
- `windowSetSize(w,h)` / `windowSetPosition(x,y)` / `windowSetTitle(title)`
- `windowIsMaximized()` / `windowIsFullscreen()`
- `windowWidth()` / `windowHeight()`

也可以直接 `miniEle.invoke('window.maximize')`。

### 2. 实现

- `SDL_Window` 只在 `main.c`，新增 `bridge_window_op`；
- `native_win.c` 只保存函数指针并转发，不依赖 SDL；
- `js_mini_native` 解析 `window.*` 子命令；`--dump` 没有窗口时回调为空，
  所有操作返回 `false` / `0`，不抛错；
- `close` 推 `SDL_EVENT_QUIT`，走现有退到托盘/退出流程。

### 3. 验收

- `tests\window_bridge.c` **7/0**：无回调返回 0、minimize 转发、setSize 两个整数、
  setTitle 文本、NULL 文本、回调次数、卸载回调；
- `tests\window_api.html` 5/0（离屏）：13 个方法存在、isMaximized 返回布尔、
  width/height 返回数字；
- 实窗验证：`windowSetTitle` 后主窗口标题为 `MiniEle window-live`，
  `windowMaximize` 后 `IsZoomed(hwnd)=True`。

exe 10,656,270 字节（68.2%），便携包 5,076,108 字节。

### 4. 边界

- 页面初始化脚本在 `page_create` 阶段执行，此时窗口还没创建，窗口方法返回 false；
  用户交互/定时器里调用正常。这是启动期的已知顺序限制；
- 不做多窗口（没有 `window.open` 的独立 SDL 窗口）、不做置顶/透明度/边框样式；
- `windowClose` 是推退出事件，和点窗口关闭按钮同一路径；托盘驻留逻辑不变。
## 8.73 阶段17 第四十九片：多窗口（一窗一进程）

### 1. 出口

- `window.open(url[, name[, features]])`：打开一个子窗口；成功返回 `null`，
  空串 / `about:blank` / `#...` 直接返回 `null` 且不拉起进程；
- `features` 支持 `"520x360"` 或 `"width=520,height=360"`，缺省 800×600；
- `miniEle.openWindow(url, w, h)` 是同一个出口的 Promise 版本，resolve `true/false`；
- 一个父页面最多拉 8 扇子窗，超过返回 false。

### 2. 实现

- `main.c` 仍是单窗口主循环；子窗口由 `mini_ele_spawn_window` 用
  `CreateProcessW` 拉起同一个 exe（`--html url --width w --height h`）；
- 每扇子窗有独立的 `page_t` / JS 上下文 / 渲染器 / 进程，互不共享内存；
- `native_win.c` 构造命令行时拒绝含 `"` 的 URL，尺寸夹在 200×150..4096×4096；
- `window.open` 注册在 global 上；`miniEle.openWindow` 走 `window.open` 桥。

### 3. 验收

- `tests\window_bridge.c` **10/0**：命令预览、`--html`/尺寸、引号拒绝；
- `tests\window_open.html` **5/0**：两个出口存在，空/about:blank/hash 都返回 null 不拉进程；
- 实窗验证：父页面调用 `openWindow` 后枚举到两个可见窗口，标题分别为
  `MiniEle parent window` 与 `MiniEle child window`，PID 不同。

exe 10,658,830 字节（68.2%），便携包 5,077,473 字节。

### 4. 边界

- 不是单进程多窗口：子窗是独立进程，不共享 localStorage/sessionStorage 的内存态
  （localStorage 仍落同一份库）；
- 没有 WindowProxy：`window.open` 返回 null，不能 `child.close()` / `postMessage` /
  读写子窗 document；
- 每个子进程会各注册一个托盘图标，托盘里可能出现多个 Mini-Ele 图标；
- `window.open('', name)` 这种"先开空白再 document.write"的用法不支持；
- 相对路径按子进程工作目录解析，页面里应传绝对路径或 http(s) URL。
## 8.74 阶段17 第五十片：便携包内置 demo 登录态

### 1. 动机

便携包里的 `app\pure-admin\index.html` 是纯静态 dist；没有登录态时直接开 `#/welcome`
会被路由守卫踢回登录页。分发对象双击/命令行打开应该先看到后台，而不是登录页。

### 2. 实现

- `tools/package.ps1` 在复制 `tests\corpus\pure-admin-thin\dist` 之后，只对
  `build\dist\app\pure-admin\index.html` 注入 `id="demo-seed"` 的 script：
  - 写 `document.cookie = "multiple-tabs=true; path=/"`；
  - 写 `localStorage["user-info"]`（admin / `*:*:*` / mock refreshToken / 2026-12-31）；
- 用 `[IO.File]::ReadAllText` + `UTF8Encoding($false)`，避免 BOM 破坏首个 script；
- 不改 corpus 源文件，seed 只存在于打包副本；重复打包时检测 `demo-seed` 不重复注入；
- README.txt 增加离线命令：`mini-ele.exe --html app\pure-admin\index.html --hash "#/welcome"`，
  并更新原生桥能力清单（readFile、窗口控制、window.open）。

### 3. 验收

- `package.ps1 -SkipBuild` 后 `build\dist\app\pure-admin\index.html` 第 15 行含 `demo-seed`；
- 无本地 mock 服务，直接
  `mini-ele.exe --html build\dist\app\pure-admin\index.html --hash "#/welcome"`，
  6 秒后导出 `_s50_pack_welcome.png`：后台框架、左侧菜单、欢迎页、右侧系统配置
  全部渲染，没有被踢回登录页；
- exe 10,658,830 字节（68.2%），便携包 5,077,737 字节。

### 4. 边界

- 这是 demo 便利性，不是真实鉴权：token 是 mock，真实后端仍会拒绝；
- 用户自己清 localStorage / 换 hash 到需要权限的页面，仍按应用自身守卫处理；
- 安装器、签名、文件关联仍未做。
## 8.75 阶段17 第五十一片：当前用户安装器与卸载

### 1. 出口

`tools\install.ps1`（也会复制进便携包根目录）：

- 默认把 `build\dist` 复制到 `%LOCALAPPDATA%\Programs\mini-ele`，不需要管理员；
- 创建开始菜单快捷方式 `mini-ele.lnk`，`-DesktopShortcut` 可再建桌面快捷方式；
- 写 `HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\mini-ele`：
  DisplayName / DisplayVersion / Publisher / InstallLocation / DisplayIcon /
  UninstallString / NoModify / NoRepair，设置 → 应用里可见；
- 生成安装目录里的 `uninstall.ps1`：删两个快捷方式、卸载注册项，再交给
  `%SystemRoot%\System32\cmd.exe` 延时 `rmdir /s /q` 删除目录；
- 不注册文件关联：不抢 `.html` 默认程序，也不改默认浏览器。

### 2. 参数

- `-Source`：安装源，缺省在项目里取 `build\dist`，在便携包里取脚本所在目录；
- `-InstallDir` / `-RegistryKeyName`：测试时可换目录和键名；
- `-DesktopShortcut` / `-NoShortcuts` / `-NoRegistry`；
- `-DryRun`：只打印计划，不写文件/注册表。

### 3. 验收

- `-DryRun` 输出安装源/目录/快捷方式/注册项/卸载脚本；
- 沙盒安装 `build\_install_test` + `mini-ele-test` 键：安装后 exe 存在、键存在，
  装好的 exe `--dump` 出 `_s51_install.png`（渲染自检页，900×700）；
- 执行生成的 `uninstall.ps1`：键与目录都消失（6 秒延时后 `dir=False`）；
- 真实用户目录安装：exe/开始菜单/桌面快捷方式/HKCU 键全部存在；
  读取 `.lnk` 参数为 `--html "<install>\index.html"`，工作目录为安装目录；
- 便携包解压形态：`build\dist\install.ps1 -DryRun` 的安装源自识别为 `build\dist`，
  沙盒安装/卸载后目录清理干净；
- 真实用户目录已卸载，快捷方式/注册项/安装目录全部清掉。

### 4. 虚拟桌面验收记录

- 用 `computer_use_tool plane="cu"` 尝试 `switch_desktop("pip")` 后截图；
- 通过开始菜单 `launch_app` 启动后，窗口出现（标题 mini-ele），没有额外黑框；
  但 `launch_app` 走 resolved_target 直启 exe，没把快捷方式的 `--html` 参数带上，
  所以页面显示内置"找不到 index.html"兜底页——这是 CU 启动方式的限制，不是安装器；
- 从 PowerShell `Start-Process` 启动 `.lnk` 时，窗口落在主桌面；切回 main 的授权
  超时，未取得主桌面截图；改用 Win32 `EnumWindows` 确认进程有可见窗口（标题 mini-ele）。

### 5. 边界

- 没有代码签名证书：exe/安装器都未签名，SmartScreen 仍可能提示；
- 不做自动更新、不做文件关联、不做服务/开机启动；
- 安装目录已存在时安装器会清空该目录（只限它自己的安装目录）；
- 卸载脚本用延时 `rmdir`，如果目录被占用会留下残目录。
## 8.76 阶段17 第五十二片：布局基线（flex/百分比/表格）

- 新增 `tests\layout_flex.html`：flex-column 卡片、flex-row、50% 宽度、表格 30/70 列、
  flex `gap`，共 14 个盒子读数；
- 新增 `--dump-text <id>`：离屏 `--dump` 前把指定元素文本打到 stdout，布局诊断页可自动读；
- 实测基线写在 `tests\layout_flex_baseline.md`，关键失败：
  flex 容器自身 0×0、column 子项多偏 12–13 px、body 高度不含 padding、`gap` 未生效；
  百分比宽度和表格列宽正常；
- 本片只记录，不改引擎。

### 边界

- `getBoundingClientRect` 当前取 `element::get_render_item()` 的首个 render item；
  匿名盒/多 render item 场景可能拿错盒子，这正是 flex 容器读 0 的原因之一。
## 8.77 阶段17 第五十三片：flex 容器、gap 与盒模型几何（2026-11-16）

### 1. 症状

`tests/layout_flex.html` 的 14 个读数里，三个 `display:flex` 容器
（`card` / `row` / `colgap`）的 `getBoundingClientRect()` 全是 0×0；
column 子项位置和高度都偏小；`gap:8px` 完全不生效。
`tests/element_card.html` 之前只能靠块级降级显示，卡片高度判断不可靠。

### 2. 根因

- `render_item_flex::init()` 覆盖了 `render_item_block::init()`，但没有调用
  `src_el()->add_render(shared_from_this())`。flex 容器元素 `m_renders` 为空，
  `element::get_render_item()` 返回 null，`host_elem_metric()` 直接 -1，JS 读 0。
- `render_item_flex::_render_content()` 只写 `m_pos.width`，自动高度时从不写
  `m_pos.height`，容器高度恒 0。
- litehtml 已经解析 `row-gap` / `column-gap`，但 `flex_line` / `flex_item` /
  `render_flex` 没有任何使用点。
- `host_elem_metric()` 把 `ri->pos()`（content-box）直接当成
  `getBoundingClientRect()` / `offsetWidth` 的返回值，带 padding 的盒子
  位置偏一个 padding、高度少一截。

### 3. 改动

- `deps/litehtml/src/render_flex.cpp`
  - `render_item_flex::init()` 末尾补 `add_render`；
  - 自动高度：row 取 `sum_cross_size`，column 取 `sum_main_size`；
  - 从 `css().get_row_gap()/get_column_gap()` 解析主轴/交叉轴 gap；
  - 主轴 gap 从可用空间扣掉，换行判断计入 gap，行间 cross gap 参与交叉轴定位。
- `deps/litehtml/include/litehtml/flex_line.h`
  - `main_gap` 字段与构造参数；
- `deps/litehtml/src/flex_line.cpp`
  - `init()` 扣除 `main_gap*(n-1)` 再分配，分配完补回 `main_size`；
  - `calculate_items_position()` 在子项之间累加 `main_gap`。
- `src/page_litehtml.cpp` 的 `host_elem_metric()`
  - `getBoundingClientRect` / `offsetLeft/Top` / `offsetWidth/Height` 改为
    border-box；
  - `clientWidth/Height` 改为 padding-box；
  - `scrollWidth/Height` 在 border/padding 基础上加溢出量。

### 4. 验收

- `tests/layout_flex.html`：`card 322×89`、`row 320×40`、`colgap 320×48`、
  `rowgap 320×28`；`gap1/gap2` 差 28；`rowgapA 60 + gap 8 + rowgapB 252 = 320`；`wrapgap` 4 项 3+1 换行，`wpD top=287`、容器 h=48；
- `tests/element_card.html` 3/0；`tests/query_geometry.html` 24/0
  （rect 与 offset 同步改成 border-box，G1 仍成立）；
- `tests/modern_api.html` 39/0；Vue 语料 10/0；React 语料 11/0；
- pure-admin `#/welcome`、`#/permission/page/index` 截图正常；
- exe 10,661,390 字节（约 67.8%），便携包 5,081,171 字节。

### 5. 边界

- `get_render_item()` 仍取首个 render item；匿名盒/一元素多 render item 的
  场景没有额外处理。
- `row-gap` 百分比在高度自动的 row 容器上按内容宽度解析，和浏览器
  "按高度解析、未定高时为 0" 不完全一致；常用像素值不受影响。
- `offsetTop` 仍跟随容器滚动变化（D1 已记录），这是本工程既有的口径差异，
  本次没有改。

## 8.78 阶段17 第五十三片续：img.width / img.height（2026-11-16）

### 1. 症状

`img.width` / `img.height` 不是访问器，`img.width = 48` 只是往 JS 对象上写一个
同名属性，既不反射到 HTML `width`/`height` 属性，也不触发重排；上传缩略图、
图片预览组件按 0×0 排版。

### 2. 改动

- `src/js_dom.cpp` 新增 `element_get_dimension()` / `element_set_dimension()`：
  - 读：`<img>` 有布局时返回 `offsetWidth/offsetHeight`（border-box），
    没有布局时回退到 `width`/`height` 属性；非 `<img>` 无属性时返回 `undefined`；
  - 写：把数字写进 `width`/`height` 属性，并 `mark_dirty()` 触发重排。
- `Element.prototype` 上注册 `width` / `height` 访问器。

### 3. 验收

- `tests/img_metrics.html`：17/0（新增 `img.width/height` 布局值、
  `new Image(120,60)`、写入反射属性 6 项）。
- `tests/img_wh.html`：6/0（写入 `width=64` / `height=32` 后
  `getBoundingClientRect` 为 64×32）。
- `tests/element_card.html` 3/0、`tests/query_geometry.html` 24/0、
  `tests/modern_api.html` 39/0。

### 4. 边界

- `img.width` 读的是 border-box 的 `offsetWidth`；浏览器对带 border/padding
  的图片通常也按渲染盒宽度读，视觉尺寸一致。
- 写成负数/非数字时只写属性字符串，litehtml 会按无效长度回退；没有做 JS 侧
  参数校验。

## 8.79 阶段17 第五十三片再续：flex 里的绝对定位子项（2026-11-16）

### 1. 症状

pure-admin 右侧设置面板 `pure-segmented` 高度 650px，把“主题色/导航模式/页签风格/
界面显示”全部推出视口，面板里只剩“整体风格”一行和一大片空白。

DOM 取证：

```text
div.pure-segmented        240×650
  div.pure-segmented-group 236×646
    div.pure-segmented-item-selected 59×646  position:absolute; height:100%
    label.pure-segmented-item        60×646
      div.pure-segmented-item-label  60×28
```

普通子项的 label 被 stretch 到 646，但它自己的内容只有 28。根因是选中滑块
`position:absolute; height:100%` 仍被当成 flex item 参与行交叉轴计算：它的
百分比高度先按容器高度解析成 646，行高随之变成 646，再反向 stretch 普通子项。

### 2. 改动

`deps/litehtml/src/render_flex.cpp`：

- `get_lines()` 和 `calc_intrinsic_size()` 跳过
  `position:absolute / fixed` 与 `display:none` 的子项，不再让它们参与主轴、
  交叉轴和固有尺寸；
- `_render_content()` 在容器最终高度确定后，单独布局绝对/固定子项：
  - 给子项一个 `height = 容器内容高度` 的百分比基准；
  - 用 `size_mode_content`，只提供基准，不用 exact-height 强设高度；
  - `height:100%` 解析成容器高，`height:auto` 仍按内容高度。

### 3. 验收

- 新增 `tests/flex_abs.html`：6/0
  - 容器高度不被绝对子项撑大；
  - 普通子项高度等于内容高度；
  - 普通子项仍被 stretch 到行高；
  - 绝对子项按内容高度解析 `height:100%`；
  - 分段控件只包住内容；
  - `height:auto` 的绝对子项不被拉满。
- pure-admin `#/welcome` 设置面板完整显示主题色、导航模式、页签风格、界面显示，
  23 个 SVG；`#/permission/page/index` 26 个 SVG。
- `tests/layout_flex.html` 读数与修复前一致；
- `tests/element_card.html` 3/0、`tests/query_geometry.html` 24/0、
  `tests/modern_api.html` 39/0。

### 4. 边界

- 绝对子项的 `left/top` 仍按静态位置/0 起点处理；`transform: translateX()` 未实现，
  所以 pure-admin 选中滑块横向位置不会跟着当前选项移动，但不会再撑高容器。
- 绝对子项的百分比高度以 flex 容器内容高度为基准；带 `top+bottom` 约束的场景
  还没有做拉伸求解。
- `display:none` 子项现在也被排除，不再产生 0 尺寸的 flex item。
- exe 10,661,390 字节（约 67.8%），便携包 5,081,171 字节。

## 8.80 阶段17 第五十四片：translate 子集与 offsetLeft/offsetParent（2026-11-16）

### 1. 症状

设置面板高度修好后，选中滑块仍被写在 `transform: translateX(1302px)`，停在
x=2324（视口外）；设置项本身都在，但选中态画到了屏幕右侧。

DOM 取证：

```text
div.right-panel                           x=1000 280×800
div.pure-segmented                        x=1020 202×32
div.pure-segmented-group                  x=1022 198×28
div.pure-segmented-item-selected          x=1022 66×28  transform:translateX(0px)
label.pure-segmented-item                 offsetLeft 0 / 66 / 132
```

两个独立根因：

1. `transform` 完全没有解析/绘制；
2. `offsetLeft` 返回了**文档坐标**。Element Plus 的 segmented 用
   `selected.offsetLeft` 算滑块位移，面板整体从 x=1280 滑到 x=1000 后，旧文档
   坐标 1302 被写进 `translateX`。

### 2. transform 子集

- `string_id.h` 增 `_transform_`；`css_properties.*` 增 `m_transform`，
  `compute()` 读原始字符串；
- `style.cpp::add_property()` 对 `_transform_` 用 `get_repr(value)` 保留原始值，
  不让通用解析器丢弃；
- `render_item.cpp` 的 `apply_translate_transform()` 在 `render_positioned()` 里、
  最终 `m_pos` 确定后调用：
  - 支持 `translate3d(x,y,z)`、`translateX()`、`translateY()`、`translate()`；
  - 支持 px 与 %（% 按元素自身 border-box 宽/高解析）；
  - 不支持 `scale/rotate/matrix/skew` 与 `em/rem/vw`；
  - 只作用于绝对/固定子项，普通流元素仍忽略。
- 视觉位移单独存 `m_transform_dx/dy`，不把 `offsetLeft/Top` 带偏。

### 3. offsetLeft / offsetTop / offsetParent

`page_litehtml.cpp` 增 `offset_parent_of()`：

- 最近的 `position != static` 祖先；
- 没有定位祖先时退到 body，或 `td/th/table`；
- `fixed` 元素与 body/html 自己返回 null（`offsetParent === null`）。

`host_elem_metric()`：

- `offsetLeft = 元素 border-left - offsetParent 外边框左`，
  `offsetTop` 同理；再减去元素自己的 `m_transform_dx/dy`；
- `getBoundingClientRect()` 改走 `js_metric_doc_left/top`（文档坐标，含 transform）。

`js_dom.*`：

- 新增 `js_host.offset_parent` 回调，`element.offsetParent` 走宿主；
- `getBoundingClientRect()` 用 `js_metric_doc_*`，不会被 offsetParent 相对坐标带偏。

### 4. 验收

- 新增 `tests/transform_translate.html`：11/0
  - `left/top` 基准；
  - `translateX(60px)`、`translateY(40px)`、`translateX(50%)`、`translate(-10px,20px)`；
  - `right + translateX(-50%)`；
  - 宽高不变；
  - `offsetLeft/Top` 相对定位父级且不含 transform；
  - `offsetParent` 是最近定位祖先；
  - class 里的 transform 也生效。
- `tests/query_geometry.html` 24/0；
- `tests/element_card.html` 3/0、`tests/flex_abs.html` 6/0、`tests/modern_api.html` 39/0；
- `tests/img_metrics.html` 17/0、`tests/img_wh.html` 6/0、`tests/native_bridge.html` 10/0、
  `tests/data_image.html` 2/0；canvas 页正常；
- `tests/layout_flex.html` 读数不变；
- pure-admin `#/welcome` 设置面板完整，选中滑块在“浅色”下，`selected` x=1022；
- Vue 10/0、React 11/0。

### 5. 边界

- transform 没有进入绘制矩阵：只做位置平移，`rotate/scale/matrix` 仍不支持；
- 普通流元素（非绝对/固定）上的 transform 仍忽略；
- `offsetLeft` 不含 transform，但 `getBoundingClientRect` 含，二者在 transform 元素上
  本来就不相等，和浏览器一致；
- `offsetParent` 对 `fixed`、body/html 返回 null；对 `td/th/table` 的特例只做了
  最近祖先回退，没有完整实现表格 offsetParent 链；
- exe 10,664,462 字节（约 67.8%），便携包 zip 5,082,544 字节。
## 8.81 表单选中态与 color-scheme（第五十五片，2026-11-16）

### 1. 起因

pure-admin 设置面板的“深色”点不动。之前已经用 `label.click()` 做主题切换诊断，
发现两个独立缺口：

- `input.checked` 是 `undefined`，`label.click()` 既不选中 radio，也不派发 `change`；
- 主题切到 `root=dark` 后，CSS 变量能换面板/侧栏背景，但欢迎页 `h1`、`body` 没有写
  `color`，在深色背景下仍是黑字。CSS 里 `html.dark{color-scheme:dark;...}` 没被解析，
  浏览器默认文字色（canvastext）不会跟着变。

### 2. `input.checked` / `defaultChecked`

`src/js_dom.cpp`：

- `Element.prototype.checked` 与 `defaultChecked` 访问器只对 `<input>` 返回布尔，
  其它元素返回 `undefined`；
- 读 `checked` 属性；写 `checked` 更新属性并 `mark_dirty`；
- radio 赋值时先清掉同 `name` 的其它 radio，再写当前项；
- 不派发 `change`（浏览器在属性赋值时也不派发），只有用户点击/标签激活才派发。

### 3. click 的默认动作

`default_click_action()` 在 `dispatch_js_event()` / `dispatch_event()` 的 click
派发末尾调用，且仅当事件没有被 `preventDefault()`：

- `input[type=checkbox]`：切换 `checked`，补 `input` 与 `change`；
- `input[type=radio]`：选中自己、清同组，补 `input` 与 `change`；
- `label`：把 click 转发给内部第一个 `input`，或 `for=` 指向的 input；
- 其余元素不做事。

这样 `input.click()`、`label.click()` 与真实鼠标点击走同一条路径，Element Plus /
Ant Design 的 segmented、switch、checkbox 组都能拿到 `change`。

### 4. `color-scheme`

litehtml：

- `string_id.h` 增 `_color_scheme_`；
- `style.cpp` 对 `_color_scheme_` 保留原始字符串；
- `css_properties.h/.cpp` 增 `m_color_scheme`，在 `compute()` 最前面读取；
- 若值包含 `dark`，默认文字色改为 `web_color(255,255,255)`，再让显式 `color`
  覆盖；没有 `color-scheme` 的页面仍是黑字。

浏览器口径是 `color-scheme` 改变 UA 默认色（canvastext），不是改 CSS 变量；这里只做
默认文字色，背景/边框默认色不跟着变。`light dark` 当前按“含 dark 即深色”处理，
不读系统偏好。

### 5. 验收

- `tests/label_activation.html` 10/0：初值、属性赋值切换/取消、radio 同组互斥、
  `label.click()`、`input.click()`、`change` 次数；
- `tests/color_scheme.html` 3/0：深色默认白字、body 继承、显式 color 不被覆盖；
- pure-admin `#/welcome`：点第二个 label 后 `root=dark`，
  `selected style=width:66px; transform:translateX(66px)`，`selected rect x=1088`，
  `body`/`h1` 计算色 `rgb(255,255,255)`，截图 `build/_s55_theme_dark3.png`；
- 回归：`transform_translate` 11/0、`query_geometry` 24/0、`element_card` 3/0、
  `flex_abs` 6/0、`modern_api` 39/0、`img_metrics` 17/0、`img_wh` 6/0、
  `native_bridge` 10/0、`data_image` 2/0、Vue 10/0、React 11/0。

### 6. 边界

- checked 以属性为唯一存储，没有 dirty checkedness / form reset / `indeterminate`；
- radio 按文档内 `name` 分组，未按 `<form>` 作用域；
- `color-scheme` 只影响默认文字色，不影响默认背景、边框、滚动条；
- pure-admin 的 `input.checked` 实测仍为 false（组件用模型/选中类驱动，不依赖原生
  checked）；这是组件实现差异，不是 checked 访问器失效，独立测试已覆盖原生路径；
- exe 10,669,070 字节（约 67.8%），便携包 zip 5,086,498 字节。

## 8.82 菜单选中态走 CSS 计算值（第五十六片，2026-11-16）

### 1. 起因

第五十五片修完深色默认文字色后，pure-admin 深色侧栏的“首页”仍然是浅蓝底
`rgb(236,245,255)`，文字却按深色主题变白，看起来像一块残留的浅色卡片。

### 2. 根因

`src/page_litehtml.cpp::compat_draw_menu_items()` 是给 `.el-menu-item` 的兜底绘制：
litehtml 对 `li/a` 菜单项不建绘制分支，所以桥层补一次背景和文字。这个兜底里写着：

```cpp
bg = active ? web_color(236, 245, 255, 255) : css.get_bg().m_color;
fg = active ? web_color(64, 158, 255, 255) : css.get_color();
```

`#ecf5ff` / `#409eff` 是浅色主题的选中色，硬编码后完全不跟 `html.dark` 的变量走。
`tests/css_variables.html` 已经证明 litehtml 能正确解析 `html.dark` 覆盖 `:root`
的变量，并在运行时切换 class 后重新取值，所以这段兜底已经没有存在理由。

### 3. 修法

- 背景只用 `css.get_bg().m_color`；alpha 为 0 时不填，直接露出侧栏背景；
- 文字只用 `css.get_color()`；选中态不再单独涂蓝；
- 不再按 `is-active` 分支选色。

浅色侧栏的选中项现在是透明底 + 主题蓝字/图标（侧栏本身白色）；深色侧栏是深色底 +
白字，和 Element Plus 的计算样式一致。

### 4. 验收

- `tests/css_variables.html` 6/0：
  - 初始 `:root` 浅色值；
  - 运行时给 `<html>` 加 `.dark` 后，`html.dark` 覆盖 `:root`；
  - body/子元素背景跟着变量更新；
  - 局部 `--accent: var(--fixed)` 覆盖；
  - 局部变量引用根变量后随主题更新。
- pure-admin `#/welcome`：
  - 浅色：`_s55_menu_light.png`，侧栏白、选中项透明、蓝字；
  - 深色：`_s55_menu_fix.png`，侧栏 `rgb(20,20,20)`、选中项同底色、白字；
  - 选中项计算 `bg=rgba(0,0,0,0) color=rgb(255,255,255)`。
- 回归：`label_activation` 10/0、`color_scheme` 3/0、`transform_translate` 11/0、
  `query_geometry` 24/0、`element_card` 3/0、`flex_abs` 6/0、`modern_api` 39/0、
  `img_metrics` 17/0、`img_wh` 6/0、`native_bridge` 10/0、`data_image` 2/0、
  Vue 10/0、React 11/0。
- exe 10,669,070 字节（约 67.8%）。

### 5. 边界

- 这次只去掉菜单项兜底里的硬编码色；兜底本身仍负责给 litehtml 不绘制的菜单项补
  背景/文字，不能整段删；
- 其它兜底路径（例如 SVG 图标）如果还有硬编码主题色，要按同一原则改成计算值；
- 选中态是否透明取决于 CSS 计算值，不再由桥层猜测。

## 8.83 根级 filter：grayscale / invert 子集（第五十七片，2026-11-16）

### 1. 起因

pure-admin 设置面板的“灰色模式”和“色弱模式”只是给 `<html>` 加
`html-grey` / `html-weakness`，对应 CSS 为 `filter: grayscale(100%)` 和
`filter: invert(80%)`。litehtml 既不解析也不执行 `filter`，所以开关只改 class，
画面完全不变。

### 2. 实现

- litehtml 新增 `string_id._filter_`、`css_properties.m_filter`，`style.cpp` 对
  `filter` 保留原始字符串，`css_properties::compute()` 读进 `m_filter`；
- `page_litehtml.cpp` 在页面内容全部画完后，从 `document::root()` 取 `filter`，
  对 `0xAABBGGRR` 像素做一次后处理：
  - `grayscale(t)`：按 `0.2126R + 0.7152G + 0.0722B` 求亮度，再按 `t` 混合；
  - `invert(t)`：每通道 `c += (255 - 2c) * t`；
- 只处理根级 filter；`grayscale` / `invert` 之外的函数（blur、brightness 等）不执行；
- 原生降级横幅在 filter 之后绘制，保持可读。

### 3. 验收

- `tests/filter.html` 3/0：
  - 初始根级 `filter` 为空；
  - 加 `grey` class 后 `getComputedStyle(root).filter === "grayscale(100%)"`；
  - 换成 `weakness` class 后为 `"invert(80%)"`；
- 像素取证：测试页红块 `#e53935` 灰化后为 `(93,93,93)`，绿块 `#43a047` 为
  `(134,134,134)`，白底保持 `(255,255,255)`；
- pure-admin 登录页和 `#/welcome` 加 `html-grey` 后整页灰化，
  `_s57_admin_grey.png` 中红色角标、蓝色主色都变灰；
- 回归 `css_variables` 6/0、`label_activation` 10/0、`color_scheme` 3/0、
  `transform_translate` 11/0、`query_geometry` 24/0、`element_card` 3/0、
  `flex_abs` 6/0、`modern_api` 39/0、`img_metrics` 17/0、`img_wh` 6/0、
  `native_bridge` 10/0、`data_image` 2/0、Vue 10/0、React 11/0；
- exe 10,672,142 字节（约 67.8%），便携包 zip 5,086,498 字节。

### 4. 边界

- 只支持根级 `grayscale` / `invert`；非根元素 filter、`blur()`、`brightness()`、
  `contrast()`、`saturate()`、`hue-rotate()`、`drop-shadow()` 未实现；
- filter 是**整页后处理**，不是 CSS 的离屏合成；根级语义正确，嵌套元素 filter
  不生效；
- 灰度/反色会同时作用于文字、图标、图片和光标；这是根级 filter 的预期行为；
- `filter: none` 与空字符串按无 filter 处理。

## 8.84 opacity 子集（第五十八片，2026-11-16）

### 1. 起因

后台页里 `opacity` 使用很密：禁用按钮、占位提示、遮罩层、淡化的标签都会写
`opacity: .5`。litehtml 原先既不解析也不绘制，所有带透明度的元素都按不透明画，
禁用态看起来仍然可点，遮罩层也会完全挡住下面的内容。

### 2. 实现

- litehtml 新增 `string_id._opacity_`、`css_properties.m_opacity_css/m_opacity/
  m_effective_opacity`，`style.cpp` 按无单位数值解析；
- `compute()` 读自己的 `opacity` 并夹到 `[0,1]`，再乘父元素的
  `m_effective_opacity`，得到**有效透明度**；
- 绘制时按有效透明度乘颜色 alpha：
  - `el_text.cpp` 的文字颜色；
  - `html_tag::draw_background()` 的纯色背景层、边框颜色；
- `background::draw_layer()` 增加 `opacity` 参数，只改纯色层 alpha，不改图片/
  渐变层；
- `getComputedStyle(el).opacity` 返回自己的 `opacity`（不是有效值），符合浏览器。

### 3. 验收

- `tests/css_opacity.html` 4/0：
  - `opacity:0.5` 读回 `"0.5"`；
  - 子元素自身 `opacity` 仍是 `"1"`；
  - 未声明时为 `"1"`；
  - `opacity:0` 读回 `"0"`；
- 像素取证 `_s58_opacity.png`：
  - 50% 红块在白底上为 `(255,128,128)`；
  - 100% 红块为 `(255,0,0)`；
  - `opacity:0` 的块完全不可见，露出白底；
  - 50% 父块内的 50% 蓝块叠成紫色，证明父子颜色都按有效透明度混合；
- 回归 `filter` 3/0、`css_variables` 6/0、`label_activation` 10/0、
  `color_scheme` 3/0、`transform_translate` 11/0、`query_geometry` 24/0、
  `element_card` 3/0、`flex_abs` 6/0、`modern_api` 39/0、`img_metrics` 17/0、
  `img_wh` 6/0、`native_bridge` 10/0、`data_image` 2/0、Vue 10/0、React 11/0；
- exe 10,672,654 字节（约 67.8%），便携包 zip 5,086,498 字节。

### 4. 边界

- 不是 CSS 的离屏组透明度：父子元素各自按有效透明度混合，**重叠子元素**的结果
  会和浏览器整组合成不同（例如父 50% 内再放一个不透明蓝块，浏览器是蓝 50% 叠白，
  这里是蓝 50% 叠在已半透明的父红上，偏紫）；
- `<img>`、内联 SVG 图标、canvas、菜单兜底绘制暂未乘有效透明度；文字/纯色背景/
  边框已覆盖；
- 不支持 `opacity` 过渡动画；只读当前值；
- 不支持 `opacity: inherit` 的显式继承语义（未声明按 1）。

## 8.85 opacity 覆盖图片 / SVG / canvas（第五十九片，2026-11-16）

### 1. 背景

8.84 只把 `opacity` 接到文字、纯色背景和边框。图片、背景图、内联 SVG 图标和
`<canvas>` 仍然按不透明绘制：后台里的禁用按钮图标、半透明头像、图表 canvas 都
不会跟着父元素变淡，和浏览器对不上。

### 2. 实现

- `background_layer` 增加 `float opacity`；`html_tag::draw_background()` 对所有
  background layer 写入 `m_css.get_effective_opacity()`，`el_image::draw()` 给
  自己构造的 layer 同样写入有效透明度；
- `document_container::draw_image()` 不动签名，容器从 `layer.opacity` 取值；
- `render_draw_image()` 增加 `opacity` 参数，在双线性插值后乘到 alpha；
- `render_blit_rgba()` 增加 `opacity` 参数，`<canvas>` 与内联 SVG 共用一个口径；
- 内联 SVG 光栅化出的 RGBA 不再逐像素改 alpha，而是在 blit 时乘 opacity，避免
  破坏 nanosvg 的缓存/共享像素；
- `compat_draw_menu_items()` 原先直接写 `0xFF......`，现在背景 alpha 用
  `bg.alpha × 有效透明度`，文字 alpha 用 `fg.alpha × 有效透明度`，菜单兜底不再
  绕过 opacity，也补上了 CSS 半透明背景。

### 3. 验收

- `tests/css_opacity_assets.html` 4/0：`<img>`、内联 SVG、`<canvas>`、背景图
  的 `getComputedStyle().opacity` 都是 `"0.5"`；
- 像素取证 `_s59_assets2.png` 四块都在白底上呈 `(241,155,153)`，即 `#e53935`
  50% 叠白；作为对照，8.84 的 100% 红块仍是 `(229,57,53)`；
- 回归 `css_opacity` 4/0、`filter` 3/0、`css_variables` 6/0、`label_activation` 10/0、
  `color_scheme` 3/0、`transform_translate` 11/0、`query_geometry` 24/0、
  `element_card` 3/0、`flex_abs` 6/0、`modern_api` 39/0、`img_metrics` 17/0、
  `img_wh` 6/0、`native_bridge` 10/0、`data_image` 2/0；
- Vue 语料 smoke 6/0、React 语料 smoke 11/0；pure-admin `#/welcome` 仍正常；
- exe 10,672,654 字节（约 67.8%），zip 5,086,606 字节。

### 4. 边界

- 仍是逐层 alpha 混合，不是离屏组透明度；父 50% 内重叠多个不透明子元素时，结果
  与浏览器整组合成不同；
- 只处理元素自身的有效透明度；`background-image` 的 `background-blend-mode`、
  多重背景层之间的混合未实现；
- SVG 图标受限于第二十六片的图标子集（path / viewBox / transform / currentColor），
  不做 filter/opacity 的 SVG 内部语义。

## 8.86 box-shadow 子集（第六十片，2026-11-16）

### 1. 背景

后台页大量用 `box-shadow` 表达卡片层次、tab 选中态和折叠按钮的边界。完全不识别时，
页面是“平的”；但第一版按整块圆角矩形填充，又会在透明元素上漏出灰色块：pure-admin
的激活 tab 与左下折叠按钮都变成了灰块。

### 2. 实现

- litehtml 只存原始字符串：`string_id` 增加 `_box_shadow_`，`css_properties` 增加
  `m_box_shadow` 与 getter/setter；`style.cpp` 用 `get_repr(value, 0, -1, true)`
  保留空格。普通 `get_repr(value)` 会把 `0 8px 12px rgba(...)` 拼成
  `08px12pxrgba(...)`，颜色和长度都会解析错；
- `document_container` 增加**非纯虚**的 `draw_box_shadow()` 默认 no-op，只有本容器
  覆盖，不影响其他容器；
- `html_tag::draw_background()` 在 inline 与普通两条分支、背景绘制之前调用，
  传入带 `border_box`、`opacity`、`border_radius` 的 `background_layer`；
- 页面解析第一条外阴影：`offset-x offset-y blur spread color`；支持三位/六位/八位
  hex、`rgb()/rgba()`、`black/white/transparent`；
- 只画盒子外侧环带：8 层同心带，每层用上下左右 4 条 `render_fill_rect`，按
  “外圈淡、内圈深”分配 alpha；blur 为 0 时单层，内边界为 0。这样不会把元素内部
  填满，透明 tab 不再漏灰；
- `inset`、多阴影、颜色为 `var(...)` / `currentColor` / 未知值时整条跳过；未知颜色
  绝不回退成黑色，否则会在后台页涂出灰块；
- 阴影 alpha 再乘 `layer.opacity`，与 8.84/8.85 的透明度口径一致；
- `getComputedStyle().boxShadow` 返回原始声明，`box-shadow` / `boxShadow` 两个名字
  都映射到同一属性。

### 3. 验收

- `tests/box_shadow.html` 4/0：外阴影、扩散阴影、`inset` 原值、`none` 原值；
- 像素取证 `_s60_shadow7.png`：外阴影近端 `(178,178,178)`，盒子内部仍为白色，
  扩散环蓝框 `(77,171,245)`；
- pure-admin `#/welcome`：激活 tab 恢复蓝字+蓝下划线，左下折叠按钮图标正常，
  灰块消失；`_s60_admin4.png` / `_s60_pack_admin.png`；
- 回归 `css_variables` 6/0、`filter` 3/0、`css_opacity` 4/0、`css_opacity_assets` 4/0、
  `label_activation` 10/0、`color_scheme` 3/0、`transform_translate` 11/0、
  `query_geometry` 24/0、`element_card` 3/0、`flex_abs` 6/0、`modern_api` 39/0、
  `img_wh` 6/0、`native_bridge` 10/0、`data_image` 2/0；
- Vue 语料 smoke 10/0、React 语料 smoke 11/0；
- exe 10,680,846 字节（约 67.9%），zip 5,090,216 字节，SHA256 前 16 位
  `9E7204090F176BBE`。

### 4. 边界

- 只取第一条外阴影；`inset`、多阴影、`var(...)`、`currentColor`、未知颜色全部跳过；
- 用 8 层直角环带近似 blur，不是高斯卷积；不跟随 `border-radius` 做圆角环带；
- 阴影只画在盒子外侧；半透明元素内部的阴影不绘制（这是避免整块灰的有意取舍）；
- 不支持 `text-shadow`，也不支持阴影作为独立合成层参与 z-order。
## 8.87 outline 子集（第六十一片，2026-11-16）

### 1. 背景

`outline` 不占布局，但它是表单聚焦、键盘导航和 `:focus-visible` 的主要视觉反馈。
组件库常用 `outline: none` 清掉默认框，再用 `outline: 2px solid ...` 或
`outline-offset` 画自定义聚焦环；不识别时这些状态完全不可见。

### 2. 实现

- litehtml 增加 `_outline_` / `_outline_offset_`，只保存原始字符串；
  `css_properties` 增加 `m_outline` / `m_outline_offset` 与 getter/setter；
  `style.cpp` 对两者走 raw 分支，`outline` 用 `get_repr(value, 0, -1, true)` 保留空格；
- `document_container` 增加非纯虚 `draw_outline()` 默认 no-op；
- `html_tag::draw_background()` 在边框之后调用，传入 `border_box`、`opacity`、
  `border_radius`；outline 仍只影响绘制，不改变盒模型；
- 页面解析宽度、`solid/dashed/dotted`、`rgb()/rgba()`/hex/`black/white/transparent`；
  `dashed`/`dotted` 当前按实线画，颜色未知（`var(...)`、`currentColor`）或 `none`/
  `hidden`/`auto` 整条跳过；
- `outline-offset` 只接受 px，支持负值（环带画进边框内侧）；宽度、偏移都按整数像素；
- alpha 乘 `layer.opacity`，与 opacity 口径一致；环带用上下左右 4 条 `render_fill_rect`，
  不跟随 `border-radius`；
- `getComputedStyle().outline` / `outlineOffset` 返回原始声明。

### 3. 验收

- `tests/outline.html` 4/0：3px 外轮廓、6px 偏移、`none`、`rgb()` 外轮廓；
- 像素取证 `_s61_outline2.png`：红环 `(229,57,53)`，偏移 6px，盒子内部仍为白色；
- pure-admin `#/welcome` 无多余轮廓、激活 tab/折叠按钮仍正常；`_s61_admin.png`；
- 回归 `css_variables` 6/0、`filter` 3/0、`css_opacity` 4/0、`css_opacity_assets` 4/0、
  `box_shadow` 4/0、`label_activation` 10/0、`color_scheme` 3/0、`transform_translate` 11/0、
  `query_geometry` 24/0、`element_card` 3/0、`flex_abs` 6/0、`modern_api` 39/0、
  `img_wh` 6/0、`native_bridge` 10/0、`data_image` 2/0；
- 便携包 `outline` 4/0；exe 10,686,478 字节（约 68.0%），zip 5,092,839 字节，
  SHA256 前 16 位 `8F2C172EE1798F2E`。

### 4. 边界

- 只处理块级/普通盒的 outline；行内盒（`display:inline` 的 `span`）不画 outline；
- `dashed` / `dotted` 近似成实线，不支持 `double`、`groove/ridge/inset/outset`；
- 不跟随圆角；`auto` / `-webkit-focus-ring-color` / `var(...)` 跳过；
- outline 不是离屏层，仍可能被后续绘制内容覆盖；z-order 未按浏览器完整分层。
## 8.88 object-fit 子集（第六十二片，2026-11-16）

### 1. 背景

后台页的头像、封面、缩略图常把 `<img>` 设成固定宽高，再用 `object-fit: cover` 保证
不拉伸。此前容器 `draw_image()` 一律把整张图填满内容盒，非等比图片会被压扁。

### 2. 实现

- `background_layer` 增加 `std::string object_fit`，默认空串，保持旧行为（fill）；
- litehtml 增加 `_object_fit_` 与 `m_object_fit`，`style.cpp` 走 raw 分支；
  `el_image` 构造 layer 时写入 `css().get_object_fit()`，背景图不受影响；
- 页面 `draw_image()` 读自然尺寸（`render_image_width/height`），按 CSS 规则算居中目标矩形：
  - `cover`：等比放大到覆盖内容盒，超出部分由 `clip_box` 裁掉；
  - `contain`：等比缩到内容盒内，留白由元素背景承担；
  - `none`：按自然像素居中，超出裁剪；
  - `scale-down`：图片比盒子小时按 `none`，否则按 `contain`；
  - 其他值 / 空串：旧的 fill；
- 目标矩形默认以内容盒中心对齐；`object-position` 在 8.89 补齐；
- 透明度仍走 `layer.opacity`，与 8.85 图片透明度口径一致。

### 3. 验收

- `tests/object_fit.html` 3/0：`fill` / `contain` / `cover` 的
  `getComputedStyle().objectFit` 原值；
- 像素取证 `_s62_fit.png`（40×20 红蓝图放进 120×40 盒）：
  - `fill` 左侧 `(229,57,53)`，铺满；
  - `contain` 左留白 `(255,255,255)`、图内红 `(229,57,53)`、右半蓝
    `(65,105,225)`、右留白 `(255,255,255)`；
  - `cover` 左侧 `(229,57,53)`，铺满并裁掉上下；
- pure-admin `#/welcome` 头像/布局无回归；`_s62_admin.png`；
- 回归 `css_variables` 6/0、`filter` 3/0、`css_opacity` 4/0、`css_opacity_assets` 4/0、
  `box_shadow` 4/0、`outline` 4/0、`label_activation` 10/0、`color_scheme` 3/0、
  `transform_translate` 11/0、`query_geometry` 24/0、`element_card` 3/0、`flex_abs` 6/0、
  `modern_api` 39/0、`img_wh` 6/0、`native_bridge` 10/0、`data_image` 2/0；
- 便携包 `object-fit` 3/0；exe 10,688,526 字节（约 68.0%），zip 5,093,177 字节，
  SHA256 前 16 位 `AD5FB02FB25A6866`。

### 4. 边界

- 只支持内容盒居中，不支持 `object-position`（`top/left/百分比`）；
- 只作用于 `<img>`；`background-image`、`<canvas>`、内联 SVG 不走 `object-fit`；
- 图片仍按 `clip_box` 方形裁剪；`border-radius` 圆角裁剪在 8.90 补齐；
- `object-fit: cover` 的裁剪依赖容器裁剪栈，嵌套滚动/固定层未单独验证。
## 8.89 object-position 子集（第六十三片，2026-11-16）

### 1. 背景

`object-fit` 只做等比缩放，目标矩形固定在内容盒中心。后台页的封面、头像常用
`object-position: top` / `left center` / `50% 20%` 指定裁切重心，CSS 里写了但此前不生效。

### 2. 实现

- litehtml 增加 `_object_position_`、`background_layer::object_position`、`m_object_position`，
  `style.cpp` 的 raw 分支与 `get_repr` 保留空格条件都包含它，保持 `left top` 这类两值原文；
- `el_image` 把 `css().get_object_position()` 写入 layer，背景图不受影响；
- 页面 `draw_image()` 在 fit 算出 `dw/dh` 后解析 `object_position`：
  - 关键词 `left/right/center`、`top/bottom/center`，px、百分比；
  - 单值：`top/bottom` 只改 y，其余只改 x；另一轴保持居中；
  - 两值：若第一个是纵向关键词、第二个是横向关键词则交换，支持 `top left`；
  - 百分比按剩余空间 `(w-dw)` / `(h-dh)` 计算，px 直接作为左/上偏移；
  - 空串、未知关键词、`calc()`：保持居中；
- computed_style host、`kCssProps`（style camelCase）与 `k_computed_props`（getComputedStyle）
  三处映射都补齐，`getComputedStyle().objectPosition` 返回原值。

### 3. 验收

- `tests/object_position.html` 3/0：`left top`、`center center`、`right bottom`
  的 computed 原值；
- 像素取证 `_s63_pos.png`（40×20 红蓝图放进 120×80 盒，contain 后目标 120×60）：
  - `left top`：图片贴顶，下方 20px 白；
  - `center center`：上下各 10px 白；
  - `right bottom`：图片贴底，上方 20px 白；
- 同一页 CSS 规则（非 inline）探针 `A[left top] B[center center]`，确认 litehtml
  的样式表分支也装载；
- 回归 18 项全绿，Vue 语料 10/0、React 语料 11/0；
- 边界：仍只作用于 `<img>`；不按 `border-radius` 裁圆角；`calc()` 与多关键词混排
  不做完整语法解析，未知值回退居中。
## 8.90 图片圆角裁切（第六十四片，2026-11-16）

### 1. 背景

后台页头像、缩略图、封面常用 `border-radius: 50%` / `8px` 把 `<img>` 裁成圆形或圆角
矩形。litehtml 的 `background_layer` 已经带四角半径，但容器 `draw_image()` 只按
`clip_box` 方形裁剪，图片四角会盖住圆角，视觉上仍是方块。

### 2. 实现

- 渲染层新增 `render_draw_image_rounded(ctx, img, x, y, w, h, opacity,
  bx, by, bw, bh, corners)`：
  - 图片仍按 `x/y/w/h` 缩放并做双线性采样；
  - 用元素盒 `(bx,by,bw,bh)` + 四角半径构造 `rr_geom`，复用已有 `rr_coverage`
    的 4×4 超采样；
  - 只对 alpha 乘覆盖率，RGB 通道保持图片原色，避免直接把颜色通道重排；
  - `corners` 为空或全零时退化成旧的 `render_draw_image`；
- `page_litehtml::draw_image()` 调 `layer_corners(layer, cs)`，有半径就走圆角路径；
  圆角几何按 `layer.border_box` 算，图片 `contain` 留白时仍以盒子边缘为裁切边界；
- 未改 litehtml 的 `border-radius` 解析，沿用已有 `layer.border_radius`。

### 3. 验收

- `tests/rounded_image.html`：80×40 红蓝图，左 `50%` 椭圆、右 `8px` 圆角；
- 像素取证 `_s64_round_final.png`：
  - 左图角上 `(24,46)` / `(30,45)` 为白 `(255,255,255)`，中心左红 `(229,57,53)`、
    右蓝 `(65,105,225)`；
  - 右图角上 `(124,46)` / `(125,45)` 为白，中心左红、右蓝；
  - `(124,50)` 是 8px 圆角的抗锯齿边，出现 `(232,81,78)` 属正常部分覆盖；
- `object_fit` 3/0 不回归；18 项核心回归全绿；Vue 10/0、React 11/0；
- pure-admin `#/welcome` 头像/布局正常，`_s64_admin.png`。

### 4. 边界

- 只作用于 `<img>`；`background-image` 的圆角由背景绘制路径处理，canvas / 内联 SVG
  不走这条；
- 只按元素自身 `border-radius` 裁，不处理父容器 `overflow:hidden` + 圆角对任意子内容的
  通用圆角裁剪（`set_clip` 仍是矩形）；
- 半径按 CSS 规则在渲染层钳到半宽/半高；百分比半径由 litehtml 先算成像素；
- 圆角边缘用 4×4 超采样，未做高斯羽化，极小半径（<1px）会退化为少量半透明像素。
## 8.91 通用圆角裁剪（第六十五片，2026-11-16）

### 1. 背景

第六十四片只解决了 `<img>` 自己的 `border-radius`。后台页更常见的是父容器
`overflow: hidden` + `border-radius`，里面放任意子内容（表格、列表、卡片、文字、图片、
canvas）。litehtml 的 `set_clip(pos, border_radiuses)` 已经把圆角参数传下来，但容器层
只用了 `pos` 做矩形裁剪，圆角部分被丢掉，子内容四角仍会盖住父容器的圆角。

### 2. 实现

- 裁剪栈从 `recti[]` 升级为 `clip_entry[]`：每层保存矩形 + 可选 `rr_geom`；
- 新增 `render_push_clip_rounded(ctx,x,y,w,h,corners)`：
  - 矩形仍与父级 `rect_intersect`，保证嵌套裁剪的矩形边界正确；
  - 圆角按本层原始盒子单独构造 `rr_geom`，不与父矩形做几何裁剪；
  - 四角全零时退化成普通 `render_push_clip`；
- `render_ctx` 增加 `rounded_depth`；`blend_px` 在写像素前逐层乘当前所有圆角层的
  `rr_coverage`，因此文字、图片、canvas、纯色块、渐变、阴影都走同一个掩码；
- 多层圆角逐层相乘：父 24px + 子 8px 同时生效；
- `set_clip` 把 `border_radiuses` 的 8 个分量转成 `render_corner[4]`，交给新接口；
  `del_clip` 仍只 `render_pop_clip`，由 `has_rr` 维护 `rounded_depth`。

### 3. 验收

- 新增 `tests/rounded_clip.html`，4 个容器：
  - 40px 圆角 + 图片；
  - 24px 圆角 + 红色子块；
  - 20px 圆角 + 长文字；
  - 父 24px + 子 8px 两层圆角 + 图片；
- JS 断言 8/0（4 个盒子几何 + 4 个 `overflow:hidden`）；
- 像素取证 `_s65_clip.png`：
  - 40px 容器角上 `(20,20)` / `(26,26)` 是页面灰 `(238,238,238)`，中心左红
    `(229,57,53)`、右蓝 `(65,105,225)`；
  - 24px 容器角上 `(20,158)` / `(26,164)` 是灰，中心红；
  - 20px 文字容器角上 `(20,296)` 灰、`(26,302)` 白，文字右端在容器边界截断；
  - 嵌套容器角上 `(20,394)` 灰、`(26,400)` 灰、`(45,416)` 是父蓝
    `(21,101,192)`、`(50,420)` 是子图红；
- 20 项回归全绿；Vue 10/0、React 11/0；pure-admin `#/welcome` 正常，
  `_s65_admin.png`。

### 4. 边界

- `overflow:hidden` 的圆角裁切只在渲染层做掩码，不改变 litehtml 的布局/滚动条计算；
- 只支持单层裁剪盒的四角半径；多层裁剪时每层各自独立求覆盖率再相乘，不做布尔几何合并；
- 圆角掩码是 4×4 超采样，没有高斯羽化；极小半径会有半透明边；
- `clip-path`、`mask`、圆角边框外侧的抗锯齿混色仍不在范围内。
## 8.92 文字样式（第六十六片，2026-11-16）

### 1. 背景

后台页大量使用 `letter-spacing` 做标题/标签的字距，用 `text-shadow` 做轻量强调。
litehtml 原本既不解析这两个属性，也没有把字距传给文本测量/绘制；文字宽度和绘制
位置会与浏览器不一致，卡片标题、徽标、按钮文字容易溢出或错位。

### 2. 实现

- litehtml 新增 `_text_shadow_`、`_letter_spacing_`：
  - `css_properties` 增加 `m_text_shadow` / `m_css_letter_spacing` 与
    `get_text_shadow()` / `get_letter_spacing()`；
  - `style.cpp` 把 `text-shadow` 放 raw 分支并保留空格，`letter-spacing` 走长度分支；
- `document_container` 新增两个有默认实现的虚函数：
  - `text_width_with_letter_spacing()` 默认退回 `text_width`；
  - `draw_text_with_style()` 默认退回 `draw_text`；
- `el_text` 从父元素取字距，测量和绘制都带 `spacing`；
- `render_olive` 的 `text_advance` 对每个字形（含缺失字形）推进
  `advance + spacing`，新增 `render_text_width_spacing` /
  `render_draw_text_spaced`；
- `page_litehtml` 实现 `draw_text_with_style`：先按 `text-shadow` 画阴影，再画正文；
  - 只取第一条阴影，支持 `x y blur color`、颜色前置、`#rgb/#rrggbb/#rrggbbaa`、
    `rgb()/rgba()`、`black/white/transparent/currentColor`；
  - 无 `blur` 时按 `(x+dx, baseline+dy)` 画一次；
  - 有 `blur` 时用 9 点近似：中心权重 110/255、外圈 35/255，半径 `blur*0.5`；
- computed host、`kCssProps`、`k_computed_props` 补 `text-shadow` / `letter-spacing`。

### 3. 验收

- 新增 `tests/text_style.html`：normal / 4px / -1px 三档字距、硬阴影
  `3px 3px 0 #e53935`、软阴影 `0 2px 4px rgba(0,0,0,0.35)`；
- JS 6/0：三行文字宽度 `113 / 145 / 105`，computed 字距
  `normal / 4px / -1px`，阴影字符串保留原始写法；
- 截图 `_s66_text.png` 可见字距差异、红硬阴影、软阴影；
- 21 项回归全绿。

### 4. 边界

- 只取第一条 `text-shadow`；多阴影、`none` 之外的值不承诺；
- `blur` 是 9 点近似，不是高斯卷积；阴影不单独乘父级 `opacity`；
- `letter-spacing` 宽度包含最后一个字符后的 spacing；`%` / `normal` 只做了
  回退，未做完整百分比解析；
- 文字阴影与文字共用同一裁剪栈，圆角父容器会一起裁。

## 8.93 表格 fixed 布局（第六十七片，2026-11-16）

### 1. 背景

Element Plus 的 `el-table` 默认 `table-layout: fixed`，Ant Design 的表头也依赖固定
列宽。litehtml 原来只做 auto 布局：指定 80px 的列会被最长内容撑到 166px，表头和
数据列错位，横向滚动/省略号都算不准。首次把 `table-layout` 放进关键字分支时还触发
`[page] HTML 解析异常：map::at`，定位到关键字解析内部映射没有该属性，改为按原始
字符串读，不再走关键字白名单。

### 2. 实现

- litehtml 新增 `_table_layout_` 与 `m_table_layout`、`is_table_layout_fixed()`；
- `style.cpp` 把 `table-layout` 放 raw 分支，`css_properties.cpp` 读取原字符串；
- `table_grid::calc_table_width(..., bool fixed_layout, ...)` 增加 fixed 分支：
  - 仅当 `table-layout: fixed`、表宽明确且不是 auto 时启用；
  - 有指定宽度的列按 `calc_percent(table_w)` 取宽；auto 列均分剩余宽度；
  - 全是指定列且有余量时按现有宽度比例分配，零宽列均分；
  - 取整误差补到最后一列，保证列宽总和正好等于表宽；
  - `min_table_width = max_table_width = table_w`，内容最小宽度不参与；
- `render_table.cpp` 四处 `calc_table_width` 调用都传 `is_table_layout_fixed()`；
- computed host、`kCssProps`、`k_computed_props` 补 `table-layout` / `tableLayout`。

### 3. 验收

- 新增 `tests/table_fixed.html`：300px 表、三列 80 / auto / 120、长文本列；
- JS 5/0：`table=300 cols=80/102/120`，auto 列 102（边框/取整，容差 ±3），
  computed `tableLayout=fixed`；
- `_s67_table.png` 可见 80px 列被内容截断而不是撑宽；
- Vue 3 + Element Plus 语料 `#/users` 50 行表格、React 18 + Ant Design 8 行表格
  均正常渲染，smoke 10/0 / 11/0；
- 22 项回归全绿。

### 4. 边界

- `table-layout: fixed` 只在表宽明确时生效；`width:auto` 仍按 auto 布局；
- 列宽只看第一行 / `<col>` 的宽度，`colspan` 的跨列宽度不重新分摊；
- 单元格内容超过列宽时按 `overflow` 规则截断或换行，不再反向撑列；
- 不实现 `border-collapse` 下的列宽补偿，边框宽度按现有 `calc_table_width` 口径。

## 8.94 遗留边界收口（第六十八片，2026-11-16）

### 1. `color-scheme` 跟随系统

- `document_container` 新增 `is_dark_mode()` 默认实现，页面层用
  `SDL_GetSystemTheme()` 返回 Windows 当前明暗；
- `css_properties` 遇到 `color-scheme: light dark` 时向容器询问，系统深色才把默认
  文字改成白色；`light` 仍保持黑色；
- computed host 与 JS 映射补 `color-scheme` / `colorScheme`；
- 新增 `tests/color_scheme_light_dark.html` 3/0；既有 `color_scheme` 3/0 不回归。

### 2. 嵌套 `filter`

- 原来只对根 `<html>` 做灰度/反色后处理；现在遍历整棵元素树，收集所有带
  `filter` 的元素；
- 按 DOM 深度从深到浅处理，子元素先于父容器，嵌套 filter 按 CSS 组合生效；
- 每个元素按 `get_placement()` 的盒子矩形做灰度/反色，滚动时减去 `scroll_y`；
- 根级 `filter` 仍覆盖整页；新增 `tests/filter_nested.html` 3/0，像素取证
  `_s68_filter.png`：灰化子块为灰、反色 80% 子块为青、普通子块仍红。

### 3. 非定位元素 `transform: translate`

- 原来只在 `render_positioned` 里应用 translate，静态流元素完全不生效；
- `render_item::render` 在正常流布局结束后也应用 translate，`offsetLeft/Top`
  仍取未平移的布局位置；
- 百分比按元素 border-box 计算：`content_width()` / `content_height()`，不再把
  margin 算进百分比基准；
- 子元素 `m_pos` 是相对父级的，父级平移后由 `get_placement()` 自然传导，不再手动
  平移子树，避免文字走两倍距离；
- computed `transform` 从恒 `none` 改为可解析 translate 时返回
  `matrix(1, 0, 0, 1, dx, dy)`；
- 新增 `tests/transform_flow.html` 9/0：静态块 translateX/Y、百分比、子文字跟随、
  宽高不变、offsetLeft 不变、computed matrix；既有 `transform_translate` 11/0 不回归。

### 4. 边界

- `filter` 仍只支持 `grayscale()` / `invert()`，且按元素矩形后处理；元素矩形外的
  溢出内容、与兄弟元素重叠的区域可能被多滤一次，不做离屏组；
- `blur()`、`sepia()`、`brightness()`、`drop-shadow()` 等未实现；
- `transform` 仍只支持 translate 子集；`rotate/scale/skew`、transform-origin、
  3D 透视未实现；computed matrix 只反映 translate；
- `color-scheme` 只影响默认文字/背景色，不实现 `prefers-color-scheme` 媒体查询，
  组件库的 `.dark` 类切换仍是主要路径。

## 8.95 WebAssembly 宿主（阶段19，2026-11-16）

### 1. 运行时与构建

- 选 **WAMR 2.4.5**（`deps/wamr`，tag `WAMR-2.4.5`，提交 `25bd7eb6`），
  Apache-2.0 WITH LLVM-exception；只开解释器 + `FAST_INTERP`（阶段20 另开
  `REF_TYPES`，阶段21 再默认开 SIMD/GC，见 §8.97）；不开 AOT/JIT/WASI/多模块/共享内存/线程。
- `cmake/wamr/CMakeLists.txt` 手工组装源清单，不 `include(runtime_lib.cmake)`：
  Windows 分支会 `enable_language(ASM_MASM)`，MinGW 没有 `ml64`。
- MinGW 下 WAMR 的 `__try/__except` 硬件边界检查不可用，改为
  `WAMR_DISABLE_HW_BOUND_CHECK=1` + `WAMR_DISABLE_STACK_HW_BOUND_CHECK=1`；
  `invokeNative_mingw_x64.s` 必须显式进源清单，否则链接缺 `invokeNative`。
- 单模块构建会把多页 linear memory 压成“一个大页”，`max_page_count` 锁成 1，
  `Memory.grow` 永远 -1。构建期读取 `wasm_loader.c`，把压缩分支的
  `#if WASM_ENABLE_MULTI_MODULE == 0` 改成
  `#if ... && !defined(WAMR_DISABLE_MEMORY_SQUASH)`，写到
  `build/cmake/wamr/wasm_loader_patched.c`；vendored 源码保持干净。
- `wasm_runtime_instantiate` 的 app heap 必须传 0：传 256 KB 时 WAMR 会把 host heap
  拼进 linear memory，导出内存凭空多 4 页。

### 2. JS 绑定

- `src/wasm_host.cpp` 是唯一 WAMR/QuickJS 交界 TU；`js_dom` 只拿
  `wasm_host_create` / `wasm_host_destroy` / `wasm_install_webassembly`。
- 导入函数在 `wasm_runtime_load` **之前**预扫描 wasm 二进制：读 type 节与 import 节，
  把原始类型字节经 `valkind_from_byte` 转成 `wasm_valkind_t`，再
  `wasm_runtime_register_natives_raw`。顺序错了 WAMR 会先 link 失败；
  用普通 `register_natives` 配 raw 回调会把实参当指针，直接 SIGSEGV。
- raw trampoline 通过 `wasm_runtime_get_module_inst(exec_env)` 找到
  `instance_box`，再用 `wasm_runtime_get_function_attachment(exec_env)` 取
  `import_desc*`，最后查该实例的 JS 函数表；start 段执行时实例可能还没进反查表，
  用 `g_pending_instance` 兜底。
- 导出函数是 `JS_NewCFunctionData2`，data[0] 持有 Instance 对象；i32/i64/f32/f64
  双向转换，i64 走 BigInt；多返回值包成数组。
- 导出 Memory 是自建 JSClass：`memory_box` 缓存唯一 ArrayBuffer，`buffer` getter
  返回同一对象；`grow` 成功后 `JS_DetachArrayBuffer` 旧 buffer，下次 getter 重建
  `wasm_memory_get_base_address` 视图。`memory_box` 持有 Instance 对象引用，
  防止实例先被 finalizer 释放。
- 生命周期：`wasm_host_create` 首次调用执行 `wasm_runtime_init()`，进程内不
  `wasm_runtime_destroy()`，避免 JS finalizer 还在用模块堆时释放全局堆。

### 3. 验收

- `tests/wasm_host.html`：17 项断言全过（validate、Module exports/imports、
  add 正负值、buffer 同一对象、grow 旧页数、旧 buffer detach、grow 超上限 -1、
  导入函数、async compile/instantiate）。
- 独立 `build/_test_wasm.exe`：同步 + 异步 + 多内存模块；`async jobs=3`。
- `--selftest-ui` / `--selftest-tray` / `--selftest-js` / `--selftest-tabs` /
  `--selftest-dirty` 全通过；Vue/React/pure-admin 三页导出 PNG，exit 0。

### 4. 边界

- 阶段19 的导入边界已在 §8.96 扩展：阶段20 起 memory/table/global 导入可用，
  但 table 仍只收本模块函数索引，shared memory 仍拒绝。
- 不支持 WASI、共享内存/多模块/线程；阶段21 起 SIMD 与 GC 默认开启，边界见 §8.97。
- WAMR 的 native 注册表是进程级的，同一 `(module,name)` 只注册一次；
  不同模块用同名但不同签名的导入不在支持范围。

## 8.96 WebAssembly 扩展（阶段20，2026-11-16）

### 1. 非函数导入与独立对象

- WAMR 的 C API（`wasm_c_api.c::do_link`）不提供 memory/table 导入的通用链接，
  `check_linked_symbol` 对 global 又要求 `is_linked`。因此新增
  `cmake/wamr/wasm_host_access.c/.h` 作为**唯一**的 WAMR 私有结构访问层：
  `miniwasm_prepare_imports` 把非函数导入的 `module_name` 临时改成 `"env"`
  （built-in 模块名，table/memory 可直接过链接检查），函数导入保持原名；
  `miniwasm_set_import_global` 在 instantiate 前写 `is_linked` 与
  `global_data_linked`；`miniwasm_get_instance_table/global` 返回实例视图；
  `miniwasm_get_export_function_index` 按导出名反算函数索引。
- `wasm_host.cpp` 的导入预扫描现在解析 kind 0/1/2/3：函数、table（funcref，
  含 min/max）、memory（min/max，拒绝 shared/memory64）、global（valtype +
  mutability）。非函数导入不注册 native trampoline，只登记 `import_desc`。
- **独立 `WebAssembly.Memory`**：`calloc` 自己的后备存储，`buffer` getter 返回
  同一 ArrayBuffer，`grow` 扩页并更新 `buffer`；`shared: true` 明确拒绝
  （WAMR 未开 `SHARED_MEMORY`）。导入 memory 时 instantiate 后把 WAMR 导入
  memory 扩到 JS 页数，复制宿主初值，再重放模块主动 data segments，最后把
  `buffer` 指向 WAMR 线性内存；wasm 写回与 JS 读是同一块。因为 WAMR 在
  `instantiate` 内执行 start，宿主预填发生在 start 之后，start 函数读不到宿主
  预填值；导入 table 的宿主预填项同样不会搬进 WAMR table，只能在实例化后
  `set` 本实例导出函数。
- **独立 `WebAssembly.Table`**：JS 数组容器，`length/get/set/grow` 可用；
  `element` 只接受 `anyfunc`/`funcref`。导入 table 后绑定
  `WASMModuleInstance->tables[index]` 视图：`set` 只接受 null 或本实例导出函数
  包装，`get` 只反查本实例导出函数，非导出函数返回 null；bound 模式 `grow`
  暂不支持。非 GC 构建把函数索引写进 table；GC 构建（阶段21）table 元素是
  `wasm_func_obj_t` 指针，`get` 走 `wasm_func_obj_get_func_idx_bound`，
  `set` 走 `wasm_func_obj_new_with_typeidx`，函数索引→类型索引由预扫描器
  解析 import/function 节后保存，不能直接写整数索引。
- **独立 `WebAssembly.Global`**：`value: i32/i64/f32/f64` + `mutable`；未绑定
  时值存在 JS 侧，绑定导入 global 后 `data` 指向实例
  `global_data + data_offset`。instantiate 前先按初值写入，instantiate 后改成
  活引用，因此 JS 读写与 wasm `global.get/set` 看到同一块；导出 global 复用
  同一套 `global_box`。
- `module_imports_fn` 按 kind 输出 function/memory/table/global；
  `build_exports` 支持 function/memory/table/global，导出函数额外记
  `__wasm_func_index` 与包装表，供 table 绑定反查。
- **`instantiateStreaming`**：接受 `Response` 或已 fulfilled 的
  `Promise<Response>`，取 `arrayBuffer()` 后复用 `compile_bytes` +
  `instantiate_module`，返回 resolved `{module, instance}`；未结算或缺
  `arrayBuffer` 时返回 rejected Promise。`Response.arrayBuffer()` 在
  `js_dom.cpp` 用 `JS_NewArrayBufferCopy` 复制 body 字节。

### 2. QuickJS 访问器 ABI

- QuickJS 的 `JS_CFUNC_getter` 是 `(ctx, this_val)`，`JS_CFUNC_setter` 是
  `(ctx, this_val, val)`，不是通用 4 参 `JSCFunction`。阶段20 的
  `memory_buffer_get` / `table_length_get` / `global_value_get` /
  `global_value_set` 按真实签名声明，注册时用 `cfunc_cast` 转成
  `JSCFunction*`；此前用 4 参会在 setter 里读到垃圾 `argc`，表现为
  `standalone Global 写后读 = [unsupported type]` 与 global 写不同步。
- WAMR 的 `wasm_valkind_t`（`WASM_I32=0`）与 WAMR 私有 `VALUE_TYPE_I32=0x7f`
  是两套枚举，global 导入必须经 `wasm_type_from_value_kind` 映射，不能直接
  比较。
- `WASMGlobalImport.global_data_linked` 只做初值拷贝；真正活引用靠
  instantiate 后把 JS `global_box->data` 指向实例 global 数据区，不能只改
  导入描述。

### 3. 特性开关评估（按真实页面）

扫描 `tests/corpus/{vue-admin,react-admin,pure-admin-thin}/dist`：没有
`WebAssembly` 引用，也没有 `.wasm` 文件；`pure-admin-thin/node_modules` 里的
`@tailwindcss/oxide-wasm32-wasi` 是 Node 侧构建工具，不会被浏览器页面加载。
当前真实页面不需要 SIMD/ref types/GC/WASI。

| 特性 | 结论 | 证据与理由 |
| --- | --- | --- |
| reference types | **开** | `WAMR_BUILD_REF_TYPES=1`。exe 11,041,294 → 11,057,678（+16,384），`libwamr.a` 722,872 → 753,246；`wasm_host.html` 17/0、`wasm_host_ext.html` 31/0 全过。现代工具链的 `table.get/set` 能过校验；JS 侧仍不暴露 externref 值。 |
| SIMD | **开（阶段21）** | `WAMR_BUILD_SIMD=1` + `WASM_ENABLE_SIMDE=1`，Windows 下由 vendored SIMDe 提供实现。`tests/wasm_simd.html` 5 个模块 10/0：i32x4.add、v128.store/load、f32x4.add、i32x4.shl、i32x4.splat+add。详见 §8.97。 |
| GC | **开（阶段21）** | `WAMR_BUILD_GC=1` + `iwasm_gc.cmake` 的 GC 源与 `WASM_ENABLE_GC=1`；`tests/wasm_gc.html` 5/0（struct.new/get、struct.set/get、array.new/get、ref.i31/i31.get_s）。table 元素改成函数引用对象，host 已适配。详见 §8.97。 |
| WASI | **关** | 需要 `wasi_snapshot_preview1`、fd 表、preopen 与路径沙箱；页面没有 WASI 模块。开了要引入 `libc-wasi` 与宿主文件系统策略，收益为 0。 |
| JIT / Fast JIT | **关** | 没有真实热点模块，解释器已能跑验收页；Fast JIT 要额外代码生成与可执行内存，收益无法验证。LLVM JIT 需要 LLVM 依赖，和 15 MiB 便携包硬线冲突；只有出现真实热点再评估 Fast JIT。 |

### 4. 验收与边界

- `tests/wasm_host.html` 17/0（阶段19 无回归）；`tests/wasm_host_ext.html`
  31/0（独立 Memory/Table/Global、memory/global/table 导入、data 段重放、
  `call_indirect`、streaming）。阶段21 的 SIMD/GC 构建下这 48 项仍是 17/0、31/0；
  新增 `tests/wasm_simd.html` 10/0 与 `tests/wasm_gc.html` 5/0，见 §8.97。
- `--selftest-js` / `--selftest-tabs` / `--selftest-ui` 全通过；Vue、React
  导出 PNG 与阶段19 同 SHA；pure-admin 未预置登录态时落到登录页，exit 0。
- 仍不做：shared memory/Atomics、memory64、multi-memory、多模块、线程；
  bound table 的 `grow`；table 放任意 JS 函数；JS 侧 externref/v128 值；
  `instantiateStreaming` 不校验 MIME（宿主 `fetch` 是同步的，返回已
  fulfilled 的 Promise）。

## 8.97 WebAssembly SIMD 与 GC（阶段21，2026-11-17）

### 1. SIMD：Fast 解释器必须走 SIMDe

阶段20 只开 `WAMR_BUILD_SIMD=1` 时，`WebAssembly.validate` 能过、执行
`i32x4.add` 却报 `unsupported opcode`。根因不是 WAMR 没有 SIMD，而是 WAMR
Fast 解释器的 SIMD 整段由 `WASM_ENABLE_SIMDE` 控制；`runtime_lib.cmake` 只在
非 Windows 平台引入 SIMDe，Windows 会设 `WAMR_BUILD_SIMDE=0`。本工程又是
手工源清单，不会经过那段判断，所以宏一直没进 `wasm_interp_fast.c`。

本阶段按 **vendored** 方式引入 SIMDe v0.8.2：`deps/simde` 只保留
`simde/` 头文件目录、`COPYING`、`README.md`（8,577,938 字节、469 个文件），
删除 `.git`、测试与 CI。根 `CMakeLists.txt` 新增 `MINIELE_WAMR_SIMD`（默认
ON）；`cmake/wamr/CMakeLists.txt` 在开启时设 `WAMR_BUILD_SIMD=1`、把
`deps/simde` 加进 include 路径，并给 `wamr` target 加
`WASM_ENABLE_SIMDE=1`。

`tests/wasm_simd.html` 的 5 个模块由 `build/_make_simd_suite.py` 生成
（`build/wasm-test/simd_*.wasm`，页面内嵌 hex）：

| 模块 | 覆盖 | 期望 | 实测 |
| --- | --- | --- | --- |
| `simd_i32.wasm`（76 字节） | `i32x4.add + i32x4.extract_lane` | 7 | OK |
| `simd_mem.wasm`（72 字节） | `v128.store/load + extract_lane` | 3 | OK |
| `simd_f32.wasm`（76 字节） | `f32x4.add + extract_lane` | 5 | OK |
| `simd_shift.wasm`（60 字节） | `i32x4.shl + extract_lane` | 8 | OK |
| `simd_splat.wasm`（48 字节） | `i32x4.splat + add + extract_lane` | 10 | OK |

首版两个模块失败：`v128.store` 压栈顺序写反，报 `type mismatch: expect
v128 but got other`；`f32x4.extract_lane` 返回 f32 而函数结果声明成 i32，报
`expect i32 but got other`。修正压栈顺序、把函数结果类型改成 `0x7d` 后
**10/0 全过**。

### 2. GC：变量打开不等于宏进编译单元

`WAMR_BUILD_GC=1` 只是 CMake 变量；`wasm_loader.c` 真正看的是
`WASM_ENABLE_GC`。GC 分支的定义在
`deps/wamr/core/iwasm/common/gc/iwasm_gc.cmake`，本工程手工源清单没有
include 它，所以首轮只改 `WAMR_BUILD_GC` 时，loader 仍走
`WASM_ENABLE_GC == 0` 的 `flag != 0x60` 分支，加载 GC 模块报
`WAMR: WASM module load failed: invalid type flag`。

`cmake/wamr/CMakeLists.txt` 现在在 GC 开启时：
- `include(.../iwasm_gc.cmake)`；
- 把 `${IWASM_GC_SOURCE}` 追加进 `WAMR_SOURCES`；
- 给 WAMR 与宿主都加 `WASM_ENABLE_GC=1`。
`iwasm_gc.cmake` 的 `add_definitions` 只作用于 `cmake/wamr` 子目录，不会
自动传给根目标，所以根 `CMakeLists.txt` 又给 `mini-ele` 加了
`target_compile_definitions(mini-ele PRIVATE WASM_ENABLE_GC=1)`。这一步是
GC 真正生效的关键。

GC 模块用 `wasm-tools 1.263.0 parse` 生成：WABT 1.0.42 的
`wat2wasm --enable-gc` 仍报 `unexpected token "struct.new"`，不能用。
`build/wasm-test/gc.wat` 编成 `gc.wasm`（199 字节），`wasm-tools validate`
通过；导出四个函数：

| 导出 | 覆盖 | 期望 | 实测 |
| --- | --- | --- | --- |
| `struct_field` | `struct.new + struct.get` | 9 | OK |
| `struct_set_get` | `struct.set + struct.get` | 42 | OK |
| `array_get` | `array.new + array.get` | 5 | OK |
| `i31_get` | `ref.i31 + i31.get_s` | 42 | OK |

加上模块 `validate`，`tests/wasm_gc.html` 共 **5/0**。

### 3. 预扫描器与 GC table

`src/wasm_host.cpp` 的 `parse_import_section` 在 `wasm_runtime_load` 之前
预扫描 type/import 节。阶段20 只认 `0x60` 函数类型，GC 模块的 type 节含
`0x5f` struct、`0x5e` array，首次跑 GC 页直接 `CompileError: 不支持的
wasm 类型`。现在补了 `skip_sleb`、`skip_valtype`、`skip_storage_type`、
`skip_type_entry`，支持 `0x60` 函数、`0x5f` struct、`0x5e` array、`0x50`
sub、`0x4e` rec；类型数组与 `type_is_func` 保持索引对齐，非函数类型占位但
不能当导入函数类型，导入校验增加 `!type_is_func[typeidx]`。

GC 真正生效后，旧扩展页 `wasm_host_ext.html` 在 table 用例上报
`RuntimeError: Exception: uninitialized element`。根因是 GC 下
`WASMTableInstance.elems` 不再是函数索引 `uintptr_t`，而是
`void*` / `WASMFuncObjectRef` 指针；宿主按 `uintptr_t` 读，`table.get` 把
指针截成 32 位得到 0，`table.set` 又写回整数索引，`call_indirect` 再把整数
当对象指针解引用。现在 `table_get` 的 GC 分支按 `void**` 读元素，空指针给
`null`，非空用 `wasm_func_obj_get_func_idx_bound()` 取函数索引再映射 JS
包装；`table_set` 用 `wasm_func_obj_new_with_typeidx()` 创建函数引用，null
写 `nullptr`。为拿函数类型索引，预扫描器新增 `func_type_indices`：导入函数
按 import 顺序记 typeidx，函数节继续追加定义函数 typeidx；`module_box`
保存该数组，`table_set` 通过 owner instance 的
`module_box->func_type_indices[n]` 与 `box->env` 创建对象。

修完后 `wasm_host_ext.html` **31/0**、`wasm_gc.html` **5/0**、
`wasm_host.html` **17/0**。GC 下 `table.get(0)` 初始为 null、`answer`
可调用、`call_indirect` 空表正确 trap、`set(0, answer)` 后 `get` 同一包装、
`call_indirect` 返回 7。

### 4. 构建与体积

根 `CMakeLists.txt` 的 `MINIELE_WAMR_SIMD` / `MINIELE_WAMR_GC` 默认 ON；
`build.ps1` 也显式传 `-DMINIELE_WAMR_SIMD=ON -DMINIELE_WAMR_GC=ON`，旧缓存
重配后仍是开启状态。

| 构建 | exe 字节 | 说明 |
| --- | --- | --- |
| `build`（交付） | **11,193,870** | SIMD+GC，Release 构建后 `strip --strip-all`；`libwamr.a` 1,003,096 |
| `build_simd` | 15,444,209 | 仅 SIMD，未 strip |
| `build_gc` | 15,493,855 | 仅 GC，未 strip |
| `build_both` | 15,553,037 | SIMD+GC，未 strip |

`build_both` 的 15.55 MB 是**未 strip** 的对照构建；交付的 `build` 走
`strip --strip-all`，落到 11.19 MB（10.67 MiB），远低于 15 MiB
（15,728,640 字节）。便携包 `build/mini-ele-0.1.0-win64.zip` 5,335,312 字节，
`build/dist` 44 个文件 13,604,653 字节；包内 exe 与 `build` 同一 SHA256
`1BEC9E3C3DCAC90F00BFC28FF4B289B04D6DE25ACCB43E99CA89417C38F668EB`，
zip SHA256 `C16265C06934882697E0A20CCC6293C775F570F6335A3A013C75AA86BD0653BC`。

### 5. 验收

主构建 `build` 四页全过：SIMD **10/0**、GC **5/0**、旧 `wasm_host`
**17/0**、旧 `wasm_host_ext` **31/0**。从 `build/dist` 解出的 exe 再跑
SIMD **10/0**、GC **5/0**。`build_both` 同四页全过；`build_simd` / `build_gc`
各自的旧页也全过。

### 6. 边界

- SIMD 只验证 i32x4、v128 内存、f32x4、shift、splat 五类；relaxed SIMD、
  f64x2、i64x2、更多 lane 操作未逐条覆盖。
- GC 的 JS 边界只有数值导出；`struct` / `array` / `anyref` / `externref`
  不作为 JS 值暴露，`WebAssembly.Struct` 等构造器不存在。
- GC table 只处理本实例导出函数的引用对象；任意 JS 函数、跨实例函数引用、
  `table.grow` 的 GC 语义未做。
- WABT 1.0.42 不能生成该 GC 语法；测试模块依赖 `wasm-tools`，仓库只保留
  生成的 `gc.wasm` hex 与测试页，不把 `wasm-tools` 作为运行时依赖。
- JIT/AOT、WASI、shared memory/Atomics、memory64、multi-memory、多模块、
  线程仍关闭。
## 8.98 文件下载（阶段22 第一片，2026-11-17）

Electron 差距清单第①组里先做边界最清楚的一块：**文件下载闭环**。它不依赖
Node/npm，也不改 Chromium 架构；只把“页面拿到一个 URL，用户选位置，字节流
落盘，失败有明确错误”这条链补齐。

### 1. JS 合同

```js
miniEle.download(url, defaultName) -> Promise<string|null>
```

- `url` 支持 `http(s)://`、`file:///`、盘符绝对路径，以及按页面目录解析的相对路径。
- `defaultName` 可选；为空时按 `Content-Disposition` 的 `filename` / `filename*`，
  再退到 URL 最后一段，最后退 `download.bin`。
- 用户取消保存对话框 → resolve `null`；网络/落盘失败 → reject `TypeError`
  （消息带 `HTTP 404`、WinHTTP 阶段或写文件错误码）。
- `miniEle.download` 走 `invoke('download', url, name)`，和其它原生桥方法一样
  是 Promise 外形；C 侧仍是同步调用，所以下载期间页面/窗口会冻结。

标准 `<a download>` 走捕获阶段的 document 监听器：

```html
<a href="http://127.0.0.1:8765/plain.bin" download="anchor.bin">下载</a>
```

监听器用 `closest('a[download]')` 找到锚点，`preventDefault()` 后把
`href` 用 URL shim 折成绝对地址，再调用 `miniEle.download`。完成/失败会派发
`miniele-download` CustomEvent，`detail` 为 `{ok, path}` 或 `{ok:false, error}`。
这只覆盖“有 `download` 属性”的锚点；普通链接仍不做页面内导航（外壳没有
浏览器式导航栈，这是既有边界）。

### 2. 原生层

`src/net_win.h` 新增：

```c
int mini_ele_http_download(const char *url, const char *base_dir,
                           const char *default_name, int timeout_ms,
                           char *out_path, int out_cap,
                           char *err, int errcap);
```

返回值：成功 `0`、用户取消 `1`、失败 `-1`；`out_path` 是用户最终选定的
绝对路径（UTF-8）。`src/net_win.cpp` 的 `do_http_download`：

1. `WinHttpCrackUrl` 解析，只接受 http(s)；其它输入走本地文件分支。
2. `WinHttpOpen` 优先 `WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY`（跟系统代理），
   失败再退回 `DEFAULT_PROXY`；连接、建请求、`REDIRECT_POLICY_ALWAYS` 跟随
   301/302，然后 `SendRequest` + `ReceiveResponse`。
3. 状态码非 2xx 直接失败，不创建目标文件；错误写成 `下载：HTTP 404`。
4. 用 `WINHTTP_QUERY_CUSTOM` 查 `Content-Disposition`，解析
   `filename*=UTF-8''…`（百分号解码）和普通 `filename="…"`；文件名去路径、
   去 `?#`、替换 Windows 非法字符、限 120 字符。
5. 保存对话框用已有的 `mini_ele_open_file_dialog(1, name, …)`；选完才
   `CreateFileW(CREATE_ALWAYS)`。按 64 KiB 块 `WinHttpReadData` → `WriteFile`，
   累计超过 **512 MB** 失败；任何读/写失败都会关闭句柄并 `DeleteFileW`，
   不把半截文件留在用户目录。
6. 本地文件分支按 `base_dir` 解析（`file:///`、盘符绝对、`/` 相对页面目录），
   选完位置后 `CopyFileW`，不把整个文件读进内存。

`page_dir_of(g_engine)` 提供相对路径的 base；`miniEle.download` 的 C 分支在
`js_mini_native` 里，和 `openFile` / `saveFile` 共用同一个原生桥入口。

### 3. 验收钩子与测试

保存对话框不能无头点击，因此原生层认一个**只给自动化用**的环境变量：

```
MINIELE_TEST_DOWNLOAD_DIR=<绝对目录>
```

设置后跳过保存对话框，直接把文件写进该目录；页面脚本无法设置进程环境变量，
所以这不是暴露给页面的任意写文件接口。没有该变量时仍然必须走对话框。

`tests/download.html` + `tests/download_server.py` 覆盖 9 项：

| 用例 | 断言 |
| --- | --- |
| `plain` | 1 MiB `/plain.bin` 落到 `plain-test.bin` |
| `header-name` | `Content-Disposition: filename="server-name-2026.bin"` 生效 |
| `header-star` | `filename*=UTF-8''server%2Dstar.bin` 百分号解码成 `server-star.bin` |
| `local-copy` | 相对路径本地文件复制为 `local-copy.py` |
| `big-stream` | **12 MiB** `/big.bin` 完整落盘，证明不复用 fetch 的 8 MB 上限 |
| `missing-404` | 404 reject，且不创建目标文件 |
| `redirect` | 302 跟随到 `/plain.bin`，落成 `redirect.bin` |
| `anchor-download` | `<a download>` 点击后收到 `miniele-download`，落成 `anchor.bin` |
| `summary` | 8 pass / 0 fail |

结果 **9/0**。外部复验：`plain-test.bin`、`redirect.bin`、`anchor.bin` 三个
1 MiB 文件的 SHA256 都是 `06B7BBFB7824AA03382051691630EB26DE85102D1B08A81E907EC0744CD8A286`；
`big-stream.bin` 为 12,582,912 字节，SHA256
`4A7408B8D9DD729EF04313A3E45321163531DB58E903FF3EA6C8E970C7EA173A`。
`build/dist` 内的 exe 复跑同一页也是 **9/0**。

### 4. 这一片修掉的两个真 bug

- `Content-Disposition` 两个分支的关键字长度都算错：普通 `filename=` 按 8 个字符偏移
  （实际 9 个，文件名变成 `=_server-name-2026.bin_`），`filename*=` 又按 9 个字符偏移
  （实际 10 个，扩展参数整个读不到、回落到 URL 最后一段 `named-star.bin`）。分别改
  成 `+9` / `+10`，两条都有独立用例兜住。
- `element.click()` 合成的事件对象是裸 `JS_NewObject`，只有 `type/bubbles/
  cancelable/button/detail`，没有 `preventDefault` / `stopPropagation`。页面
  监听器一调 `preventDefault()` 就 `TypeError: not a function`，`<a download>`
  拦截因此抛错。改成复用 `new_event_object(...)`，合成 click 和真实鼠标事件
  一样带取消方法。这个修复对既有“脚本点击”语义也是补齐，不只是为下载页。

### 5. 体积与回归

| 项 | 值 |
| --- | --- |
| `build/mini-ele.exe` | **11,212,302** 字节（+18,432） |
| exe SHA256 | `6EA704316A456B9906F3660536B92BCC6FAC6DA89CC0BDF6F719E4950D645765` |
| `build/mini-ele-0.1.0-win64.zip` | 5,344,640 字节 |
| zip SHA256 | `B054748D3269A58DAC1907E1501A5BB89EB47A5A26BDB71440184173832CC04B` |
| `build/dist` | 44 文件 13,623,094 字节 |

四页 WASM 无回归：SIMD 10/0、GC 5/0、`wasm_host` 17/0、`wasm_host_ext` 31/0；
`--selftest-ui` 全部通过。`element.click()` 的事件对象改动也由下载页的
`anchor-download` 用例直接覆盖。

### 6. 边界

- 同步下载：下载期间 UI 阻塞，没有进度条、没有取消按钮、没有断点续传；
  大文件/慢网下体验仍是“点了等”。进度/取消属于下一片。
- 512 MB 上限是防无限写盘的硬闸，不是浏览器级配额；真实超大文件需要
  分片/续传，不在本片。
- 只处理 http(s) 与本地文件；`data:`、`blob:`、FTP 不支持。
- 不带 Cookie/登录态/CORS 语义；需要登录的下载链接仍会 401/403。
- `Content-Disposition` 只按 UTF-8 的 `filename*` 与普通 `filename=` 解析；
  其他字符集（如 RFC 2047 编码）不保证。
- 同名文件由保存对话框的覆盖提示决定；测试钩子路径下则是
  `CREATE_ALWAYS`，会覆盖。
- `fetch` 仍保留 8 MB 响应体上限；下载是独立入口，两者不共用上限。
- 保存对话框本身未在无头验收里点选；无头验收通过
  `MINIELE_TEST_DOWNLOAD_DIR` 走同一段落盘代码，对话框路径沿用
  `saveFile` 已有的 `GetSaveFileNameW`。

## 8.99 DevTools 控制台与诊断出口（阶段23 第一片，2026-11-17）

Electron 差距清单第①组的下一块。Electron 的 DevTools 是 Chromium 自带，本项目
没有 Chromium，也不引入第二套 JS 引擎；这一片只做**宿主侧能被读到、能被看到**
的最小闭环：`console.*` 与未捕获异常进环形缓冲，命令行能导，F12 能看，滚轮能翻。

### 1. 为什么先不做 CDP

开源 DevTools 前端是现成的：Chromium 的 `chrome-devtools-frontend`（及其 npm
构建产物）就是 Chrome DevTools 本体；`@chrome-devtools/*` 还把组件拆成了可单独
引用的包。但**前端只是壳，后端要讲 Chrome DevTools Protocol（CDP）**：需要
`Runtime.evaluate`、`Debugger.setBreakpoint`、`HeapProfiler`、`Network.*` 等一整套
JSON-RPC，还要能暂停/单步 QuickJS。QuickJS 官方发布版没有调试器支持，能对上的
方案要换 forked QuickJS（例如 VS Code 的 QuickJS 调试适配器就是这么做的），
属于换引擎级别，不在当前阶段。

页面注入型方案（Eruda / vConsole）也不适合：它们本身是一大坨依赖 DOM/BOM 的
前端代码，当前 QuickJS 的 DOM 覆盖面还撑不起，且会把调试面板画进页面、改页面
布局。结论：**先用 Clay 画一个轻量抽屉，后端留成稳定的只读 API**，以后要接
CDP 时，`js_console_*` 这组出口可以直接当 `Runtime.consoleAPICalled` 的数据源。

### 2. 宿主环形缓冲

`js_engine` 尾部新增：

```cpp
struct console_line { int level = 0; std::string text; };
std::vector<console_line> console_lines;
unsigned console_version = 0;
```

- 上限 **600 行**，单行截 **2000 字节**；超限时 `erase(begin())` 逐行淘汰。
- `console_version` 每次写入自增，外壳靠它判断"有没有新日志"，不轮询内容。
- level：`0` = `console.log` / `console.info`，`1` = `console.warn`，`2` =
  `console.error` 与所有未捕获异常。

写入点共 6 类：

| 路径 | 文案 |
| --- | --- |
| 脚本/模块执行异常 | `[js] 脚本执行出错：…` / `[js] 模块执行出错：…` |
| 未处理 Promise 拒绝 | `[js] 未处理的 Promise 拒绝：…` |
| QuickJS 异步任务异常 | `[js] 异步任务出错：…` |
| `requestAnimationFrame` / `setTimeout` 回调抛出 | `[js] setTimeout 回调出错：…` |
| 事件监听器抛出 | `[js] <type> 监听器出错：…` |
| `on<type>` handler 抛出 | `[js] <type> on-handler 出错：…` |

`js_flush_rejections` 从无参改成接收 `js_engine*`，唯一调用点传 `engine`，否则
拒绝日志只能写 stderr、进不了缓冲。stderr 输出**原样保留**：命令行调试、既有
日志抓取都不受影响。

### 3. 只读出口

```c
int      js_console_count(js_engine*);
int      js_console_line(js_engine*, int idx, char* out, int cap, int* level);
void     js_console_clear(js_engine*);
unsigned js_console_version(js_engine*);
```

`idx` 从 0（最旧）开始；`js_console_line` 拷贝 `min(size, cap-1)` 字节并补 `\0`。
页面层转发成 `page_console_*`（`page.h` / `page_litehtml.cpp`），`main.c` 不认识
QuickJS 类型。

这组函数第一版被写在 `js_dom.cpp` 的匿名命名空间里，链接报
`undefined reference to mini_ele::js_console_count`。`nm -C` 只看到
`(anonymous namespace)::js_console_count`，改成放到 `} // namespace` 之后、
`js_drop_file` 之前，符号才导出。这个坑和阶段22 的 `filename*` 注释闭合是同
一类：**C++ 作用域/注释边界不会报错，只会静默改变链接结果**。

### 4. 两个出口

- **`--dump-log`**：离屏路径在 `--dump-text` 之前打印
  `[console:<level>] <line>`，跑完退出。适合 CI / 无头验收。
- **F12 抽屉**：`ui_shell.c` 新增 `ui_set_console` / `ui_console_is_open` /
  `ui_console_y0` / `ui_console_height` / `ui_console_scroll`。抽屉是 Clay 浮层，
  贴 Root 左下角，宽 = 视口宽，高 = 42%（夹在 150–300 px），完全不参与页面布局。
  行按 level 上色：log/info 灰白、warn 黄、error 红。滚轮一格一行，`0` 表示贴底
  看最新；Esc 关闭，F12 开/关。
- 抽屉打开时 `page_set_top_inset(page, buf_h)`，把 blit-scroll 整个关掉：抽屉在
  底部，整页搬运会把它的像素一起搬走。代价是打开抽屉时滚动走整屏重绘，正确性
  优先。
- 命中测试把抽屉当外壳区域：点击/滚轮不会漏给页面；关闭后底部立刻还给页面。
- 页面切标签时比较 `page_t*`，指针变了就重新拉一次日志（版本号可能相同）。

### 5. 验收

`tests/devtools_log.html`：4 条 `DEVTOOLS-MARK`（log/info/warn/error）、一条
`Promise.reject`、一条 `setTimeout` 抛错。`--dump-log` 输出 6 条：

```
[console:0] [js] DEVTOOLS-MARK log 42
[console:0] [js] DEVTOOLS-MARK info
[console:1] [js] DEVTOOLS-MARK warn
[console:2] [js] DEVTOOLS-MARK error
[console:2] [js] 未处理的 Promise 拒绝：Error: DEVTOOLS-MARK reject
[console:2] [js] setTimeout 回调出错：Error: DEVTOOLS-MARK timer
```

`tests/devtools_scroll.html` 写 120 条 `SCROLL-MARK` + 1 条 error，真窗口里向上
滚 5 格，抽屉从 `line-105…tail-error` 变成 `line-102…line-117`。

`--selftest-ui` 49 → **59 项**，新增 10 项：抽屉打开、贴底高度、命中吃掉、上方
页面不被拦、滚轮能翻、翻到最旧停、翻回最新停、700 行输入不崩、能关、关掉后
底部还给页面。

真实窗口（虚拟桌面）也实拍过：`--ui-console` 起窗即开抽屉，F12 关闭后整窗
`900x700` 重绘、再按 F12 打开；抽屉里滚轮翻页生效。离屏导出
`build/_s23_console.png` 与包内 exe 的 `build/_s23_pkg_console.png` 都是 6 行。

### 6. 体积与回归

| 项 | 值 |
| --- | --- |
| `build/mini-ele.exe` | **11,906,062** 字节（阶段22 为 11,212,302，+693,760） |
| exe SHA256 | `963603BFCE3EE95167B05662869247DAF28C5B00A8CC47EF78A32797EDC91B65` |
| `build/mini-ele-0.1.0-win64.zip` | 5,354,891 字节 |
| zip SHA256 | `937046664ED27571731357A95A23064548C0944989A93F5C9969FEEE71BD25CD` |
| `build/dist` | 44 文件 14,317,223 字节 |

四页 WASM 无回归：SIMD 10/0、GC 5/0、`wasm_host` 17/0、`wasm_host_ext` 31/0；
下载页 9/0；`--selftest-ui` 59/0。包内 `build/dist/mini-ele.exe` 跑
`devtools_log.html` 仍输出 6 条并画出抽屉。

### 7. 边界

- 只有 console 与未捕获异常；没有 `Runtime.evaluate`、没有断点/单步、没有 DOM
  树/样式检查器、没有网络面板、没有 Sources。
- 600 行、2000 字节是硬上限；更早的日志被淘汰，不能回看。
- 日志只在内存里，进程退出即丢；崩溃报告还没有落盘（下一片）。
- 抽屉不接管键盘，页面仍能收到按键；它只是显示层，不是完整 DevTools。
- 抽屉打开时整页滚动走整屏重绘，低配机器上会掉帧。

## 8.100 Eruda 3.4.3 接入与 `pointer-events`（阶段24，2026-11-17）

阶段23 的 Clay 抽屉只是"日志能看见"，Electron 的 DevTools 是完整面板（console /
elements / network / sources / resources / info / snippets / settings）。这一片
按用户拍板换成 **Eruda 3.4.3**（页面注入型面板，纯 JS，无 CDP 依赖），并把
"打开任意页面按 F12 就能用、每个面板都点得动"当成验收口径。

### 1. 为什么是 Eruda，而不是 DevTools 前端

- `chrome-devtools-frontend` 是 Chrome DevTools 的壳，后端只讲 CDP：
  `Runtime.evaluate`、`Debugger.*`、`HeapProfiler`、`Network.*` 一整套 JSON-RPC，
  还要能暂停/单步 QuickJS。发布版 QuickJS 没有调试器支持，等于换引擎。
- Eruda 是**同一个 JS 世界里的面板**：它用 `document.createElement` 画 UI，
  用 `window.console`/`XHR`/`fetch` 打桩取数据，不需要第二个进程、不需要协议。
  代价是一个 488 KB 的 minified 包和一堆 DOM/CSS 能力要求——后者正好是可以补的
  引擎缺口，前者落在 15 MiB 硬线内。
- vConsole 同类但面板少、样式依赖更强，未采用。

### 2. 资产内嵌

- `assets/eruda.js` = 499,928 字节，SHA256
  `332F95B14B1DC53CDBE6042E0EA95AC6025AC691C285D51B647C64360FE939E2`
  （官方 npm `eruda@3.4.3` 的 `dist/eruda.js` 原样入库）。
- `CMakeLists.txt` 用 objcopy 把 JS 变成只读段，符号 `_binary_eruda_js_start` /
  `_binary_eruda_js_end`；`src/eruda_asset.h` / `src/eruda_asset.cpp` 提供
  `eruda_asset_size()` / `eruda_asset_data()`，不落盘、不读文件、exe 自带。
- 单文件 exe 从 11,906,062 增到 **12,420,110** 字节（+513 KB），15 MiB 硬线仍有余量。

### 3. 注入与开关

`src/page_litehtml.cpp` 新增四个入口：

| 入口 | 语义 |
| --- | --- |
| `devtools_eval` | 在页面 JS 上下文里求值（内部用 `js_eval_global`） |
| `devtools_inject` | 首次调用：求值 `eruda.init({defaults:{displaySize:80}}); eruda.show();`，置 `devtools_injected=1`、`devtools_visible=1` |
| `page_devtools_show/hide` | 只对已注入的页面调 `eruda.show()` / `eruda.hide()`，改 `devtools_visible` |
| `page_devtools_toggle` | F12 的语义：**首次注入后直接返回已置好的可见性，不能再翻一次** |

那个"不能再翻一次"是本轮的第一个坑：`devtools_inject` 内部已经 `eruda.show()` 并把
`devtools_visible` 置 1，`toggle` 回到末尾又取反成 0 → 紧跟一次 `hide()`，现象是
"按 F12 只闪一下悬浮球，面板自己收起来"。现在首注入分支直接 `return p->devtools_visible`。

F12 归 Eruda 的总开关；阶段23 的 Clay 抽屉挪到 **Ctrl+Shift+D**，作轻量日志出口保留。

### 4. 引擎侧补的两块

**4.1 `Node` 常量（静态 + 实例侧）**

`luna-dom-viewer` 通篇写 `node.nodeType === Node.ELEMENT_NODE`。引擎只 `def("Node",3,false)`
造了构造器，没写静态常量 → 右边恒 `undefined` → `isExpandable()` 恒 false → 树一行不长。
`src/js_dom.cpp` 在 `def("HTMLButtonElement",10,true)` 之后补 9 个 nodeType 常量与 6 个
`DOCUMENT_POSITION_*`，同时写进构造器（静态侧）与 `JS_GetClassProto(ctx, g_element_class)`
（实例侧）——`initTpl` 写的是 `o.nodeType === o.ELEMENT_NODE`，只补静态一侧会抛
`cannot read property 'rmClass' of undefined`，elements 直接不建 `$children`。

**4.2 `pointer-events`（vendored litehtml 端到端支持）**

eruda 的面板布局是标准的"整屏穿透 + 局部接管"：

```css
._container      { pointer-events: none; position: fixed; inset: 0 }
._container *    { pointer-events: all }
.eruda-notification { pointer-events: none !important }   /* 整屏通知层 */
```

引擎原来**完全没有**这条属性（全仓 grep 零命中），命中测试把这层整屏透明容器当普通
元素，点面板 tab 命中的是 `.eruda-notification`，面板一律点不动。补法（6 个文件）：

| 文件 | 改动 |
| --- | --- |
| `string_id.h` | 属性 id 列表加 `_pointer_events_`（名字表由 `#__VA_ARGS__` 自动生成 `pointer-events`） |
| `css_values.h` | `pointer_events_strings = split_css_values<3>("auto;none;all")` + `enum pointer_events` |
| `css_properties.h` | 成员 `m_pointer_events` + `get/set` inline |
| `css_properties.cpp` | `m_pointer_events = static_cast<pointer_events>(el->get_property<int>(...))`；计算样式表加 `pointer_events` 字符串 |
| `style.cpp` | `m_valid_values` 表登记 + `case _pointer_events_` 进 SINGLE KEYWORD 分组（存索引） |
| `render_item.cpp` | `get_element_by_point` / `get_child_by_point` 里"命中自身"那一步按 none 抹掉 |

两个必须记住的坑：

1. **不能用 `get_property<std::string>` 读枚举成员**。`html_tag::get_property<Type>` 的
   继承分支做 `reinterpret_cast<const Type*>(&parent->css() + offset)`，Type 必须与
   `css_properties` 成员的真实类型一致；用 `std::string` 读一个 4 字节枚举，会在父元素
   的成员偏移上构造 `std::string`，读垃圾指针 → `std::bad_alloc`，表现为**启动即崩**
   （`[page] HTML 解析异常：std::bad_alloc`）。正确姿势是 visibility 那一套：
   `m_valid_values` 存关键字索引，`get_property<int>` + `static_cast`。
2. **`none` 只屏蔽"这一层"，不是整棵子树作废**。第一版直接 `return nullptr` 跳整棵子树，
   eruda 的 `._container *{pointer-events:all}` 就被一起吞掉，面板仍然点不动。浏览器语义是
   "自己不参与命中、后代写 auto/all 的仍可点"，所以只在 `ret == m_element` 的收尾处抹掉，
   孩子照常递归。另外 `all` 与 `auto` 等价，不认 `all` 会整条声明被丢（`m_valid_values`
   里查不到就 `add_parsed_property` 不进），同样点不动。

### 5. 验收

离屏（`--devtools`）：

- console：`tests/eruda.html` 4 条日志（string / 带对象 / warn 黄条 / error 红条），
  `build/_s24_console.png`。
- elements：`--hash elements` 后在面板内点 `textContent === 'elements'` 的 tab，
  再 `tool.select(document.body)` + `childNodeDomViewers` 里 `options.node === document.body`
  的项 `.expand()`，树展开到 `<html lang="zh-CN">` → `<head>…</head>` / `<body>` →
  `<h1>` / `<p class="lead">` / `<div class="card" id="panel-a">` /
  `<div class="card" id="panel-b">` / `<script>`，`build/_s24_elements5.png`。

窗口态（真实窗口，F12 由外壳转发给页面）：

- `build/_s24_win_elements.png`：`.eruda-elements` 出树（`<html>` → `<head>` / `<body>`），
  页面内容在面板上方仍可见，文档高度 439 → 1200（eruda 会把面板挂进 body）。
- `build/_s24_win_console2.png`：面板先开、收起、点页面按钮、再开，console 收到
  `E24 按钮被点了` 与 `E24 CLICK target=BUTTON @106,360` 两条。
- `build/_s24_win_network.png` / `_resources.png` / `_sources.png` / `_info.png` /
  `_snippets.png` / `_settings.png`：8 个 tab 逐个点开，各自画出表格/表单/滑杆。

### 6. 体积与回归

| 项 | 值 |
| --- | --- |
| `build/mini-ele.exe` | **12,420,110** 字节（阶段23 为 11,906,062，+514,048） |
| exe SHA256 | `1DE193D1252C35C60D1EBC1957C872A9C01DDD29CE4C3C33006C79909B978F03` |
| `assets/eruda.js` | 499,928 字节，SHA256 `332F95B1…` |

三页语料无回归：Vue 4/0（`_reg24b_vue.png`）、React 11/0（`_reg24b_react.png`）、
pure-admin 登录页正常（`_reg24b_admin.png`）。命中测试的改动不碰绘制路径。

### 7. 边界

- ~~没有 `@font-face`：eruda 的图标字体（`luna-dom-viewer-icon`，9 处 base64 WOFF）
  显示成 "□"/"_"/"-"，展开/折叠三角与面包屑图标是 tofu；点击仍有效（三角本身点位偏窄）。~~
  **阶段25 已修**：九个图标字体全部登记并转 sfnt，三角是 12×16 真字形（见 §8.101）。
- `sources` 面板显示 `Sorry, unable to fetch source code:(`——没有网络栈，取不到脚本源码。
- `network` 表格能出行，但字段是 `undefined`（eruda 读的是 Resource Timing / response 详情，
  引擎没有）。
- ~~eruda 初始化期仍有 `[js] MutationObserver 回调出错：TypeError: cannot read
  property 'get' of undefined`（内部按 `chobitsu` 的 client id 取表），不阻塞面板构建。~~
  **阶段32 复核：当前构建不再出现**（8 个场景 0 次，见 §8.108）；回调异常现在
  带 stack 进 console 与运行日志。
- 不是 CDP：没有断点/单步/堆快照/远程连接；面板与页面同进程同 JS 世界。
- eruda 会把面板 DOM 挂进页面 body，`documentElement` 高度随之变化（439 → 1200）；
  页面自身的 `scrollTop` 语义不受影响，但依赖"body 只有页面内容"的脚本会看到额外节点。

## 8.101 `@font-face` 与 WOFF1 → sfnt（阶段25，2026-11-17）

阶段24 把 Eruda 接进来了，但九个图标字体一个都没加载：元素树的展开/折叠三角、
tab 图标、关闭按钮全是 6px 的 tofu 方块，看得见、点得偏。这一片补的就是 `@font-face`。

### 1. 定位：连 litehtml 都不认 `@font-face`

- litehtml 的 `document_container` 里**没有** `@font-face` 这回事，`font` 只能按
  family 名去 `create_font` 拿系统字体。
- `import_css` 只在两处被调：`<link>`（`el_link.cpp:26`）与 `@import`
  （`stylesheet.cpp:266`）。**内联 `<style>` 不走它**，所以"在 import_css 里扫字体"
  这条路走不通。
- 扫描点因此选在 `src\lexbor_bridge.cpp` 的 `build_children()` 里
  `tag == "style"` 分支：拿到 CSS **原文**（`collect_text` 之后、`expand_inset_shorthand`
  之类的改写之前）交给 `font_face_scan_css()`，改写过的 CSS 里 base64 可能已经被动过。
- 加载侧：`create_font` 能拿到 `descr.family`（`page_litehtml.cpp:347`），
  所以 `font_for` 的签名从 `font_for(int size, int bold)` 改成
  `font_for(const char *family, int size, int bold)`；缓存键也从 `"%d:%d"`（size:bold）
  变成 `family + ":size:bold:g<generation>"`——`generation` 是字体表的版本号，
  新字体登记一次就 +1，旧缓存整体作废。

### 2. WOFF1 要自己拼回 sfnt

Eruda 的九个字体全是 `data:application/x-font-woff;base64,…` 的 **WOFF1**
（flavor `0x00010000`），不是 ttf。WOFF1 只是 sfnt 的"表级打包"：

- 44 字节头 + n×20 目录（都是大端）；目录里 `compLength < origLength` 的表是 zlib 压过的；
- 重建：拼 12 字节 sfnt 头（`0x00010000` + `numTables`）+ n×16 目录（tag / checksum /
  offset / length，checksum 直接抄 WOFF 的 `origChecksum`）+ 表体，每张表 4 字节对齐；
- 解压用 **puff 2.3**（`deps/puff/puff.c`，zlib 许可，Mark Adler，37,891 字节）：
  项目里没有 zlib，而只用一个裸 inflate 不值得把 zlib 整个拉进来。
- `looks_like_sfnt()` 认 `0x00010000` / `'OTTO'` / `'true'` / `'typ1'` 四种开头，
  重建完先验一遍再进注册表。

### 3. 注册表与"不推进 generation"

`src\font_face.cpp` 用一张 `std::map<std::string, blob>` 按**归一化 family** 存字节：

- 归一化：去引号、转小写、压空白、去掉 `!important`；
- 同 family 同字节**重复登记不推进 generation**（每轮 DOM 重建都会重新扫 CSS，
  要是每次都推进，字体缓存会被反复作废，等于每帧重建字体，慢且会闪）；
- 外部 `url()`、woff2、坏字节一律 `[font-face] 跳过 …` 打一行日志，不静默失败。

`src\render_olive.c` 侧新增两条入口：

- `font_blob_acquire_mem(key, bytes, sz)`：把字节进 `g_font_blobs` 引用计数表
  （按 key 去重、`malloc` 拷贝），日志 `[font] 载入 @font-face 字节 …`；
- 公开的 `render_font_load_memory(key, bytes, len, size_px, bold)`：从内存造
  `render_font_t`，内部复用抽出来的 `font_from_blob()`；失败返回 `NULL`，
  由调用方回落系统字体。

`font_for` 的新顺序：先按逗号切 family 列表逐个 `font_face_lookup`，命中就
`render_font_load_memory("face:<family>", …)`；全不中再走原来的
`render_font_load(font_path…)` 系统字体链。

### 4. 踩过的四个坑（改这块前必看）

1. **`@font-face` 是 10 个字符**：写成 `pos + at + 11` 会跳过它自己的 `{`，
   抓到后面 `[class*=…]` 规则块，于是全部报「没有 src」。
2. **data URI 里的分号**（`…;charset=utf-8;base64,`）会切断按裸 `;` 切声明的解析器 →
   改成按括号深度 + 引号状态切。
3. **`puff()` 只吃裸 deflate、不剥 zlib 头**：直接喂 `rc=-2`、0 字节解出。正确做法是先
   校验 zlib 头（`CM==8`、`(CMF<<8|FLG)%31==0`、不许带 FDICT），`src += 2; src_len -= 2`
   再 `puff()`，并接受 `rc >= 0` 且 `dest_len == orig_len`。
4. **`puff.h` 没有 `extern "C"` 守卫**：`font_face.cpp` 里必须
   `extern "C" { #include "puff.h" }`，否则链接报 `undefined reference to 'puff'`。

### 5. 验收

- 离屏 `tests\eruda_geom.html`（900×700，`--devtools`）：
  九条 `[font-face] 登记 …（woff N 字节 → sfnt）` 齐全；
  `[font] 载入 @font-face 字节 face:eruda-icon（6896 字节）` /
  `face:luna-data-grid-icon（1932）` / `face:luna-dom-viewer-icon（1972）`；
  几何输出 `icon[1] class=luna-dom-viewer-icon luna-dom-viewer-icon-caret-down
  x=0 y=230 w=12 h=16`——caret 宽度 **6 → 12 px**（此前 tofu 只有 6px，点位偏窄）。
- 离屏 `tests\eruda.html --hash elements`（1000×720）：树完整、行首三角是真字形。
- **窗口态**（诊断版真窗口 1000×720，`_s25_gw3/4/5.png`）：
  按 F12 调起抽屉 → 点 elements tab 切面板 → 点 `<html>` 的 caret 展开出
  `head` / `body` → 点 `head` 的 caret 展开出 `meta` / `title` / 五段 `style` →
  点 `body` 的 caret 展开出 `h1` / `div.card` / `script`。整条点击链路生效。
- 回归：`--selftest-ui` 全过、`--selftest-tray` 通过、`--selftest-js` 全过；
  语料 React **11/0**、Vue **10/0**、pure-admin 登录页正常；
  React 与 pure-admin 的 dump 与阶段24 基线**逐字节相同**（Vue 页因页内 smoke
  面板行数变化而不同，断言仍是 0 失败）。
- 体积：12,420,110 → **12,458,510** 字节（+38,400，15 MiB 的 79.2%）。

### 6. 边界

- 只做 **内联 `data:` URI** 的 ttf / otf / woff1；外部 `url()` 字体文件**不下载**；
- **woff2 不支持**：它用 Brotli 压缩 glyf 等表，要另引 Brotli 解码器，与"只差 38 KB"的
  账算不过来，暂不做；
- 不做 `unicode-range` / `font-display` / 多权重家族匹配（`bold` 只影响字体选择，
  不解析 `@font-face` 里的 `font-weight`）；
- 树的**方向键展开/折叠**不是宿主问题：Eruda 3.4.3 的 `luna-dom-viewer` 源码里
  没有 `ArrowRight` / `ArrowLeft`（整个 bundle 只有 hotkey 模块的 3 处 `keydown`），
  这个能力上游就没有，只能点箭头。

### 8. 第三方源码的补丁怎么带（`deps/patches`）

`deps/litehtml` 是 submodule 指针，**里面的文件不由本仓库追踪**：这一整套 `pointer-events`
（以及阶段 61~68 的 flex / table 修改）改在 `deps/litehtml` 里，`git status` 一个字都不显示，
别人 clone 后拿到的是 `5ab3370` 的原树，构建出来的面板点不动。

所以偏离统一导出成 **`deps/patches/litehtml-local.patch`**（21 文件 / 63661 字节）：

- 钉定提交是 `5ab33701846c003b13fbd1ea996ccc68be2b1001`，补丁按 **LF 行尾**生成；
- 取源码后先 `git apply -p1 --check ..\patches\litehtml-local.patch`，再真应用；
  CRLF 检出会报 `patch does not apply`，先统一成 LF；
- 已核对：钉定原树 + 补丁 = 本地 `deps/litehtml` 251 / 251 逐文件一致
  （`build\_s24_lh_patch.py` 生成、`build\_s24_lh_verify.py` 在 `%TEMP%` 应用后逐文件比对，mismatch 0）；
- 其余五个子模块（lexbor / quickjs / SDL3 / olive.c / clay）仍是原树，无补丁；
- 阶段25 的 `deps/puff` 也是**文件入库**（两个文件，未改一行），不进子模块表；
- 升级 litehtml 前先把这个补丁往新提交上试，冲突人工移植，然后同改
  `deps/VERSIONS.md` 的钉定提交与 `deps/patches/README.md` 的表。

这条改变了 `RULES.md` R1（只 include 不改）在 litehtml 上的成立范围：**litehtml 是改过的**，
所以补丁必须跟着仓库走，否则"能构建"这件事不可复现。

## 8.102 Network 面板的数据源：三处缺失与补齐（阶段26，2026-11-17）

阶段24 把 Eruda 接进来之后，network 面板能列出"有一行"，但 URL / 状态码 / 类型 /
大小那一排全是 `undefined`。这一片查清了数据是怎么来的，并把缺的三块补上。

### 1. 面板自己**不** hook 请求

`assets/eruda.js` 里的 network 插件（偏移 ~245,186）只做两件事：

```js
Jt.domain("Network").enable();
var i = Jt.domain("Network");
i.on("requestWillBeSent", this._reqWillBeSent);
i.on("responseReceivedExtraInfo", …); i.on("responseReceived", …);
i.on("loadingFinished", …); i.on("loadingFailed", …);
```

`Jt` 就是内嵌的 **chobitsu**（bundle 里出现 17 次）。真正 hook 请求的是 chobitsu 的
`Network.enable()`（偏移 ~334,820），它 patch 三样东西：

- `window.XMLHttpRequest.prototype` 的 `open / send / setRequestHeader` → `XhrRequest`
  （模块 3411，偏移 ~154,926）；
- `window.fetch`（仅当它是函数且属性判定通过）→ `FetchRequest`；
- `window.WebSocket`。

所以"面板没有数据"不是面板的事，是**引擎侧这三个 API 的表面不够**，chobitsu 的
事件根本没发出来（或发出来时字段是空的）。

### 2. 三处缺失（实测，不是推断）

一张探针页（`tests/s26_netapi.html`，只有 1000×720 的离屏 dump）把 chobitsu 依赖的
浏览器接口逐条打出来，得到第一手结论：

| 依赖点 | chobitsu 用法 | 修之前 |
|---|---|---|
| `<a>` 的 URL 拆解 | `x.href = url; return x.protocol + "//" + x.host + x.pathname + x.search + x.hash` | `protocol/host/hostname/pathname/search/hash/origin` **全是 undefined**，拼出 `undefined//undefinedundefined…` |
| `Response.headers` | `headers.forEach((v,k)=>…)` 摊成对象、`headers.get("Content-type")` 估 size | `get` 有、**`forEach` 是 undefined** → fetch 的 `.then` 里抛 `TypeError: not a function`（`vendor/eruda.js:2:157741`）→ 请求被记成一条 `error` 空壳 |
| XHR 状态机 | `readyState === 2` 时取 `Content-Type` 与 `getAllResponseHeaders()`，`=== 4` 时收尾 | `send()` 里 `1 → 4` 一步到位，**2 永不出现**，`responseReceivedExtraInfo` 永不触发 |

另外 `Response.type` 也是 undefined（浏览器里同源 fetch 是 `basic`）。

### 3. 改动（四片）

1. **`src/page_litehtml.cpp`：`location.href` 补成绝对路径。**
   `page_url` 原来直接拼 `"file:///" + base_dir + "/"`，在 `build\` 下用
   `--html ..\tests\x.html` 跑会得到 `file:///../tests/`——锚点解析出来的地址也带
   `..`。现在相对目录先 `_fullpath()` 补绝对、再把 `\` 换成 `/`：
   `file:///C:/Users/…/tests/`。`opts->base_dir` 本身不动（storage 散列、脚本目录
   仍按原值算）。
2. **`src/js_dom.cpp`：`install_element_url_shim()`。**
   在 `Element.prototype` 上补 `protocol / host / hostname / port / pathname /
   search / hash / origin` 八个 getter：取元素的 `href` 属性，按
   `document.baseURI`（没有则 `location.href`）折成绝对，再拆协议、authority、
   路径、query、fragment。`href` 本身**不动**（仍是属性原值），这样不会改变既有
   页面里"写 href 再读回来"的语义。
3. **`src/js_dom.cpp`：`headers_enumerate()`。**
   `headers` 对象在 `get` 之外补 `has` 与 `forEach(value, name, headers)`（magic
   0/1，原始头文本经 `JS_NewCFunctionData` 的 func_data 带进去）。同一处给
   `js_response` 加 `type`（恒 `"basic"`）与 `redirected`，`clone()` 与
   `new Response()` 也一并复制。
4. **`src/js_dom.cpp`：XHR 补 `2` / `3`。**
   响应到手后先 `readyState = 2` → 派发 `readystatechange`，再 `3`，最后才填
   `responseText` 并 `4`。宿主仍是一次同步请求，2/3 是连着派发的（没有真实流式
   间隔），但顺序与浏览器一致，chobitsu 的两个分支都能走到。

### 4. 验收

- `tests/s26_netapi.html`（离屏）：
  `protocol=file: host= pathname=/C:/Users/…/tests/net_panel.json origin=file://`；
  `type=basic redirected=false headers.forEach=function`（收到 1 条
  `content-type`）；XHR `states=2,3,4`。
- `tests/net_panel.html`（离屏 `--devtools`，1000×720）：fetch + XHR + 缺文件三条
  请求进面板，表格列全有值；点开详情显示
  `file:///C:/Users/…/tests/net_panel.json` / Response Headers
  `content-type: application/json` / 响应体 JSON 全文。缺文件那条是
  `status=0 type=unknown` 的红行。
- 面板内部账本（`eruda.get('network')._requests`）3 条，字段为
  `name/url/status/type/subType/size/method/time/startTime/resTxt/resHeaders/done`，
  不再有 undefined。
- **窗口态**（`_s26_w1..w4.png`）：`MiniEle Net` 快捷方式起真窗口 1000×720 →
  按 F12 调起抽屉 → 点 `network` tab → 表格出现 8 行
  `net_panel.json GET 200 json 92 51ms…`（自动循环每 4 秒补一轮），
  窗口日志没有任何 `TypeError` / 未处理拒绝。
- 回归：`--selftest-ui` 全过、`--selftest-tray` 通过、`--selftest-js` 全过；
  语料 React **11/0**、Vue **10/0**、pure-admin 登录页正常，
  三份 dump 与阶段25 基线**逐字节相同**。
- 体积：12,458,510 → **12,467,214** 字节（+8,704，15 MiB 的 79.3%）。

### 5. 边界与坑

- **`--hash` 不是 eruda 的能力**：`assets/eruda.js` 全文没有 `location.hash`
  （`.hash` 的 4 处都在 URL 解析库和 `fullUrl()` 里）。`--hash elements` 之所以
  "有效"，是 `tests/eruda.html` 页内脚本自己判 `location.hash === '#elements'`
  再点 tab 的；`--hash network` / `--hash info` / `--hash zzz` 都停在 console。
  离屏要验别的面板，只能页内调 `eruda.get(name).show()` 再点 `.luna-tab-item`。
- **`eruda.get(name).show()` 只显示那一块，不切 tab**：叠层时画面还停在 console，
  必须再点 tab 元素（阶段25 的老坑）。
- 请求头一律 `Empty`：chobitsu 的 `requestWillBeSent` 带的是
  `request.headers`，我们的 fetch/XHR 没把请求头回填进事件（`XhrRequest` 只认
  `setRequestHeader` 显式设过的，fetch 侧 `options.headers` 是对象、渲染成
  `[obj]`）。不影响状态码/URL/大小这些主字段。
- `data`（postData）对 GET 是 `undefined`：chobitsu 只在 `n.data` 非空时才带，
  GET 没 body 属于正常。
- `size` 是"content-length 或文本长度 + 中文字符补偿"（`T()` 里按
  `encodeURIComponent` 的 `%xx` 个数加），不是真实字节数；`time` 是
  `Date.now()` 差值（模块 3981 = `Date.now`，不是 `performance.now`）。
- 仍然**不是 CDP**：没有断点/单步/堆快照/远程连接，面板与页面同进程同 JS 世界。

## 8.103 崩溃诊断：进程死了也要留下证据（阶段27，2026-11-17）

Eruda 能看页面，看不到**进程死因**。阶段26 之前全仓 grep 过一遍：
`SetUnhandledExceptionFilter` / `MiniDumpWriteDump` / `AddVectoredExceptionHandler` /
`__try` **零命中**——一次访问违例就是"窗口没了、什么都没留下"。这一片给进程装上一个
顶层异常过滤器，把现场落在 `%LOCALAPPDATA%\mini-ele\crash\`。

### 1. 三件事

`src/crash.h` / `src/crash.cpp`（新模块，约 560 行）：

1. `crash_install()` 装 `SetUnhandledExceptionFilter`——进程内**任何线程**的未处理
   异常都会走到 `crash_filter`；
2. 过滤器里写两份文件：`crash-<时间>-<pid>.txt`（人读，UTF-8+BOM）与同名 `.dmp`
   （`MiniDumpWriteDump` + `MiniDumpNormal`：线程栈 + 模块列表 + 寄存器上下文）；
3. 写 `pending.txt`（只放报告文件名）；下次启动读到就提示一次，`crash_ack()` 把它
   改名 `seen.txt`（报告本体不删）。

报告字段（按顺序）：生成时间 / 进程+pid / 命令行 / 存活秒 / **阶段** / 异常代码
（人话名）/ 故障读·写·执行地址（带模块名+偏移）/ 异常地址 / 主模块基址 / 线程 /
16 个寄存器（`RIP RSP RBP RAX…EFLAGS`）/ `StackWalk64` 调用栈 / 内存转储大小 /
「怎么用」。

`crash_set_phase()` 是主线程写一行"现在在做什么"（定长 memcpy，无锁）：
`启动：解析参数` → `页面已加载：<path>`。崩溃报告里的「阶段」永远只比崩溃早一步。

### 2. 三个坑（都是编译/工具链层面的，不是设计层面）

- **GCC（本工具链 MinGW x64）不支持 C++ 的 `__try/__except`。**
  第一版照 Windows 习惯包了 SEH，`error: '__try' was not declared in this scope`。
  改法：去掉 SEH，`MiniDumpWriteDump` 直接调用、失败路径全部返回 0；靠
  `InterlockedExchange(&g_in_filter, 1)` 的重入闸门保证只有一个线程写报告
  （第二个进来的线程直接 `EXCEPTION_EXECUTE_HANDLER` 放行）。
- **MinGW 宽字符 `swprintf` 的 `%s` 按窄串解释（MSVCRT 语义）。**
  `swprintf(g_dir_w, MAX_PATH, L"%s%s", local, CRASH_DIR_SUFFIX)` 把宽路径截成了
  `C`：crash 目录没建、报告落空、日志打印成"报告目录 C\"。改法：新增
  `utf8_to_wide()`（`MultiByteToWideChar`）与 `wpath_join()`
  （`wcsncpy`+`wcsncat` 手工拼），**所有路径拼装**（pending/seen/crash-*.txt/
  报告/dmp/read_last 的模式与最终路径）都走 `wpath_join`。
- **exe 没有符号表，`addr2line` 问不出东西。**
  `objdump -t` → `no symbols`，`nm` 取不到 `crash_test_null`，`addr2line` 全是
  `??:0`（链接参数只有 `-static -static-libgcc -static-libstdc++ -Wl,--gc-sections`，
  没有 `-s`，但 PE 里就是没有符号表）。改法不是加 `-g`（Release 包会变大），而是
  **把链接期的 map 当符号服务器**：`CMakeLists.txt` 里
  `target_link_options(mini-ele PRIVATE "-Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/mini-ele.map")`，
  构建产出 `build/mini-ele.map`（10,962,072 字节，31,647 个符号条目），
  `tools/crash_symbolize.ps1` 负责把报告里的 `mini-ele.exe+0x偏移` 翻成函数名。

### 3. 符号化这条路的数据流

map 里每条符号是**两行**：第一行是节名兼 mangled 符号名（如
` .text$_ZL12crash_filterP19_EXCEPTION_POINTERS`），第二行是
`0x地址 0x大小 CMakeFiles/mini-ele.dir/src/crash.cpp.obj`。地址是**链接期 VA**
（含 ImageBase），报告给的是 **RVA**（运行时地址 - 运行基址）。所以：

```
链接期地址 = exe 的 PE ImageBase + RVA
```

ImageBase 直接读 PE 头（`e_lfanew + 0x30`，PE32+ 的 OptionalHeader 里 8 字节）——
用"最小符号地址下取整"会被地图里的 0 地址/绝对符号带偏（第一版就是这么把基址算成
`0x0` 的，所有帧都判"没有覆盖的符号"）。查表用"地址排序 + 二分 + 回退 8 格取最小
覆盖区间"，名字交给 `c++filt` 还原。

### 4. 验收（全部实测）

- `--crash-test`：退出码 **-1073741819（0xC0000005）**；crash 目录出现
  `.dmp`（76,655 字节）/ `.txt`（1,724 字节）/ `pending.txt`。
- `--crash-last` 全文正确：`异常代码: 0xC0000005 (ACCESS_VIOLATION（非法内存访问）)`、
  `故障: 写 0x10（不属于任何已加载模块）`、`阶段: 启动：解析参数`、`存活: 0.08 秒`、
  `主模块基址: 0x…（0xBF9000 字节）`、16 个寄存器、6 帧调用栈（`#00 +0x705CCC` /
  `#01 +0x7D6D5C` / `#02 +0x1340` / `#03 +0x1146` / `#04 KERNEL32.DLL+0x2DDA7` /
  `#05 ntdll.dll+0xC9C5C`）。
- `--crash-test-late --html …/eruda.html`：页面加载完才崩，报告里的「阶段」变成
  `页面已加载：..\tests\eruda.html`，栈里多出 `load_page` 一帧——证明阶段与调用栈
  都是真的现场，不是固定文案。
- `tools/crash_symbolize.ps1`（同一份报告）：
  `#00 +0x705ECC → crash_test_null（src/crash.cpp）`、
  `#01 +0x71CBC7 → load_page（src/main.c）`、
  `#02 +0x7CD914 → main（src/main.c）`，`异常地址 → crash_test_null`。
  `#03/#04` 是 CRT 入口（`__tmainCRTStartup` 一带），map 里这些节没有大小信息，
  脚本如实报"没有覆盖"。但完整链路已经通了：**偏移 → 函数名 → 源文件**。
- 启动提示三处同源：stderr 一行 `[崩溃] 上次异常退出留下的报告：…（--crash-last
  查看全文）`；宿主控制台环形缓冲里一条 level 2（`--dump-log` 打出来是
  `[console:2] [崩溃] …`）；**窗口态**弹原生对话框（`_s27_notice_gui.png`），
  "是"直接 `ShellExecuteW` 打开报告目录。离屏/自检/`--dump` 一律不弹（会把脚本卡死）。
- `pending.txt` 只提示一次：第二次启动提示行数 **0**（已改名 `seen.txt`）。
- 回归：`--selftest-ui` 59/0、`--selftest-tray` 14/0、`--selftest-js` 185/0；
  三份语料 dump 与**阶段26 基线逐字节相同**（Vue `83D1041F…`、React `5324BF3B…`、
  pure-admin `FD33C0CF…`），窗口日志零 `TypeError`。
- 体积：12,467,214 → **12,515,854** 字节（+48,640，15 MiB 的 79.6%）。
  其中崩溃模块 + `dbghelp` 静态导入约 47 KB；`build/mini-ele.map` 只留在构建目录，
  **不进包**。zip 重打：**5,362,390** 字节，
  SHA256 `8F1DE5F5D4E7BC6F71BF72E83A4670B9E067698A606C1AE4A37BA3E3871823DE`；
  `build/dist` 46 文件 14,929,521；zip 条目 47；licenses 14。

### 5. 边界

- `.dmp` 是 `MiniDumpNormal`：线程栈 + 模块 + 上下文，**不含堆内存**（要堆得上
  `MiniDumpWithFullMemory`，体积会从 76 KB 涨到几十 MB）。
- 符号化依赖**同一次构建**的 `build/mini-ele.map`；包发出去不带 map，用户只能看到
  模块名 + 偏移，开发者拿自己那次的 map 才能翻。重新构建后旧报告要配旧 map。
- 只覆盖**进程级崩溃**（访问违例/栈溢出/abort）。JS 异常、页面里的 throw 仍是
  Eruda console 的事，不落盘。
- 运行期日志仍是内存里 600 行封顶（`src/js_dom.cpp` 的 `console_push`），这一片
  只解决"崩溃那一刻落盘"，没做常规日志落盘。

## 8.104 运行期日志落盘：600 行内存缓冲接上磁盘（阶段28，2026-11-17）

### 为什么

阶段23 起 `console.*` 与未捕获异常都进宿主环形缓冲（`src/js_dom.cpp` 的
`console_push`，600 行封顶），Eruda 和控制台抽屉读的就是它。但它**只在内存**：
窗口一关、任务管理器一结束、进程一崩，全丢。阶段27 补的是"崩溃那一刻"的现场，
常规运行历史仍是黑的——用户回头想查"刚才那页报了什么错"，只剩 stderr 里那几行。

### 形态

新模块 `src/logsink.h` / `src/logsink.cpp`（C 接口，`extern "C"`，`main.c` 能直接调）：

- 目录 `%LOCALAPPDATA%\mini-ele\logs`，文件 `mini-ele.log`；
  取不到 `LOCALAPPDATA` 就退到 exe 同目录，再失败整体静默关闭（不影响页面）。
- 每行 `YYYY-MM-DD HH:MM:SS.mmm [console:N] 文本`，`N` 与环形缓冲同一口径
  （0 普通 / 1 警告 / 2 错误），`--dump-log` 里看到的就是同一批内容。
- 一条日志占一行：异常栈里的 `\r\n` 折成 ` ↵ `，按行读日志不会被续行绊住。
- 超过 1 MiB 滚动：`mini-ele.log` → `mini-ele.1.log` → `mini-ele.2.log`，
  只留两份旧的（最多约 3 MiB）。
- 每条 `fflush`。日志量是几十行级别，攒批省不下什么，反倒可能丢掉崩溃前最后一行。

接线只有两处：

1. `main()` 里 `crash_install()` 之后立刻 `log_sink_init()`——参数解析期的
   console 也能落盘（和崩溃报告同一条时间线）。
2. `console_push()` 在写完环形缓冲后调 `log_sink_line(level, text)`。
   因此**所有** console 输出与未捕获异常自动双写，不需要各调用点分别改。

崩溃报告里新增一行 `日志文件: <路径>`（阶段27 的报告字段），把"现场"和"历史"
两份文件连起来；`--log-path` 打印本次日志绝对路径。

### 验收

- `--log-path` → `C:\Users\…\AppData\Local\mini-ele\logs\mini-ele.log`。
- `--html ..\tests\eruda.html`（页面打 4 条 console）后文件尾 4 行齐全，
  error 的栈折成单行：`Error: 演示用错误 ↵     at <eval> (<script>:9:89) ↵ `。
- 滚动：预填 1,100,000 字节再启动 → 旧文件变 `mini-ele.1.log`、新文件 379 字节；
  再预填一次 → `.1` 推成 `.2`（内容确认是上一轮），链条正确。
- `--crash-test-late --html ..\tests\eruda.html`：退出码 -1073741819，
  报告里 `阶段: 页面已加载：…`、`日志文件: …\logs\mini-ele.log`，
  日志末尾仍是崩溃前那 4 条。`tools\crash_symbolize.ps1` 照旧能翻
  （`#00 → crash_test_null`、`#01 → load_page`、`#02 → main`）。
- 回归：`--selftest-ui` 59/0、`--selftest-tray` 14/0、`--selftest-js` 185/0；
  三份语料 dump 与阶段26/27 基线**逐字节相同**（Vue `83D1041F…`、
  React `5324BF3B…`、pure-admin `FD33C0CF…`），日志零 `TypeError`。

### 边界

- 不按天切分、不压缩、不做远程上报；滚动按大小，不按日期。
- 只记 console/异常这一条通道；宿主内部 `fprintf(stderr)` 的诊断行（`[net]账本`
  这类）仍不进日志文件。
- 多进程同时写同一文件没有加锁（单实例是常态）；两个实例同时开时后写的那份
  可能夹行。
- 体积：+5,632 字节（12,515,854 → 12,521,486），没有新增第三方。

## 8.105 阶段29：`sources` 面板能取到源码（`location.href` 还回文档 URL）

### 问题

阶段24 起 Eruda 的 `sources` 面板一直显示 `Sorry, unable to fetch source code:(`。
Eruda 的 `_renderDef` 用 `bo()({url: location.href, dataType: "raw"})` 取源码，
而宿主给的 `location.href` 是**目录**（`file:///…/tests/`），读目录当然失败。

### 改法：把"目录 URL"和"文档 URL"分开

- `page_options.page_url` / `base_dir` 的语义**不变**，仍是目录：相对资源解析、
  锚点、`storage` 事件里的 `url`、脚本基址、Element URL shim 的基址都用它。
- 新增 `page_options.document_url`（`src/page.h`），`main.c` 的 `fill_page_options()`
  用 `_fullpath` 求绝对路径、`\` → `/`、拼成 `file:///C:/dir/page.html`；
  `path` 为空（纯内联/自检）不填。
- `page_litehtml.cpp` 的 `page` 多一个 `std::string document_url`；`page_create()`
  只接受 `file:///` / `http://` / `https://` 前缀；不填时 `host_document_url()`
  **退回 `page_url`**，旧行为不变。
- `js_host` 新增可选钩子 `document_url`（`src/js_dom.h`，紧跟 `page_url`）；
  `location.href` 优先走它，`pathname` 等仍维持 `"/"`。

### 验收

- 取源码链路（`tests/s29_source.html`）：`location.href =
  file:///C:/Users/…/tests/s29_source.html`；XHR `readyState=4 status=200 len=887`；
  `fetch status=200 len=887`，响应头是 `<!DOCTYPE html>\n<html>\n<head>…` 原文。
- 面板（`tests/s29_sources.html`，eruda 就绪后**点 `sources` tab**）：错误文案消失，
  面板铺满整页源码（探针页 48 行全部有行号，`<!DOCTYPE html>` 到 `</html>`）。
- 长文件（`tests/s29_long.html`，本页 160 行）：内部 `.luna-text-viewer` 的
  `scrollHeight=2208` / `clientHeight=719`，写 `scrollTop=400` 回读 400，滚动后
  顶行是第 34 行左右——长文件能滚到底，`sources` 阅读不受限。
- 一条被证伪的旧结论：之前记的“只铺首屏几行 / `scrollTop` 写回 0”不是布局或
  虚拟化边界，而是用 `eruda.get('sources').show()` 切面板时**没有隐藏 console**：
  `eruda-console` 与 `eruda-sources` 同时 `display:block`，console 的白底和日志把
  源码第 4 行起盖住。真实 UI 点 tab 走 `DevTools.showTool()`（先 `hide()` 其它
  active tool），console 变 `display:none`，源码完整可见。`#eruda-sources` 的
  `scrollHeight` 等于 `clientHeight` 也是因为它不是实际滚动容器（滚动在内部
  `.luna-text-viewer` 上）。另外 `getBoundingClientRect()` 对 `display:table-row`
  的 div 高度报 0（litehtml 的行盒口径），但绘制与行数正常。
- 回归：`--selftest-ui` 59/0、`--selftest-tray` 14/0、`--selftest-js` 185/0；
  三份语料 dump 与阶段26–28 基线**逐字节相同**（Vue `83D1041F…`、
  React `5324BF3B…`、pure-admin `FD33C0CF…`）。
- 体积：+2,560 字节（12,521,486 → 12,524,046），没有新增第三方。

## 8.106 阶段30 第一片：`location` 的 pathname / search / hash 拆真值

### 问题

阶段29 只把 `location.href` 换成了文档 URL，其余字段仍是写死的：
`protocol` 恒 `file:`、`origin` 恒 `file://`、`pathname` 恒 `"/"`、`search` 恒空。
SPA 的路由基址、eruda 的 URL 判断、按目录拼相对路径的库都拿不到真实分段。

### 改法

- `src/js_dom.cpp` 新增 `split_document_url()`（返回 `url_parts`：protocol / origin /
  host / hostname / port / pathname / search / hash），按 `#` → `?` →
  `scheme://authority` 的顺序切分。file URL 的 authority 为空，`origin` 就是
  `file://`，`pathname` 是 `/C:/…`；没有 authority 的 `about:` / `data:` 只填
  protocol + pathname。
- location 对象创建时用拆出的值填 `protocol` / `origin` / `pathname` / `search` /
  `host` / `hostname` / `port`（新增 port）。文档 URL 自带 `#…` 且没给 `--hash`
  时，把它作为初始 `location.hash`。
- 不做百分号解码（浏览器 `location.pathname` 也是编码后的原样），也不解析
  `..` / `.`；http(s) 走同一函数，离线只实测了 file: URL。

### 验收

- `tests/s30_location.html`：`href=file:///C:/Users/…/tests/s30_location.html`、
  `protocol=file:`、`origin=file://`、`pathname=/C:/Users/…/tests/s30_location.html`、
  `search=`、`host=`、`hostname=`、`port=`。
- `--hash "#/x"`：`hash=#/x`（其余字段不变）。
- 同页 `new URL(location.href)` 对照：`pathname` / `origin` 一致。
- 回归：`--selftest-ui` 59/0、`--selftest-tray` 14/0、`--selftest-js` 185/0；
  三语料 dump 与阶段26–29 **逐字节相同**（Vue `83D1041F…`、
  React `5324BF3B…`、pure-admin `FD33C0CF…`）。
- 体积：+1,536 字节（12,524,046 → 12,525,582），没有新增第三方。


## 8.107 Network 详情闭环：POST data / 响应体 / Type 列（阶段31）

### 之前的口径

阶段26 验的是 GET 本地 JSON：列表有 URL / 状态 / 大小，详情能看响应头与响应体，
但 “POST 的 `data`” 标为未验证；网络表的 Type 列实际空着，只有 Size / Time 有值。

### 结论：能力早已在链路里，缺的是两处头名大小写

- XHR：`send(body)` → chobitsu 的 `XhrRequest.handleSend` 把 body 放进
  `request.postData`；`readyState=4` 时 `handleDone` 读 `responseText` → `done`
  事件；chobitsu 把 `resTxt` 存进自己的 `Map`，`Network.getResponseBody` 取回，
  eruda 的 `_loadingFinished` 再写进请求对象。
- fetch：`RequestInit.body` 同样进 `postData`；响应体走 `clone().text()`。
- 真正缺的是：eruda `_updateType()` 按**小写** `resHeaders["content-type"]`
  判类型；宿主把响应头原名（`Content-Type`）喂过去，Type 列就是空。

### 改动（`src/js_dom.cpp`，两处）

- `headers_enumerate` 的 `forEach` 键改成小写——Fetch 规范里 header list 的名字
  一律小写，`Response.headers` 的遍历也应当如此；值不动。
- XHR `getAllResponseHeaders()` 输出前把每行头名转小写（值不动），
  chobitsu 的 `XhrRequest` 拿到的 `resHeaders` 与 Chrome 的形状一致。

### 验收

- `tools/net_echo.py` 在 `127.0.0.1:18765` 回显 method / path / content-type /
  `X-Probe` / body（只监听回环，不落盘）。
- `tests/s30_net_post.html`：XHR POST `{"hello":"xhr"}`、fetch POST
  `{"hello":"fetch"}`，注入后发，跑完读 eruda 账本：
  - `data` 分别是两段原文；`resTxt` 是回显 JSON 全文；req / res headers 都有值。
  - 详情面板四段：Request Data、Request Headers、Response Headers、Response Body。
  - Type 列 `json`，Size 117 / 121，status 200。
  - 真实点击路径：点 `tr.luna-data-grid-node` → `_selectedRequest=POST echo` →
    详情展开（不是只有内部赋值才管用）。
- 回归：59/0、14/0、185/0；三语料 dump 逐字节不变；exe 体积不变
  （12,525,582），zip +19 → 5,366,893 字节（哈希随之变化）。

### 边界

页面加载期（eruda 注入前）的请求仍不在表里；Size 来自
`Content-Length` / 响应体长度折算，不是网络层真实字节数；没有瀑布图与耗时分解；
`file://` 不能 POST，所以探针走回环 HTTP。


## 8.108 阶段32：eruda 初始化期 MutationObserver 报错的复核与可诊断化

### 问题

阶段24 的边界里记着：eruda 初始化期会打一条
`[js] MutationObserver 回调出错：TypeError: cannot read property 'get' of undefined`
（当时判断是 chobitsu 内部按 client id 取表），不阻塞面板构建，但一直是
ADMISSION 里挂着的已知缺陷。

### 复核：当前构建不再复现

在当前阶段31 的构建上逐场景搜 stderr 与 `--dump-log`，命中数都是 0：

| 场景 | 结果 |
|---|---|
| `tests/s30_location.html` + `--devtools`，settle 300 / 800 / 1200 / 1800 ms | 0 |
| `tests/net_panel.html`（network 有 3 条请求、详情展开） | 0 |
| `tests/s29_sources.html`（点真实 sources tab） | 0 |
| `tests/async_observe.html`（自建 MutationObserver，三类记录） | 0 |
| React / pure-admin 语料 + `--devtools` | 0 |
| 窗口态（隐藏窗口跑 5 s，`--devtools`） | 0 |
| `tests/s32_toggle.html`：eruda.hide/show 各两次 | 0 |

代码侧也核对了一遍：eruda 全局只有 **1 个** `MutationObserver`（模块里的
`handleMutation`，按 attributes / childList / characterData 分发）。带 `.get`
的候选里，`elements._rmCfg()` 用的是 `this._devtools.get("settings")`，而
其它插件的 `_rmCfg()` 用 `this._container.get("settings")`；但 elements 的构造器
`this._devtools=n` 在 `init` 前就赋值，当前初始化顺序走不到未定义的那一拍。
宿主这边 `MutationObserver` 的记录形状由 `tests/async_observe.html` 的 37 项断言
覆盖，没有缺字段。

### 改动：把回调异常从 stderr 挪到 console + 运行日志

不改 vendored `assets/eruda.js`。`mut_flush()` 里回调抛异常原本只
`fprintf(stderr, ...)`，现在改走 `console_push(engine, 2, ...)`：
带完整 `js_exception_text`（有 stack 时一并带上），进 eruda console 的环形缓冲，
同时由日志汇落 `%LOCALAPPDATA%\mini-ele\logs\mini-ele.log`。这样万一在未覆盖的
页面复发，现场不再只存在于启动它的那个控制台。

### 验收

- 上表 8 个场景 0 命中；`%LOCALAPPDATA%\mini-ele\logs\mini-ele.log` 里也搜不到。
- 回归：59/0、14/0、185/0；三语料 dump 逐字节不变
  （`83D1041F…` / `5324BF3B…` / `FD33C0CF…`）。
- 体积 12,525,582 → **12,526,094**（+512）；zip 5,366,815；
  `build/dist` 46 文件 14,939,761；没有新增第三方。

### 结论与边界

旧口径在当前构建上已经过期，ADMISSION 里那句话删掉，改成“阶段32 复核不再出现”。
但不能证明它在所有页面永远不会出现——所以保留新加的 console/日志通道；
真复发时，日志里会有带 stack 的完整异常，而不是只有一行 message。


## 8.109 阶段33：location / history 真栈

### 问题

阶段17 起 `location` 只给“读得到”的静态字段：`assign/replace/reload` 是
no-op，`history.pushState/replaceState` 只写 `state`，`back/forward/go` 也是
no-op。hash 模式勉强能用，但 web history 的 `router.push` 不改 `href`，
`history.state` 也不跟条目走。

### 改法

`js_engine` 增加一份 history 栈：每条记 `{JSValue state, std::string url}` 与
当前下标；初始条目就是文档 URL、`state=null`。`location` 的 `href/search/hash`
改成 getter/setter，真值是引擎里的 `page_href/page_search/page_hash`。

- `pushState(state,title,url)`：解析 URL（相对地址按当前 href 折绝对，
  `.`/`..` 归一），丢掉当前位置之后的条目，压入新条目并同步 `location`。
- `replaceState`：只替换当前条目。
- `back/forward/go(delta)`：切下标、同步地址，先派 `popstate`（`state` 是目标
  条目的 state），hash 变了再派 `hashchange`（带 `oldURL/newURL`）。
- `location.assign(url)` / `replace(url)`：走同一套；`replace` 替换当前条目。
- `location.href/search/hash` 赋值等价于同文档导航。
- 同文档判定按 `protocol + host + pathname`；指向另一个 HTML 时 console 报
  “跨文档导航暂不支持”，不改地址。`reload()` 同样报明原因。

### 验收

`tests/s33_history.html` 走完整链路：

| 步骤 | 结果 |
|---|---|
| init | `len=1 state=null` |
| push1 / push2 | `len=2/3`、`href=#/one/#/two`、`state={"p":1}/{"p":2}` |
| back | `state={"p":1}`，事件 `popstate:{"p":1}` + `hashchange:#/two->#/one` |
| forward | `state={"p":2}`，`hashchange:#/one->#/two` |
| go(-2) | 回初始条目 `state=null`、hash 清空 |
| replaceState | `len` 不变、`href=#/three`、`state={"p":3}` |
| assign/replace | `len` 按 push/replace 变化、`hashchange` 都到 |
| search/hash 赋值 | `href=?q=1#/five`、再 `#/six`，`len` 各加 1 |
| 跨文档 assign | 地址不动，console 一条“跨文档导航暂不支持” |

带 `--devtools` 跑同一页 0 异常。回归 59/0、14/0、185/0；三语料 dump
逐字节不变（`83D1041F…` / `5324BF3B…` / `FD33C0CF…`）。体积
12,526,094 → **12,542,990**（+16,896），zip 5,372,371，dist 46 文件
14,956,657，没有新增第三方。

### 边界

- 阶段33 当时是单文档页面：跨文档导航不会加载新 HTML、`reload()` 不支持；
  这两条已由阶段34（§8.110）补成真导航，这里只保留历史语境。
- `popstate/hashchange` 同步派发；浏览器是任务队列，依赖“回到事件循环再读”
  的代码可能看到时序差异。
- `history.state` 只读；`pushState` 的 URL 没有做 origin 安全校验。

## 8.110 阶段34：锚点 + 跨文档导航 + reload

### 问题

阶段33 的 history 真栈只覆盖同文档。`<a href="other.html">` 点击仍走
`on_anchor_click` 的同文档路径，`location.assign/replace` 指向另一个 HTML 时
只在 console 报“跨文档导航暂不支持”；`location.reload()` 也没有宿主钩子。
另外，跨文档导航后新页面的 `location` 看不到 `?query#hash`。

### 设计：JS 只发意图，主循环重建

页面不能在自己的 JS 调用里销毁自己的 QuickJS 上下文。阶段34 把导航拆成
“意图 → 下一帧重建”两段：

- `js_host` 新增 `request_navigation(user, url, replace)` 与
  `request_reload(user)`。JS 层先调钩子；钩子接受就直接返回，不销毁页面。
- `js_engine_request_navigation()` 是页面层用的包装：`<a href>` 点击统一走
  `location_navigate`，相对地址折绝对、判同文档；同文档立即 push/replace 并派
  `hashchange`，跨文档交给宿主。
- `page_litehtml.cpp` 的 `page` 记 `pending_nav / pending_nav_url /
  pending_nav_replace / pending_reload / pending_reload_url`。宿主钩子只接受
  `file:///`：`/C:/…` 还原成 `C:\…`、`%xx` 解码、`/`→`\`；query/hash 从文件
  路径里剥掉，但完整 URL 另存，留给新文档的 `location`。
- 主循环每帧在重建段之前取 `page_take_navigation()` / `page_take_reload()`，
  写 `g_pick_path / g_pick_document_url / want_reload`；重建仍只在一个地方，
  用 `load_page_doc(path, w, h, parser, document_url)` 把完整 URL 交给
  `page_options.document_url`，所以 B 页拿到的 `href` 是
  `file:///…/s34_nav_b.html?from=assign`，`search=?from=assign`。
- `location.reload()` 不重读启动参数：宿主钩子用新增的
  `js_engine_get_href()` 抓当前 `location.href`（含 `?query#hash`），主循环据此
  重新加载同一 URL。`--hash` 只在第一页生效（`fill_page_options()` 拷一份后清空
  `g_start_hash`），否则 A 页的 `#/foo` 会被硬塞进 B 页（实测踩到）。
- 锚点路径：`olive_container` 保存 `js_engine*`，`on_anchor_click(url)` 交给
  `js_engine_request_navigation(js, url, 0)`；`target=_blank` 目前也按同标签。

### 验收

真窗口 900×600，`tests/s34_nav_a.html` / `tests/s34_nav_b.html`：

| 步骤 | 结果 |
|---|---|
| A 页 `<a href="s34_nav_b.html">` | 载入 B，标题“阶段34 B”，`href=file:///…/s34_nav_b.html` |
| B 页回 A 链接 | 载入 A，日志 `JS 导航 → …s34_nav_a.html（assign）` |
| 同文档 `<a href="#/foo">` | 地址不变，`hashchange … a.html -> … a.html#/foo` |
| assign 带 query | B 页 `href=…?from=assign`、`search=?from=assign` |
| replace 带 query | B 页 `?from=replace`，日志 `（replace）` |
| reload（初始 `#/foo`） | 重载同一 URL，日志 `URL：…s34_nav_a.html#/foo`，hash 不丢 |
| 初始 `--hash` + 跨文档 | B 页 `hash=`，A 的 `#/foo` 不再串页 |

`--selftest-js` / `--selftest-ui` / `--selftest-tray` 全通过；三语料 dump
逐字节不变（`83D1041F…` / `5324BF3B…` / `FD33C0CF…`）。体积
12,542,990 → **12,546,574**（+3,584），zip 5,372,712，dist 46 文件
14,960,241，没有新增第三方。

### 边界

- 跨文档只认 `file:///`；`http(s)://` 仍被宿主拒绝，console 保留原警告。
- 文档级后退栈没有做：`assign` 后 `history.back()` 仍只在当前文档的栈里走。
- `target=_blank` 不新开标签，按同标签处理。
- 跨文档重建走 `load_page_doc()`，没有复制 `load_page()` 里的崩溃上下文/提示段，
  是阶段34 留下的一个小分叉。
- `popstate/hashchange` 仍是同步派发；`<a>` 同 URL 重复点击是否新增条目未按浏览器
  语义收口。

## 8.111 阶段35：跨文档后退栈

### 问题

阶段34 让跨文档 `assign/replace` 能加载新 HTML，但 `history.back/forward/go` 仍只在
当前文档的 `history_entries` 里走：新文档的 JS 栈只有它自己一条，退不回上一份文档。
`history.length` 也只报本页条数。

### 设计：页内先走，越界交宿主

- `js_host` 新增 `request_history_go(user, delta)` 与 `history_length(user)`。
- `history_go/back/forward` 先算本页目标：落在 `history_entries` 内就 `history_move_to`
  （`popstate/hashchange` 照旧）；越界把差值交给宿主：
  `target < 0` 交 `target`，`target >= size` 交 `target - (size - 1)`。
- `page` 记 `pending_history / pending_history_delta`；主循环消费后按标签的文档栈跳转。
  跳转只写 `g_pick_path / g_pick_document_url`，仍走唯一的
  `page_destroy → load_page_doc → page_create` 重建段，并置 `hist_hop` 避免二次压栈。
- 每个 `tab_slot` 带一条 `hist_urls[16]` 文档 URL 栈：`assign` 压栈、
  `location.replace`/`history.replaceState` 替换当前并截断前进、`reload` 只替换当前条；
  满了丢最旧一条。`doc_url_for_path()` 与 `page_url_to_path()` 负责路径 ↔ `file:///`。
- `history.length = 文档条数 + 本页同文档条数 - 1`。条数在 `page_create` 前通过
  `page_options.doc_history_len` 传进去，保证首段内联脚本读到的就是正确值。
- 同文档 `pushState/hash` 改 `location.href` 后，主循环每帧用 `page_get_href()` 回写
  当前文档条，跨文档退回本页时 URL（含 `?query#hash`）不丢；`history.state` 仍随旧
  QuickJS 引擎销毁，回退后为 `null`。
- 顺带修 F5/菜单重载：先取当前 `location.href` 再重载，不再丢 `?query#hash`。

### 验收

真窗口 1000×720，`tests/s35_doc_a.html` → B → C：

| 步骤 | 结果 |
|---|---|
| A `assign` → B | 标题“阶段35 B”，`href=…s35_doc_b.html?from=a`，`history.length=2` |
| B `assign` → C | `href=…s35_doc_c.html?from=b`，`length=3` |
| C `back` | 回到 B，`?from=a` 保留，`length=3` |
| B `back` | 回到 A，`length=3` |
| A `forward` → B → `forward` → C | 两级前进都命中正确文档 |
| C `go(-2)` | 直接回到 A |
| A `go(+2)` | 直接回到 C |
| A `replace` → C | `?from=replace`，`length=1`（前进条目已截断） |
| C 上 F5 | 重载后仍是 `?from=replace`，`length=1` |
| A `pushState(?p=1)` → B → `back` | 回 A 时 URL 是 `…s35_doc_a.html?p=1`，`length=2`，`state=null` |

`--selftest-js` / `--selftest-ui` / `--selftest-tray` 全通过；三语料 dump
逐字节不变（`83D1041F…` / `5324BF3B…` / `FD33C0CF…`）。体积
12,546,574 → **12,550,670**（+4,096），zip 5,374,461，dist 46 文件 14,964,337，
没有新增第三方。

### 边界

- 文档栈只存 URL；旧文档的 `history.state`、同页多条 `pushState` 条目不跨文档恢复。
- 跨文档回退不补发 `popstate`（新文档脚本重新执行，事件对象无处可取）。
- 每标签上限 16 个文档；更旧的条目丢弃，`go(-N)` 超出范围时原地不动（日志记“历史跳转越界”）。
- 只认本地 `file:///`；`http(s)://`、`target=_blank` 新标签仍未做。
- 多标签栈互相独立，但当前只对活动标签派发；后台标签的定时器导航仍未覆盖。

## 8.112 阶段36：`target=_blank` 同进程新标签

### 问题

阶段34/35 让同标签点击能跨文档并保留后退栈，但 `<a target="_blank">` 仍被当作当前
标签处理：新页面会覆盖旧标签，两边共用一条文档历史。真实浏览器里 `_blank` 是“开一个
新浏览上下文”，历史互相独立；`window.open` 返回的 `window` 还要能拿到 `opener`。

本阶段只补“同进程新标签”这一半：`_blank` 不再覆盖当前页，历史互相独立；`window.open`
保持独立的进程窗口行为不动，避免改坏已有的多窗口能力。

### 设计：JS 只发意图，主循环插标签

- `js_host` 新增 `request_new_tab(user, url)`，`js_engine_request_new_tab()` 用
  `url_join_absolute` 把 `href` 折成绝对 URL；只收 `file:///`，其它协议直接
  `console_push` 报“只支持本地 file:/// 新标签”，不静默改成同标签。
- `page` 只记 `pending_new_tab / pending_new_tab_url`；`host_request_new_tab()` 再做一次
  `file:///` 与 `page_url_to_path()` 校验（路径解码仍只在主循环做一套）。
- `on_anchor_click()` 读 `get_attr("target")`，`_stricmp(target, "_blank") == 0` 时先走
  `js_engine_request_new_tab`；宿主接受就直接 return，不再走同标签导航。其它 target
  （`_self` / `_top` / `_parent` / 命名窗口）保持当前标签语义。
- 主循环在 `page_take_reload` 之后消费 `page_take_new_tab`，把结果暂存为
  `new_tab_url / new_tab_pending`；真正的插标签在“动 tabs[]”的唯一一段里：
  - 满 6 个标签 → 只记日志，不回落同标签；
  - URL 解码失败 → 只记日志；
  - 否则 `make_blank_page()` + `tab_insert(tab_active + 1)`，切到新标签，写
    `g_pick_path / g_pick_document_url`，下一帧由唯一的重建段
    `page_destroy → load_page_doc → page_create` 载入。
- 新标签 `hist_count` 从 0 开始；重建段看到 `fresh_tab_pending` 就把 `anticipated`
  定为 1，载入后文档栈恰好一条；重建末尾清零。旧标签的 `hist_urls[]` 不被触碰，
  A/B/C 三条历史各自独立。
- 新标签一律按 `noopener` 处理：window 全局显式
  `JS_SetPropertyStr(ctx, global, "opener", JS_NULL)`。页面里
  `window.opener === null` 与浏览器的 noopener 分支一致，也不会摸到 `undefined`。

### 验收

真窗口 1000×720，`tests/s36_doc_a.html`：

| 步骤 | 结果 |
|---|---|
| A 点 `target="_blank"` 链接 | 活动标签右侧出现“阶段36 B”，B 的 `href=…s36_doc_b.html?from=blank`，`search=?from=blank`，`length=1`，`opener=null` |
| B 按钮 `location.assign` → C | 标签标题变“阶段36 C”，C `href=…s36_doc_c.html?from=b`，`search=?from=b`，`length=2` |
| C 点 `history.back()` | 回到 B，仍是 `?from=blank`，`length=2` |
| 切回 A 标签 | A 仍是 `length=1`，没有被 B/C 的历史污染 |

`--selftest-js` 185 OK / 0 FAIL、`--selftest-ui` 59 / 0、`--selftest-tray` 14 / 0。
三语料 dump 与阶段35 基线逐字节一致（Vue `83D1041F…`、React `5324BF3B…`、
admin `FD33C0CF…`）。体积 12,550,670 → **12,554,254**（+3,584），zip
5,375,495，dist 46 文件 14,967,921，没有新增第三方。

### 边界

- 只认本地 `file:///`；`http(s)` 的新标签仍没有网络文档栈，报不支持。
- 标签上限仍是 6 个；满员时 `_blank` 不打开，也不回落成同标签覆盖当前页。
- `window.open` 没有改成新标签：仍由 `mini_ele_spawn_window` 开独立进程窗口。
- 没有 WindowProxy / `postMessage` 跨标签通道，`window.opener` 恒为 `null`；
  新标签拿不到打开者，打开者也拿不到新标签的引用。
- `_top` / `_parent` / 命名窗口仍按当前标签处理，没有多窗口语义。
- 新标签只保证“第一次载入”走 `fresh_tab_pending` 这条路径；后台标签的定时器导航
  仍未覆盖。

## 8.113 阶段37：HTTP(S) 顶层文档

### 问题

阶段36 之前，`load_page_doc()` 只 `read_file(path)`，`fill_page_options()` 只按本地路径
推 `base_dir` / `document_url`；`location.assign`、文档历史跳转与 `target=_blank`
也只接受 `file:///`。HTTP 字节层（WinHTTP、远程图片、网络脚本、fetch）其实已经在
`net_win.cpp` 与 `js_dom.cpp` 里存在，缺的是把“顶层文档”接到这条线上。

### 设计

- `main.c` 新增 `is_http_url()` 与 `read_document()`：本地路径仍走 `read_file()`；
  `http(s)` 走 `mini_ele_http_request()`，15 s 超时，只收 2xx，把响应体抄成以
  `'\0'` 结尾的 C 字符串。请求前剥掉 `#片段`，但 `document_url` 保留完整 URL。
- `fill_page_options()` 对 HTTP 文档把 `base_dir` 设为 URL 最后一段之前
  （例如 `http://host/a/b.html?x=1` → `http://host/a`），`document_url` 保留原串；
  `page_create()` 的 `page_url` 在 HTTP 基准下直接是 URL 目录，不再套
  `file:///`。
- `page_litehtml.cpp`：`resolve_url()` 对 HTTP 目录做 URL 拼接（根路径拼回
  origin、`//host` 补协议）；`import_css()` 增加 HTTP 分支，`<link rel=stylesheet>`
  与 `@import` 的 2xx 响应进入 litehtml；`host_net_fetch()` 把相对 `fetch()` 落到
  文档 URL 目录；`host_request_navigation()` 与 `host_request_new_tab()` 接受
  `http(s)`。
- `js_dom.cpp`：`page_dir_of()` / `script_base_dir()` 不把 HTTP 目录交给
  `_fullpath`；`fetch_script_bytes()` 在 HTTP 文档下先把相对 `src` 折成绝对 URL 再走
  WinHTTP；`js_engine_request_new_tab()` 放行 `http(s)`。
- `main.c` 的文档历史/新标签用 `doc_target_for_url()`：`http(s)` 原样保留，
  `file:///` 才走 `page_url_to_path()`。`doc_url_for_path()` 对 HTTP 文档直接返回
  URL，历史栈里不会出现 `file:///http://…`。

### 验收

离屏与真窗口 1000×720，`tests/s37_http.html` + `s37_http_b.html`：

| 步骤 | 结果 |
|---|---|
| CLI `--html http://127.0.0.1:8123/s37_http.html` | 标题 `阶段37 HTTP 顶层文档`，`location.href` 为真实 URL，`length=1`；外链 CSS、外链 JS、相对 fetch、相对图片全部生效 |
| A 点同标签 `A → B` | B `href=…s37_http_b.html?from=a`、`search=?from=a`、`length=2` |
| B 点 `history.back()` | 回到 A，`href=…s37_http.html`、`length=2` |
| A 点 `target="_blank"` | 活动标签右侧出现第二标签，B `?from=blank`、`length=1` |
| 新标签 B 点 `location.assign` | 同标签载入 A `?from=b`、`length=2` |
| 切回原标签 | 原标签仍是 A 无 query、`length=2`，历史未被新标签污染 |
| 真实 `https://example.com/` | 标题 `Example Domain` 与正文取回成功（该站没有显式文字色，受系统暗色默认影响，见边界） |

服务端日志逐条出现 `s37_http.html`、`s37_http.css`、`s37_http.js`、`s37_pixel.png`、
`s37_data.json`，证明相对资源确实按 HTTP 目录请求。自检
`--selftest-js` 185/0、`--selftest-ui` 59/0、`--selftest-tray` 14/0；三语料 dump
与阶段36 基线逐字节一致（Vue `83D1041F…`、React `5324BF3B…`、admin `FD33C0CF…`）。
体积 12,554,254 → **12,560,398**（+6,144），zip 5,378,332，dist 46 文件 14,974,065，
没有新增第三方。

### 边界

- 只做 GET 顶层文档；没有 cookie / 鉴权 / POST 表单 / 缓存 / 离线。
- WinHTTP 会跟随重定向，但 `document_url` 仍是原始 URL，跨主机重定向后相对资源
  可能仍按原目录解析。
- 不主动解 gzip，也不按 `Content-Type` 的 charset 转码；非 UTF-8 文档可能乱码。
- 网络文档里的相对 `type=module` 仍走 `path_resolve`，未按 URL 归一化（阶段41 已修）；本条只保证
  经典外链脚本。
- 默认文字色仍取系统明暗主题；`color-scheme` / `light-dark()` 没有完整实现，
  只写 `color-scheme` 的站点（如 example.com）可能文字与背景对比不足。
- `window.open` 仍是独立进程窗口，没有 WindowProxy / `postMessage`；`_top` /
  `_parent` / 命名窗口仍按当前标签处理。

## 8.114 阶段38：HTTP 文档元数据（最终 URL + charset）

### 问题

阶段37 已经能载入 HTTP 顶层文档，但两个真实站点问题没解决：

1. WinHTTP 默认跟随 301/302，但 `document_url` 仍是请求前的 URL。跨目录重定向后，
   `base_dir` 还按旧目录算，相对 CSS/图片/fetch 会 404；`location.href` 也不是浏览器
   里看到的最终地址。
2. 文档字节直接按 UTF-8 交给 Lexbor。GBK/GB2312/GB18030 中文站点会整页乱码，
   标题也跟着错。

### 设计

- `net_win` 的 `mini_ele_http_request()` 增加可选 `out_final_url`。在
  `WinHttpReceiveResponse()` 之后用 `WINHTTP_OPTION_URL` 查询最后一跳 URL；查询长度时
  `ERROR_INSUFFICIENT_BUFFER` 也算成功，再取 UTF-8 字符串。调用方用
  `mini_ele_bytes_free()` 释放。
- `main.c` 的 `read_document()` 把最终 URL 交回。若原 URL 带 `#片段` 而最终 URL 没有，
  把片段补回去（重定向目标自己带 `#` 时不补）。`load_page()` / `load_page_doc()` 用最终
  URL 调 `fill_page_options()`，所以 `base_dir` 与 `document_url` 都落在最后一跳目录；
  本地文档仍保留调用方传入的完整 `?query#hash`。
- charset 判定顺序：`Content-Type` 里的 `charset=` 优先；没有就扫文档前 4 KB 的
  `<meta charset>`。只对明确声明的非 UTF-8 编码转码：GBK/GB2312 → 936，
  GB18030 → 54936，Big5 → 950，Shift_JIS → 932，EUC-KR → 949，
  Windows-1252/ISO-8859-1 → 1252。转换走
  `MultiByteToWideChar` → `WideCharToMultiByte(CP_UTF8)`，失败保留原字节并继续。
- 未声明 charset 的 UTF-8 文档不做任何事；未知 charset 也不猜，避免把正常页面转坏。

### 验收

`tests/s38_server.py`（127.0.0.1:8124）：

| 用例 | 结果 |
|---|---|
| `/old/s38_redirect.html` 302 → `/new/s38_final.html?from=redirect` | 日志最终 URL 为 `…/new/s38_final.html?from=redirect`；`location.href` 同值；相对 CSS、图片、`fetch('s38_data.json')` 都从 `new/` 取到 |
| `/s38_gbk.html`，响应头 `text/html; charset=gbk` | 日志 `345 → 383 字节`；标题 `阶段38 GBK 文档`，正文中文正常 |
| `/s38_meta_gbk.html`，响应头不带 charset，文档内 `<meta charset=gbk>` | 日志 `198 → 222 字节`；标题 `阶段38 META GBK 文档`，正文中文正常 |
| 真窗口 1000×720 | 重定向页显示最终 URL、蓝色标题线、图片边框与 fetch JSON；GBK 页标题与正文无乱码 |

`--selftest-js` / `--selftest-ui` / `--selftest-tray` 全过；三语料 1280×800 dump
与阶段37 基线逐字节一致（Vue `83D1041F…`、React `5324BF3B…`、admin `FD33C0CF…`）。
体积 12,560,398 → **12,562,958**（+2,560），zip 5,380,386，
dist 46 文件 14,976,625，没有新增第三方。

### 边界

- 只认响应头或文档前 4 KB 的 `<meta charset>`；两者都没有、字节又不是 UTF-8 的文档
  仍会乱码，不做统计式自动探测。
- `ISO-8859-1` 按 Windows-1252 处理（浏览器实际也常这样），不是严格 Latin-1。
- 重定向后的外链 CSS / 经典脚本请求仍以请求 URL 为基准；只有顶层文档的
  `base_dir` / `document_url` 跟着最终 URL 走。
- 没有 cookie / 鉴权 / gzip / POST 顶层文档；`window.open` 仍是独立进程窗口；
  网络文档里的相对 `type=module` 仍未按 URL 归一化（阶段41 已修）。

## 8.115 阶段39：`light-dark()` 与 `color-scheme` 默认色

### 问题

`https://example.com/` 在阶段37/38 能取回标题 `Example Domain`，但页面是白字白底，
正文几乎不可见。站点只用一条 CSS：

```css
html { color-scheme: light dark; background: light-dark(#eee, #222); }
```

它既没有显式 `color`，也没有 `light-dark()` 之外的兜底色。引擎当时有两个缺口：
litehtml 的颜色解析不认 `light-dark()`，`color-scheme` 又解析成紧凑串 `lightdark`，
默认色判断只认带空格的 `light dark`，于是把 `dark` 当成"强制深色"，
默认正文色给成白色；背景的 `light-dark()` 又没解析出来，页面仍用浅底。

### 设计

- `deps/litehtml/src/web_color.cpp` 增加 `parse_light_dark_func()`：
  只接受 `CV_FUNCTION`、函数名 `light-dark`、非空 `document_container`；
  `parse_comma_separated_list(tok.value)` 必须正好两组、每组非空；按
  `container->is_dark_mode()` 选第一或第二组，组内必须恰好一个 token，再递归
  `parse_color()`。分支里的颜色可以是 hex、`rgb()`、`hsl()`、命名色或嵌套。
- `parse_func_color()` 改为接收 `document_container*`，先试 `light-dark`，再走
  `rgb/rgba`、`hsl/hsla`；`parse_color()` 把 `container` 透传下去。`parse_color` 的
  声明来自 `web_color.h`，不再重复前置声明。
- `deps/litehtml/src/css_properties.cpp` 的默认色判断补上紧凑写法：
  `m_color_scheme == "lightdark"` / `"darklight"` 与带空格的 `light dark` /
  `dark light` 一样按"跟随系统"处理；只有单独 `dark` 才强制深色默认色。
- 选择分支只看 `is_dark_mode()`（Windows/SDL 系统主题），不跟元素自己的
  `color-scheme` 走。

### 验收

| 用例 | 结果 |
|---|---|
| `tests/s39_lightdark.html`，`html` 背景 `light-dark(#eee,#222)`、`body` 色 `light-dark(#111,#eee)`、`h1` 色 `light-dark(#0b63b6,#7fc4ff)` | 1000×700 离屏：浅灰底、黑正文、蓝标题，说明系统浅色主题选中第一分支 |
| `https://example.com/` 1000×700 离屏 | 浅底黑字，正文与多语言段落可读；标题 `Example Domain` |
| `https://example.com/` 1000×720 真窗口 | 同上，短时间黑帧后正常出页；日志 `HTTP 文档最终 URL：https://example.com/（charset=utf-8）`、`载入 https://example.com/（标题：Example Domain）` |

三套自检 `--selftest-js` 185 OK / 0 FAIL、`--selftest-ui` 59 OK / 0 FAIL、
`--selftest-tray` 14 OK / 0 FAIL。三语料 1280×800 dump 与阶段38 基线逐字节一致
（Vue `83D1041F…`、React `5324BF3B…`、admin `FD33C0CF…`）。
体积 12,562,958 → **12,566,030**（+3,072），zip 5,381,952，dist 46 文件
14,979,697，没有新增第三方。

### 边界

- `light-dark()` 只按系统主题选分支；元素级 `color-scheme: light` / `dark` 的局部
  强制还没实现，`color-scheme: only light` 等值也未细分。
- 系统深色分支未在本机实测（当前 Windows 是浅色主题）；代码路径与浅色分支对称，
  但真窗口证据只有浅色分支。
- `light-dark()` 只接在颜色属性上；`background` 简写、`border-color`、渐变里的
  颜色都走同一个 `parse_color`，但还没有逐一造夹具。
- `example.com` 的 `/s.js` 仍有 `TypeError: not a function`，与本阶段颜色修复无关，
  未作为阻塞项。

## 8.116 阶段40：HTTP cookie / 会话

### 问题

阶段37/38 能加载网络文档，但 `do_http()` 每个请求都 `WinHttpOpen` 一次。WinHTTP 的
cookie jar 是 session 级的：新建 session 等于把 `Set-Cookie` 丢掉，登录页下发的
session cookie 不会带到后续图片 / CSS / fetch，也不会带到 302 链的下一跳。

### 设计

- `src/net_win.cpp` 增加 `http_session()`：进程级静态 `HINTERNET`，首次用
  `WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY` 打开，失败回退 `DEFAULT_PROXY`；成功后不关闭，
  随进程退出回收。
- `do_http()` 与 `do_http_download()` 共用该 session；错误分支只关 request / connect，
  不再 `WinHttpCloseHandle(session)`。
- 每个请求仍按自己的 `timeout_ms` 调 `WinHttpSetTimeouts(session, ...)`；当前请求串行，
  下个请求会重新设置。
- `Set-Cookie` / `Cookie` / 302 链 / Path / Domain 匹配全部交给 WinHTTP 自己的策略，
  没有手写 cookie 解析；下载也能带已有登录 cookie。

### 验收

`tests/s40_server.py`，127.0.0.1:8130：

| 用例 | 结果 |
|---|---|
| `/s40_cookie.html`，响应 `Set-Cookie: sid=abc123; Path=/; HttpOnly`，页面含
`/s40_pixel_cookie.png` | 文档请求 `cookie=(none)`；图片请求 `cookie=sid=abc123`，说明
Set-Cookie 已进 jar 并自动带到资源请求 |
| `/s40_redir` 302 → `/s40_redir2`（同时 `Set-Cookie: hop=one`）→ `/s40_after`
（同时 `Set-Cookie: hop2=two`） | `redir2 cookie=hop=one`、`after cookie=hop2=two; hop=one`；
最终页正文 `Cookie: hop2=two; hop=one` |
| 真窗口 1000×720 打开 `/s40_redir` | 最终页显示 `Cookie: hop2=two; hop=one`，截图
`build/_s40_win_redirect.png` |

三套自检 `--selftest-js` 185 OK / 0 FAIL、`--selftest-ui` 59 OK / 0 FAIL、
`--selftest-tray` 14 OK / 0 FAIL。三语料 1280×800 dump 与阶段39 基线逐字节一致
（Vue `83D1041F…`、React `5324BF3B…`、admin `FD33C0CF…`）。
体积 12,566,030 → **12,566,030**（+0），zip 5,381,952 → **5,381,958**（+6），
dist 46 文件 14,979,697，没有新增第三方。

### 边界

- cookie 只存在进程内，退出即丢；没有跨进程持久化，也没有 cookie 管理界面。
- `document.cookie` 仍是 `src/js_dom.cpp` 的 `g_engine->cookies` 内存表，与 WinHTTP
  自动 jar 不互通：JS 写入的 cookie 不会自动进 HTTP 请求，HTTP `Set-Cookie` 也不会
  出现在 `document.cookie`。
- HttpOnly / Secure / SameSite / Domain / Path 的细节没有单独造夹具，当前依赖 WinHTTP
  自带策略；下载已共用 session，但没有单独造“登录后才可下载”的鉴权夹具。
- 仍是单线程串行请求；共享 session 的超时设置按每个请求覆盖，并发请求不在当前模型内。

## 8.117 阶段41：网络文档的相对 `type=module`

### 问题

阶段17 第九片已能让模块 loader 取 `http(s)` 字节，阶段37 也让网络文档的外链脚本可加载；
但网络文档的**入口模块**（`<script type="module" src="./entry.js">`）仍走
`path_resolve(base_dir, src)`。`path_normalize()` 会把 URL 里的 `//` 当重复斜杠折掉，
`http://host/dir/entry.js` 变成 `http:/host/dir/entry.js`；loader 随后按本地文件读取，
入口模块永远加载不出来。根路径动态 `import("/dir/x.js")` 也走"页面目录 + 根路径"，
会得到 `/app/static/x.js` 而不是站根 `/static/x.js`。

### 设计

- 入口模块分支增加 `http_base` 判断：`script.src` 是绝对 URL 时原样使用；页面是网络文档
  且 `src` 是相对路径时，用 `url_resolve(base_dir + "/", script.src)` 折成绝对 URL；
  本地文档继续走 `path_resolve()`，保持阶段17 的站根路径补丁。
- `mini_ele_module_load()` 处理前导 `/` 的模块名时，若 `host->page_url` 是 URL，改用
  `url_resolve(page_url, name)` 解析到 origin；本地文档仍用 `script_base_dir()` 拼页面目录。
- `mini_ele_module_normalize()` 已有"引用方是 URL 时用 `url_resolve`"的分支，本阶段只补齐
  入口与 loader 两条断点；模块缓存键因此是稳定的绝对 URL。

### 验收

`tests/s41_server.py`（127.0.0.1:8131）静态服务 `tests/`；`tests/s41_module.html` 的入口是
`<script type="module" src="./s41_entry.js">`，入口 `import './s41_dep.js'`，再
`import('/s41_dyn.js')`。

| 用例 | 结果 |
|---|---|
| `http://127.0.0.1:8131/s41_module.html` 1000×700 离屏 | 页面显示 `静态模块：dep-ok`、`动态模块：dyn-ok`；服务器日志 4 个 200（html / entry / dep / dyn） |
| 同上，模块加载日志 | `[mod] load http://127.0.0.1:8131/s41_dep.js`、`[mod] load http://127.0.0.1:8131/s41_dyn.js`，没有 `http:/...` 或本地路径 |
| 真窗口 1000×720 | 同样显示静态 / 动态两行，截图 `build/_s41_win.png`；日志 `build/_s41_win.log` |

三套自检 `--selftest-js` 185 OK / 0 FAIL、`--selftest-ui` 59 OK / 0 FAIL、
`--selftest-tray` 14 OK / 0 FAIL。三语料 1280×800 dump 与阶段40 基线逐字节一致
（Vue `83D1041F…`、React `5324BF3B…`、admin `FD33C0CF…`）。
体积 12,566,030 → **12,566,542**（+512），zip 5,381,958 → **5,381,994**（+36），
dist 46 文件 14,980,209，没有新增第三方。

### 边界

- 裸模块名仍需要 import map；`import "https://…"` 直接由 loader 取字节，但没有 SRI / integrity。
- 网络模块没有单独的超时/重试/缓存层，仍共用 `fetch_script_bytes()` 的 15 秒与 WinHTTP session。
- 只验证了同源静态模块；跨源模块（CORS）仍按 WinHTTP 直接 GET 处理，不模拟浏览器的 CORS 预检。

## 8.118 阶段42：gzip 响应解压

### 问题

在此之前所有请求都没有 `Accept-Encoding`，服务器只能回 identity；对坚持 gzip 的站点，
响应体会被当作正文直接交给 HTML 解析器，页面直接是乱码。仓库已有 `deps/puff`，
但它只做一次性裸 deflate 解压，不认 gzip 的头 / trailer。

### 设计

- `do_http()` 在调用方没有显式写 `Accept-Encoding` 时补 `Accept-Encoding: gzip`；
  流式下载路径保持 identity，避免把 `.zip` 之类二进制当文本解压。
- 响应读完后从 WinHTTP 的 CRLF 原始头取 `Content-Encoding`；只认 exact `gzip` / `x-gzip`。
- `gunzip_body()` 剥 10 字节固定头与可选 FEXTRA / FNAME / FCOMMENT / FHCRC，
  去掉 8 字节 trailer，按 trailer 的 ISIZE 分配输出，再调 `puff()` 解裸 deflate。
- 解压结果同样受 8 MB 上限约束；ISIZE 越界或 puff 返回非 0 时整次请求失败并报
  `gzip 解压失败`，不会把压缩字节当正文继续解析。

### 验收

`tests/s42_server.py`（127.0.0.1:8132）把 HTML / CSS / JS / JSON 四个资源都用
`Content-Encoding: gzip` 回；`Accept-Encoding` 日志四行都是 `gzip`。

| 用例 | 结果 |
|---|---|
| `http://127.0.0.1:8132/s42_page.html` 1000×700 离屏 | 标题、浅蓝底 / 蓝标题 CSS、`页面：gzip-ok`、`fetch：json-ok` 全部生效；截图 `build/_s42_gzip.png` |
| 真窗口 1000×720 | 同四行内容，截图 `build/_s42_win.png`；日志 `build/_s42_win.log` |
| 包内 `dist/mini-ele.exe` | 同页仍显示 `gzip-ok` / `json-ok`，截图 `build/_s42_pkg.png` |

三套自检 185/59/14 全过；三语料 1280×800 与阶段41 基线逐字节一致
（Vue `83D1041F…`、React `5324BF3B…`、admin `FD33C0CF…`）。
体积 12,566,542 → **12,573,198**（+6,656），zip 5,381,994 → **5,385,891**（+3,897），
dist 46 文件 14,986,865，没有新增第三方。

### 边界

- 只支持 gzip / x-gzip；`br`、`deflate`、多编码叠加未接。
- gzip 多成员（concatenated members）只按最后一个成员的 ISIZE 计算，未做逐成员拼接。
- 只作用于 `do_http()` 的文档 / 脚本 / fetch；流式下载不声明 gzip。
- 压缩体先受 8 MB 响应上限，解压后再受 8 MB ISIZE 上限；没有单独的压缩炸弹配额。
