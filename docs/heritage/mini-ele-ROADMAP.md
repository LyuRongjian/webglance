# 阶段计划与验收记录

> 规矩 R6：按顺序推进，每阶段"能跑 + 能验收"才允许开下一阶段。
> 验收记录写在每阶段末尾，必须写清**跑了什么、看到了什么**（规矩 R15）。

---

## 阶段总览

| 阶段 | 目标 | 状态 |
| --- | --- | --- |
| 0 | 文档 + 工程骨架 + 可构建 | ✅ 已完成 |
| 1 | litehtml 自带解析器 + olive.c 渲染静态页面 | ✅ 已完成 |
| 2 | DOM 后端换成 Lexbor | ✅ 已完成 |
| 3 | QuickJS 接入 + DOM 绑定 | ✅ 已完成 |
| 4 | 鼠标事件 / 命中测试 / addEventListener / 文档滚动 | ✅ 已完成 |
| 4.5 | 脏矩形局部重绘 + motion 事件合并 | ✅ 已完成 |
| 5 | Clay 做原生外壳（菜单、托盘） | ✅ 已完成：菜单条 + 三块面板（跟随被点项对齐）+ 托盘 + 23 项外壳自检 + 托盘自检 + 窗口态肉眼复核 |
| 6 | olive.c 渲染能力补齐（字体缓存、渐变、圆角、阴影退化） | ✅ 已完成 |
| 7 | QuickJS 事件与定时器（addEventListener / setTimeout / rAF / wheel） | ✅ 已完成 |
| 8 | 整棵重建 + 快照 diff 脏区（替代一次性整屏重绘） | ✅ 已完成（含收尾：重建漏内存已定位并修掉，见阶段 8 末） |
| 9 | 容器级滚动（`overflow:auto/scroll`） | ✅ 已完成：滚轮先问容器、容器吃掉就只脏容器盒子；4 项自检 + 窗口态三项复核 |

---

## 阶段 0：文档 + 骨架 + 可构建

**交付**
- `README.md` / `ARCHITECTURE.md` / `RULES.md` / `ROADMAP.md`
- `CMakeLists.txt` + `build.ps1`
- `deps/` 第三方源码钉版本（SDL3 / litehtml / olive.c / stb），`deps/VERSIONS.md` 记录版本；2026-11-14 起六大件改 git 子模块
- `src/` 三件套骨架：`main.c`（SDL 主循环）、`page_litehtml.cpp`（容器适配）、`render_olive.c`（光栅）

**验收标准**
- 断网状态下 `build.ps1` 能完成构建
- 产物为单个 `mini-ele.exe`

**验收记录**
- 构建成功；见阶段 1 记录。

---

## 阶段 1：静态页面渲染（已完成）

**目标**：窗口里正确显示 `index.html` 的静态内容——纯色/圆角背景、边框、文字（中英混排）、列表、flex 行。

**已完成**
- `render_olive.c`：实心填充、**抗锯齿圆角矩形（4x4 超采样 + 内部快速路径）**、四边独立边框、圆形
- `render_olive.c`：**圆角边框环带**（外圆角形状减内圆角形状，内半径 = max(0, 外半径-对应边宽)，四角独立，角上按更靠外一侧取色形成 45° 斜接）
- `render_olive.c`：**三种渐变逐像素填充**——linear（按投影 t 插值）、radial（椭圆归一化距离）、conic（`atan2f(dx,-dy)` 得 0°朝上、顺时针角度）
- `render_olive.c`：字体系统 = stb_truetype 字形烘焙 + **1024x1024 A8 图集** + 哈希字形缓存 + 字距（kerning） + UTF-8 解码
- `render_olive.c`：图片加载（stb_image）+ 双线性缩放着色
- `page_litehtml.cpp`：完整实现 `document_container`（字体、文字、背景、边框、图片、裁剪栈、@import、媒体查询）
- 裁剪栈（规矩 R5）：`set_clip` / `del_clip` → `render_push_clip` / `render_pop_clip`，所有绘制都受裁剪约束
- `page_render` 离屏渲染 + `--dump` 导出 PNG（无需显示器即可验收）

**验收标准**
1. `mini-ele.exe --dump frame.png` 能导出 900x700 的页面截图
2. 截图里：中文与英文文字清晰、基线一致、不重叠
3. 卡片圆角平滑无锯齿，背景色与边框颜色正确
4. 列表圆点、flex 三列排布正确
5. 进程静止时不持续重绘（规矩 R14）

**验收记录（2026-11-13 实际执行）**

跑了什么：
```powershell
$env:PATH = "...\codeblocks-25.03mingw-nosetup\MinGW\bin;" + $env:PATH
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
.\build\mini-ele.exe --dump build\frame.png          # 900x700
.\build\mini-ele.exe --dump build\frame_full.png --height 900
.\build\mini-ele.exe                                  # 窗口模式，跑 3 秒后手动结束
```

看到了什么：
1. 构建退出码 0；`mini-ele.exe` 6.9 MB，**把 MinGW 从 PATH 移除后仍能运行**（全静态链接生效，不再报 0xC0000135）。
2. `--dump` 导出 900x700 PNG，退出码 0；`[main] 文档高度 = 854 px`（视口 700，文档更高，符合预期）。
3. 截图目视：中文与英文同一基线、行间距正常、无重叠；四张卡片圆角平滑；`#fff7e8` 暖黄背景与 `#165dff` 2px 边框颜色正确；`ul` 三项圆点标记正常；`--height 900` 下 flex 三列（蓝/绿/红）按 140px 宽 + 12px 间距正确排列。
4. 像素采样：卡片左边距 28px、右边距 28px（白 872 结束、灰 875 起）；左上角 (28,28) 附近存在 245→248→253→255 的渐变过渡，确认 4x4 超采样抗锯齿在生效。
5. 窗口模式：SDL 窗口标题 `mini-ele`，`SDL_CreateRenderer` 成功，窗口内画面与 `--dump` 一致（用 `PrintWindow` 抓窗口位图核对），主循环未因错误退出。

期间修掉的两个真 bug（记录在此，避免以后再踩）：
- `document::render()` 必须在 `draw()` 之前调用，否则所有盒子坐标都是 0，整页只有一团字叠在左上角（首帧就是这样，文档高度也是 0）。
- 圆角抗锯齿的"快速路径"判定写错（用 `||` 组合），导致角上像素被当成满覆盖，圆角等于没画。正确判据是"像素不落在任何一个角的半径矩形内"。

**阶段1 补齐记录（2026-11-13 第二轮，用户明确要求"不能接受"的两条）**

补的两条：
1. `border-radius` + `border` 同时存在时边框按直角绘制 → 已改为沿圆角走。
2. 渐变只做中间色近似 → 已改为逐像素三色插值。

实现要点（查 litehtml 源码确认的两个事实，记录下来免得以后再翻）：
- `draw_borders` 回调拿到的 `borders.radius` **已经被 litehtml 算好**（`src/html_tag.cpp` 里先 `get_borders()` 再 `calc_percents(border_box.width/height)` 赋给 `bdr.radius`），所以光栅层直接用，不需要自己换算百分比。
- `linear_gradient` 直接给出 `start` / `end` 端点与已归一化（首 0 尾 1、repeating 已自行扩展周期）的 `color_points`，光栅层只负责插值。

光栅层新增四个函数（接口见 `src/render_olive.h`）：
- `render_stroke_rounded_borders`：外圆角形状减内圆角环带；内半径按边算 `max(0, 外半径 - 对应边宽)`；四角独立；角上两带重叠时取"更靠外一侧"的颜色 → 等宽时自然形成 45° 斜接。
- `render_fill_linear_gradient`：按像素在渐变轴上的投影 t 插值。
- `render_fill_radial_gradient`：椭圆归一化距离 `sqrt((dx/rx)^2 + (dy/ry)^2)`。
- `render_fill_conic_gradient`：`atan2f(dx, -dy)`，0° 朝上、顺时针递增。
- 顺带把 `rr_geom` 的构造抽成 `rr_geom_build()` 供三处复用；`page_litehtml.cpp` 侧加了 `layer_corners()` 与 `build_stops()` 两个 helper，颜色转换仍只在 `cvt_color()`（规矩 R3）。

验收（`--height 1700` 导出 900x1700 帧图，文档高 1651px）：
- 像素扫描四色边框卡（x=450 竖向）：y572–574 = `#F53F3F` 恰 3px 上边，y695–702 = `#FF7D00` 恰 8px 下边；横向 y=650：x28–33 = `#00B42A` 恰 6px 左边，x871 = `#86909C` 恰 1px 右边。四条边宽度与颜色**逐像素精确**。
- 左 6、上 3、右 1、下 8 的不等宽圆角卡，放大 2 倍看四个角，环带连续、角上按外圈取色，无断裂。
- 圆角 + 3px 蓝框卡左上角放大 6 倍：弧线平滑、粗细均匀、抗锯齿无台阶；采样 (28,436) 底色 → (32,438) `#165DFF` → (36,442) 白，证明边框沿弧线走。
- `linear-gradient(to right, 蓝 → 绿 40% → 橙)`：左 `#1560F7` / 中 `#12B027` / 右 `#F97E01`，正中 40% 处落在绿色。
- `linear-gradient(135deg, 紫 → 玫红 → 橙)`：左上 `#7B2ECD` / 中心 `#ED358A` / 右下 `#FE7A06`，轴方向正确。
- `radial-gradient(circle at center, 白 → 蓝)`：中心 `#FBFCFF` / 半径中点 `#91B2FF` / 边缘 `#1F63FF`。
- `conic-gradient(蓝 → 绿 → 橙 → 蓝)`（260×260 方盒）：正上 `#165DFF`（0°）、右 `#069E60`（90°，蓝→绿 75%）、下 `#7F9915`（180°，绿→橙 50%）、左 `#C47540`（270°，橙→蓝 25%），色标分布与 CSS 定义一致；0° 接缝两侧 157/158/159px 采样为 `#175DFD`/`#165EFE`/`#165FFB`，**连续无跳变**。
- 首轮踩的坑：conic 一开始测试卡是 844×110 的扁条，色轮被几何压扁成"水平渐变"的错觉，曾误判为方向反了；换成方盒后立刻正确，说明实现没问题、是测试用例几何不合适。

**已知限制（阶段1 明确不做，不许悄悄带进阶段2）**
- 边框只支持 `solid`（`dashed`/`dotted`/`double` 仍按实线画）
- 渐变不支持 `repeating` 语义之外的浏览器级细节（如 `color-hint` 的自定义中点带内插值精度）
- 文字无 `text-transform`、无下划线/删除线
- 无滚动（文档高于视口时只显示上半部分）
- 无鼠标事件（滚轮、点击都无效）

---

## 阶段 2：DOM 后端换成 Lexbor（已完成）

**为什么**：阶段1 用的是 litehtml 内置 gumbo 解析器；目标是让 HTML 解析与 DOM 由 Lexbor 承担，为阶段3 的 JS 绑定做准备。

**做法**
- 写 `src/lexbor_bridge.cpp`：把 litehtml 需要的 element 树从 Lexbor DOM 构建出来
  （litehtml 的 `create_element()` + `element::appendChild()` + `document::finalize_from_external_root()` 这条路是官方支持的）
- 保留 gumbo 作为回退开关（`--parser gumbo|lexbor`，默认 gumbo），出问题能一键切回阶段1 的基线

**风险**：这是历史放弃率最高的一环。必须先在阶段1 拿到稳定渲染基线，否则无法判断"适配器错了"还是"渲染本来就坏"。

**验收标准**：`--parser lexbor --dump` 出的图与阶段1 基线像素级基本一致（允许 ±1px 文字差异）。

**验收记录（2026-11-13 实际执行）**

跑了什么：
```powershell
.\build\mini-ele.exe --parser gumbo  --dump build\frame_gumbo.png  --height 1700
.\build\mini-ele.exe --parser lexbor --dump build\frame_lexbor.png --height 1700
```

看到了什么：
1. 两条路径都打印 `文档高度 = 1651 px，视口 900x1700`，退出码 0。
2. stderr 分别打出 `[page] 解析器 = gumbo（litehtml 内置）` 与 `[page] 解析器 = Lexbor（阶段2），litehtml 只做布局与绘制`——**确认真的走了桥接路径**，而不是"桥接失败悄悄回退、恰好出图一样"。
3. 两张 PNG 的 SHA256 完全相同，且与阶段1 基线一致：`E4BD404D14F039F68937CA418B8C46CCFFB7C7C91FAE449BFECA7AC7AD2C0B3D`。验收标准是"允许 ±1px 文字差异"，实际是**逐字节相同**，比标准更严。
4. 体积：6.92 MB → 7.74 MB（+0.82 MB）。Lexbor 静态库本身 3.83 MB（216 个 .c），`--gc-sections` 丢掉了用不到的部分。

桥接层复刻的四条规则（对照 `deps/litehtml/src/document.cpp:300-390` 的 `create_node`，写在这里免得以后"优化"时踩坏）：
- **元素**：属性名/值原样进 `string_map` 交给 `document::create_element()`；它内部先问 container，再回退到 `el_para` / `el_image` / `el_style` 等特化类。
- **文本**：必须走 `container->split_text()` 拆成"词"(el_text) 与"空白"(el_space)。直接塞一个 el_text 会让断行行为和 gumbo 路径不一致——这也是"出图能逐字节相同"的关键。
- **`<script>` 的子文本不拆分**（对应 `parseTextNode=false`）。
- **根元素**取文档节点的最后一个元素子节点（对应 `root_elements.back()`），并把 Lexbor 的 `compat_mode` 映射成 litehtml 的 `document_mode`（必须在 `create_element` 之前设置，否则 `html_tag::set_attr` 会走错分支）。
- Lexbor 的树翻完之后立刻 `lxb_html_document_destroy()`，litehtml 侧不持有任何 Lexbor 指针（避免两套内存生命期纠缠）。

**已知限制**
- 桥接层目前只认 HTML 命名空间的常规节点；SVG/MathML 子树会被当成普通元素交给 litehtml（阶段1 本来也不支持）。
- `--parser` 只支持空格分隔写法（`--parser lexbor`），不支持 `--parser=lexbor`；与其他参数保持一致。
- 解析器开关还没进 `build.ps1` 的示例命令里，跑验收时需要手写。（已补进 `build.ps1` 的输出提示）
- **回退分支目前没有被真正触发过**：Lexbor 在本页面上没失败过，`[page] Lexbor 解析失败，回退到内置 gumbo 解析器` 这条路径属未验证代码。将来若要验证，可临时用一个非法输入或断掉 `deps/lexbor` 的方式跑一次。

**窗口模式复验（PiP 虚拟桌面，2026-11-13 第二轮）**

`--dump` 只能证明"离屏画对了"，不能证明"上屏也对"（纹理上传、窗口 resize、SDL 像素格式都在这条路上）。所以在虚拟桌面里实跑了一次带参数的窗口：

```powershell
cmd /k "cd /d C:\Users\LyuRongjian\Projects\mini-ele\build && mini-ele.exe --parser lexbor"
```

看到了什么：
1. 控制台打出 `[page] 解析器 = Lexbor（阶段2），litehtml 只做布局与绘制`，紧接着 `[main] 文档高度 = 1651 px，视口 900x1700`——窗口模式下确认走的是 Lexbor，中文日志也不再乱码。
2. SDL 窗口标题 `mini-ele` 正常起来，画面里圆角卡、3px 蓝框、四边 6/3/1/8px 异色边框、渐变都在。
3. **逐像素比对**：把窗口客户区从桌面截图里裁出来（900x693），与 `--dump` 的 `frame.png` 同位置逐像素比，**623,700 个像素全部相同，最大通道差 = 0**。
   - 客户区原点不是目测的：用基线帧在整屏截图上做粗搜对齐（采样比对，得分 0 即完全吻合），得到原点 (510,166)。
   - 比对用一次性 PY+PIL 脚本（未入库，PIL 13.0.0；本机没有 numpy，故用纯 Python 逐像素）。
   - 证据图：`build\window_lexbor.png`（客户区裁剪）、`build\window_lexbor_shot.png`（整屏，含控制台日志）。
4. 一个值得记的事实：请求的窗口高 1700px 在 1080p 屏上被系统收缩，客户区只有 **900x693**。所以窗口模式只能证明**顶部 693 行**上屏正确，下面 958 行仍以 `--dump` 为准（两者同为一条渲染路径，且宽度未变、文档高度仍是 1651，未触发重排差异）。

收尾：`Stop-Process -Name mini-ele -Force` 关进程，`alt+F4` 关控制台，未留下残留窗口。

---

## 阶段 3：QuickJS + DOM 绑定（已完成）

**做法**
- QuickJS（quickjs-ng `master`）vendored 到 `deps/quickjs`；CMake 只编 `dtoa.c / libregexp.c / libunicode.c / quickjs.c` 成静态库，**不改第三方源码**（R1）
- 可变 DOM 由 Lexbor 持有（canonical）。JS 改完 DOM 后按脏标记**整棵重建 litehtml 文档**再 `render()`——litehtml 的 `rebuild_render_tree()` / `update_styles()` 是私有的，零散改样式不会重排（源码依据见 `ARCHITECTURE.md` §2.6）
- 绑定范围（阶段3 实际做到的）：
  - `document.getElementById(id)`、`document.querySelector(sel)`（只认 `#id` / `.class` / `tag`，复杂选择器打日志返回 null）、`document.documentElement`、`document.body`
  - `element.id / className / tagName / textContent / innerText / style`（读写）、`getAttribute / setAttribute / removeAttribute / hasAttribute`
  - `style` 的 23 个 camelCase 属性（`color`、`backgroundColor`、`borderRadius`、`fontSize` …）+ `setProperty` + `cssText`
  - `console.log / info / warn / error`、`innerWidth / innerHeight`
  - 内联 `<script>` 按文档顺序同步执行；外链 `<script src>` 跳过并打日志
- **默认解析器改为 Lexbor**（脚本需要可变 DOM）。`--parser gumbo` 仍可切回，但会打印"gumbo 路径没有可变 DOM，不执行脚本"
- 未做（顺延阶段4）：`addEventListener` / `setTimeout` / `requestAnimationFrame` / `scrollTop`
  → **阶段4 已补上 `addEventListener`（含冒泡）**；`setTimeout` / `requestAnimationFrame` / `scrollTop` 仍未做。

**验收标准**：页面里一段 `document.getElementById("x").style.color="red"` 执行后截图变红。

**踩坑记录**
1. `lexbor_build_document()` 的形参取名 `document`，把 `litehtml::document` 类型遮蔽了，`make_shared<document>` 报 `expected a type, got 'document'`。改名 `lex_doc` 后过。
2. QuickJS 的访问器函数签名带 `magic` 形参，必须用 `JS_NewCFunctionMagic(..., JS_CFUNC_generic_magic, i)` 注册；用 `JS_NewCFunction` 会类型不匹配（好在是编译期错误，不是运行时崩）。
3. 目视误判：JS 设的底色在缩略图上看起来"只画了右边一截"。给 `draw_solid_fill` 加 `MINI_ELE_TRACE_FILL` 日志后比对——litehtml 给的盒子是 `(44,296 812x16)`，最终像素包围盒也是 `x44-855 / y296-311`，**完全一致**，是缩略图目视误差。这条调试开关保留在代码里并写进了 `ARCHITECTURE.md` §5。

**验收记录（2026-11-13，PiP 虚拟桌面）**

1. 离屏验收：`mini-ele.exe --html tests\script.html --dump script.png --width 900 --height 900`
   - 日志（原文）：
     ```
     [page] 解析器 = Lexbor（阶段3），litehtml 只做布局与绘制
     [js] 脚本开始执行
     [js] 脚本执行结束，innerWidth = 900
     [js] 执行了 1 段内联脚本，DOM 变更 = 是
     [page] JS 改过 DOM，已按新 DOM 重建渲染树
     [main] 文档高度 = 368 px，视口 900x900
     ```
   - 像素证据（纯 Python + PIL 统计，本机无 numpy）：
     - 红字 `#FF0000` 系像素 **593 个**，包围盒 `x45-328 / y191-202`（正是 `<p id="x">` 那一行）
     - JS 设的底色 `#FFF7E8` **12067 像素**，包围盒 `x44-855 / y296-311`，等于 `<p>` 的 `812x16` 盒 → 底色没被截断
     - 文字确实被 `textContent` 换掉（画面显示"文字已由 textContent 改写"）
   - 反向对照（R16）：`--parser gumbo` 跑同一页 → 日志 `[page] 解析器 = gumbo（litehtml 内置）；gumbo 路径没有可变 DOM，不执行脚本`，画面是**原色原文**（`build\script_gumbo.png`）。两张图放一起，"脚本真的执行了"不是猜的。
2. 阶段1/2 回归：`--dump frame.png --width 900 --height 1700`（默认 Lexbor）SHA256 = `E4BD404D14F039F68937CA418B8C46CCFFB7C7C91FAE449BFECA7AC7AD2C0B3D`，与阶段2 基线**逐字节相同**；文档高度仍 1651 px → 接入 QuickJS 没有碰渲染路径。
3. 真窗口复验（PiP）：Git CMD 里跑
   ```
   cd /d C:\Users\LyuRongjian\Projects\mini-ele\build && mini-ele.exe --html C:\Users\LyuRongjian\Projects\mini-ele\tests\script.html --width 900 --height 700
   ```
   - 窗口里红字、改写后的文字、底色都在；控制台五行中文日志无乱码（`log_init_console()` 的修复在阶段3 继续有效）
   - **逐像素比对**：客户区原点 (510,166)（用离屏帧在整屏截图上粗搜得到），900×693 = **623,700 像素全同，最大通道差 0**
   - 客户区高被系统压到 693（请求 700），底部 36 个像素是窗口边框——与阶段2 同一现象，不是渲染差异
   - 证据图：`build\script.png`、`build\script_gumbo.png`、`build\window_script_shot.png`（整屏，含控制台日志）
4. 体积：7.74 MB → **8.96 MB**（+1.22 MB，`libquickjs.a` 本身 1.38 MB）。当时按旧预算 3~5 MB 记为超标；**2026-11-13 用户把预算改为 15 MB 后，此值判定为合格（余量 6.04 MB）**，压体积手段降级为备选（`ARCHITECTURE.md` §6），仅在逼近 15 MB 时启用。
5. 收尾：`Stop-Process -Name mini-ele -Force` + `alt+F4` 关控制台，PiP 无残留窗口。

**已知限制**
- 一次 DOM 变更 = 一次完整 element 树重建 + 一次全量布局。验收页毫秒级；将来接动画帧必须改成增量更新（阶段4 立项）。
- `querySelector` 只认三种简单形式；外链脚本不执行；没有事件、定时器、`document.write`。
- 脚本是同步跑的，异常只打到 stderr（`[js] 脚本执行出错：…`），不向页面抛出。

---

## 阶段 4：鼠标事件 / 命中测试 / addEventListener / 文档滚动（已完成）

**目标**：点击卡片触发 JS 回调；滚轮能滚动文档；拖拽窗口边缘能 resize 且重排正确。

**动手前先查清的 litehtml 语义（写在这里，别再翻源码）**
- `document::on_mouse_over/on_lbutton_down/on_lbutton_up(x, y, client_x, client_y, redraw_box)` 返回 `bool` = 是否需要重绘；`on_mouse_leave(redraw_box)` 同理。
- `get_over_element()` 公开可用，命中结果拿它就行，不用自己做矩形比较。
- `on_scroll` **只管 overflow 容器**（`overflow:auto/scroll` 的盒子），文档级滚动 litehtml 不管，必须自己实现。
- 容器侧的 `on_mouse_event` 只发 enter/leave，不发 click/mousedown——click 语义得在页面层拼。
- `set_cursor(const char*)` 给的是 CSS 光标名（`pointer` / `default` / `text` …），不是枚举。

**做法**
1. **坐标即真相**：命中测试把视口坐标加上滚动偏移传进去（`(x, y + scroll_y)`），因为 litehtml 的盒坐标是文档坐标；绘制回调反过来统一 `y -= scroll_y`。这样"滚动"只改一个整数，渲染树一行都不用动。
2. **元素 ↔ Lexbor 节点的旁表**：`mini_ele::element_node_map = vector<pair<litehtml::element*, lxb_dom_node_t*>>`。`lexbor_build_document()` 建树时 emplace，`lexbor_node_for_element()` 沿 `parent().get()` 上溯查表（litehtml 的文本节点不单独建 Element，所以点中文字要落回父元素）。
3. **引擎生命期 = 页面生命期**：`js_dom` 整文件重写成持久化引擎——`js_engine` 持 `JSRuntime` / `JSContext` / 监听器表，`page_create` 里建、`page_destroy` 里先销毁。监听器按 **Lexbor 节点指针**存，不进 litehtml 元素（因为 litehtml 树会被整棵重建）。
4. **事件对象与冒泡**：`addEventListener(type, fn)` 存进监听器表；派发时构造事件对象（`type/target/currentTarget/clientX/clientY/button/stopPropagation/preventDefault`），沿 `node->parent` 上溯冒泡，`stopPropagation()` 生效。
5. **事件改了 DOM 就整棵重建**：`js_take_dirty()` 取走并清空脏标记，`rebuild_if_dirty()` 重建 litehtml 文档 + 重排 + 夹滚动；接在 move/leave/down/up 四个入口后面。重建后 `p->over_node` 置空（litehtml 元素全作废），但 `p->down_node`（Lexbor 节点）保留，否则会丢 click。
6. **文档滚动自己做**：`page_scroll(delta_y)` 把 `scroll_y` 夹在 `[0, 文档高 - 视口高]`；`page_render` 里把所有绘制回调减 `scroll_y`，并把 `document::draw()` 的 clip 传成 `(0, scroll_y, w, h)`。
7. **光标**：`set_cursor` 只存字符串，主循环每次 move 后问 `page_cursor()`（0 箭头 / 1 手型 / 2 文本），变了才 `SDL_SetCursor`。
8. **resize**：`SDL_EVENT_WINDOW_RESIZED` → `page_set_viewport()` 同步 JS 视口、夹滚动、按新宽度 `render()` 重排。

**踩到的四个真问题（都曾让验收失败）**
1. **`document::draw()` 的 clip 是文档坐标，不是屏幕坐标。** 一开始传 `position(0,0,w,h)`，滚动后 y > 视口的元素被整体剔除——画面表现为"下半屏整片空白，body 底色画到 830px 但卡片只画到 390px"。改成 `position(0, scroll_y, w, h)` 后连续绘制正常。
2. **`document::render()` 只有两参**（`render(max_width, render_type)`），写三参直接编译失败；宽度重排调用 `render((pixel_t)width)`。
3. **`js_engine` / `element_node_map` 定义在 `namespace mini_ele` 里**，页面结构体里必须写全限定名，否则成员被静默丢弃，报一串"no member named js"。
4. **`struct js_engine` 原先落在 `js_dom.cpp` 的匿名 namespace**，与 `js_dom.h` 里的 `mini_ele::js_engine` 前向声明成了两个不同类型（`js_dispatch` redeclared / ambiguous）。把 `js_listener` / `js_engine` 移进 `mini_ele` 命名空间、匿名 namespace 留在其后才解决。

**验收记录（2026-11-13，离屏 + PiP 虚拟桌面）**

跑了什么：
```powershell
# 基线回归（阶段1/2/3 同一页，默认 Lexbor）
.\build\mini-ele.exe --html index.html --dump frame.png --width 900 --height 1700
# 事件验收页离屏
.\build\mini-ele.exe --html tests\events.html --dump events.png --width 900 --height 700
# 真窗口（Git CMD 里）
mini-ele.exe --html C:\Users\LyuRongjian\Projects\mini-ele\tests\events.html --width 900 --height 700
```

看到了什么：
1. **基线没被碰坏**：`frame.png` SHA256 仍是 `E4BD404D14F039F68937CA418B8C46CCFFB7C7C91FAE449BFECA7AC7AD2C0B3D`，文档高 1651 px，与阶段 3 **逐字节相同**（此时 `scroll_y = 0`，所有减偏移都是 0）。体积 9,411,086 字节 = 8.96 MB，阶段 4 没加依赖，持平。
2. **离屏事件页**：`tests/events.html` 导出 900x700，文档高 2124 px（远高于视口，滚动有得滚），日志 `[js] 执行了 1 段内联脚本，DOM 变更 = 否，已注册监听器 2 个`。`build\events.png` 57,739 字节。
3. **点击 → JS 回调**（PiP 真窗口）：点 `#btn` 一次，按钮底色转橙，日志行变绿"点击了 1 次，target.id = btn"，控制台 `[js] click 处理完毕，count = 1` + `[page] 事件处理改了 DOM，已按新 DOM 重建渲染树`；再点一次 `count = 2`。证据图 `build\stage4_after_click.png`、`build\stage4_bubble.png`。
4. **冒泡**：点 `#inner` → 页面出现红字"冒泡到了外层：target.id = inner，currentTarget.id = outer"，控制台 `[js] 外层收到 click，target.id = inner`——事件对象沿父链冒泡、`target` 与 `currentTarget` 分别正确。
5. **`:hover` 与光标**：鼠标滑过按钮按钮变绿（CSS `:hover` 生效），控制台 `[main] 光标 = pointer`；移到空白卡片回到 `[main] 光标 = default`。这说明 `set_cursor` 的字符串真的被主循环用上了。
6. **滚轮整页滚动**：滚一格（`main.c` 里换算成 60 px），画面从"第1段"推进到"第1~7段连续绘制"，第 7 段在底部且被视口正确裁掉。证据图 `build\stage4_scroll_fixed.png`；修 clip 之前的错误画面留在 `build\stage4_scroll_before_fix.png` 做对照。
7. **拖边框 resize + 重排**：把右边框从 900 拖到 667，控制台原文
   `[page] 视口变化 667x700，按新宽度重排后文档高度 = 2140 px`
   ——文档高度从 2124 变成 2140，说明**按新宽度真的重排了**（更窄 → 段首那句导语从一行折成两行，肉眼可见）。证据图 `build\stage4_resized.png`。
8. 收尾：`alt+F4` 关窗，控制台无残留，PiP 桌面只留 Git CMD。

**CU 操作记录（下次再跑验收要省时间）**
- 拖窗口边框的命中区只有约 **2 px**：本窗口客户区右缘 x≈1409，阴影从 1410 起，归一化坐标 **734~736** 才落在边框上；727/729/725/726/733 都落进客户区（变成点击页面，窗口不动）。
- 抓边框前必须先在同一次 CU 调用里 `cu.screenshot()`；`cu.drag` 一次成功即可，失败重试不要连着做（会把指针停在窗口内触发 hover 重绘）。
- 本应用没处理 F11，`Win+←` / `F11` 都不会改变窗口尺寸，别拿它们当 resize 验收手段。
- 想确认"到底走了哪条路"，看日志里 `[page] 视口变化 …` 与 `[main] 光标 = …` 这两行（R16）。

**已知限制（阶段4 明确不做）**
- 没有 `removeEventListener`、没有 `scrollTop` 属性读写、滚轮的 `wheel` 事件不投进 JS（只有引擎自己滚）。
- 没有 `overflow` 容器级滚动：litehtml 的 `on_scroll` 未接入，长列表内的 `overflow:auto` 盒子目前滚不动。
- 命中测试依赖 litehtml 的命中结果，因此**文本节点不可单独命中**（点中文字落回父元素），也没有 `pointer-events` 语义。
- 一次事件改 DOM = 一次整棵重建 + 一次全量布局，够用但不适合动画帧（与阶段3 同一限制）。
- 滚动是即时跳变（60 px/格），无平滑无惯性；resize 过程中每收到一次 RESIZED 就重排一次，没有节流。
- 只做了三种光标（箭头 / 手型 / 文本），其余 CSS 光标名都落到箭头。

**阶段4 收尾：共享字体字节（2026-11-13，已完成）**
- 起因：用户问"打开占多大内存"，实测窗口常驻 72 MB，拆因发现 `render_font_load()` 每建一个字体实例就整读一遍 `msyh.ttc`（18.79 MB），而容器按 `(字号, 粗体)` 建实例 → 同名文件的每个新字号都白复制一份整字体。
- 做法：`src/render_olive.c` 加进程级 `font_blob` 链表缓存（path → bytes + 引用计数），`render_font_load` 只取 blob，`render_font_free` 只还引用；各字号仍各自保留 `stbtt_fontinfo` / 图集 / 字形缓存。不碰第三方源码（R1）。
- 回归：基线 hash 仍 `E4BD404D…2C0B3D`，`events.png` 仍 57,739 字节，exe 9,411,086 → 9,412,622（+1,536）。
- 收益：index（多字号+粗体）离屏峰值 97.82 → **62 MB**，窗口 72.76 MB；events 页（1 个 regular 字号 + bold，本就是两个不同文件）**没降**（72.09 → 72.08），原因是那 34.9 MB 是两份真实字体，不是重复。
- 已知答案：再往下只剩"换更小字体 / 字体子集化"（改画面）和 `CreateFileMapping` 映射（改 IO 路径），都要用户拍板；详见 `ARCHITECTURE.md` §8.4。

---

## 阶段 4.5：脏矩形局部重绘 + motion 事件合并（2026-11-13，已完成）

**为什么做**：阶段4 每收到一个鼠标事件就整屏 900x700 重画一遍，hover 换色这种只动 60x36 的改变也要付整屏代价。桌面外壳常态是"鼠标一直在动"，这笔开销必须有办法省掉。

**做法**

1. `page_litehtml.cpp` 的 `struct page` 加脏区字段（**视口坐标**）：`dirty` / `dirty_full` / `dirty_x0,y0,x1,y1`。三个状态——`dirty_full=1` 整屏、`dirty=1` 有矩形、`dirty=0` 缓冲区仍然有效。
2. litehtml 的四个鼠标入口本来就在传 `redraw_box` 回调（文档坐标），阶段4 里是空 lambda 被丢掉了；现在捕获进脏区：`dirty_doc_box()` 把盒子 `y -= scroll_y` 换成视口坐标再并进脏区。
3. 滚动（`page_scroll`）、resize（`page_set_viewport`）、JS 改 DOM 后的整棵重建（`rebuild_if_dirty`）、窗口重新暴露（`page_invalidate`）一律 `dirty_all` —— 这些情况所有元素坐标都会变，局部重绘必错。
4. `page_render_dirty()` 两个分支；`page_render()`（`--dump` 走这条）末尾清脏标记，保持离屏导出永远是整屏。

**两层 clip（局部重绘唯一容易做错的地方）**

- ctx 裁剪栈：**视口坐标**的脏矩形 —— 保证没有任何元素能画到脏区外，缓冲区其余部分保持上一帧内容。
- 传给 `document::draw()` 的 `clip`：**文档坐标** —— litehtml 用它自己跳过不在脏区里的盒子，局部重绘才真的省工作量，而不是"整屏画一遍再裁一刀"。
- 两个坐标系混用就会一边漏画一边白画；这是阶段4 `(0, scroll_y, w, h)` 那条纪律的直接延伸（见 `ARCHITECTURE.md` §2.7）。

**motion 事件合并**：`SDL_PollEvent` 循环里把 `SDL_EVENT_MOUSE_MOTION` 只存最后一个（`motion_e` + `has_motion`），本轮事件全部处理完再统一做一次命中测试。一帧内挪十次只命中一次；down/up/wheel/leave 仍各自即时处理（顺序不能乱，否则会丢 click）。

**验收：确定性逐像素自检（`--selftest-dirty`）**

窗口态肉眼验收这次没做成：`switch_desktop("pip")` 后截图仍是带图标的桌面，从 PowerShell 起的窗口也被开到了另一个会话里，CU 看不到它（原因见本节末尾「卡点」）。于是改成不依赖 GUI 的证明——把"局部重绘的结果"和"整屏重绘的结果"逐像素比：

```
build> .\mini-ele.exe --html tests\events.html --selftest-dirty --width 900 --height 700
[selftest] 470 个用例（悬停扫描 464、点击重建 3、滚动 3；可悬停位置 14 个，
           局部重绘 2 次、无脏区 462 次），与整屏重绘不一致 0 个
```

- 悬停扫描 464 个点：每个点先 `page_mouse_move`，再用脏区重绘画进缓冲 A，然后用整屏重绘把同一状态画进缓冲 B，逐像素比对。**464 个点全等**。
- 点击重建 3 次：点 `#btn` 让 JS 改 DOM → 整棵重建 → 整屏脏，结果仍与整屏重绘全等。
- 滚动 3 次：`page_scroll(120)` 后同样全等（下半屏没有残留旧内容）。
- 脏区命中确认：日志里出 `[page] 重绘 44,174 60x36（脏区）` —— 就是 `.btn` 的盒子（60x36 = 2160 px²，占 900x700 的 **0.34%**）。一次 hover 换色的绘制量从 630,000 px² 降到 2,160 px²。
- 证据文件：`build\stage45_selftest.log`（自检那次运行的 stderr 原文，含每条 `重绘 …（脏区）` / `重绘 …（整屏）`）。
- 回归不受影响：`frame.png` 仍 `E4BD404D14F039F68937CA418B8C46CCFFB7C7C91FAE449BFECA7AC7AD2C0B3D`，`events.png` 仍 57,739 字节，exe 9,412,622 → **9,417,230**（+4,608，8.98 MB，离 15 MB 硬线还差 6 MB）。

**口径与遗留**

- `--selftest-dirty` 只读页面层、不开 SDL 窗口，和 `--dump` 一样是验收开关，不进产品功能面。
- 没做的：窗口态肉眼复核（受 CU 桌面状态阻塞，不是代码问题）；`overflow` 容器级滚动仍整屏（`on_scroll` 未接）；动画帧级别的增量重排（一次 DOM 变更仍整棵重建）。

**窗口态验收（2026-11-13，用户实跑 900x700 `tests/events.html`）**

我在 CU 这边看不到那个窗口，验收证据由用户在自己桌面跑出来：`build\stage45_window.log`（149 行）＋ 截图（按钮已转橙、文案"点击了 5 次，target.id = btn"、红字冒泡行正确、页面无残影）。

| 日志证据 | 说明 |
| --- | --- |
| `[page] 重绘 44,174 60x36（脏区）` × **11** | 真窗口里 hover **确实走的是局部重绘**，矩形就是 `.btn` 的盒子 |
| `[main] 光标 = pointer` / `= default` 交替 × **14** | 命中测试与 CSS `cursor` 在脏矩形改动后仍然正常 |
| `[js] click 处理完毕，count = 1..5` | 连点 5 次都被处理，每次后跟 `事件处理改了 DOM` + `重绘 900x700（整屏）` |
| `[js] 外层收到 click，target.id = inner` | 冒泡链路没有被脏矩形改动破坏 |
| 截图像素 | 按钮橙色、计数文案更新、无旧文案残留、卡片无残影 → 局部重绘没有漏画 |

同一次运行里另有 **98 次整屏重绘**：其中 6 次能对上"点击 → DOM 重建"，其余当时无法归因（滚动与窗口暴露都会整屏，旧日志没带原因）。为此补了两处：

- **整屏重绘带原因**：`dirty_all(p, why)` 记住原因，日志变成 `[page] 重绘 900x700（整屏，原因：滚动 / DOM 重建 / 视口变化 / 暴露·重排请求 / 首帧）`。再跑一次即可把 98 次拆开。
- **滚轮也合并**：一帧内多格滚轮先累加再滚一次（`wheel_dy`），此前是每格各整屏重绘一次。快速滚动时重绘次数从"每格一次"降到"每帧一次"，滚动位置不变（累加，不是只认最后一格）。

跑完这两处后：`--selftest-dirty` 仍 470 用例 0 不一致，`frame.png` hash 不变，`events.png` 仍 57,739 字节，exe 仍 9,417,230。

**日志抓取坑（很重要，下次别浪费时间）**

在 PowerShell 里用 `2> log.txt` 抓 stderr，会把 UTF-8 字节按 GBK 二次转码，日志全文变乱码（`重绘` → `閲嶇粯`）。正确抓法二选一：

```
cmd /c "mini-ele.exe --html ..\tests\events.html --width 900 --height 700 2> stage45_window.log"
# 或先设 [Console]::OutputEncoding = [Text.Encoding]::UTF8 再跑
```

**残留的环境问题（已作废，见「阶段5 收尾：统一测试」）**：当时 `cu.switch_desktop("pip")` 返回 ok，但 `screenshot()` 拿到的仍是带图标的桌面，`Start-Process` 起的窗口也落在 CU 看不到的会话里，所以本轮窗口态验收只能由用户手动跑。真正的用法是 `switch_desktop` 与 `screenshot()` 放在同一个 cell、起窗走 `.bat` 脚本。

---

## 阶段 5：Clay 原生外壳（2026-11-13，菜单条 + 面板对齐 + 托盘已完成）

**目标**：把"窗口自己那套 UI"（顶栏、菜单、设置弹窗、托盘）从页面渲染管线里分出来，用 Clay 做布局、仍然用 olive.c 画像素。验收标准是**菜单可点击且不影响页面重绘**。

**为什么是 Clay**：它只算布局、产出绘制指令（矩形 / 文字 / 边框 / 裁剪），不做光栅化，所以不吃体积、不抢渲染所有权；换成任何"自带渲染器"的 UI 库都会和 olive.c 抢帧缓冲。单头文件 303,701 字节，MIT。

**分层（这条是阶段5 的核心纪律，写进 `RULES.md` R20）**

- `src/ui_shell.h/.c` 是**纯 C**，不认识 litehtml、不认识 DOM、不认识 JS；页面层也完全不知道它在。
- 外壳只做三件事：在视口坐标里排自己的 UI、按指针事件决定"吃不吃这个事件"、算出自己的脏区交给 `main`。
- 页面层新增的唯一接口是 `page_invalidate_rect(page, x, y, w, h)`：外壳把脏区给它，它把"外壳底下那块页面"重画干净，然后 `main` 再 `ui_render()` 把外壳叠上去。**顺序不能反**（先页面垫底、再叠外壳），否则菜单下面的页面内容是上一帧的残留。
- 顶栏 32px **覆盖在页面上**，不占页面布局、不改页面视口：页面仍然按 900x700 排，只是最上面 32px 被盖住。这样外壳的加减完全不影响页面重排，`frame.png` 的 hash 也就不可能被外壳弄脏（实测阶段5 全程 `E4BD404D…2C0B3D` 不变）。

**实现要点**

| 文件 | 做了什么 |
| --- | --- |
| `deps/clay/clay.h` | Clay 0.14 单头文件，`CLAY_IMPLEMENTATION` 只在 `ui_shell.c` 里定义一次 |
| `src/ui_shell.h` | 接口契约：`ui_init/shutdown/set_bounds/set_status/bar_height/is_open/pointer_move|down|up|leave/take_dirty/render/force_panel/panel_bounds` |
| `src/ui_shell.c` | 布局（顶栏 + 三个菜单项 + 三块面板 + 右侧状态文字）、绘制（遍历 `Clay_RenderCommandArray` 画 RECTANGLE / TEXT / BORDER / SCISSOR）、命中、脏区、点击判定 |
| `src/page.h` / `page_litehtml.cpp` | 加 `page_invalidate_rect()`（一行 `dirty_union_view`） |
| `src/tray.h/.c` | 托盘：独立线程 + 一个从不显示的 WS_POPUP 窗口 + `Shell_NotifyIcon`，菜单"显示窗口 / 隐藏窗口 / 退出"，主循环只读三个原子标志 |
| `src/main.c` | 指针事件先给外壳再给页面、外壳脏区先 `page_invalidate_rect` 再渲染、渲染顺序"页面 → 外壳"、`--ui` / `--ui-panel N` / `--selftest-ui` / `--selftest-tray`、托盘事件轮询 |
| `CMakeLists.txt` | 加 `src/ui_shell.c`、`src/tray.c` + `deps/clay` include + 链 `shell32 user32` |

**尺寸与内存的取舍**

- Clay 默认按 8192 元素预留 arena：5,785,280 字节。外壳总共十几个元素，`ui_init()` 里 `Clay_SetMaxElementCount(512)` + `Clay_SetMaxMeasureTextCacheWordCount(2048)` 把它压到 **445,120 字节**（0.42 MB）。
- 外壳字体只用 regular（`msyh.ttc`），走页面同一份 `font_blob` 引用计数缓存；**不用 bold**，否则在没有粗体的页面上会平白多占 16.10 MB。
- 产物 9,417,230 → **9,614,862** 字节（+197,632 ≈ 0.19 MB，9.17 MB），离 15 MB 硬线还有 5.82 MB。其中托盘本体只占 5,632 字节（`Shell_NotifyIcon` 走系统 shell32，不引入任何新库），后续两处输入归属修复一共 +1,024 字节。

**面板跟着菜单项走（布局前算不出来的经典坑）**

面板位置是**布局的一部分**，但"被点的是哪一项、那一项在哪"要等布局跑完才知道。两条路：

1. `Clay_FloatingElementConfig` 的 `CLAY_ATTACH_TO_ELEMENT_WITH_ID`：Clay 0.14 自带，能直接挂到菜单项的元素 id 上。缺点是它的 `attachPoints` 以"项盒子的底边"为基准，而项在 32px 顶栏里是垂直居中的（项高 26px，底边在 y≈29），要凑到顶栏下沿必须再补一个"32 − 项底边"的偏移，那个值同样是布局之后才知道的。
2. **锚点校正重排**（本轮采用）：`ui_render` 里最多排两次版——先按上一帧的菜单项左边界当锚点排一次，拿到本帧 `Clay_GetElementData` 的项矩形后，若锚点变了就再排一次。只在"首帧展开 / 换菜单项 / 窗口 resize"时多跑一次，常态一次收敛。布局便宜（十几个元素），比维护一套浮动坐标省心。

实测锚点：文件项 x=63、视图 x=105、关于 x=147，面板左边界分别对齐到 63 / 105 / 147（`--selftest-ui` 三条断言都在盯这件事）。面板宽 320，最右的"关于"面板 147+320=467 < 900，窗口很窄时 `panel_anchor_for()` 会把左边界往回夹。

**托盘为什么单独一个线程（写进 RULES R22）**

SDL3 没有托盘 API，托盘只能用 Win32 `Shell_NotifyIcon`；而图标点击、右键菜单的结果都是发给**我们自己的 HWND** 的消息，必须有窗口过程。这个窗口不能塞进 SDL 的事件泵（SDL 的 `Pebble` 只转发它认识的消息，拿不到 `WM_APP+1`）。所以：

- `tray.c` 起一个线程：`RegisterClassExW` → `CreateWindowExW(WS_POPUP)`（从不 `ShowWindow`）→ `Shell_NotifyIconW(NIM_ADD)` → `GetMessageW` 循环。
- 主线程与托盘线程**只通过三个 `volatile LONG` 原子量**交换"显示 / 隐藏 / 退出"，不共享指针（R20 的分层纪律搬到线程上）。
- 显示/隐藏仍走 SDL（`SDL_ShowWindow` / `SDL_HideWindow`），托盘不碰 SDL 的窗口句柄。
- 退出：主线程 `PostMessageW(hwnd, WM_CLOSE)` → 窗口过程里 `NIM_DELETE` → `DestroyWindow` → `PostQuitMessage`，`WaitForSingleObject` 500ms 收尸。
- 图标用系统 `IDI_APPLICATION`（不引 `.ico` 资源，省一次资源编译；等真要品牌化再补）。

**踩到的三个真坑（都改在了我们自己的代码里，没碰 Clay 源码，R1 未破）**

1. **`CLAY_STRING_DYNAMIC` 根本不存在**：Clay 的 `CLAY_STRING` 只吃字符串字面量。动态文案（右侧状态行、面板行）必须手搓 `Clay_String`（`isStaticallyAllocated = false` + 稳定的静态缓冲），否则编译不过。
2. **`CLAY_ID_LOCAL(idx ? ...)` 不能拼字符串**：`CLAY_ID` 系列只吃字面量。菜单项这种"循环里生成"的元素用 `CLAY_IDI("MenuItem", idx)`，面板用固定 `CLAY_ID("Panel")`。
3. **宏里的逗号会被初始化列表吃掉**：写 `.textColor = {dim ? CL_PANEL_DIM : CL_PANEL_TEXT, 255}`，而 `CL_PANEL_DIM` 本身就是 `107, 114, 128` 三个数——展开后三元表达式变成了逗号运算符，颜色被拆成 `{128, 33, 41, 255}`（实测像素 `R128 G33 B41`，看着是砖红色）。凡是要进花括号的颜色，**先算成 `Clay_Color` 变量再塞进去**。

**Clay 指针状态机不可直接用来判点击（重要）**

把点击写在 `Clay_OnHover` 回调的 `CLAY_POINTER_DATA_RELEASED_THIS_FRAME` 上会出两种毛病：第一帧凭空报一次"松开"（内部 `pointerDown` 上一态初值），于是**没点就弹面板**；而且松开实际**晚一帧**才报，手指离开到响应差一帧。

改成自己判：布局跑完后用 `Clay_GetElementData(CLAY_IDI("MenuItem", i))` 记下每个菜单项的矩形，`ui_pointer_down` 记 `press_item`，`ui_pointer_up` 时"松开还在同一项"才算点击。Clay 只管悬停高亮，不参与点击判定。

**验收（离屏，不依赖显示器）**

阶段5 当时以为 CU 抓不到本程序窗口（原因见阶段4.5 末尾那个已作废的「残留的环境问题」），所以先把验收做成两条离屏的腿：

1. **离屏出图**：`--dump` 加 `--ui`，把外壳叠进导出的 PNG；`--ui-panel N` 指定展开哪块面板。证据 `build\stage5_bar.png`（只有顶栏）、`stage5_file.png` / `stage5_panel.png` / `stage5_about.png`（三块面板）、`stage5_crop.png`（左上角 3 倍放大看边框圆角字色）。
2. **`--selftest-ui` 自检**（不开窗口，本轮 23 项：原 14 项 + 面板对齐 4 项 + 面板对齐细分断言 5 项）：
   ```
   build> .\mini-ele.exe --selftest-ui --width 900 --height 700
   [ui-selftest] OK   顶栏背景色 = #1F2329
   [ui-selftest] OK   顶栏以外不涂色（页面像素原样）
   [ui-selftest] OK   顶栏悬停的脏区只有顶栏那一条
   [ui-selftest] OK   刚重绘过，脏区应清空
   [ui-selftest] OK   点一次菜单 → 面板展开
   [ui-selftest] 面板矩形 = (63,32)-(384,127)
   [ui-selftest] 文件项矩形 = (63,3)-(104,29)
   [ui-selftest] OK   面板左边界对齐被点的"文件"项
   [ui-selftest] 视图面板 = (105,32)-(426,146)，视图项 = (105,3)-(146,29)
   [ui-selftest] OK   换到"视图"项，面板左边界跟着对齐
   [ui-selftest] OK   面板确实右移了（不是固定停在左边）
   [ui-selftest] 关于面板 = (147,32)-(468,127)
   [ui-selftest] OK   第三块面板同样对齐"关于"项
   [ui-selftest] OK   点面板外空白 → 关面板且这一下不给页面
   [ui-selftest] 结果：全部通过
   ```
3. **托盘自检**：`build> .\mini-ele.exe --selftest-tray` → 真去 `Shell_NotifyIcon(NIM_ADD)` 注册再 `NIM_DELETE` 撤掉，实测 `[tray-selftest] OK  Shell_NotifyIcon(NIM_ADD) 注册→撤销`、退出码 0（这条能验证"图标注册成功"，验证不了"图标长得对、菜单点得动"——那要真桌面点一下）。注：没有 explorer 的会话（部分远程/服务会话）这条会 FAIL，`tray_init()` 随之降级为"没有托盘，只在任务栏出现"。
4. **窗口态冒烟**（4 秒，我这边的证据）：`build\stage5_smoke.log` 里有 `[ui] Clay 外壳已就绪：arena 445120 字节，字体 13px，顶栏 32px`、`[tray] 托盘图标已添加（Shell_NotifyIcon NIM_ADD 成功）`，以及外壳脏区驱动的 `[page] 重绘 0,0 900x32（脏区）`——说明窗口里用的是"页面只重画被外壳盖住那一条"的路径。内存实测工作集 77.11 MB / 私有 58.69 MB（托盘那层约 +0.1 MB 工作集 / +0.16 MB 私有）。

**回归**：`frame.png` hash 仍 `E4BD404D…2C0B3D`（页面渲染零影响）、`events.png` 仍 57,739 字节、`--selftest-dirty` 仍 470 用例 0 不一致、`--selftest-ui` 23 项全通过、`--selftest-tray` 通过。

**没做的（阶段5 剩余部分，都不阻塞阶段6）**

- 菜单开合目前是**整窗脏区**（面板高度要等布局跑完才知道；宁可一次整屏，也不做"帧末补脏区"那种跨帧补偿——那会让"渲染完就干净"的约定失效）。
- 托盘图标用的是系统默认 `IDI_APPLICATION`，没做自己的 `.ico`（要品牌化再补一次资源编译，体积约 +1~4 KB）。
- 面板里的菜单项都是**占位文案**（"新建页面（未实现）"等）——真正的文件打开/退出动作还没有接页面层的打开流程。
- 顶栏与页面之间没有阴影/分隔线，"覆盖"这件事在深色顶栏下够了，浅色顶栏还需要补一条线。

---

## 阶段5 收尾：统一测试（窗口态复核 + 整屏重绘归因）（2026-11-13）

阶段5 的验收原本只做离屏出图 + 自检，窗口态靠用户手跑（当时记的是"CU 抓不到本程序窗口"）。这条结论**作废**：PiP 虚拟桌面能起窗、能拍、能点，只要按下面的路径走。

**PiP 里起窗口的正确姿势（记账，别再绕）**

1. `cu.switch_desktop("pip")` 与 `cu.screenshot()` **必须在同一个 cell** 里，否则拿不到干净桌面。
2. 起窗口不能用 Run 对话框直接带引号参数（报"文件名、目录名或卷标语法不正确"），要用磁盘脚本 `build\run_window_test.bat`（`cd /d build` + `mini-ele.exe --html ... 2> stage5_window_cu.log`）；`win+r` → 输脚本路径 → 回车 → 等 ~5 秒。
3. PowerShell `Start-Process` 会把窗口开到另一个会话，CU 看不见；`cu.scroll` 只发滚轮不发 motion（这条直接催生了 R24）。

**窗口态复核通过的项目（逐条实测）**

| 项目 | 结果 |
| --- | --- |
| 三块面板依次展开 | 文件 / 视图 / 关于 面板左边界各自对齐被点项（63 / 105 / 147） |
| 视图面板内容 | 视口 900x700、文档高度 2124 px、滚动位置 0 px、重绘"脏矩形局部更新" |
| 关于面板内容 | litehtml + olive.c + SDL3 + stb / 原生外壳 Clay 0.14（MIT）/ 菜单条与页面渲染完全隔离 |
| 点面板外空白 | 面板收起，且这一下不落到页面（按钮仍是蓝的、文案仍是"等待点击..."） |
| 页面区滚轮 | 状态行实时跟随，实测滚到 660 / 720 / 360 px |
| 滚轮压在顶栏 | 页面不动，状态行仍"滚动 0 px"（R24 修复后的验收动作） |
| 托盘左键 | 隐藏窗口后再点图标能唤回，滚动位置保留 |
| 托盘右键菜单 | 三项可见、正确锚在图标旁（右下角） |
| 托盘"隐藏窗口" | 失焦态点中 → 窗口消失（本次以 `cmd=1002` 取胜） |
| 托盘"退出 mini-ele" | 进程真退出，两个窗口与托盘图标同时消失 |

**这一轮抓到并修掉的两个真 bug**

1. **滚轮归属靠"上一次 motion"**（已修，写成 RULES **R24**）：`cu.scroll` 这类程序化滚轮不带 motion，指针压在顶栏/面板上时归属不可靠，第一次滚表现为"要先 hover 一下才有反应"。改成用 `SDL_EVENT_MOUSE_WHEEL` 自带的 `mouse_x / mouse_y` 现算，新增只读的 `ui_hit_test()`（复用 `ui_hit`，不动悬停状态）。
2. **托盘菜单"看得见、点不动"**（已修，补进 RULES **R22**）：窗口隐藏/失焦时点菜单项，项高亮但 `TrackPopupMenu` 返回 `cmd=0`。三处改动——托盘窗口改成屏幕外 `-100,-100` 的 1x1 + `ShowWindow(SW_SHOWNOACTIVATE)`（完全隐藏的窗口 `SetForegroundWindow` 必失败）；新增 `tray_grab_foreground()`（`AttachThreadInput` → `SetForegroundWindow` → `BringWindowToTop` → 解除 attach）；菜单锚点改 `GetCursorPos()`（托盘回调是 explorer 转发的，队列坐标可能是 `(0,0)`，实测菜单会弹到屏幕左上角）。修后 `cmd` 分别取到 1001 / 1002 / 1003，三项都真的执行了。

**整屏重绘归因（阶段4.5 的遗留）**

窗口里实滚 8 次向下 + 4 次向上（`cu.scroll`，指针压在页面区），`stage5_window_cu.log` 里 33 行重绘记录，按原因归类：

| 类别 | 次数 | 说明 |
| --- | --- | --- |
| 整屏 · 滚动 | 16 | 滚轮一次触发多条重绘，滚动仍然是 `dirty_all`（R19 的既定口径） |
| 整屏 · 暴露/重排请求 | 4 | 窗口唤回前台时整屏重画 |
| 脏区 `0,0 900x32` | 13 | 全部来自外壳顶栏（悬停/状态文字） |

结论：滚动是整屏重绘的绝对主力；脏矩形完全没有覆盖 `scroll` 路径。若以后要把滚动做便宜，正路是"先把帧缓冲整体上移 `-dy` 再只补露出来的一条"（blit-scroll），这属于新立项，不在阶段6 范围。

**回归（本轮代码改动后）**

- `--selftest-ui` **23 项全通过、退出码 0**；`--selftest-tray` `[tray-selftest] OK`、退出码 0；`--selftest-dirty` 470 用例 0 不一致、退出码 0
- `frame.png` SHA256 仍 `E4BD404D14F039F68937CA418B8C46CCFFB7C7C91FAE449BFECA7AC7AD2C0B3D`；`events.png` 仍 57,739 字节
- `mini-ele.exe` **9,614,862 字节（9.17 MB）**；内存工作集 77.22 MB / 私有 58.57 MB / 峰值 77.96 MB
- 临时诊断 `fprintf` 已清理：只在"抢前台失败"和"菜单选了三项之一"时各打一行

---

## 阶段 6：外壳接线（面板动作 + 快捷键 + 标题 + 关窗退托盘）（2026-11-13 完成）

**目标**：让外壳从"能看、能点开面板"变成"真的能干活"——面板里的动作落到页面层，快捷键能用，窗口标题跟着文档走，关窗退到托盘而不是退出。这一阶段不改渲染管线，`frame.png` 的 hash 必须一动不动。

**做了四件事**

| 位置 | 改动 |
| --- | --- |
| `src/ui_shell.h/.c` | 面板行可点：`UI_ACTION_NONE/OPEN/RELOAD/QUIT` + `ui_take_action()` + `ui_panel_row_bounds()`；文件面板三行改成"打开本地 HTML…（Ctrl+O）/ 重新载入（F5）/ 退出（Ctrl+Q）"；行悬停高亮；顶栏底边 1px 分隔线（Clay `.border` bottom） |
| `src/page.h` / `page_litehtml.cpp` | `page_title()`：扫源码里的 `<title>`（`extract_title()`，压空白、解 `&amp; &lt; &gt; &quot; &#39;`），存在 `page::title[256]` |
| `src/main.c` | `load_page()` 抽出"读文件 + 建 page"（启动 / F5 / Ctrl+O 共用）；`apply_window_title()`；`pick_file_cb()` + `SDL_ShowOpenFileDialog`；快捷键 Ctrl+O / F5 / Ctrl+Q；`SDL_EVENT_WINDOW_CLOSE_REQUESTED → SDL_HideWindow`；外壳动作在循环里执行 |
| `RULES.md` | 新增 R25（外壳只报动作）、R26（关窗退托盘 + quit hint）、R27（标题来源与限制） |

**分工（R25）**：外壳只把"用户点了哪一行"记成 `UI_ACTION_*`，`ui_take_action()` 读完清零；读文件、建页面、退出进程全在 `main.c`。开关面板和动作行的命中判定都沿用 R20 那条"按下记、松开同项才算"，不碰 Clay 的 `RELEASED_THIS_FRAME`。

**这一轮抓到的真 bug：关窗把进程一起关了（SDL3 的默认行为）**

第一次测"点 X 退托盘"时，日志里明明有 `[main] 关窗请求 → 隐藏到托盘（退出请用托盘菜单或 Ctrl+Q）`，但 `Get-Process mini-ele` 已经查不到进程，托盘图标也一起没了。原因是 **SDL3 默认 `SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE = 1`**：最后一个窗口被关掉时它补发 `SDL_EVENT_QUIT`，我们的循环里那条分支直接 `running = 0`。修法：窗口模式启动前 `SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0")`，写进 R26。修后复测：关窗 → 窗口消失、进程仍在（`Get-Process mini-ele` 有 PID）→ 托盘左键唤回 → `Ctrl+Q` 退出。

**验收（窗口态，PiP 虚拟桌面，逐项实点）**

| 项目 | 结果 |
| --- | --- |
| 启动标题 | 加载 `tests/events.html` → 标题栏 `阶段4 事件验收`（跟着 `<title>` 走）；换成无 `<title>` 的 `index.html` → 回落 `mini-ele` |
| 文件面板三行 | 打开本地 HTML…（Ctrl+O）/ 重新载入（F5）/ 退出（Ctrl+Q），行悬停高亮正常 |
| 点"打开本地 HTML" | 弹 SDL 原生打开对话框（筛选器 `HTML 页面 (*.html;*.htm;*.xhtml)`），选 `index.html` → 页面切过去（日志 `[main] 已切换页面：…\index.html（文档高度 … px）`），标题同步变成新文档的 |
| 点"重新载入" | 日志 `[main] 动作：重新载入（F5 等价）` → `[main] 已切换页面：…\tests\events.html（文档高度 2124 px）`，面板收起 |
| 点"退出" | 日志 `[main] 动作：退出（Ctrl+Q 等价）`，进程真退出 |
| `F5` | 日志 `[main] 载入 …\index.html` + `已切换页面`，页面重排重绘 |
| `Ctrl+Q` | 日志 `[main] Ctrl+Q → 退出`，窗口、进程、托盘图标一起消失 |
| 点窗口 X | 日志 `[main] 关窗请求 → 隐藏到托盘`，**进程仍在**（修掉 quit hint 之后） |
| 托盘左键 | 唤回窗口，页面内容与滚动位置保留 |

**调试过程里踩的坑：点击"落到了上一行"**

第一次点"重新载入"却弹出了打开对话框。原因是 CU 的 0-1000 归一化坐标换成屏幕像素后，再减"窗口客户区原点"这一步我是按截图目测的，差了一行（20 px）。正确做法不是继续猜，而是**让程序自己报**：临时加 `[win-dbg] 窗口位置=(510,166) 像素尺寸=900x700 scale=1.00`、`[mouse-dbg] down 原始=(…) 换算=(…)`、`[ui-dbg] press_row=… 行0=44..66 行1=71..93 行2=98..120`，一次就定出客户区原点 `(515,170)`，之后按 `cu_y = (170 + 行中心y) / 1080 × 1000` 计算，三行全部一次点中。诊断行验完即删。

**`--selftest-ui` 从 23 项增到 33 项**

新增 10 条断言：

- 顶栏第 31 行像素 = `#3A404A`（1px 分隔线），第 30 行仍是 `#1F2329`（线没画粗）
- 文件面板首行矩形落在面板矩形内（`(77,44)-(370,66)`，面板 `(63,32)-(384,132)`）
- 点"打开本地 HTML" → `ui_take_action()` 只返回 `UI_ACTION_OPEN`，面板收起
- 点"重新载入" → 只返回 `UI_ACTION_RELOAD`，面板收起
- 点"退出" → 只返回 `UI_ACTION_QUIT`，面板收起

即：**外壳绝不自己执行动作**这件事有断言盯着；三次点击之间会重开面板，保证验的是三行各自的矩形。

**回归**

- `--selftest-ui` **33 项全通过、退出码 0**（`build\stage6_ui_selftest.log`）
- `--selftest-tray` `[tray-selftest] OK`、退出码 0；`--selftest-dirty` 470 用例 0 不一致、退出码 0
- `frame.png` SHA256 仍 `E4BD404D14F039F68937CA418B8C46CCFFB7C7C91FAE449BFECA7AC7AD2C0B3D`；`events.png` 仍 57,739 字节
- `mini-ele.exe` 9,614,862 → **9,623,054 字节（9.18 MB，+8,192）**，离 15 MB 硬线还有 5.81 MB
- 内存：工作集 72.89 MB / 私有 58.02 MB（三次采样一致；上一轮 77.22 / 58.57，差异在采样波动范围）
- 离屏合成图 `build\stage6_file.png`（文件面板三行 + 分隔线）；窗口态日志 `build\stage6_window_cu.log`

**没做的（都属于后续阶段）**

- 面板里的"打开"只认 HTML 文件对话框，不做多标签、不做拖拽打开、不记忆上次目录。
- 打开/重载后**滚动位置归零**（新 `page_create`，没有"保留滚动"的语义）——真要保位置得在重建前把 `scroll_y` 记下来再 `page_scroll`，本轮没做。
- `document.title` 的 JS 改动不跟随窗口标题（R27 记的已知限制）。
- 顶栏右侧状态文字仍是"视口 / 文档高度 / 滚动位置"，没加"当前文件名"。

---

- box-shadow 模糊：需要可分离高斯卷积，估计 +100 行 + 每帧额外开销
- 径向/圆锥渐变：逐像素插值，+150 行
- 带圆角的边框：需要路径描边，+200 行
- HarfBuzz 复杂文字整形：体积 +800KB，中文竖排/阿拉伯文才需要
- Canvas2D：等于再造 canvas_ity，暂不引入

---

## 已拍板：解析器行为变更（2026-11-13）

三件事均已确认，写进 `RULES.md` R18，代码只改了第 3 条：

1. **默认解析器 = Lexbor**（`src/main.c:89` `parser = 1`）——确认。任何页面默认执行内联 `<script>`，与阶段3 之前"默认 gumbo、脚本不跑"的差别属于既定产品行为。
2. **`--parser gumbo` 不执行脚本 = 设计限制**（`page_litehtml.cpp:622`）。gumbo 树由 litehtml 私有持有且不可变，JS 改不了它，该路径下 `p->lex == NULL`、引擎不创建。定位固定为"布局/绘制对照 + 回退"，不保证与 Lexbor 布局一致。
3. **Lexbor 失败回退 gumbo 时，降级必须可见**——已改代码：`page_create()` 回退分支置 `p->degraded = 1`，`page_render()` 末尾调 `draw_degraded_banner()` 在画面顶部画 30 px 橙色条 + 白字"降级模式：Lexbor 解析失败，已回退 gumbo 解析器，脚本与事件不可用"。

**实现与验收**
- 提示条画在文档绘制之后、不参与布局与命中测试；文档高度不变（index 仍 1651 px），位置固定不随滚动移动。
- 复现方式：`MINI_ELE_FORCE_FALLBACK=1`（调试开关，强制走回退分支）。
- 验收：`MINI_ELE_FORCE_FALLBACK=1 .\mini-ele.exe --html index.html --dump fallback_banner.png --width 900 --height 300` → 截图 `build\fallback_banner.png`，顶部橙色条与白字可见（41,071 字节）。
- 回归：正常路径 `frame.png` hash 仍 `E4BD404D…2C0B3D`、`events.png` 仍 57,739 字节，说明提示条只在降级路径出现。

## 阶段 7：JS 能力补齐（2026-11-13 完成）

**背景**：阶段6 收尾后，`tests/` 里的真实页面暴露出六个 JS 缺口——`scrollTop` 读写、`wheel` 事件投给 JS、`setTimeout`/`requestAnimationFrame`、`removeEventListener`、`document.addEventListener`、`document.scrollingElement`。缺一个，页面就只能"看得见、动不了"，所以整段一起补。

**新增契约（`src\js_dom.h`）**

- `js_host{ void* user; int(*scroll_y)(void*); int(*scroll_max)(void*); void(*set_scroll_y)(void*,int); }`：JS 层只拿到三个函数指针，不认识 litehtml/olive（R20 分层照旧）。`js_engine_create(doc, w, h, const js_host*)` 因此改成 4 参。
- 新增 `js_dispatch_wheel` / `js_dispatch_simple` / `js_tick` / `js_text_of`；三个派发入口内部统一走 `dispatch_event(engine, target, type, x, y, button, delta_y, has_delta, prevented_out)`，wheel 额外带 `deltaY / deltaX / deltaMode`，`preventDefault()` 的结果通过 `prevented_out` 回到页面层。
- 定时器队列 `js_timer{id, due, fn, raf, dead, born_tick}` + `clock_base / clock_started / now_rel / tick_id`；`element_remove_event_listener` 用 `same_callable()`（`JS_TAG_OBJECT && JS_VALUE_GET_PTR 相等`）与 `add_listener()` 共用同一套判定。
- document 级监听挂在 `doc_root_node()`（冒泡终点）；`document.scrollingElement` 用 `JS_DefinePropertyGetSet` 返回 `documentElement`；`scrollLeft` 恒 0（setter 只认 `documentElement/body`，其它元素写时打印一次提示）。

**页面侧（`src\page_litehtml.cpp`）**

- `struct page` 加 `js_host`、`scroll_depth`、`last_mx / last_my / has_mouse`；新增 `host_scroll_y / host_scroll_max / host_set_scroll_y`（setter 夹取后走 `page_scroll(p, y - p->scroll_y)`）。
- `page_scroll()` 末尾派发 `scroll`（`js_dispatch_simple(js, lexbor_document_node(p->lex), "scroll")`）；新增 `page_wheel(p,x,y,delta_y)`（目标优先 `p->over_node`，没有就投 document；prevented 则不滚）、`page_tick(p,now_ms)`、`page_element_text(p,id,...)`。
- `lexbor_bridge` 加 `lexbor_document_node()`，不把 lexbor 头文件传染到 page 层。

**主循环（`src\main.c`）**

- `SDL_EVENT_MOUSE_WHEEL → page_wheel(page, wheel_x, wheel_y, wheel_dy)`（坐标按 R24 现算）；每帧在 `ui_take_dirty` 之前 `if(page_tick(page,(double) SDL_GetTicks())) dirty = 1;`。
- 新增 `--selftest-js`（内联测试页 `k_js_page`，`page_create(400,300,lexbor)`，16 条 `JS_CHECK`），跑假时钟推 `page_tick`、用 `page_element_text()` 读 DOM 断言，不靠像素。

**本轮踩到的三个真 bug**

1. **`rebuild_if_dirty()` 先夹滚动再 render 是错的**：刚建出来的 document `height()` 还是 0，`max_scroll` 算成 0，把 JS 刚设的 `scrollTop=400` 打回 0。修法：先 `doc->render(width)`，再夹 `scroll_y`，最后同步 `cont->scroll_y`（滚动不影响布局，不用重排）。
2. **`element_set_scroll_top` 里顺手 `g_dirty` 是错的**：滚动不是 DOM 变更，置了会让每次滚动都整棵重建渲染树。已改成注释写清"不要置 g_dirty"。
3. **rAF 自激**：`requestAnimationFrame` 回调里再调 `requestAnimationFrame`，`due == now_rel` 会被同一个 `js_tick` 的 while 循环反复取到，一帧跑满 64 个。窗口态实测 3 秒 rAF 帧数涨到 8128、`setTimeout` 计数卡在 0。修法：`js_timer` 加 `born_tick`，`js_tick` 开头 `tick_id++`，`take_due_timer()` 跳过同帧注册的项。修后 3 秒 setTimeout 12、rAF 336。

**窗口态复核又抓到两个（都属于"页面在动"才暴露的）**

4. **面板点开一闪就没**：页面整屏重绘会把顶栏与面板那几块像素一起涂掉，而外壳脏标记早在 `ui_take_dirty()` 里消费光了。修法：`page_render_dirty()` 返回"画过"（`rc == 0`）时主循环把 `ui_need` 置 1，让 `ui_render()` 跟着重跑一遍（R30）。
5. **悬停不变色、光标不变手型，但点击是好的**：litehtml 的悬停状态挂在渲染树上，DOM 重建即清空；指针不动就没有新 motion，`:hover` 一直是死的。修法：`page` 记最后指针位置，`rebuild_if_dirty()` 重建完按它重判一次 `on_mouse_over()` 并重算 `over_node`（R30）。

**验收**

- `--selftest-js` **16 项全通过、退出码 0**（`build\stage7_js_selftest.log`）——含"JS 写 `documentElement.scrollTop=400` → 页面滚动位置 400"、"`preventDefault` 后页面没滚（仍在 400）"、"`removeEventListener` 生效后滚轮把页面滚到 340"。
- `--selftest-ui` **33 项全通过**（`build\stage7_ui_selftest.log`）；`--selftest-dirty` **470 用例 0 不一致**（必须带 `--html ..\tests\events.html --width 900 --height 700`，`build\stage7_dirty_events.log`）；`--selftest-tray` OK。
- 基线 `stage7_frame.png` 247,074 字节、SHA256 `E4BD404D14F039F68937CA418B8C46CCFFB7C7C91FAE449BFECA7AC7AD2C0B3D`，与阶段1/2/3/4/5/6 完全一致；`events.png` 57,739 字节；`stage7_js_gap.png` 80,299 字节（900x700）。
- **窗口态（PiP 虚拟桌面）逐项实点**：悬停 `跳到 600` 按钮变绿、光标变手型；点击后页面滚到 600（顶栏状态 `滚动 600 px`、卡片里 `scrollTop` 回读 600）；滚轮上滚 4 格回到 0（`wheel 次数 7 / deltaY -180`），下滚 `deltaY 60` 且页面不动（`preventDefault` 生效）；`点我（3 次后自动摘掉监听）` 连点到 3 次后状态变"监听已移除"、再点数字不再变；顶栏"文件"点开三行动作面板并能一直开着。证据：`build\stage7_window_ok.png`、`build\stage7_panel_file.png`、`build\stage7_cu_3.png`、`build\stage7_cu_5.png`。
- 体积：`mini-ele.exe` 9,623,054 → **9,637,902 字节（+14,848）**，离 15 MB 硬线还有 5.7 MB。
- 内存：`index.html` 工作集 73.64 MB / 私有 60.93 MB（阶段6 为 72.89 / 58.02，+0.75 / +2.9）；`js_gap.html`（每 250ms 改一次 DOM）工作集 80.98 / 私有 69.19 MB——这是重建造成的分配抖动，不是新增泄漏，采样点单次。

**窗口态复核的几何坑（下次别再猜）**

- 客户区原点会随启动时机变（本轮先后量到 `(510,166)`、`(512,169)`），**每次起窗都要用截图重新量**顶栏暗色带 `#1F2329` 的行范围，别沿用上一轮的常量。
- 顶栏三个菜单项矩形（`--selftest-ui` 的 `(63,3)-(103,28)` / `(105,3)-(145,28)` / `(147,3)-(187,28)`）才是点击依据；按截图上文字位置目测容易差 3~20 px，"文件"真的落在 `x≈83`，不是 `x≈22`（那里是 `mini-ele` 字样）。
- 页面坐标 == 客户区坐标（页面自客户 `y=0` 起画，顶栏 32 px 直接叠在上面，R20）。所以"按钮在离屏图里的 `y`"就是客户 `y`，屏幕 `y = 客户 y + 客户区原点 y`。

**新增演示页与脚本**

- `tests\js_gap.html`：5 张卡片（定时器计数 / `scrollTop` 读写与"跳到 600 / 回到顶部" / `wheel` 计数与向下滚 `preventDefault` / `removeEventListener` 三次自摘 / 15 段占位把文档撑到 2400 px）；rAF 每 8 帧才改一次 DOM，避免每帧整棵重建。
- `build\run_stage7_window.bat`、`build\run_stage7_index.bat`（CRLF，`2>` 覆盖旧日志）。

**没做的（留给后续阶段）**

- `overflow` 容器级滚动（现在 `scrollingElement` 之外的元素写 `scrollTop` 只打印提示、不生效）。
- 外链 `<script src>`、`dashed/dotted/double` 边框、`box-shadow/filter`；`blit-scroll`（滚动整屏重绘）仍待立项。
- "JS 每改一次 DOM 就整棵重建 + 整屏重绘"的代价没收敛：`js_gap.html` 每 250ms 一次，窗口日志被 `[page] 事件处理改了 DOM，已按新 DOM 重建渲染树` 刷屏（1839 行量级）。要不要做增量重排/限流，等用户拍板。

- "JS 每改一次 DOM 就整棵重建 + 整屏重绘"的代价没收敛：`js_gap.html` 每 250ms 一次，窗口日志被刷屏（1839 行量级）。用户拍板"做"，见下一节阶段 8。

## 阶段 8：重建之后只重画变了的盒子（2026-11-13 完成）

**背景**：阶段7 收尾记下的唯一遗留项——"JS 每改一次 DOM 就整棵重建渲染树 + 整屏重绘"。`tests\js_gap.html` 这类页面每帧都在改文字，于是每帧都是"重建 + 630,000 像素重绘 + 一行日志"，日志刷到 1839 行。用户选择"做"，即收敛这笔代价。

**做法（不改任何第三方源码，R1）**

1. `src\lexbor_bridge.h/.cpp` 新增 `uint32_t lexbor_node_signature(lxb_dom_node_t*)`：FNV-1a 32 位指纹，只混"该元素全部属性（名+值）+ **直属**文本子节点"。刻意不含后代文本——含了的话改一个字的 div 会让所有祖先都进"变了"名单，脏区一路扩到整页。
2. `src\page_litehtml.cpp`：
   - `struct page_snap{ node; x,y,w,h; sx0,sy0,sx1,sy1; sig }`（盒子 + 指纹 + 子树绘制范围），`page` 加 `std::vector<page_snap> snap`、`int rebuild_count`、`int repaint_count`。
   - `snap_take(page*)` 在 `render()` **之后**拍快照；`grow_with_descendants()` 把"元素实际画到哪儿"算成 自己盒子 ∪ 所有后代盒子；`dirty_from_diff()` 按 Lexbor 节点指针当 key 比对新旧快照：盒子变或指纹变 → 脏区并上"旧子树范围 + 新子树范围"；新增节点 → 新子树范围；消失节点 → 旧子树范围；全都没变 → 返回 0（连重绘都省）；并集 > 视口 60% → 退回 `dirty_all`；最后四周各留 2 px。
   - `rebuild_if_dirty()` 尾部由"`dirty_all` + 每次一行日志"改成"`dirty_from_diff` → `snap_take` 刷新基线 → 返回 need"，日志改成 `[page] DOM 重建 #N：变化 A / 新增 B / 删除 C 个盒子，脏区 x,y WxH`，前 3 次逐条、之后每 64 次一条。
3. `src\js_dom.cpp` 去伪脏：`set_attr_string()` 改成返回 `bool`（值相同不写、返回 false），`style_set_property` / `set_id` / `set_class` / `cssText` / `setAttribute` 全部改成"真变了才 `g_dirty = true`"；`element_set_text` 先用 `lxb_dom_node_text_content` 比旧文本，相同则不写不置脏。
4. `src\main.c`：`--selftest-dirty` 新增第四段"定时器重建"（假时钟 `now += 250` 推 3 次 `page_tick`，每次 `page_render_dirty` 与 `page_render` 逐像素比对），汇总行改成 473 用例；点击段保留差异包围盒打印（仅 diff>0 时出现，诊断用）。

**踩到并修掉的四个坑**

1. **快照不能在重建前重拍**。第一版在 `rebuild_if_dirty` 开头 `snap_take`，可那时 JS 已经改完 DOM，新旧两侧指纹都是"新"的，diff 恒为 0。症状：点击后按钮颜色明明变了，脏区却算成"没变化"，`--selftest-dirty` 报 996 像素不一致。改为只在 `render()` 之后拍。
2. **盒子只取 `element::get_placement()`（内容盒）不够** → 溢出字形漏画（events.html 按钮实测漏 996 px）。改用子树并集。
3. **脏区边界差 1 行 2 像素**（文字降部/抗锯齿超出盒子，实测差异在 `137,250..138,250`，正好在脏区下沿外一行）→ 四周 +2 px 解决，473/0 全绿。
4. **litehtml 没有 `get_place()`**，正确 API 是 `element::get_placement()`；`render_item` 侧有 `pos() / calc_placement() / children() / get_placement()`。

**验收**

- `--selftest-dirty --html ..\tests\events.html --width 900 --height 700` → **473 用例，不一致 0**（`build\stage8_dirty_events.log`）；重建行：`#1 变化 2 个盒子，脏区 42,182 816x70`、`#2/#3 变化 1，脏区 42,232 816x20`。
- `--selftest-dirty --html ..\tests\js_gap.html --width 900 --height 700` → **473 用例，不一致 0**（`build\stage8_dirty_jsgap.log`）；重建行：`变化 1 个盒子，脏区 42,-250 119x22` ——**2,618 px ≈ 900x700 的 0.42%**，此前是整屏 630,000 px。
- `--selftest-js`（16 项）、`--selftest-ui`（33 项）、`--selftest-tray`（OK）全通过，退出码均 0（`stage8_js_selftest.log` / `stage8_ui_selftest.log` / `stage8_tray_selftest.log`）。
- 基线未变：`stage8_frame.png` 247,074 字节 / SHA256 `E4BD404D14F039F68937CA418B8C46CCFFB7C7C91FAE449BFECA7AC7AD2C0B3D`；`stage8_events.png` 57,739（SHA256 `BB5E47D45AB7F30DEBD3D156B86039CEB250ED9AFC3CA8F4AA4E8061263D0CAC`）；`stage8_js_gap.png` 80,299。
- 体积：`mini-ele.exe` 9,637,902 → **9,645,070 字节（+7,168，约 9.20 MB）**，15 MB 硬线余量约 5.69 MB。
- **窗口态（PiP 虚拟桌面，`tests\js_gap.html`）**：900x700 窗口、文档 2400 px，定时器与 rAF 计数一路在涨（截图先后 `52 → 165 → 181`、rAF `1488 → 4680 → 5112`），画面无残影。窗口日志 **54 行 / 其中重建行 20 条 / 重绘行 4 条**（阶段7 同页同长跑到 1839 行）；重建行 `脏区 42,226 192x22 / 200x22 / 208x22`，即每帧 192~208x22 ≈ 4,200~4,600 px，**约为整屏的 0.7%**。证据：`build\stage8_pip_js_gap.png`、`build\stage8_window_cu.log`。

**顺带查清的一件事：内存随"重建次数"线性涨，与阶段8 无关**

- 同一构建，`tests\js_gap.html` 窗口约 3 分钟：工作集 85.08 → 99.73 → 105.46 → 109.6 → 113.53 → 117.35 MB，私有 73.5 → 87.83 → 105.53 MB，约 **+4 MB / 12 秒**，线性不收敛。
- 对照页 `tests\raf_only.html`（rAF 每帧回调、**一次都不写 DOM**，因此 0 次重建）：90 秒采样 5 次，工作集 71.25 → 71.26 → 71.26 → 71.26 → 71.21 MB，私有 56.35 → 56.26，**完全平**。
- 结论：涨的不是 rAF/定时器机制，而是"每次重建"这条路径（每帧一次重建 = 每帧一次分配未回收）。阶段7 记录的 80.98 / 69.19 MB 是短时单次采样，没看出这个趋势。用户当时说"内存先不动了"，所以本轮只查清、不修。

**收尾：漏点找到了、也修掉了（2026-11-13，同一轮里接着做的）**

- 根因：`lxb_dom_node_text_content()` **不是零成本读取**——它在文档自己的池里新建一个文本节点、把内容拷进去再返回（`deps/lexbor/source/lexbor/dom/interfaces/node.c:1554 / 1595`）。这块内存归 DOM 所有，只有整份文档销毁才回收；本项目把 DOM 活到页面关闭，于是**每次重建按文本量留一批**。
- 分层定位（每步单变量）：`--churn 1200`（JS 堆恒 0.11 MB）→ 禁重建则平（51.66 → 51.70）→ 禁 diff 仍涨（51.67 → 63.07）→ 禁 render 仍涨（51.69 → 62.90）→ `--bench-only` 脱离 JS 仍涨（65 元素 ≈ 9 KB/次、10 元素 ≈ 2 KB/次）→ weak_ptr 数文档/元素：都正常释放 → 全局 `operator new/delete` 计数：C++ 存活字节恒 2.74 MB → **无文本页 2000 次后收敛、带文本页一路涨** → 锁定文本读取。
- 修法（R1 内，不改第三方源码）：新增 `mini_ele::lexbor_node_text()` 直读 `lxb_dom_character_data_t::data`（元素节点递归收子树），替换 9 处调用（`lexbor_bridge.cpp` 文本/CDATA/注释建树三处 + `lexbor_node_signature`；`js_dom.cpp` 的 `element_get_text` / `element_set_text` / script 收集 / `js_text_of`）。
- 效果：`--bench-only 6000` 由 49.3 → 91.3 MB（线性）变为 3000 次止于 53.8 MB（前 200 次预热后平住）；`--churn 1200` 由 69.63 → 76.47 变为 51.69 → 55.89（波动无趋势）；**PiP 真窗口 220 秒 / 实重建 4,288 次：工作集 78.19 → 78.48 MB、私有 66.58 → 66.68 MB，12 次采样全平**（改前同口径 3 分钟 85 → 117 MB）。证据：`build\stage8_fix_window.log`（155 行，末行 `DOM 重建 #4288`）、`build\stage8_fix_pip_js_gap.png`（定时器 923 次、rAF 26,336 帧，画面还在动）。
- 留下的诊断入口（以后怀疑"重建又漏了"可以直接量，不必起窗口）：`--churn N`（推 tick + 每 200 帧打 `JS=… RSS=…`）、`--bench N` / `--bench-only N`（脱离 JS 纯建树/建树+render，每 200 次打 RSS）。
- 回归：`--selftest-js` 16 项、`--selftest-ui` 33 项、`--selftest-tray`、`--selftest-dirty` **473/0** 全通过；三张基线图字节数与 hash 未变（247,074 / `E4BD404D…C0B3D`、57,739 / `BB5E47D4…6D0CAC`、80,299）；体积 9,645,070 → **9,649,166 字节（+4,096）**。

**新增演示页**

- `tests\raf_only.html`：rAF 空转对照页（只累加 JS 局部变量，不碰 DOM），用来把"重建导致的增长"与"循环本身"分开。

**没做的**

- 真正的**增量重排**（树级增量，只重排受影响的子树）没做；本轮只做到"整棵重建 + 局部重绘"。重建本身的漏点已在收尾里修掉，重建的**耗时**仍按整棵树算。
- 外链 `<script src>`、`dashed/dotted/double` 边框、`box-shadow/filter`、`blit-scroll`、`frame_full.png` 与当前 `index.html` 不同步，均照旧未处理（`overflow` 容器级滚动已在阶段 9 做掉）。

---

## 阶段 9：容器级滚动（`overflow: auto / scroll`）

**为什么不用自己实现**

litehtml 自带 `scroll_view`：`render_item` 在 `overflow > visible` 时给块级元素建一个，`draw` 里把子元素坐标减去 `get_scroll_left/top()` 再裁到盒子里；`document::on_scroll(dx, dy, x, y, client_x, client_y)` 会从指针点往下找最内层"能吃掉这次滚动"的元素、改它的 `scroll_view`，再返回 `std::vector<scroll_values>{dx, dy, scroll_box}`。整棵重建时 `document::rebuild_render_tree()` 会 `save_scroll_views` / `restore_scroll_views`（`deps/litehtml/src/document.cpp:893`），所以"每帧整棵重建"不会把容器滚动位置打回 0。这三条成立，外壳这边只要**把滚轮先交给它**、再把"被滚区域"当脏区。

**交付**

- `src\page_litehtml.cpp` 的 `page_wheel`：JS 的 wheel 没 preventDefault 之后，先调 `p->doc->on_scroll((pixel_t) 0, (pixel_t) delta_y, (pixel_t) x, (pixel_t) (y + p->scroll_y), (pixel_t) x, (pixel_t) y)`。
  - 返回非空：`p->over_node = nullptr`（容器内整体位移，悬停元素要重判），把每个 `scroll_box` 换算成视口坐标（`y - p->scroll_y`）、四周各 +2 px（与 R31 同口径，抗锯齿溢出）并入脏区；面积超过视口 60% 就退 `dirty_all`。返回 1。
  - 返回空：才落到原来的 `page_scroll(p, delta_y)`（整页滚动）。滚轮在容器底/顶继续滚时，litehtml 判"不可滚"返回空，于是链式交给整页——与浏览器同一个行为。
- `struct page` 新增 `int scroll_count`，滚动日志按"前 3 次 + 每 64 次"打 `[page] 容器滚动 #N：M 个容器，脏区 x,y WxH`。
- `tests\overflow.html`（3.9 KB）：420x220 `overflow:auto` 容器里 20 行彩条（内容 1,136 px、视口 220 px、最大纵向滚动 916 px），下面再给 20 个"页面段"让整页也能滚——用来区分"容器吃掉"和"整页在滚"。
- `src\main.c` 的 `selftest_dirty` 加第五段"容器滚动"：先把页面拉回顶部并重绘一次（第三段已把整页滚下 360 px，否则容器已经滚出视口、(240,200) 会打在页面上），然后 `page_wheel(page, 240, 200, +120)` 三格向下、最后一格向上，逐次比对"脏区重绘 vs 整屏重绘"。**另外单独统计"容器没动"**：只比"局部 == 整屏"的话，一次什么都没滚的空操作也是完全一致的，测不出来。

**卡了半轮的坑：滚轮方向**

第一版自检用 `page_wheel(page, 240, 200, -120)`，结果 4 次滚轮全被记成"容器吃掉 4 次"但 `[page] 容器滚动` 一行都没打。逐层查：容器元素在（`div id=box pos=29,129 420x220`，`overflow=3`=auto）、`render_item` 子项 8 个、`v_scroll(1000)` 能移动 228 px —— **`scroll_view` 一直都在、内容高度也算对了**。真正的差别只有符号：本项目 `wheel_dy += -(int)e.wheel.y * 60`，所以**正数 = 向下滚**；`-120` 在 `m_top = 0` 处被 `std::clamp` 夹住，`is_v_scrollable` 自然返回 false。改成正数后一切正常。这条写进了 RULES（R33）。

**验收（2026-11-13）**

- `--html ..\tests\overflow.html --selftest-dirty --width 900 --height 700` → **474 用例 / 不一致 0**，其中容器滚动 4 次、**容器吃掉 4 次、容器没动 0 次**；脏区恒为 `27,127 424x224`（容器盒子 420x220 + 2 px 边），即 **94,976 px ≈ 900x700 的 15.1%**，此前同样是整屏 630,000 px。日志：`build\stage9_dirty_overflow.log`。
- `--html ..\tests\events.html` 同口径 → **477 用例 / 不一致 0**（该页没有 overflow 容器，第五段自然退化成整页滚动，`容器吃掉 0 次`）。日志：`build\stage9_dirty_events.log`。
- `--selftest-js`（16 项）、`--selftest-ui`（33 项）、`--selftest-tray` 全通过。
- 三张基线图字节数与 hash 未变：`stage9_frame.png` 247,074 / `E4BD404D…C0B3D`、`stage9_events.png` 57,739 / `BB5E47D4…6D0CAC`、`stage9_js_gap.png` 80,299 / `713C1EED…F113`；`stage9_overflow.png` 61,903（容器只露 1~4 行，裁剪正确）。
- 体积：9,649,166 → **9,651,726 字节（+2,560）**，15 MB 硬线余量约 5.69 MB。

**窗口态（PiP 虚拟桌面，`tests\overflow.html`）**

| 动作 | 看到的 |
| --- | --- |
| 起窗（900x700，顶栏 `文档 2198 px 滚动 0 px`） | 容器露第 1~4 行，证据 `build\stage9_win_before.png` |
| 指针压在容器里向下滚 4 次（12 格 ≈ 720 px） | 容器滚到第 **14~17** 行，页面**一动不动**、顶栏仍 `滚动 0 px`，证据 `build\stage9_win_after.png` |
| 再滚 8 次（超出容器剩余 196 px） | 容器停在底部，多出来的**链式滚了整页**（顶栏 `滚动 1260 px`），与浏览器同行为，证据 `build\stage9_win_bottom.png` |
| 指针移到容器外再滚 3 次 | 整页滚到 `1498 px`（到底），容器不再动，证据 `build\stage9_win_page.png` |

窗口日志 `build\stage9_window.log`（24 行）：`容器滚动 #1~#4` 各带 `脏区 27,127 424x224`，链式段是 `重绘 900x700（整屏，原因：滚动）`。

**没做的（阶段 9 范围内已知缺口）**

- 容器滚动**不派发 `scroll` 事件**给 JS（整页滚动同样没派）。
- 元素级 `scrollTop / scrollLeft` 绑定没做：JS 读不到容器当前滚到哪，也设不了。
- 容器内的 `overflow-x` 只有横向一并支持到了 litehtml 的程度，没单独验证过（本阶段只验纵向）。

## 阶段 10：补完容器滚动的 JS 侧（scroll 事件 + 元素级 scrollTop/scrollLeft）

阶段 9 把"滚轮先问容器"做完之后，页面里能滚了，但 JS 还是全瞎：容器滚了没有任何事件，`box.scrollTop` 读出来永远是 0、写进去也不动。浏览器里这两件事是刚需（自定义滚动条、懒加载、吸顶头、滚动进度条都靠它），所以本阶段补这条链路。

**源码依据（已核，全部在 R1 内使用，没动第三方一行）**

- `litehtml::element` 只暴露"动作"：`pixel_t v_scroll(pixel_t dy)` / `h_scroll(dx)`（返回实际移动的像素）。**`v_scroll(0)` 不能当读接口**——传 0 永远返回 0，第一版差点栽在这。
- 真正的状态与几何在 `render_item` 上：`get_scroll_top() / get_scroll_left()`（`deps/litehtml/include/litehtml/render_item.h`）、最大值在 `scroll_view.h` 的 `get_max_v_scroll / h_scroll`，文档坐标用 `get_placement()`。`document::root_render()` 是公开的（`document.h:167`），`render_item::get_element_by_point(x, y, client_x, client_y, pred)` 也是公开的（`render_item.cpp:1395`）。
- `scroll_view` 没有 setter，只有相对滚动的 `v_scroll / h_scroll`（自带 clamp）。所以"写绝对值"必须自己算 `delta = value - cur`，再由 clamp 兜边界。

**交付**

1. `src\lexbor_bridge.h/.cpp`：新增 `lexbor_element_for_node(const element_node_map&, lxb_dom_node_t*)`——**只认精确匹配、不往上找**。JS 的 `scrollTop` 落在具体容器上，往父节点兜会把"容器滚"错算成"整页滚"。
2. `src\js_dom.h`：`struct js_host` 加两个钩子 `elem_scroll`（读，非容器返回 -1）、`set_elem_scroll`（写绝对值）；新增 `js_dispatch_scroll(js_engine*, lxb_dom_node_t *target)`。
3. `src\js_dom.cpp`：`dispatch_event` 增加 `bool bubbles` 形参（原来只有冒泡版本），`js_dispatch_scroll` 传 `false`——**元素的 `scroll` 不冒泡**，冒到 document 会让"监听整页滚动"的代码以为页面在滚（R34）。`element_get/set_scroll_top`、`element_get/set_scroll_left` 重写成两段：`documentElement / body` → 仍走 `js_host` 的 `scroll_y`；普通元素 → `elem_scroll / set_elem_scroll`。`scrollLeft` 补齐 setter。
4. `src\page_litehtml.cpp`：
   - `page_wheel` **不再调 `document::on_scroll`**（它只回 `scroll_box`、不回元素，拿不到节点就没法派发事件），改成 `root_render()->get_element_by_point(x, y + scroll_y, x, y, [delta]{return ri->is_v_scrollable(delta);})` 拿 `element::ptr`，`v_scroll(delta)` 得 `moved`；非 0 才算容器吃掉。命中规则与 `on_scroll` 完全一致。
   - `after_elem_scroll()`：容器盒子（`get_placement()`，视口坐标 `y - scroll_y`、四周 +2 px、> 视口 60% 退 `dirty_all`）入脏区 → `++scroll_count` → `snap_take()` → 在 `scroll_depth < 2` 时 `js_dispatch_scroll(node)` 再 `rebuild_if_dirty`。
   - `host_elem_scroll()`：走 `el->get_render_item()` 的 `get_scroll_top/left`；`host_set_elem_scroll()`：`delta = value - cur` → `v_scroll/h_scroll` → `moved == 0` 时（前 3 次）打提示并返回，动了才 `after_elem_scroll`。
   - `struct page_scroll_state{ node, top, left }` + `scroll_state_save/restore`：**重建前按 Lexbor 节点存、新树 render 后搬回**（见下面第一个坑）。
5. `src\main.c`：`--selftest-js` 从 16 项扩到 **31 项**。新增两张自检页：`k_scroll_page`（200x100 `overflow:auto` 容器 + `#cnt/#top/#doc/#set/#p` 状态行 + `#plain` `overflow:hidden` + 1200 px 占位）、`k_click_page`（左上角 120x40 按钮 → 点击写容器 `scrollTop=300`）。
6. `tests\scroll_top.html`：验收页。深色标题条里两行 JS 状态（`容器 scrollTop = N px，收到 scroll 事件 N 次` / `document 收到 scroll N 次`）、420x220 容器 20 行彩条、`滚到 300` 按钮 + 回读行、12 个页面段、三个监听器（容器 `scroll`、document `scroll`、按钮 `click`）。

**坑 1：整棵重建会把容器滚动位置丢掉（真 bug，不是 JS 侧的问题）**

第一轮验收 4 项 FAIL，症状很怪：`bx.scrollTop` 在监听器里读是对的（60），只要监听器改一个字（`#top` 文本变了 → DOM 脏 → 整棵重建），第二下滚轮又从 0 滚到 60，于是"第二次应该到 120"永远不成立；窗口里更明显——滚动条一碰就弹回顶部。

根因不在 JS：`restore_scroll_views` 只活在 litehtml 自己的 `rebuild_render_tree()` 里，而本外壳走的是"Lexbor 常驻 DOM → 新建一棵 `document`"，那条路**不搬任何滚动位置**。修法在 R1 内：`scroll_state_save()` 在 `lexbor_build_document()` 之前遍历旧 `p->map` 记下每个非零 `(node, top, left)`，`scroll_state_restore()` 在新树 `render()` 之后按节点 `v_scroll/h_scroll` 搬回去。节点指针跨重建不变（DOM 常驻），这就是天然的钥匙。

**坑 2：容器滚动后没重拍快照 → 一次 `scroll` 监听器改字就退整屏重绘**

修完坑 1，功能对了，但重绘退化：`DOM 重建 #N：变化 21`（20 行彩条 + 容器），脏区 `864x1201` 直接退整屏。原因：容器滚动那一步只标了脏区、没有 `snap_take()`，于是快照还是"滚动前"的坐标，下一次重建 diff 一看"21 个盒子全动了"。

修法：`after_elem_scroll()` 里在标完脏区后 `snap_take()`——脏区马上会把那块像素补上，所以此刻的树就是"即将画出来的样子"。修完窗口日志变成 `DOM 重建 #1：变化 1 … 脏区 18,26 864x17`（只重画那行读数）。

**自检两项约定（写进代码注释，免得下次再踩）**

- `--selftest-js` 里新建页面后第一个 `page_tick` 的**绝对时间就是定时器基准**。传 350 会把基准钉在 350，300 ms 的定时器要等到 650 才到期；必须先用 `page_tick(sp, 0.0)` 钉住基准。
- `extern "C"` 段内不能写 `extern "C" static int f();` 这种前向声明（本身非法）。阶段 10 的辅助函数整体放在 `rebuild_if_dirty()` 之后（同段内），`page_create` 更早就用到的两个钩子则在 `extern "C" {` 紧跟处声明。

**验收（2026-11-13）**

- `--selftest-js`：**31 项全通过**（原 16 项 + 15 项新增，`OK 31 / FAIL 0`）。新增断言覆盖：容器滚 60 / 120、容器收到 `scroll`、`document` 不收到（不冒泡）、JS 写 `scrollTop=300` 生效并回读、写也派发 `scroll`、`overflow:hidden` 写无效、到底后链式滚整页、整页滚时 `document` 收到、点按钮写 `scrollTop` 生效、重复写同值稳定。日志：`build\stage10_js.log`。
- `--selftest-dirty`（900x700，四个页面）全部 **不一致 0**：`events` 477 / `js_gap` 477 / `overflow` 474 / `scroll_top`（新页）474，容器吃掉 4 次、容器没动 0 次。日志：`build\stage10_dirty_*.log`。
- `--selftest-ui`（33 项）、`--selftest-tray` 全通过。
- 三张基线图字节数与 hash 未变：`stage10_frame.png` 247,074 / `E4BD404D…C0B3D`、`stage10_events.png` 57,739 / `BB5E47D4…6D0CAC`、`stage10_js_gap.png` 80,299 / `713C1EED…F113`；新验收页帧 `stage10_scroll.png` 76,722。
- 体积：9,651,726 → **9,660,430 字节（+8,704）**，占 15 MB 硬线的 61.42%，余量约 5.79 MB；零新依赖。

**窗口态（PiP 虚拟桌面，`tests\scroll_top.html`，900x700）**

| 动作 | 看到的 |
| --- | --- |
| 起窗 | 顶栏 `文档 1504 px 滚动 0 px`，读数 `容器 scrollTop = 0 px，收到 scroll 事件 0 次` / `document 收到 scroll 0 次`，证据 `build\stage10_win_start.png` |
| 指针压在容器里连滚 8 格 | 容器到 `300 px`（露第 7~10 行），读数跳到 `scrollTop = 300 px，收到 scroll 事件 1 次`，**页面仍 `滚动 0 px`、document 仍是 0 次** |
| 点 `滚到 300` 按钮 | 行变成 `JS 写 scrollTop = 300，回读 300`（JS 写值生效且能读回），证据 `build\stage10_win_click.png` |
| 继续在容器里滚 | 容器到 `900 px`（20 行全露），`scroll 事件 8 次`，document 仍 `0 次`，证据 `build\stage10_win_wheel.png`、`stage10_win_bottom.png` |
| 容器到底后继续滚 | 链式滚整页（顶栏 `滚动 180 px`），document 计数器开始累加 → **`document 收到 scroll 4 次`**，证据 `build\stage10_win_page.png`、`build\stage10_win_back.png` |

这四态正好把两件事同时验证了：容器滚动**只动容器、只派发给容器**；整页滚动**才**到 document。窗口日志 `build\stage10_window.log`：`容器滚动 #1~#3` 各带 `脏区 27,111 424x224`，每次监听器改字是 `DOM 重建 #N：变化 1 … 脏区 18,26 864x17`。

**顺手修的一处操作失误（记录，免得下次又怀疑代码）**

窗口里"点按钮没反应"排查了一轮，最后是 CU 点击坐标偏了 3 px（按钮纵坐标实测 354~383，我点的是 351，正好在按钮上边缘外面）。教训：窗口只要重新起过一次，就重新从截图里量按钮的像素包围盒再换算 `px/1920*1000`，不要沿用上一轮的数字。

**没做的（阶段 10 范围内已知缺口）**

- 还没有 `scrollHeight / clientHeight / offsetTop / getBoundingClientRect` 绑定：JS 读不出"还能滚多远"，只能读当前 `scrollTop`。**`scrollHeight / clientHeight / offset*` 已在阶段 11 补上**，`getBoundingClientRect` 仍未做。
- 横向（`scrollLeft`）只做到与纵向同构的读写，验收页只验纵向；横向容器没有实测样本。

## 阶段 11：元素几何（JS 自己算"还能滚多远"）

阶段 10 给了 JS `scrollTop / scrollLeft` 的读写和 `scroll` 事件，但少了另一半：JS 知道"滚到哪了"，不知道"能滚到哪"。自定义滚动条、懒加载、"到底了"提示、滚动进度条全要 `scrollHeight - clientHeight`，所以本阶段把几何补上：`clientWidth / clientHeight`、`scrollWidth / scrollHeight`、`offsetLeft / offsetTop / offsetWidth / offsetHeight`。

**源码依据（已核，R1 内使用）**

- `render_item::pos()` 返回 `position& m_pos`（`deps/litehtml/include/litehtml/render_item.h:112`）——就是这个元素自己的盒子，也是它 `scroll_view` 的视口（`render_item.cpp:983` 里 `set(m_pos, child_size)`）。所以 **client 尺寸 = `pos().width/height`**，和 litehtml 的夹取口径同源。
- `render_item::get_placement()`（public，`render_item.cpp`）给文档坐标，`offsetLeft / offsetTop` 用它。
- **拿不到最大滚动值**：`scroll_view::get_max_v_scroll / get_max_h_scroll` 存在（`scroll_view.h:32/36`），但 `m_scroll_view` 是 `protected`、`render_item` 没有任何 getter（`friend class document` 也没帮上忙）。改库源码不合法（R1），于是用一件现成的事实替代：**`v_scroll/h_scroll` 自带 clamp 并把"实际移动了多少"返回**。所以"滚到极远 → 读回移动量 → 按相反方向滚回来"就能拿到精确上界，两次调用严格互逆（`m_top` 精确回到原值），不标脏、不发事件、不拍快照。

**交付**

1. `src\js_dom.h`：`enum js_metric`（8 项，编号固定，JS 与宿主侧靠它对齐）+ `js_host` 第三个钩子 `int (*elem_metric)(void *user, lxb_dom_node_t*, int which)`（拿不到布局返回 -1）。
2. `src\js_dom.cpp`：`element_get_metric`（magic 选字段）。**文档滚动元素自己算**——`client*` 取引擎里的视口尺寸，`scrollHeight = 视口高 + host->scroll_max`（本工程整页没有横向滚动，`scrollWidth` = 视口宽），`offsetLeft/Top` 恒 0，不进宿主钩子。普通元素才调 `elem_metric`。8 个只读访问器注册进 `Element.prototype`；`define_accessor` 与 `make_fn` 加 `magic` 形参。
3. `src\page_litehtml.cpp`：`scroll_max_of(ri, horizontal)`（上面那套"极远往返"取上界）+ `host_elem_metric`（client/offset 走 `pos()`，offset 坐标走 `get_placement()`，scroll 尺寸 = client + 上界）。`page_create` 里挂钩子。
4. `src\page_litehtml.cpp` **改了开页顺序**：`js_engine_create` 之后、`js_run_document_scripts` 之前先 `doc->render()`。原来"脚本先跑、最后才 render"，内联脚本读几何全是 0（浏览器里布局对 JS 是同步可见的，这个坑不补，几何 API 一上线就被绊住）。代价是打开文件多一次布局（一次性，不是每帧）；四张基线图逐字节未变，说明画面没受影响。
5. `src\main.c`：`--selftest-js` 从 31 项扩到 **38 项**（`k_scroll_page` 里加 `#geo` 行 + 一个 700 ms 定时器，把 11 个数字用 `sscanf` 解析后逐项断言）。
6. `tests\geometry.html`：验收页。标题条三行（`容器：scrollHeight W px，clientHeight H px，offsetTop N` / `容器 scrollTop = N，还能滚 M` / `页面 scrollTop = N，还能滚 M`）、420x220 容器 20 行彩条、**一条 8 px 进度条，宽度 = `scrollTop / (scrollHeight - clientHeight)`**、`滚到一半` 按钮（`target = (scrollHeight - clientHeight)/2`）、12 个页面段。

**坑 1：`JSCFunctionMagic` 的 `magic` 是最后一个参数（QuickJS 的坑，不是我们的）**

第一轮 6 项 FAIL，现象极整齐：`clientWidth`（200）对，其余 5 个全是 200；documentElement 那组 4 个全是视口宽 400。原因是 `typedef JSValue JSCFunctionMagic(JSContext*, JSValueConst, int argc, JSValueConst*, int magic)`（`deps/quickjs/quickjs.h:468`）——`magic` 在**第 5 位**，我按"第三个参数"写了，于是拿到的是 `argc`（getter 恒 0）。改成 `(JSContext*, JSValueConst, int, JSValueConst*, int magic)` 后全过。**教训：带 magic 的 C 函数签名要照 quickjs.h 的 typedef 抄，别凭"看起来像"排参数。**

**坑 2：内联脚本读几何全 0（开页顺序）**

`tests\geometry.html` 第一次导出的帧，标题条上写着 `scrollHeight 0 px，clientHeight 0 px`——脚本跑的时候文档还没 `render()`，`get_render_item()` 是空，宿主按 -1 交回 0。修法是脚本前先布局一次（见交付第 4 条）。这条也解释了为什么几何读数是"只读快照"：它反映**最近一次布局**，脚本改 DOM 后没重建之前读到的还是旧几何（和浏览器"读几何会强制同步布局"不同，本外壳不做事后重排）。

**自检与验收（2026-11-13）**

- `--selftest-js`：**38 项全通过**（`OK 38 / FAIL 0`），新增 7 项断言：容器 `clientWidth/Height` 与 `offsetWidth` = 200x100、`scrollHeight` = 600、`offsetTop` = 0、`overflow:hidden` 的 `scrollHeight` = `clientHeight`（没有 `scroll_view`，按盒子高度交回）、`documentElement clientHeight` = 300 且 `scrollHeight` ≥ 1200、**整页滚到底后 `scrollTop` 恰等于 `scrollHeight - clientHeight`**（两者口径自洽的硬证据）。日志：`build\stage11_js.log`。
- `--selftest-dirty`（900x700，**五个页面**）全部 **不一致 0**：`events` 477 / `js_gap` 477 / `overflow` 474 / `scroll_top` 474 / `geometry`（新页）474，容器吃掉 4 次、容器没动 0 次。日志：`build\stage11_dirty_*.log`。
- `--selftest-ui`（33 项）、`--selftest-tray` 全通过。
- 四张基线图字节数与 hash 逐字节未变：`stage11_frame.png` 247,074 / `E4BD404D…C0B3D`、`stage11_events.png` 57,739 / `BB5E47D4…6D0CAC`、`stage11_js_gap.png` 80,299 / `713C1EED…F113`、`stage11_scroll.png` 76,722 / `EE0930C1…DAD1A`；新页帧 `stage11_geometry.png` 80,347 / `5A94E5E6…F5AC8`。
- 体积：9,660,430 → **9,665,550 字节（+5,120）**，占 15 MB 硬线的 61.45%，余量约 5.78 MB；零新依赖，只多 include 已经引入过的 `litehtml/render_item.h`。

**窗口态（PiP 虚拟桌面，`tests\geometry.html`，900x700）**

| 动作 | 看到的 |
| --- | --- |
| 起窗 | 标题条：`容器：scrollHeight 1120 px，clientHeight 220 px，offsetTop 142 ｜ 页面：scrollHeight 1553 px，clientHeight 700 px`，`容器 scrollTop = 0，还能滚 900 px`，`页面 scrollTop = 0，还能滚 853 px`；证据 `build\stage11_win_1.png` / `hdr11_start.png` |
| 容器里滚 5 格 | 容器到 `300`、**还能滚 600**（正好 900-300）、进度条约 1/3，页面仍 `0 / 853`，证据 `stage11_win_2.png` |
| 点 `滚到一半` | 行变成 `点按钮：目标 450，回读 450，还能滚 450`，进度条正好一半，证据 `stage11_win_3.png` |
| 容器滚到底 | `scrollTop = 900，还能滚 0 px`，进度条满格，`scroll 事件 4 次`，页面仍 `0 / 853`，证据 `stage11_win_4.png` / `hdr11_bottom.png` |
| 容器到底后继续滚 | 链式滚整页（顶栏 `滚动 360 px`），容器读数**保持 900/0**，证据 `stage11_win_5.png` |
| 整页滚回顶部 | 顶栏 `滚动 0 px`，容器仍是 `900 / 0 / 4 次`（页面滚动 + 重建都没把容器位置弄丢），证据 `stage11_win_7.png` / `hdr11_top.png` |

窗口日志 `build\stage11_window.log`（28 行）：`容器滚动 #1~#3` 各带 `脏区 27,140 424x224`，监听器改字是 `DOM 重建 #N：变化 1~2 … 脏区 18,39 864x354`（读数行 + 进度条一起改，两条叙事性盒子合成一个大盒子，属单矩形脏区的固有代价），整页滚动仍是 `重绘 900x700（整屏，原因：滚动）`（blit-scroll 属未立项项）。

**没做的（阶段 11 范围内已知缺口）**

- `getBoundingClientRect()` 没做：它要的是**客户端坐标**（还要扣掉祖先容器的滚动与裁剪），和 `offsetLeft/Top` 的文档坐标不是一回事，单独一个阶段做更稳。
- `scrollIntoView()` / `element.scrollTo()`（带对象参数）没做。
- `overflow: hidden / visible` 的元素 `scrollHeight` 返回的是**盒子高度**（浏览器会给出内容高度）：litehtml 只对 `overflow: auto/scroll` 建 `scroll_view`，内容尺寸没有公开接口。已在代码注释里标为已知近似。
- 脏区仍是"一个并集矩形"：读数行（页顶）和进度条（页中）一起变时合成 `864x354`，其实两块互不相干。多矩形脏区属独立立项（R15 记录的单矩形约定）。




## 阶段 12（第一片）：键盘事件通道（keydown / keyup）（2026-11-13 进行中）

阶段 11 之后用户拍板"自用外壳 + 迷你 Electron 两条线都要"，于是后续重排为：**12 键盘与输入 → 13 数据层（localStorage + fetch）→ 14 canvas 2D → 15 体验打磨**。阶段 12 的第一片只做一件事：**把真实键盘事件送进页面的 JS**。此前 `keydown / keyup / input / change` 在 `src\*.c/.cpp/.h` 里 grep 命中 **0** —— 页面能点、能滚，但按键盘什么都不会发生，"能填表、能搜索"这条路根本不通。

**为什么先做它**：后面三片全依赖它。`<input>` 的值编辑要 `keydown` 处理退格与光标；`localStorage` 的"回车提交"要 `keydown`；canvas 的快捷键同理。先把通道打通，后面每片都只是"在通道上加语义"。

**交付**

1. `src\js_dom.h`：`struct js_key_event { const char *key; int key_code, mods, repeat; }` + `int js_dispatch_key(js_engine*, lxb_dom_node_t *target, int down, const js_key_event*, int *prevented)`。
2. `src\js_dom.cpp`：`dispatch_event()` **末位新增默认形参** `const js_key_event *key = nullptr` —— 传空时行为与阶段 11 逐字节一致（这也是基线图没动的原因之一）。`key` 非空时往事件对象上挂 `key / keyCode / which / shiftKey / ctrlKey / altKey / metaKey / repeat` 七个字段。`mods` 位：1 Shift / 2 Ctrl / 4 Alt / 8 Meta。
3. `src\page.h` / `src\page_litehtml.cpp`：`int page_key(page_t*, int down, const char *key, int key_code, int mods, int repeat)`；`struct page` 新增 `lxb_dom_node_t *focus_node = nullptr`，**为空时事件目标是 document 根**（焦点链接上之后改它就行，接口不用再动）。
4. `src\main.c`：`dom_key_name()`（SDL keycode → DOM 名与 keyCode）+ `dom_key_from_sdl()`（翻不出来时按**物理 scancode** 兜底，见坑 2）；`SDL_EVENT_KEY_DOWN` / `SDL_EVENT_KEY_UP` 两个分支；外壳快捷键（F5 重载 / Ctrl+O 打开 / Ctrl+Q 退出）**先于页面处理**，被外壳吃掉的键连 keyup 一起吞（见坑 3）。
5. `src\main.c`：`--selftest-js` 从 **38 项扩到 46 项**（新增 8 项，`k_key_page` 专用页）。
6. `tests\keyboard.html`：验收页。标题条三行读数（最近按键 + keyCode / 修饰键与按下·抬起计数 / Enter 的 preventDefault 计数）、34 px 大字符、按键清单 chips、最近 8 次历史。

**键名与 keyCode 口径（照浏览器那套老编号）**

| 键 | key | keyCode |
| --- | --- | --- |
| 字母 / 数字 | `"a"` … `"z"` / `"0"` … `"9"`（SDL3 的 keycode 就是 ASCII，不必逐个列举） | 65~90 / 48~57 |
| 小键盘数字 | `"0"` … `"9"`（与主键区同值） | 48~57 |
| Enter / Escape / Backspace / Tab / 空格 / Delete | 同名（空格是 `" "`） | 13 / 27 / 8 / 9 / 32 / 46 |
| 方向键 | `ArrowLeft / ArrowUp / ArrowRight / ArrowDown` | 37 / 38 / 39 / 40 |
| Home / End / PageUp / PageDown / Insert | 同名 | 36 / 35 / 33 / 34 / 45 |
| Shift / Control / Alt（左右都算） | 同名 | 16 / 17 / 18 |
| F1 ~ F12 | `"F1"` … `"F12"` | 112 ~ 123 |
| 其他可打印 ASCII 标点 | 字符本身 | 0（浏览器给的是 VK 号，不强求） |
| 翻不出来 | `"Unidentified"` | 0（同时 stderr 打一行一次性日志） |

**坑 1：没有焦点时元素上的监听器收不到（这是"语义"不是 bug）**

本阶段还没有焦点链，目标恒为 document 根，所以 `div.addEventListener('keydown', …)` 一次都不会触发——自检把这条**当成断言固定住**（`#el` 保持 `el0`），免得下一片做焦点链时有人以为是回归。同时 `[js] 已注册监听器 2 个` 的日志证明那个元素监听器**确实注册上了**，断言不是空转。

**坑 2：自动化注入的方向键不是方向键**

第一次窗口验收按 `down` / `up`，页面收到 `Unidentified`。开一次性日志才看清：`keycode 0x4000005a scancode 90` = **`SDLK_KP_2`**，`up` 是 `SDLK_KP_8` —— CU 的 `cu.press("down")` 走的是小键盘数字键码，SDL 如实报告 KP_2 / KP_8。两件事一起补：① `dom_key_from_sdl()` 在 keycode 翻不出时按 `SDL_SCANCODE_*` 再翻一次（真键盘的扩展键不受影响，还给某些输入法/布局留了后路）；② 小键盘数字按浏览器语义映射成 `"0"`~`"9"`。**顺带记一句实话：方向键的映射本身没法用注入验证**，字母/数字/Enter/Backspace/F3 都是实测通过的（见下表）。

**坑 3：外壳吃掉的 keydown，它的 keyup 漏给了页面**

按 F5 重载后页面计数归零但历史里留着 `↑F5` —— 页面收到了一个**没有 keydown 的 keyup**，浏览器里不会出现这种不成对的事件。修法：`swallow_key()` / `swallow_consume()`（最近 8 个被吞的 keycode，keyup 时按值取走并清空）。修完再按 F5：`按下 0 / 抬起 0`、历史为空。

**自检与验收（2026-11-13）**

- `--selftest-js`：**46 项全通过**（`OK 46 / FAIL 0`）。新增 8 项：keydown 带 `key=a` 与 `keyCode=65`、无修饰键时三个修饰位为 false、回调改 DOM → `page_key` 报需要重绘、Shift 按下 `shiftKey` 为 true、Ctrl 按下 `ctrlKey` 为 true、keyup 计数、`preventDefault()` 可调用、元素监听器不触发。日志：`build\stage12_js.log`。
- `--selftest-dirty`（900x700，**六个页面**）全部 **不一致 0**：`events` 477 / `js_gap` 477 / `overflow` 474 / `scroll_top` 474 / `geometry` 474 / `keyboard`（新页）474。`keyboard` 页的 `容器吃掉 4 / 容器没动 4` 是"这页没有滚动容器"的正常结果（R33 记的口径）。日志：`build\stage12_dirty_*.log`。
- `--selftest-ui`（33 项）、`--selftest-tray` 全通过。
- 六张基线/验收帧：`stage12_frame.png` 247,074 / `E4BD404D…C0B3D`、`stage12_events.png` 57,739 / `BB5E47D4…6D0CAC`、`stage12_js_gap.png` 80,299 / `713C1EED…F113`、`stage12_scroll_top.png` 76,722 / `EE0930C1…DAD1A`、`stage12_geometry.png` 80,347 / `5A94E5E6…F5AC8`（**五张全部逐字节未变**）、新页 `stage12_keyboard.png` 70,762 / `CFE47231…36EF`。
- 体积：9,665,550 → **9,670,158 字节（+4,608）**，占 15 MB 硬线的 61.48%，余量约 5.78 MB；零新依赖。

**窗口态（PiP 虚拟桌面，`tests\keyboard.html`，900x700）**

| 动作 | 看到的 |
| --- | --- |
| 起窗 | `最近按键（还没按）`、`按下 0 / 抬起 0`、`最近 8 次：` 空；证据 `build\stage12_win_1.png` |
| 按 a / b / Shift+c / Enter | `按下 5 / 抬起 5`、`keyup "Enter"`、`keyCode 13`、`Enter preventDefault 已阻止 1 次`、大字符 `Enter`、历史 `↓b ↑b ↓Shift ↓c ↑c ↑Shift ↓Enter ↑Enter`；证据 `stage12_win_2.png` |
| 按 a / 1 / F3 / Backspace | 历史里 `↓a ↑a ↓1 ↑1 ↓Backspace ↑Backspace ↓F3 ↑F3`、`keyCode 114`（F3）、`8`（Backspace）；证据 `stage12_win_7.png` |
| 按 F5（外壳快捷键） | 页面归零、历史为空、**连 ↑F5 都没有**（keydown 与 keyup 成对吞掉），窗口重载成功；证据 `stage12_win_9.png` |

窗口日志 `build\stage12_window.log`：`[main] 未知键` 行数 **0**（坑 2 修完后不再出现），每次改字仍是 `DOM 重建 #N：变化 1~5 … 脏区 16,29 868x249`，没有意料外的整屏重绘。

**没做的（阶段 12 范围内剩余的缺口，下一片接）**

- **`input` / `change` 事件**：现在只有 keydown / keyup，没有"值变了"这一层。
- **焦点链**：`focus / blur`、`document.activeElement`、Tab 走焦点、`focus_node` 的赋值路径（字段已在，没人写它）。
- **`<input>` / `<textarea>` 的值与光标**：litehtml **没有表单元素类**（`deps\litehtml\src` 下 input/textarea/select 相关 .cpp 全无，`element.cpp` 里只有 CSS 选择器用的 `select(`），所以只能"把 value 当文本节点塞进 DOM 让 litehtml 自然排版 + 自己画光标"，光标位置靠自家字体度量算宽度——这条路线还要跟用户确认细节（是否要选区、密码框、多行）。
- `event.repeat` 已接进接口（`page_key` 的第 6 个形参），但 `input/change` 之前它没有可观察的用处。
- 组合键的 `key` 在 Shift 下仍是小写字母（`Shift+A` 给 `"A"` 还是 `"a"` 目前取决于 SDL 的 keycode，按 keyCode 判断更稳）——留作下一片统一口径。

---

## 阶段 12（第二片）：焦点链（activeElement / focus·blur / Tab 步进）

**目标**：让"谁拿着键盘"这件事变成页面能读写、外壳能驱动的状态。上一片只把键投到 document 根，
这一片补上 `document.activeElement`、`element.focus()/blur()`、`focus/blur` 事件与 Tab/Shift+Tab 步进。

### 1. 源码落点

| 文件 | 改动 |
| --- | --- |
| `src/js_dom.h` | `js_host` 加 `get_focus / set_focus` 两个钩子；新增 `js_dispatch_focus()`、`js_purge_wrappers()` 声明 |
| `src/js_dom.cpp` | `document.activeElement`（无焦点回落 body）、`element.focus()` / `element.blur()`、**包装对象身份缓存**、`js_dispatch_focus`（不冒泡） |
| `src/lexbor_bridge.h/.cpp` | 新增 `lexbor_node_is_element / lexbor_node_attr / lexbor_collect_tabbables` ——焦点顺序与 tabindex 判定必须在有 Lexbor 完整类型的翻译单元里做（page 层只拿不透明指针） |
| `src/page.h` | `page_key` 加第 7 个形参 `int *prevented`；新增 `page_focus_step / page_focus_id` |
| `src/page_litehtml.cpp` | `page_focus_set`（派 blur→focus）、`host_get_focus/host_set_focus`、`page_focus_step`（先序 + 回绕）、`page_focus_id`；`page_key` 里"Tab 未被 preventDefault 才走一格" |
| `src/main.c` | `page_key` 调用点补第 7 个参数（传 `NULL`/`&pv`）；新增 18 条 JS_CHECK 与两页自检 HTML（焦点页 / Tab 拦截页） |
| `tests/focus.html` | 新验收页（三块可聚焦盒子 + activeElement/事件/计数读数 + focus 变底色） |

### 2. 语义口径（写进 R37）

- **焦点是一个指针**：`page::focus_node`。空 = 没有焦点，事件目标回落 document 根，`activeElement` 回落 `body`。
- **换焦点派两个事件**：旧元素 `blur`、新元素 `focus`，**都不冒泡**（`focusin/focusout` 没做）。
- **可 Tab 的顺序** = DOM 先序里 `tabindex >= 0`、或 `a[href]` / `button` / `input` / `select` / `textarea`；
  `tabindex="-1"` 能 `focus()` 但不进 Tab 顺序；到头回绕。
- **Tab 的默认行为归页面层**：`page_key` 先派 keydown，页面 `preventDefault()` 了就不走；否则走一格。
  事件目标仍是"按 Tab 之前的焦点元素"（与浏览器一致：焦点在 keydown 之后再挪）。
- **`element.blur()` 只对当前焦点元素有效**（对别的元素调 `blur()` 是空操作，浏览器语义）。
- **换焦点不产生脏区**：引擎不画 focus 环，画面变化只来自页面自己在 focus/blur 里改的样式。

### 3. 三个真坑

1. **`document.activeElement === document.body` 恒为假**。原本每次 `wrap_element()` 都新建一个 JS 对象，
   同一个节点两次取到的是两个对象，`===` 永远不成立（浏览器里包装对象身份稳定）。修法：引擎里加
   `unordered_map<node, JSValue> wrappers`，`wrap_element` 命中就 `JS_DupValue` 交回；只缓存 `parent` 非空的节点，
   DOM 重建后 `js_purge_wrappers()` 整批释放（删掉的节点指针不能留）。修完 `activeElement === body` 立刻成立。
2. **自检里"Tab 到队尾回绕"写成了假断言**。第一版把 `#n`（无 tabindex）读回自己的文本当断言——它永远通过，
   等于没测。改成"连按三次 Tab 后 id 必须是 `c`"（依次经过 a/b/c，`#n` 被跳过是必要条件），
   再补一条"第四次回绕到 a"。
3. **`page_key` 的 prevented 必须先外传再走 Tab**。原来 `bool prevented` 只在本函数里用，
   Tab 没法知道页面拦没拦。加第 7 个形参 `int *prevented`（已有的 6 个调用点全部补 `NULL`，窗口路径传 `&pv`）。

### 4. 验收数据

| 项 | 结果 |
| --- | --- |
| `--selftest-js` | 46 → **64 项，OK 64 / FAIL 0**（`build\stage12b_js.log`） |
| `--selftest-dirty` | 七页：477/477/474/474/474/474/**474**，**不一致 0**（`build\stage12b_dirty_*.log`） |
| `--selftest-ui` / `--selftest-tray` | 33 项通过 / 通过 |
| 六张老基线帧 | **逐字节未变**（frame `E4BD404D…C0B3D`、events、js_gap、scroll_top、geometry、keyboard） |
| 新页离屏帧 | `build\stage12b_focus.png` 68,339 / `464E51D0…304B6`（900x700） |
| 体积 | 9,670,158 → **9,680,910**（+10,752），占 15 MB 硬线的 61.55%，余量 5.77 MB |

### 5. 窗口态实按（PiP 虚拟桌面，900x700）

| 操作 | 读数（`stage12b_win_*.png`） |
| --- | --- |
| 起窗 | `activeElement body`、`最近事件（还没有）`、`focus 0 / blur 0`、`keydown 目标 document` |
| 按 Tab | `activeElement a`、`focus:a`、`focus 1 / blur 0`，A 变蓝底，提示行"焦点在 a" |
| 再按 Tab | `activeElement b`、`focus:b`、`focus 2 / blur 1`、`keydown 目标 a`、`当前按键 keydown "Tab" keyCode 9` |
| 按 x | `keydown 目标 b`、`keydown "x" keyCode 88` —— 证明键跟着焦点换了目标（A 上的监听器不再收到） |
| Shift+Tab | 走回 A：`activeElement a`、`focus 3 / blur 2`、`keydown 目标 b`（事件先给旧焦点，再换焦点） |
| Esc | `activeElement body`、`blur:a`、`focus 3 / blur 3`、`keydown "Escape" keyCode 27` |

窗口日志 `build\stage12b_window.log`：19 行、`未知键` 0 行；三次 DOM 重建的脏区分别是
`868x269`（Tab，表头多行文字一起变）、`868x269`、**`192x36`**（Esc 只把 B 块底色改回去）——
焦点驱动的样式变化确实只重画变化区域。

**这一片没做的**：`input` / `change` 与 `<input>/<textarea>` 的值、选区、光标（下一片）；
`focusin/focusout`、`tabindex` 正数排序、`:focus` 伪类、引擎自绘 focus 环。
## 阶段 12（第三片）：`<input>` 的值 / 光标 / 编辑

（2026-11-13 完成。第一片是键盘通道、第二片是焦点链，本片把"能打字的输入框"补上。）

### 1. 侦察结论：litehtml 没有表单元素

`deps\litehtml\src` 下**没有任何** `input` / `textarea` / `select` 相关的 `.cpp`——litehtml 不做表单控件，
`<input>` 在它眼里就是一个普通块盒。所以"输入框"这件事只能由外壳自己做，而能用的公开 API 只有：

| 需求 | 可用的公开 API |
| --- | --- |
| 元素对应的盒子与位置 | `element::get_placement()`（位置盒，阶段 11 已用） |
| 字体与度量 | `element::css()` → `css_properties::get_font()` / `get_font_size()` / `get_font_metrics()` |
| 内边距 / 边框 | `css_properties::get_padding()` / `get_borders()` |
| 量一段文字的宽 | `document_container::text_width(text, hFont)` |

路线因此定成两条：

- **值只存在 DOM 里**——`<input>` 唯一的那一个文本子节点就是真源。排版、换行、裁剪、超宽缩排全交给 litehtml，
  引擎**不自己画字**（自己画就得重做字形/换行/对齐，等于第二套排版）。
- **光标是引擎补画的一条 2px 竖线**——`edit_caret` 只存一个**字节下标**，绘制阶段用
  `content box 左边界 + text_width(光标前缀)` 算 x，`font_metrics.height` 算高，垂直居中。这样光标位置永远跟着
  litehtml 排出来的字走，不用维护第二份坐标。

### 2. 源码落点

| 文件 | 改动 |
| --- | --- |
| `src/lexbor_bridge.h/.cpp` | 新增 `lexbor_node_tag_is()`、`lexbor_node_set_text()`、`lexbor_init_input_values()`。`set_text` 用 `lxb_dom_character_data_replace` **原地改 data**，只有"没有文本子节点"时才 `create_text_node + append_child`（判 `LXB_DOM_EXCEPTION_OK`）——阶段 8 那种"每次改文本都往文档池里塞新节点"的坑不再重演 |
| `src/js_dom.h` | `js_host` 加 `get_value / set_value / get_caret / set_caret`；新增 `js_mark_dirty()` 声明 |
| `src/js_dom.cpp` | `element.value`（get/set）、`selectionStart` / `selectionEnd`（get/set，本片无选区故 start==end）；`js_mark_dirty` 定义 |
| `src/page_litehtml.cpp` | `page` 加 `edit_node / edit_value / edit_caret / edit_changed`；`node_is_input / input_value / caret_clamp / dirty_edit_box / edit_begin / edit_end / edit_caret_rect / draw_edit_caret / edit_apply_key`；四个 host 钩子；`page_focus_set` 接编辑态；`page_key` 加默认动作；两条绘制路径补光标；`page_create` 里建树前搬初值 |
| `src/main.c` | 新增 `k_input_page` + 17 条 JS_CHECK；`dom_key_from_keypad()`（小键盘，见坑 2） |
| `tests/input.html` | 新验收页：两个 `<input>`（`#ti` 初值 `abc`、`#t2` 初值 `zzz`）+ 值/光标/input/change 四行读数 + hint |

### 3. 语义口径（写进 R38）

- **值的真源 = DOM 文本子节点**。`element.value` 读它、写它；引擎不另存一份字符串。
- **`<input value="abc">` 的初值在建树前搬进文本子节点**（`lexbor_init_input_values`）。否则 litehtml 排的是空盒子，
  值只在属性里，光标前缀量不出宽度。
- **打字只认单字节可打印 ASCII**（`0x20..0x7E`）；Ctrl / Alt / Meta 组合一律不插字。
- **程序化 `element.value = x` 改 DOM + 标脏，但**不派 `input`**（浏览器也是这样：脚本赋值不触发事件）。
- **`change` 在"离开输入框且值变过"时发一次，且在 `blur` 之前**（浏览器顺序）。
- **不在编辑态时 `selectionStart` 返回 -1**，JS 层按"值末尾"折算；`set_caret` 对非编辑框是空操作。
- **插入 / 删除按字节下标**（不是 UTF-8 字符宽度）——本片只处理 ASCII，等做 IME/Unicode 时再改成码点下标。
- **光标不闪**。闪烁要 500ms 定时器重画，与"空闲不重绘"的既有约定冲突，留给阶段 15。

### 4. 四个真坑（+ 本轮新增两个）

1. **`js_dom` 的访问器签名必须是 `JSCFunctionMagic`**：`(ctx, this_val, argc, argv, int magic)`。
   第一版按普通 `JSCFunction` 写，编译直接过不去——QuickJS 的 magic 是**第 5 个形参**，与阶段 11 同一个坑的第二次踩。
2. **`lxb_dom_document_create_text_node` 返回 `lxb_dom_text_t*` 不是 `lxb_dom_node_t*`**，要 `lxb_dom_interface_node()` 转。
3. **追加成功的判据是 `LXB_DOM_EXCEPTION_OK`**（不是 `LXB_STATUS_OK`，也不是 `LXB_DOM_EXCEPTION_CODE_OK`）。
4. **自检里"程序化赋值不发 input"第一版期望 `i3`、实际 `i4`**：前面 d / Backspace / Z / Delete 各发过一次 input。
   是**断言算错**，不是引擎错，改成 `i4` 后全通。
5. **（本轮窗口态新发现）`document.activeElement` 之外还有个"光标残留"**：`edit_end` 只清指针、没把旧框标脏，
   于是 Tab 离开输入框后那条 2px 光标线**留在屏幕上**。修法：`edit_end` 里先 `dirty_edit_box(p)` 再清 `edit_node`。
6. **（本轮新发现）小键盘数字 1~9 全是 `Unidentified`**。原写法是
   `if(k >= SDLK_KP_0 && k <= SDLK_KP_9)`——`SDLK_KP_1..KP_9` 是 `0x59~0x61`，而 `SDLK_KP_0` 是 `0x62`，**倒序**，
   范围判断把 1~9 全漏掉。改成显式表 `dom_key_from_keypad()`，同时按 `SDL_KMOD_NUM` 区分：
   NumLock 开 → `0..9`；关 → `ArrowLeft/Right/Up/Down`、`Home/End/PageUp/PageDown/Insert/Delete`（浏览器同口径），
   并且**必须在 `dom_key_name` 之前判**（那边一律把 `KP_x` 当数字）。

### 5. 验收数据

| 项 | 结果 |
| --- | --- |
| `--selftest-js` | 64 → **81 项，OK 81 / FAIL 0**（`build\stage12c_js.log`；第三片新增 17 条） |
| `--selftest-dirty` | 八页 477/477/474/474/474/474/474/**474**，**不一致 0**（`build\stage12c_dirty_*.log`） |
| `--selftest-ui` / `--selftest-tray` | 33 项通过 / 通过 |
| 六张老基线帧 | **逐字节未变**（events `BB5E47D4…63D0CAC`、js_gap `713C1EED…3DF3DE6F113`、scroll_top `EE0930C1…74BDAD1A`、geometry `5A94E5E6…7BA5F5AC8`、keyboard `CFE47231…C870336EF`、focus `464E51D0…E18E304B6`） |
| 新页离屏帧 | `build\stage12c_input.png` **52,845** / `8E96F14F905991389815CB6AD40366BFBD715B68E9E9E962264C56C0BCDDCFED`（900x700；输入框 `abc` + 末尾光标线，第二框 `zzz`） |
| 体积 | 9,680,910 → **9,699,342**（+18,432），占 15 MB 硬线的 **61.67%**，余量 **5.75 MB** |

> 说明：`stage12c_input.png` 这一版换过两次——最初只有**一个**输入框，窗口态发现"按 Tab 无法验证 change"
> （只有一个可聚焦控件，Tab 后焦点没变、不会发 blur），于是给验收页补了 `#t2`，帧与 hash 都按新页重出。

### 6. 窗口态实按（PiP 虚拟桌面，900x700）

| 操作 | 读数（`stage12c_win_1..6.png`） |
| --- | --- |
| 起窗 | 值 `abc`、光标 `3 / 3`、input 0、change 0，光标线在 `c` 后面 |
| 按 `x`、`y` | 值 `abcxy`、光标 `5 / 5`、**input 2**（每次都发） |
| 按 `backspace` | 值 `abcx`、光标 `4 / 4`、**input 3** |
| 按 `delete`（光标在末尾） | 值不变、input 仍 3 —— 到尾就不删 |
| 按 `Tab` | 焦点从 `#ti` 走到 `#t2`，**change 1**（离开前值变过），光标线跟着挪到第二框 |
| `Shift+Tab` + 按 `z` | 回到 `#ti`，值 `abcxz`、光标 `5 / 5`、input 4；`#t2` 仍是 `zzz`（**往旧框打字不改旧框**） |
| 按 `left` | `cu.press` 落到 `SDLK_KP_4`，本机 NumLock 开着 → 插入 `4`（`abcxz4`、input 5） |

窗口日志 `build\stage12c_window.log`：无 `未知键` 行（第一次那版的 `0x4000005c` 已随小键盘表修掉）。

**CU 的两条硬限制（写进文档，免得下次又绕）**：

- `cu.type()` 是 Unicode 注入，SDL 只收到 `TEXT_INPUT`，**收不到 `KEY_DOWN`**，所以对输入框完全无效——必须用 `cu.press("x")` 这种真实虚拟键。
- `cu.press("left"/"right"/"down"/"up")` 注入的是**小键盘**键（`SDLK_KP_4` 等），NumLock 开就是数字 `4`；
  本环境 `cu.press("numlock")` 不支持，**方向键仍然无法用 CU 在窗口态验证**，方向键只有 `--selftest-js` 覆盖。

**这一片没做的**：选区（range 选择、拖动选字、`select()`）、密码框（`type=password` 画圆点）、
多行 `<textarea>`、IME / Unicode 文本输入（SDL `TEXT_INPUT` 未接）、光标闪烁、点选落点定位光标
（现在点进输入框光标恒在末尾）、`maxlength` / `readonly` / `disabled`。

## 阶段 13（第一片）：localStorage 落盘（2026-11-13）

### 1. 要解决的问题

页面脚本原来**一点持久化都没有**：刷新一下，计数器、开关、草稿全归零。浏览器里最便宜的那条路是
`localStorage`——同步、字符串键值、没有事务、没有网络。这一片就只做它，`fetch` 留到第二片。

### 2. 分层：格式归 JS 层，落盘归页面层

这是这一片唯一的设计决定，后面所有实现都是它的推论：

| 层 | 文件 | 管什么 | **不认识**什么 |
| --- | --- | --- | --- |
| 语义 + 格式 | `src\js_dom.cpp`（`storage_*` 一段） | 键值对容器、转义、序列化、解析、64 KB 上限、`length` 维护 | 文件在哪、路径有没有中文 |
| 字节出入口 | `src\page_litehtml.cpp`（`host_storage_read/write` 两个函数） | 把"路径 + 缓冲"递给下一层 | 文件里是什么格式 |
| 文件系统 | `src\storage_win.cpp`（新 TU） | `%LOCALAPPDATA%` 路径、UTF-8→宽字符、临时文件+改名替换 | 键值对、序列化格式 |

`js_host` 只多了两个函数指针：

```c
size_t (*storage_read)(void *user, char *out, int cap);       /* 整份读，没有库返回 0 */
int    (*storage_write)(void *user, const char *text, int len); /* 整份写，1 = 成功 */
```

**为什么单独拆一个 TU**：`windows.h` 会把 `mouse_event`（Win32 鼠标注入 API）带进全局命名空间，
和 `litehtml::mouse_event` 撞名，`ovile_container::on_mouse_event` 的 `override` 直接编译不过；
`far` / `near` / `interface` 这几个空宏也会咬到别的头文件。把 Win32 关进一个只有三个函数的小文件后，
`page_litehtml.cpp` 一行 `windows.h` 都不用。

### 3. 库文件位置与格式

- 位置：`%LOCALAPPDATA%\mini-ele\storage\<16 位散列>.dat`
- 文件名 = 页面 `base_dir` 的 **FNV-1a 64 位**散列（`%016llx`）。**同一目录下的页面共用一个库**。
  浏览器里 `file://` 是"一个文件一个 origin"，这里刻意放宽成目录级——本工程是本地小工具，
  页面常按功能聚在一个目录里，目录级更像"这个应用的数据"（R39 记了这一条）。
- 没有 `base_dir` 时散列空串，所有"没给目录"的页面共用一条库；路径算不出来时只打一行日志，
  本页 `localStorage` 退化成纯内存（页面照常跑）。

格式 v1（纯文本、逐行、UTF-8、无 BOM）：

```
mini-ele-storage 1
k:<转义后的 key>
v:<转义后的 value>
…（重复）
```

转义只处理三个字符：`\` → `\\`、换行 → `\n`、回车 → `\r`。遇到不认识的转义整条跳过（打一行日志），
文件头不认识整份当空库——**坏文件不能让页面打不开**。

写盘是"临时文件 `*.dat.tmp` + `MoveFileExW(MOVEFILE_REPLACE_EXISTING)`"：崩在写一半时旧库还在，
不会读到半截内容。**每次改动整份写**，不做增量、不做防抖。理由：防抖要再设计一套"进程被杀前最后一次写"
的 flush 路径，而库通常只有几十字节到几 KB，整份写的代价比这套机制便宜得多。

### 4. 语义（与浏览器对齐的部分，以及刻意不对齐的部分）

- `getItem(k)` 没有这个键 → **`null`**（不是 `undefined`、不是空串）。
- `setItem(k, v)` 的非字符串值按浏览器语义转成字符串（`123` 存成 `"123"`）。
- `removeItem(k)`：键不存在时是空操作（不写盘）。
- `clear()`：已经是空库时不写盘。
- `key(n)`：越界返回 `null`；**顺序按字典序**（内部 `std::map`），浏览器是插入序——**这一点不模仿**。
- `length`：每次改动后重设到 `localStorage` 对象上（`JS_SetPropertyStr`），所以 `localStorage.length` 一直准。
- 上限 **64 KB**，按"序列化之后的总字节数"判；超了**整条** `setItem` 失败（值不写入、不截一半），
  打一行 `[storage] 超过 65536 字节上限，setItem 被拒`。
- 不做 `storage` 事件（那是跨标签页广播，本工程单页面，没有接收方）。
- 新增 `window` 全局（= global 的别名），所以 `window.localStorage` 与裸 `localStorage` 是同一个对象。

### 5. 三个真坑

1. **`windows.h` 与 litehtml 同名符号**：`mouse_event` 是真实函数、不是宏，`#undef` 也没用；
   `#define far` 还会把别的头文件里的标识符啃掉。最后是**拆 TU**（`storage_win.cpp`）解决，
   而不是在调用处加命名空间前缀——后者只能糊住一两个符号，下一个符号还会再炸。
2. **文件头判定多算一位**：`lines[0].compare(0, 17, "mini-ele-storage")`——`"mini-ele-storage"` 是 16 个字符，
   第 17 位是那个空格，于是**每次打开都判"文件头不认识、按空库处理"**，表现是"写得进、读不出"。
   离屏跑第二遍时看到 `[storage] 文件头不认识` 才发现。改成 `compare(0, 16, …)`。
3. **自检里的双层转义**：C 字符串里写 `'a\nb\\c'`，`\n` 先被 C 变成**真换行**，JS 那边就成了跨行的
   未闭合字符串 → `SyntaxError: unexpected end of string`，页面上 11 条断言全挂。
   改成 `String.fromCharCode(10)` / `(92)` 拼出来，两层转义不再互相踩。

### 6. 验收数据

| 项 | 结果 |
| --- | --- |
| `--selftest-js` | 81 → **92 项，OK 92 / FAIL 0**（`build\stage13a_js.log`；本片新增 11 条） |
| `--selftest-dirty` | 八页 477/477/474/474/474/474/474/474，**不一致 0**（`build\stage13a_dirty_*.log`） |
| `--selftest-ui` / `--selftest-tray` | 33 项通过 / 通过（`build\stage13a_ui.log` / `stage13a_tray.log`） |
| 六张老基线帧 | **逐字节未变**（events `BB5E47D4…`、js_gap `713C1EED…`、scroll_top `EE0930C1…`、geometry `5A94E5E6…`、keyboard `CFE47231…`、focus `464E51D0…`） |
| 新页离屏帧 | `build\stage13a_storage.png` **67,498** / `2F49D89E826D25AF0F490E22B140ACA89968CE5AE78C525C4CC96825C25B6AAB`（900x700；第二遍打开、`persist = "yes"`） |
| 体积 | 9,699,342 → **9,725,966**（+26,624），占 15 MB 硬线的 **61.84%**，余量 **5.72 MB** |

自检里那 11 条断言（`k_storage_page` + `k_storage_page2`，`base_dir = "__selftest__"` 与真实页面隔离）：

1. `setItem/getItem` 往返；2. 写两条 `length = 2`；3. `key(0)/key(1)` 是 `alpha/beta`（字典序）；
4. 覆盖写 `length` 不涨、值是新的；5. `removeItem` 后 `length = 1`、再读 `null`；
6. 换行/反斜杠原样往返；7. `123` 存成 `"123"`；8. `window.localStorage === localStorage`；
9. 70 KB 单值整条失败读回 `null`；10. `clear` 后只剩收尾写的一条；
11. **换一个页面实例读同一个库，仍能取到上一页写的 `keep = yes`** —— 这条才是"落盘"的证明。

### 7. 窗口态（PiP 虚拟桌面，900x700）

| 帧 | 内容 |
| --- | --- |
| `build\stage13a_win_1.png` | 起窗就显示 `上次留下的 persist = "yes"`（库是之前离屏跑写下的 → **跨进程可读**） |
| `build\stage13a_win_2.png` | `ctrl+q` 退出后**重新起一个进程**，仍是 `persist = "yes"`（写→读闭环成立） |

两帧里其余读数与离屏帧一致：`clear 之后 length = 0`、`key(0)=alpha / key(1)=beta`、
`转义往返 = OK`、`70 KB 单值: getItem = null`、`收尾: length = 1, persist = yes`。
窗口日志 `build\stage13a_window.log` 无 `[storage]` 报错行。

### 8. 没做的（留给后面）

- **`fetch` / WinHTTP**（阶段 13 第二片）：优先近零体积的方案，先量 `WinHTTP` 静态链接涨多少再定。
- `sessionStorage`：语义上不需要落盘，等真有页面用它再加。
- `storage` 事件跨页广播：单页面外壳没有接收方。
- 定期/退出时 flush：现在是"改一次写一次"，不存在"没来得及写"的窗口。
- 库的迁移/压缩（现在超过 64 KB 就是拒写，不做 GC）。

## 阶段 13（第二片）：fetch / WinHTTP（2026-11-14）

### 1. 先量体积，再定方案

上一片结束时余量 5.72 MB。这一片只有两个候选：**WinHTTP（系统 DLL）** 和 libcurl（vendored 静态库）。
先用 20 行探针实测同一套编译参数下的增量：

| 探针 | 体积 |
| --- | --- |
| 只有一个 `main` 的空程序 | 21,504 |
| 加上 `WinHttpOpen/Connect/OpenRequest/Send/QueryHeaders/ReadData/Close` | **22,016** |

**+512 字节**——WinHTTP 是系统组件，静态链接多出来的只是导入表与几十行代码。libcurl 是几百 KB 量级，
还带一堆依赖，直接出局。结论：用 WinHTTP，剩余体积留给 canvas。

### 2. 一个必须交代的取舍：fetch 是**同步**的

真浏览器里 `fetch` 是异步的。这里做成同步：**`fetch()` 调用里就把请求发完、把响应体读完**，
然后返回一个**已经结算**的 Promise。理由：

- 异步就得有线程或每帧轮询的网络状态机。线程违反 R12（不开自己的循环/线程）；状态机要把
  "请求句柄 → 每帧推进"搬进主循环，这一片的工作量翻倍，而且窗口态调试成本极高。
- 本地外壳的页面几乎都是"打开时拉一次数据"，同步的代价（打开时顿一下）可以接受。
- 语义没有骗人：`fetch(url).then(r => ...)` 照样能用，`.catch` 照样能接失败——Promise 早已
  resolved，回调在微任务里跑。

代价写在 R40：**不许在 rAF / setTimeout 循环里直接 fetch**，那会把每帧都卡在网络上；
真需要轮询，用 `setTimeout` 串起来并且给 `timeoutMs`。

### 3. 三层，各管一段

| 层 | 文件 | 管什么 | 不认识什么 |
| --- | --- | --- | --- |
| JS 语义 | `js_dom.cpp` 的 fetch 段 | Promise、Response（status/ok/statusText/url/headers）、`text()`/`json()`、引数解析 | URL 怎么取、代理、TLS |
| 协议分派 | `page_litehtml.cpp` 的 `host_net_fetch` | 判断 `http(s)://` 还是本地路径；相对路径按页面目录 | HTTP 细节、文件编码 |
| 取字节 | `net_win.cpp`（新 TU） | WinHTTP 请求、代理、重定向、超时、本地文件读取 | Response 对象、JSON |

`js_host` 只多两个钩子：`net_fetch`（同步取一次字节）与 `net_free`（释放页面层 malloc 的 buffer）。
**不跨模块 free**：谁分配谁释放，走回调。

### 4. API 表面与语义

```js
fetch(url[, { method, headers, body, timeoutMs }]) -> Promise<Response>
Response: status / ok / statusText / url / headers.get(name) / text() / json()
```

- 方法默认 GET；`body` 原样按 UTF-8 字节发出（不自动 JSON 化）；GET/HEAD 不发送 `body`。
- `headers` 只接受字符串键值对象（不支持 `Headers` 实例、不支持数组形式）。
- `timeoutMs` 默认 10,000，上限 60,000；连接/发送/接收三段都用它。
- `ok` = 200..299；`statusText` 只翻译十几个常见码，其余空串。
- `headers.get` 名字大小写不敏感，同名多行用 `", "` 拼接，找不到返回 `null`。
- 响应体上限 **8 MB**，超了整个请求失败（不是截断）。
- 跟随重定向（WinHTTP 的 ALWAYS 策略），TLS 走系统证书校验，**不做**忽略证书选项。
- 失败（DNS/超时/连不上/文件不存在）→ Promise **reject**，`e.message` 是一句人话
  （"连不上主机（WinHTTP 错误 12029）"这种），同时往 stderr 打一行 `[net]`。
- 本地路径规则：`http(s)://` 之外都按文件处理；`file:///C:/x` 是绝对路径，
  `file:///x.json` 与 `x.json` 都按**页面目录**解析（浏览器里前者不合法，本地外壳放宽，R40 记了）。
- `content-type`：本地文件按扩展名推（json/html/css/js/png/jpg/其它 text/plain）。

### 5. 踩到的坑（六个，全是真撞出来的）

1. **微任务不 drain，`.then` 永远不跑**。QuickJS 的 Promise 回调排在 job 队列里，
   我们从来没有 `JS_ExecutePendingJob`——fetch 返回的 Promise 明明 fulfilled，页面却一行不更新。
   修法：`drain_jobs()`，在 `js_run_document_scripts` 末尾与 `js_tick` 末尾各跑一次（每帧限 64 个）。
2. **文件响应没有状态行**。`headers.get` 的实现原本"跳过第一行"（假设它是 `HTTP/1.1 200 OK`），
   可本地文件的响应头只有一行 `content-type: …`，被当成状态行吃掉 → `get()` 返回 `null`。
   修法：只在第一行以 `HTTP/` 开头时才跳过。
3. **代理类型选错，所有 https 变 12029**。`WINHTTP_ACCESS_TYPE_DEFAULT_PROXY` 读的是
   `netsh winhttp` 那套**机器级**代理，本机是 `127.0.0.1:26001`（一个早已不在的端口），
   而用户浏览器的 WinINET 设置是直连。症状：`Test-NetConnection example.com:443` 通，
   fetch 却"连不上主机"。修法：优先 `WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY`（跟随 WinINET/PAC，
   与浏览器一致），不支持时退回 DEFAULT。
4. **相对 URL 没有基准目录**。`load_page()` 从来没填 `opts.base_dir`——所以 `fetch('data.json')`
   报"相对路径需要页面目录"，而**相对图片其实一直也解析不出来**（这是顺手修掉的老问题）。
   现在按 HTML 文件所在目录填 `base_dir`；六张老基线逐字节未变，证明没有副作用。
5. **POST 体不能转宽字符**。WinHTTP 的头要宽字符，**请求体是原始字节**。一开始把 body 也 `widen()`
   了，发出去的是 UTF-16 字节流，服务器收到的内容全错。修法：body 直接传 `char*` + 长度。
6. **`file:///` 相对写法的归类**。`file:///fetch_data.json` 在 Windows 上不是合法路径，
   要么当"根目录绝对路径"（然后打不开），要么当相对路径。选择了后者（去掉开头斜杠按相对处理），
   写进 R40，免得以后有人以为是 bug。

### 6. 验收数据

| 项 | 结果 |
| --- | --- |
| `--selftest-js` | 92 → **98 项，OK 98 / FAIL 0**（`build\stage13b_js.log`，新增 6 条 fetch） |
| `--selftest-dirty` | 八页 477/477/474×6，**不一致 0**（`build\stage13b_dirty_*.log`，计数与上一片完全一致） |
| `--selftest-ui` / `--selftest-tray` | 33 项 / 通过（`build\stage13b_ui.log` / `stage13b_tray.log`） |
| 六张老基线 + input | **逐字节未变**（events `BB5E47D4…`、js_gap `713C1EED…`、scroll_top `EE0930C1…`、geometry `5A94E5E6…`、keyboard `CFE47231…`、focus `464E51D0…`、input `8E96F14F…`）→ 证明"补 base_dir"没有改变任何既有页面的排版 |
| 新页离屏帧（脱网） | `build\stage13b_fetch_offline.png` **70,223** / `B410D13EFEB465D4C3163FF34D5DA8BA328180C901065723682D68B9E7B58D3D`（900x700，两次运行逐字节一致） |
| 新页离屏帧（带本地服务器） | `build\stage13b_fetch.png` **72,079** / `E2D450BB5E4A605CCFC4062AF8CE2CFC9091DC51F9AD1BB0B15F0810BA38540F` |
| PiP 窗口态 | `build\stage13b_win_1.png`（起窗）、`stage13b_win_2.png`（提窗）、`stage13b_win_3.png`（`ctrl+q` 后已退出）；窗口日志 `build\stage13b_window.log` 只有那条"文件不存在"的预期报错 |
| 体积 | 9,725,966 → **9,764,366**（+38,400），占 15 MB 硬线的 **62.08%**，余量 **5.69 MB** |

六条新断言（`main.c` 的 `k_fetch_page`，`base_dir = ..\tests`）：

1. `typeof fetch` 是 `function`；2. 本地文件 `status = 200 / ok = true`；
3. `json()` 解析出 `n = 7 / s = ok / arr[2] = 3`；4. `text()` 拿到完整正文；
5. 不存在的文件让 Promise **reject**；6. 响应头 `content-type = application/json` 取回。

真网络那条不进自检（会依赖外部服务），单独验证：

- **本地 HTTP**：`python -m http.server 8123` 指到 `tests\`，页面里三条全部命中——
  `http: status = 200`、`http JSON: n = 7（WinHTTP 读回来的）`、`POST: status = 501`。
  服务器日志同时记到 `GET /fetch_data.json 200` 与 `POST /echo 501`：**POST 的方法和体真的到了对端**
  （python 自带的 server 不支持 POST，所以回 501；这是"到达"的证据，不是失败）。
- **HTTPS + 代理**：另建一页 fetch `https://example.com`，结果 `200 / true / OK`，
  正文长度 577、含 `Example Domain`。这条是代理修正（坑 3）的回归证据。

### 7. 没做的（写清楚，别当成 bug）

- `AbortController` / 取消请求：同步实现天然没有取消点。
- 流式读取（`response.body`）、`Response.clone()`、`blob()` / `arrayBuffer()` / `formData()`。
- `FormData` / `Blob` / `URLSearchParams` 作为 body；只收字符串。
- Cookie 容器、缓存、`credentials`、CORS 预检（本地外壳没有"另一个源"这个概念）。
- 并发/连接池：每次 fetch 一个新 session（用完即关），没有 keep-alive 复用。
- 自动重试、断点续传、`Range`。
- 响应体压缩：没有主动发 `Accept-Encoding`，服务器按未压缩回；若服务器硬要 gzip，正文会是二进制。

## 阶段 13（第三片）：sessionStorage 与 storage 事件（2026-11-14）——收干

### 1. 这一片补的是"半件 API"和"一条通知"

第一片把 localStorage 落了盘，第二片把 fetch 打通，但数据层还差两块：

- **sessionStorage**：API 和 localStorage 一样，语义是"活到这个页面关掉为止"，不落盘、不跨页面；
- **`storage` 事件**：同一个库的**别的**页面被改，要收到一条通知（浏览器里是跨标签页通信最常用的手段）。

顺手补了两个"不补就演不下去"的东西：

- **`setInterval` / `clearInterval`**：演示页"每秒写一条让对面收"就得靠它。之前只有 setTimeout，
  一写就是 `ReferenceError: setInterval is not defined`。
- **`window.addEventListener` / `removeEventListener`**：`storage` 按规范派发在 **window** 上，脚本里最自然的
  写法就是 `window.addEventListener('storage', …)`；而本工程的 `window` 只是 global 的别名，global 上
  没有这两个方法。现在给了一对别名，**就是文档节点上的监听器**（`document.addEventListener` 的同一张表）。

### 2. sessionStorage：同一张实现，另一张表

不新写一套 C 函数：`getItem / setItem / removeItem / clear / key` 这五个方法的形态与 localStorage
完全相同，只有背后的 `std::map` 不同。所以：

| 项 | localStorage | sessionStorage |
| --- | --- | --- |
| 值放在哪 | `std::map` + **整份落盘** | `std::map`，**只在内存** |
| 容量上限 | 64 KB（按序列化字节，整条失败） | 同样是 64 KB（口径一致，不另立标准） |
| 跨页面实例 | 共享（同一个 `.dat`） | **不共享**：每个引擎一份（一个窗口 = 一个标签页） |
| `storage` 事件 | 改库会通知同库的别的页面 | **不派事件**（规范里它只影响自己） |
| `length` / `key(n)` | 有（字典序） | 有（同一套 C 实现） |
| `window.sessionStorage` | — | 与裸 `sessionStorage` **同一对象**（`===` 成立） |

一个容易误判的点：自检里"第二个页面实例读不到第一个写的 sessionStorage"是**正确行为**，
不是"没落盘所以丢了"。浏览器里换一个标签页也读不到。

### 3. `storage` 事件：两条通路，一条语义

语义先定死（和浏览器一致）：**改库的那一方自己不收事件**，同一个库的**别的**页面各收一条。
本工程的"别的页面"有两种，所以两条通路：

| 通路 | 场景 | 做法 | 时机 |
| --- | --- | --- | --- |
| ① 进程内广播 | 同一个进程里两个 `page_t`（自检就是两个实例） | 写库成功后遍历 `g_engines` 注册表，找 `store_ident` 相同的别的引擎：**先把改动落到对方内存表**，再派事件 | 立刻（写的一方回调里） |
| ② 跨进程轮询 | 两个窗口 / 两个 exe（PiP 双开就是） | `js_tick` 里每 16 帧（约 0.25 秒）问一次 `host->storage_stamp()`；代变了就整份读回来、解析、逐键对差，各派一条 | 至多 ~0.25 秒延迟 |

三条实现细节值得记：

1. **代（stamp）**：`storage_win.cpp` 用文件最后写入时间（FILETIME，100ns）×31 + 文件大小算一个
   `long long`。写入走"临时文件 + 改名替换"，所以别人一写这个值必然变。自己写完**立刻**把代记下来
   （`storage_persist` 末尾），否则下一次轮询会把自己的写当成"外面改的"，白派一轮事件、还把值再覆盖一遍。
2. **对差再派**：跨进程那条要先把"对方新增/改了哪些键、删了哪些键"算成一个 change 列表，再逐条应用。
   边遍历边 `erase` 会被事件回调里的写操作踩迭代器。
3. **派发要临时换引擎**：`wrap_element`、监听器表、事件派发都挂在全局 `g_engine` 上。给 B 派事件时
   把 `g_engine` 切成 B、派完切回来（单线程，安全）；不切的话包装对象会建到 A 的缓存里。

事件字段（`storage_events.html` 第 ③ 栏就是逐条打印）：

| 字段 | 值 |
| --- | --- |
| `type` | `"storage"` |
| `key` | 键名；`clear()` 引起的那条是 **null** |
| `oldValue` / `newValue` | 字符串或 **null**（新增时 old 为 null，删除时 new 为 null） |
| `url` | 文档 URL，本工程按"页面所在目录"拼成 `file:///…/`（页面层新钩子 `page_url`） |
| `storageArea` | 对应的 storage 对象（`=== localStorage` 成立） |
| `stopPropagation` / `preventDefault` | 有，但事件**不冒泡**（只在文档节点上的监听器收到） |

### 4. 三个真坑

1. **`js_text_of` 一直在读"当前引擎"的文档**。它用 `doc_root_node()`（跟着全局 `g_engine`），
   `engine` 形参只用来判空。单引擎时看不出问题；这一片自检同时活着两个页面，写完库去读**接收方**的
   `#e1`，拿到的却是**写方**的文档——`find_by_id` 找不到节点，两条断言一起 FAIL。
   修法：用 `engine->doc` 自己算根节点。这个 bug 从阶段10（多页面自检第一次出现）就潜伏着。
2. **`setInterval` 重新入队后不能 free 回调**。定时器结构里的 `JSValue fn` 是"队列持有的那份引用"；
   跑完把 `t` 塞回队列再用 `JS_FreeValue(t.fn)` 会放掉还被队列引用的值（悬空）。所以重排和回收分两支：
   `period >= 0 && !dead` 就重排、不 free；否则 free。`id` 保持不变，`clearInterval` 才认得它。
3. **`window.addEventListener` 之前根本不存在**（见 §1）。它不是 bug 而是缺口，但如果不补，
   `storage_events.html` 的监听器注册不上，`--selftest-js` 里"已注册监听器 0 个"会把问题伪装成"事件没派发"。

### 5. 验收

- `--selftest-js`：**109 OK / 0 FAIL**（上一片 98，这一片 +11：sessionStorage 5 条、跨实例 1 条、
  storage 事件 2 条、setInterval 3 条）。日志 `build\stage13c_js.log`。
- 八页 `--selftest-dirty`：477 / 477 / 474×6，**不一致全 0**（`build\stage13c_dirty_*.log`），计数与上一片一致。
- `--selftest-ui` 33 项通过；`--selftest-tray` 通过（NIM_ADD 注册→撤销）。
- **八张老基线逐字节一致**：`stage13c_chk_{events,js_gap,scroll_top,geometry,keyboard,focus,input}.png` 与
  `stage13a_storage.png` 的 SHA256 与上一片完全相同（含 storage 那张 67,498 / `2F49D89E…`——
  先把 tests 目录的库恢复成 `persist = yes` 再拍，证明"库内容变了图才会变"）。
- 新基线：`stage13c_storage_events.png` 62,749 / `BFFCCAE1…033533C48`；`fetch` 离线那张仍是
  70,223 / `B410D13E…B58D3D`（fetch 路径没动）。
- **PiP 双开（真跨进程）**：两个 `mini-ele.exe` 同时打开 `tests\storage_events.html`（同一目录 = 同一个库）。
  两帧分别拍到两个实例：窗口代号 `658079` 收到 **39 次**、`765612` 收到 **57 次**，每条都是
  `beat: 38 → 45` 这种"对方的值 → 变了的值"，`storageArea` 都是 `[localStorage]`。
  截图 `build\stage13c_win_1.png`、`stage13c_win_2.png`。
  另外两页的 sessionStorage 各写 2 条、互不可见，同时 `localStorage` 里有对方写的 `beat`。

### 6. 体积

| 构建 | 字节 | 占 15 MB |
| --- | --- | --- |
| 阶段13 第二片 | 9,764,366 | 62.08% |
| **阶段13 第三片** | **9,778,190** | **62.17%** |

**+13,824 字节**（涨在 `storage` 事件的派发/对差、sessionStorage 的五个回调、stamp 的一次 stat、
setInterval 的重排逻辑）。余量 5,950,450 ≈ **5.67 MB**，canvas 2D 的预算没被吃掉。

### 7. 这一片刻意没做

- **sessionStorage 的"浏览器级配额"语义**：Chrome 按源给 5 MB 左右，本工程沿用 64 KB 的单条口径，
  不做按源累计配额，也不做 `QuotaExceededError`（超限就是静默失败 + 一行 stderr，和 localStorage 一致）。
- **跨进程写冲突**：两个进程同时整份写，**最后写入者赢**（原子改名保证文件不残缺，但不保证合并没有丢）。
  真要合并得引入锁或 CRDT，本片不做。
- `window.onstorage` 这种属性式监听器（只支持 `addEventListener`）。
- `StorageEvent` 的构造器（`new StorageEvent(...)`）、`isTrusted`、`storageArea` 为 sessionStorage 的事件。
- `BroadcastChannel`、`SharedWorker`——那是另一套跨页面通信，不在 localStorage 的语义里。
- 事件派发的"同 URL 才通知"这一层：本工程 `store_ident` 就是库文件路径，同目录必然同 URL，等价。
## 阶段 14：canvas 2D（2026-11-14）——canvas_ity 位图 + 外壳贴回页面

### 1. 结论先行：自己不写光栅器

`<canvas>` 要求的东西和"画框"不是一回事：路径填充（奇偶/非零环绕）、圆弧展平、贝塞尔、
线宽与端点、抗锯齿覆盖、裁剪栈、文字排版——自己写一版能看的效果，等于重做一个两万行的
2D 光栅器，而且第一版必然在自交路径和多边形环绕规则上出错。

所以引入 **canvas_ity**（单头文件、ISC、3494 行、161 KB 源码），和 litehtml 自带测试容器用的
是同一份。它只管"一块 RGBA8 位图上的 2D 绘制"，**和 olive.c 的分工是硬的**：

| 归谁 | 画什么 |
| --- | --- |
| `olive.c` | 页面本身：底色、边框、圆角、文字、图片、裁剪区、编辑光标 |
| `canvas_ity` | 只画某一块 `<canvas>` 自己的位图，不知道页面存在 |
| `src\canvas_host.cpp` | 两边的唯一接缝：一块位图 + 一次 `render_blit_rgba` |

R1 没破：`deps\canvas_ity\canvas_ity.hpp` 是**逐字节拷贝**（SHA256 `61D32D06…8AD27C` 与 litehtml 自带那份
一致），只 include，不改一行。

### 2. "单头 + 宏开实现"这个坑

canvas_ity 把声明和实现塞在同一个头里，实现由 `#define CANVAS_ITY_IMPLEMENTATION 1` 打开。于是：

- **只能有一个 TU 开这个宏**（`src\canvas_host.cpp`）；
- `js_dom.cpp` 也 include 同一个头，但**不开宏**——它只要类声明来调成员函数。

两处都开的话是一堆 `duplicate symbol`；两处都不开是一整片 `undefined reference to canvas_ity::canvas::…`。
这个错误看起来像"库没链上"，实际是宏的问题。

### 3. 三层结构

```
页面 JS  ctx.fillRect(x,y,w,h)
   │  js_dom.cpp：CanvasRenderingContext2D（32 方法 + 9 访问器）、parse_css_color、ctx 缓存
   ▼
canvas_host.cpp：registry（node→entry）+ canvas_ity::canvas 实例 + 懒读像素
   │  canvas_pixels()：version 变了才 get_image_data（没画就不重读）
   ▼
page_litehtml.cpp：draw_canvases() 在 doc->draw 之后贴一次；host_invalidate_node 标局部脏区
   │
   ▼
render_olive.c：render_blit_rgba()（裁剪 + 双线性 + 按 alpha 混合）
```

几个关键取舍：

- **`getContext('2d')` 同节点返回同一对象**（`js_engine::canvas_ctxs` 缓存）。真实页面里
  `ctx === el.getContext('2d')` 是常见断言，每次新建对象会让它恒假。
- **画一次 canvas 不置 `g_dirty`**。`g_dirty` 是"DOM 变了要整棵重建渲染树"的旗子；画一帧就整树重建，
  60 fps 的动画页会直接卡死。canvas 只走 `host->invalidate_node` → 一个局部脏矩形。
- **尺寸取 `width`/`height` 属性**（缺省 300×150）。CSS 尺寸决定它贴在页面上多大，位图尺寸是属性决定的——
  两者不等时就是缩放，和浏览器一致。
- **默认黑笔 + 线宽 1 + 字号 10px**，且字号在 `getContext` 时**当场落地**（`canvas_set_font_size(e,10)`）。
  canvas_ity 没有内置字体，不设字体时 `measureText` 恒为 0、`fillText` 什么都不画——这不是 bug，
  是"默认状态没初始化"。

### 4. 语义定型（写页面的人必须知道）

| 项 | 本工程的行为 |
| --- | --- |
| `fillStyle` / `strokeStyle` / `lineWidth` / `globalAlpha` / `font` / `textAlign` / `textBaseline` / `lineCap` / `lineJoin` | 字符串形式存进 JS 隐藏属性（`__fill` 等），**读回原字符串**；同时换算成 canvas_ity 的数值状态 |
| `save()` / `restore()` | 变换、裁剪、数值状态（颜色/线宽/alpha）都回滚；**`fillStyle` 这些字符串副本不回滚**（已知近似） |
| `getImageData` | 返回 `{width,height,data:[…]}`，`data` 是**普通数组**（不是 Uint8ClampedArray）；越界像素填 0；w/h 上限 4096 |
| `putImageData` | 逐字节 clamp 写回；`data.length` 不够就整条失败（stderr） |
| `drawImage` | 源**只能是另一个 `<canvas>` 元素**；支持 `dw/dh` 缩放；没有 `Image`、没有 `HTMLImageElement` |
| 渐变 / 阴影 / `globalCompositeOperation` / `Path2D` / `toDataURL` | **没有**。`createLinearGradient` / `createRadialGradient` / `createConicGradient` 一律返回 `null` + stderr |
| `ctx.canvas` | 是那个元素的包装对象（`tagName` 在本工程里一直是**小写** `canvas`，不改老口径） |

### 5. 五个真 bug（都记在 R42 里）

1. **画布盒子塌成 0 高**。litehtml 对 `<canvas>` 退化成普通块盒：只给 `width/height` 属性不管用，
   只给 inline `style="width:…"` 也不够——它默认按 **inline** 排，没有内容就是 0 宽 0 高。
   必须 `canvas{display:block}` + CSS 尺寸（自检页第一版就是这么全零的）。
2. **三块画布贴到同一个位置**。`render_item::pos()` 对"没有内部盒子的元素"交回**上一个盒子的位置**
   （实测三块都拿到 `1,23`）。改用 `get_placement()`（绝对文档坐标，和 `offsetLeft/offsetTop` 同源）。
3. **canvas 动画永远只画第一帧**。`page_tick` 原来写的是 `if(p->dirty) return rebuild_if_dirty(p);`，
   而画布脏区也会置 `p->dirty` —— 重建函数发现 DOM 没变（`js_take_dirty` 已被消费）返回 0，
   于是 tick 返回 0，主循环认为"这一帧没变化"就不重绘。修法：重建返回 0 时再看 `canvas_pending`。
4. **`measureText` 宽度 0、文字不显示**。原因见 §3 最后一条：字体没落地。自检里加了一条
   `measureText('abc').width > 0` 把这件事钉住。
5. **中文全是豆腐块**。`load_font()` 的候选表原来按"英数优先"排（segoeui/arial 打头），
   canvas 里的汉字就没有字形可画。改成**中文优先**（`Deng.ttf` → `simhei.ttf` → 宋体/雅黑 ttc → 拉丁兜底），
   实测命中 `C:\Windows\Fonts\Deng.ttf`（16,324,168 字节）。canvas_ity 只认单 TTF 的 `glyf`，
   **ttc 集合与字重都不支持**，所以宋体/雅黑两个 `.ttc` 只是排在后面陪跑。

### 6. 验收（本轮实跑）

- **`--selftest-js`：122 OK / 0 FAIL**（阶段13 是 109，本片 +13）。
  canvas 段 10 条：ctx 身份、非同 canvas/非 2d 返回 null、`ctx.canvas`、`fillStyle` 往返、
  像素 R/G/B + 两画布互不影响 + `drawImage` 拼贴、尺寸与 `data.length`、`measureText`、
  **帧缓冲里红像素数 > 3000**、画完无脏区 `page_render_dirty` 返回 1；动画段 4 条：
  新建画布首帧就要重绘、两个间隔都返回 1、两帧 hash 不同。
- **八页 `--selftest-dirty`**：477 / 477 / 474×6，**不一致 0 个**（与阶段13 完全一致）。
- **九张老基线逐字节一致**（SHA256 相同）：events 57,739 / js_gap 80,299 / scroll_top 76,722 /
  geometry 80,347 / keyboard 70,762 / focus 68,339 / input 52,845 / storage 67,498 / fetch 离线 70,223。
  canvas 的代码路径在"没有 canvas 的页面"上完全空转，这一点是硬证据。
- **ui 33 / tray 1** 通过。
- **窗口态（PiP）**：`tests\canvas.html` 跑起来后动画卡片从 `帧 450` 涨到 `帧 4020`，
  控制台日志是清一色的 `[page] 重绘 #N 30,339 420x200（脏区）` —— 画布动画的每帧重绘
  **只画那块 420×200**，不是整屏；每 30 帧一次 `DOM 重建 #K: 变化 1`，那是 `df` 文本更新。
- **体积** 9,778,190 → **9,919,502**（+141,312），15 MB 硬线的 **63.08%**。
  141 KB 里绝大部分是 canvas_ity 的实现代码（`-O2 -s -static` 之后），这是这一片唯一一次
  体积上台阶，且换来的是一整块 2D 光栅器。

### 7. 本片没做（写页面时按这个范围）

- 渐变、`shadowBlur/shadowColor`、`globalCompositeOperation`、`Path2D`、`Image`/`HTMLImageElement`、
  `toDataURL`、`createPattern`、`isPointInPath`、`setLineDash`；
- 改 `width`/`height` **属性**不会重建位图（只在首次 `getContext` 读）；
- `save/restore` 不回滚 `fillStyle` 那批字符串副本（数值状态是回滚的）；
- 位图与 CSS 尺寸不一致时用双线性缩放（和 `render_draw_image` 同口径），没有 `imageSmoothingEnabled` 开关；
- 没有为高 DPI 做 2× 位图（窗口缩放系数在本工程里一直是 1）。
## 阶段 15（第一片）：标题跟随 JS + 重载后滚动位置保持（2026-11-14）

阶段14 收干之后进入"体验打磨"。这一阶段不补新能力，只把**用起来别扭**的地方一个个抹平。
四片的排法：① 标题与滚动位置（本片）→ ② blit-scroll 与多矩形脏区 → ③ 多标签与拖拽打开
→ ④ 阶段5 两项遗留（菜单开窗整窗脏、托盘自绘 `.ico`）。先做①，因为它最便宜、也最容易被用户直接感知。

### 1. 目标与边界

| 现象（改之前） | 改之后 |
| --- | --- |
| JS 改 `document.title`，窗口标题栏不动（R27 的已知限制，从阶段6 挂到现在） | 标题栏跟着变；清空标题回落到 `--title` / `"mini-ele"` |
| 滚到中间按 F5，画面回到顶上，得重新滚一遍 | 同一个文件重载，位置保持；`Ctrl+O` 换文件从顶上开始 |
| `document.title` 根本不存在，脚本里读到 `undefined` | 读写访问器都在；读回的是去首尾空白的文本 |

边界（本片不做）：多标签（第③片）、blit-scroll（第②片）、跨会话记住滚动位置（那要落盘，
和"重载保持"不是一回事）、跨文件恢复位置。

### 2. 改动清单（文件级）

| 文件 | 改动 |
| --- | --- |
| `src/js_dom.h` | `js_host` 末尾加 `void (*set_title)(void *user, const char *title)` |
| `src/js_dom.cpp` | `find_tag_in()` / `title_node()`（在 DOM 里找 `<title>`）、`trim_ws()`、`document_get_title` / `document_set_title`，并在 document 对象上挂 `title` 访问器 |
| `src/page_litehtml.cpp` | `host_set_title()`（按 UTF-8 边界截断后写 `page::title`）、`page_scroll_to()`、`js_host.set_title` 接线、`title` 字段注释改写 |
| `src/page.h` | 新增 `page_scroll_to(page_t*, int)`；`page_title()` 的注释改成"活值" |
| `src/main.c` | `last_title[256]` 每帧比对；重载分支加 `keep_scroll`（同路径才保留）+ `page_scroll_to` 恢复 + 日志 |
| `tests/title.html` | 新建验收页：三按钮改标题（追加计数 / 固定串 / 清空）+ 十段长页（滚到中间按 F5 验位置保持） |

### 3. 语义定型

- **标题真源在 DOM**：`document.title` 读 = `lexbor_node_text(<title>)` 去首尾空白；
  写 = `lexbor_node_set_text` **原地**改那个文本子节点（不新建节点，阶段8 的内存事故就是这么来的）。
  找不到 `<title>`：读回空串，写只落标题缓存（本工程没有 `createElement`，不为它单开建节点路径）。
- **改标题不置 `g_dirty`**：`<title>` 不参与布局。置了等于"每改一次标题整棵重建一次"，
  和 canvas 的 `invalidate_node` 是同一条原则——脏标记按"画面有没有变"给。
- **窗口标题由主循环每帧比对**（`page_title()` vs `last_title`），变了才 `SDL_SetWindowTitle`。
  页面层不认识窗口（R2）；同时覆盖"脚本跑完标题才定"的载入时序。
- **`page_scroll_to()` 只做一件事**：把"设绝对位置"翻译成 `page_scroll(p, y - scroll_y)`。
  夹取、整屏标脏、给 JS 派发 `scroll`、清悬停状态全在不远处那个函数里，不写第二套。
- **滚动恢复只在同一文件重载时发生**（`strcmp(use, cur_path)`）。`Ctrl+O` 换文件必须从顶上开始。

### 4. 三个编译/语义坑

1. **`k_scroll_page` 重名**。阶段9 已经在 `--selftest-js` 里用过这个名字（那是测容器滚动的页），
   阶段15 又写了一个同名的 `static`，同一函数作用域直接 `redefinition`。改名 `k_keep_scroll_page`。
2. **`host_set_title` 未声明**。`page_create()` 在 1188 行就把它挂进 `js_host`，函数体在 1542 行，
   静态函数必须先声明。补一行前向声明（和 `host_invalidate_node` 挨着）。
3. **`lxb_dom_element_local_name` 返回 `const lxb_char_t*`**（`unsigned char*`），
   C++ 里不能隐式转成 `const char*`，得显式 `(const char*)`。`element_get_tag` 早就这么做过了，
   这次是新写的遍历助手又踩了一遍。

### 5. 验收（本轮实跑）

- **`--selftest-js`：130 OK / 0 FAIL**（阶段14 是 122，本片 +8）。
  新增 8 条：`document.title` 写后 `page_title` 立刻新值、读旧/写新两段都通、
  滚动页确实比视口高、`page_scroll_to(300)` → 300、新页面按旧位置恢复 → 300、
  负数夹到 0、超大值夹到"文档高 − 视口高"、`page_scroll_to(0)` 回顶。
- **八页 `--selftest-dirty`**：477 / 477 / 474×6，**不一致 0 个**。
- **九张老基线逐字节一致**（SHA256 与阶段14 的 `stage14_chk_*` 全同）：
  events 57,739 / js_gap 80,299 / scroll_top 76,722 / geometry 80,347 / keyboard 70,762 /
  focus 68,339 / input 52,845 / storage 67,498 / fetch 离线 70,223。
  说明"标题/滚动"这两条改动对既有页面**零像素影响**。
- **ui 33 / tray 1** 通过。
- **窗口态（PiP）**：
  `stage15_pip_1.png` 起窗，标题栏是文档标题（不是 `--title` 的兜底串）；
  点「追加计数」→ `stage15_pip_2.png`，标题栏变 `阶段15 · 标题与滚动位置 #1`，
  控制台同一帧打出 `[main] 窗口标题更新为：… #1`；
  滚三轮到 `1080 px` → `stage15_pip_3.png`（顶栏 `滚动 1080 px`）；
  按 F5 → `stage15_pip_4.png`，画面仍停在段 5~9，控制台打出
  `[main] 已恢复滚动位置 1080 px（新文档高度 2105 px，实际 1080 px）`。
- **体积** 9,919,502 → **9,926,158**（+6,656），占 15 MB 硬线的 **63.11%**，余量约 5.53 MB。
  增量全是代码：两个访问器 + 一个遍历助手 + 一个钩子 + 一个 `page_scroll_to` + 自检 8 条 + 验收页。

### 6. 本片没做

- 多标签、拖拽打开文件（第③片）；
- blit-scroll（滚动仍是整屏重绘，第②片）；容器内分散变化仍合并成一个 union 脏区；
- 跨进程/跨会话记住滚动位置（要落盘，属数据层，不是体验层）；
- `<title>` 缺失时自动造一个 title 元素（没有 createElement）；
- 标题栏跟随"文件名"（现在只跟文档标题，`--title` 只在空标题时兜底）。

### 7. 下一步（阶段15 剩余三片）

| 片 | 内容 | 关键风险 |
| --- | --- | --- |
| ② | blit-scroll（滚动时把已有像素按位移搬一次，只补露出来的边条）+ 多矩形脏区（容器内分散变化不再并成一个 union） | 搬像素要保证与整屏重绘逐像素一致，`--selftest-dirty` 是唯一可信判据 |
| ③ | 多标签 + 拖拽打开（OS 拖文件进来、标签切换、关标签） | 多页面 = 多 JS 引擎；`g_engine` 是全局单例，得先改成"当前引擎"指针（阶段13 第三片踩过 `doc_root_node()` 跟全局走的老坑） |
| ④ | 菜单开窗整窗脏（面板高度未知，宁可整屏）+ 托盘自绘 `.ico`（不依赖用户系统里的图标文件）（**已完成**，见文末「阶段 15（第四片）」） | 自绘 ico 要写 ICO 容器 + BMP/DIB 位图，纯 Win32 位运算，体积代价很小 |
## 阶段 15（第二片）：blit-scroll + 多矩形脏区（2026-11-14）

第一片解决的是"位置对不对"，这一片解决"重画得太多"。
两个独立的浪费：① 整页滚动一下就把 630,000 像素全重画，其实只有一条边是新的；
② 屏幕左右各变一次，脏区却并成一个横跨全宽的大矩形，中间那片根本没变也跟着重画。

### 1. 目标与边界

| 问题 | 改法 | 判据 |
| --- | --- | --- |
| 滚动 = 整屏重绘 | 先把缓冲区里的页面像素按 dy 整体搬一次，只重画露出的一条 | 搬完的画面必须与整屏重绘**逐像素一致** |
| 两个远隔变化被并成一个 union | 脏区改成最多 8 个矩形，互相碰到才合并 | 同上；老页面的 dirty 用例数不变 |

边界（本片不做）：容器内部滚动的搬像素（容器内是裁剪+子元素位移，仍走"脏容器盒子"那条路）、
水平滚动搬像素（本工程整页只有纵向滚动）、跨行 stride 与 width 不等时的逐行搬运优化（直接按整块 memmove，
多搬几列 padding 不吃亏）。

### 2. 实现

**多矩形脏区**（`page_litehtml.cpp`）

- `page::dirty_rects[8]` + `dirty_rect_count`，替换原来的 `dirty_x0/y0/x1/y1`。
- `dirty_union_view()` 先找"能并进去的已有矩形"（含 2 px 容差，见下），并了就 `dirty_rect_compact()`
  反复合并到不再相交；没有可并的且槽位未满就追加。
- 8 个槽满时：并进"长完面积增量最小"的那个，而不是退整屏——满槽通常只是屏幕花，
  并一块往往仍比整屏省。
- `page_render_dirty()` 变成逐矩形：每个矩形 `push_clip` → 填背景 → `doc->draw`（文档坐标 clip）→
  canvas / 光标 → `pop_clip`。日志在 1 块时保持原样（`重绘 #N x,y wxh（脏区）`），
  多块时打 `重绘 #N 2 块 6084 px（多矩形脏区）`。

**blit-scroll**（`page_litehtml.cpp` + `main.c`）

- `page_set_top_inset(p, top)`：顶栏占的行数。`main.c` 在 `ui_init` 之后设成 `ui_bar_height()`，
  并且每帧渲染前按 `ui_is_open()` 重设（面板展开 → inset = 整窗高 → 不搬）。
- 搬像素在 `page_render_dirty()` 的最前面做，准入条件全中才搬：
  ① `dirty_full && dirty_scroll`（脏区纯粹来自整页滚动，没有混进 DOM 重建 / canvas 像素）；
  ② `last_scroll_y >= 0`（上次真画过，有账可对）、`last_w/h` 与本次一致（同一块缓冲、同一视口）；
  ③ `|dy| < height - top_inset`（位移没超过可见高，搬得动）。
- 搬法：`dy>0`（内容上移）时把 `[top, h-dy)` 搬到 `[top, h-dy)` 的上一段，露出底部 `dy` 行；
  `dy<0` 时反向，露出顶部 `dy` 行。一次 `memmove` 搞定（行是连续的，pitch 相同）。
- 露出部分不是"再整屏画一遍"，而是**塞进脏矩形列表**当第 1 块，交给上面的多矩形路径重画。
- 日志 `[page] 搬 60 px + 补条 60 px（blit-scroll #1）`，前 3 次与每 64 次各打一条。

### 3. 语义定型

- **2 px 容差不是随手定的**：输入框里每敲一个字，光标条与文本会各脏一条；容差 0 时它们永远不相交，
  一次输入就能把 8 个槽用光。2 px 让"相邻的细条"合成一块。
- **满槽并"增量最小"的那个**，不是并第一个：并第一个会让某块慢慢长成整屏，并最小的能拖更久。
- **搬像素只对"整页滚动"开放**。容器滚动是子元素在裁剪区里位移，缓冲区里的容器那块像素并不
  整体平移（旁边静止内容还在），搬了必错。
- **滚动之后又发生 DOM 变化 → 直接放弃搬**（`rebuild_if_dirty` 末尾判 `need && dirty_scroll`）。
  这时旧像素里没有新变化，而 `dirty_from_diff` 标出的盒子因为 `dirty_full` 已立起来被丢弃，
  搬完就会留下"那一小块没更新"的错位。实测 js_gap.html 就是这么错了 1248 个像素
  （滚动时 JS 改了一行计数文本）。
- **顶栏行不参与搬运**：缓冲区里那几行是 Clay 顶栏的像素，搬了就把顶栏搬到页面里去。
  面板展开时整窗都不搬，因为面板像素同样躺在缓冲区里。
- **搬错比不搬难查**：所有准入条件都是"能核对"的，任何一条不满足就走原来的整屏/多矩形路径。

### 4. 三个真坑

1. **`dirty_full` 会吞掉后到的矩形**。老整屏路径下这无所谓（反正整屏都画）；加了 blit 之后，
   "滚动先立 full、随后 DOM 重建又来标盒子"就变成"盒子被丢、只搬像素"→ 那块 DOM 变化永远不刷新。
   修法：`rebuild_if_dirty` 发现"有变化且 dirty_scroll 还立着"就把 `dirty_scroll` 撤掉、`dirty_full`
   保持，退回整屏。这条是 js_gap 的 1248 像素差报出来的。
2. **自检里"顶栏没被动"不能无条件断言**。没走 blit 时页面本来就会把整窗重画一遍（真实窗口里
   外壳随后重画顶栏），顶栏像素当然变。断言必须包在 `if(used)` 里，否则在"短页面/有滚动脚本"的
   页面上全是假失败（实测 keyboard/focus/input/storage 四页文档高 < 视口，压根滚不动）。
3. **短页面滚不动 ≠ blit 有问题**。`blit 0/4` 的四个页面文档高只有 290~406 px，`page_scroll` 被夹成
   0，`dirty` 根本没立起来。为了有可信的 blit 证据，专门造了 `tests\blit.html`（2410 px、无脚本）。

### 5. 验收（本轮实跑）

- **`--selftest-dirty` 九页全部 0 不一致**（原八页 + 新增 `blit.html`）：
  events 480 / js_gap 483 / scroll_top 480 / geometry 480 / keyboard 480 / focus 480 / input 480 /
  storage 480 / blit 480 个用例。
  新增两段：**多矩形**（两个远隔矩形同时标脏，断言 `page_dirty_rect_count == 2` 且与整屏逐像素一致）、
  **blit**（+120 / −240 / +100000 / −60 四种位移，逐像素比对，并记录真搬次数）、
  **顶栏 inset**（top=32，断言"真搬时顶栏行 0 差异、页面区 0 差异"，没搬则跳过）。
- **多矩形：2 块脏区成立 1/1**（九页都成立）。
- **blit 真搬**：events 3/4、blit.html 3/4（第 4 个是 +100000 的巨跳，按设计退回整屏）；
  其余四页文档高 < 视口，滚不动，`0/4` 是正确结果。
- **`--selftest-js` 130 OK / 0 FAIL**（与第一片同）。
- **ui 全部通过 / tray 通过**。
- **九张老基线逐字节一致**（`build\stage15b_chk_*.png` 与 `stage15_chk_*.png` SHA256 全同）。
- **PiP 窗口态**（`stage15b_pip_1.png` / `stage15b_pip_2.png`）：起窗后滚五格，控制台打出
  `搬 60 px + 补条 60 px（blit-scroll #1）`、`… #2`、`搬 120 px + 补条 120 px（blit-scroll #3）`，
  顶栏状态 `滚动 600 px`，画面停在段 4~7。
- **体积** 9,926,158 → **9,937,934**（+11,776），占 **63.18%**，余量约 5.52 MB。

### 6. 本片没做

- 容器内部滚动的像素搬运（仍靠"脏容器盒子"）；
- 水平滚动搬运；
- 大位移（≥ 可见高）的分段搬运（现在直接退回整屏，代价可接受）；
- 脏矩形数量可配（现在硬编码 8）。

### 7. 下一步

| 片 | 内容 | 关键风险 |
| --- | --- | --- |
| ③ | 多标签 + 拖拽打开（**已完成**，见下节） | 多页面 = 多 JS 引擎，`g_engine` 全局单例得先改成"当前引擎"指针 |
| ④ | 菜单开窗整窗脏 + 托盘自绘 `.ico`（**已完成**，见下节） | ico 要写 ICO 容器 + DIB 位图 |
## 阶段 15（第三片）：多标签 + 拖拽打开（2026-11-14）

### 1. 目标与边界

- 一个窗口里开多张页面（上限 **6**），标签条只在 **>1** 时出现（单标签窗口版式完全保持，阶段14 之前的截图不用重拍）；
- `Ctrl+T` 新建（新的是内置空白页）、`Ctrl+W` 关当前、`Ctrl+Tab` / `Ctrl+Shift+Tab` 前后切、标签条上可直接点标签 / 点 `×` / 点 `+`；
- 把 HTML 文件拖进窗口 = 新开一个标签（标签满时退化为"替换当前标签"）；
- **不做**：标签拖拽排序、标签右键菜单、跨窗口拖标签、会话恢复（重启不记标签）。

### 2. 实现

| 文件 | 改动 |
| --- | --- |
| `js_dom.cpp` | `g_dirty` 全局旗子 → `js_engine::dirty`；新增 `mark_dirty(engine)`；`js_run_document_scripts / js_mark_dirty / js_take_dirty` 全按引擎读写；`js_text_of` 无 id 分支不再回落 `doc_root_node()` |
| `ui_shell.h/.c` | `UI_TAB_H 26`、`UI_TAB_MAX 6`、`ui_chrome_h()`、`ui_set_tabs()`、`ui_take_tab_click/close/new()`、`ui_tab_bounds / ui_tab_close_bounds / ui_tab_new_bounds()`、`build_tab / build_tab_strip()`、`hit_tab / hit_tab_close / hit_tab_new()` |
| `main.c` | 抽出 `fill_page_options()`、内置 `k_blank_page`、`tab_slot` + `tab_insert / tab_remove / tab_slot_drop`、事件泵只记意图、`--selftest-tabs`、`--test-drop`、`--selftest-ui` 增 8 条 |

关键点：**活动标签始终由 `page / html / cur_path` 三个老变量指代**，所以窗口循环里一百多处 `page_*(page, …)` 一行没改。

### 3. 三个真坑（机制见 `ARCHITECTURE.md` §8.21.5）

1. `Ctrl+W` 只置了 `want_close_tab`，**没有任何消费点**——真窗口按下去毫无反应；headless 自检全绿也看不出（它测 `tab_remove`，不测键盘）。
2. 循环里 `CLAY_ID("TabGap")` 重复 → `[ui] Clay 错误(4): An element with this ID was already declared`；改 `CLAY_IDI("TabGap", i)`。
3. `g_engine` 仍是全局单例，"跨引擎读全局"就是 bug——`js_text_of` 是现成例子。

### 4. 验收（本轮实跑）

| 项 | 结果 |
| --- | --- |
| `--selftest-tabs`（新增） | 25 条全通过（三张空白页 / 中间插入顺移 / 删活动位 / 删前面位 / 删空返回 -1 / 读盘插成标签且标签名 = `document.title` / 满 6 拒插，末行 `标签数 = 6 / 上限 6`） |
| `--selftest-ui` | 全部通过（新增 8 条：58 px、两个矩形 `(6,35)-(197,56)` / `(200,35)-(391,56)`、`×` 只在活动标签、`+` 有矩形、第 40 行 x=3 像素 `312A26` = `#262A31`、点第二个报 1、点 `×` 报 0 且不报切换、回单标签 32 px 且第 40 行还给页面） |
| `--selftest-js` | 130 OK / 0 FAIL |
| `--selftest-dirty` | 九页 `483 / 482 / 479×6 / 480`，**不一致 0**（计数与第二片逐字相同） |
| 老基线 | 十张 `stage15c_chk_*.png` 与 `stage15_chk_*` / `stage15b_blit.png` SHA256 全同 |
| PiP | `pip_1` 起窗单标签（无标签条）→ `pip_3` 滚到 180 px → `pip_4` `Ctrl+T` 出标签条、`Ctrl+Tab` 回第一页仍 `滚动 180 px` → `pip_17/18` 新建后 `Ctrl+W` 关掉、标签条消失、标题回文档标题 → `pip_drop2` 用 `--test-drop`：`拖入的文件已开成新标签（共 2 个）`，标题变 `阶段15 第二片：滚动搬像素（blit-scroll）` |
| 体积 | **9,961,998** 字节（63.34%，余量 5,766,642） |

### 5. 本片没做 / 已知取舍

- **真 OS 拖拽没有截图证据**：CU 的 `cu.drag` 在 PiP 里把桌面图标拖进窗口，SDL 一条 `DROP_FILE` 都没收到（合成鼠标事件不构成 OLE 拖放）。替代证据是 `--test-drop`（真 `SDL_PushEvent`）。真人手拖仍需要一次。
- 关闭按钮只画在活动标签上（关别的标签得先切过去）；
- 后台标签的定时器不 tick（切回来靠 `js_take_dirty` 触发重建，错过的帧不补跑）；
- `Ctrl+O` 仍是"替换当前标签"，不是新开标签。
## 阶段 15（第四片）：菜单开合只脏条带 + 托盘自绘图标（2026-11-14）

阶段 5 留的两项尾巴（`## 阶段 5` 末尾"先到此"那两条），补完。

### 1. 目标与边界

1. **菜单开合不再整窗重画**：展开/收起下拉面板时，脏区从 `900x700` 收到"顶栏（含标签条）∪ 上一帧面板矩形"；
2. **托盘图标自绘**：不再 `LoadIconW(NULL, IDI_APPLICATION)`（那把系统通用图标），改成自己画的 `.ico`；
3. 只碰 `ui_shell.c` / `tray.c` / 新增 `tray_icon.c`，**不动任何第三方源码**（R1），不新增依赖。

### 2. 实现

| 文件 | 改动 |
| --- | --- |
| `ui_shell.c` | 新增 `g_panel_drawn`（上一帧**真画过**面板；`g_open` 收起后 `g_panel_*` 还是旧值，不能拿它当判据）、`ui_mark_chrome_band()`（`bottom = ui_chrome_h()`，`g_panel_drawn` 时再取 `g_panel_y1+1` 更大者 → `ui_mark_dirty(0,0,g_w,bottom)`）；`ui_bottom()` 由 `g_open >= 0` 改为 `g_panel_drawn`；三处整窗 `ui_mark_dirty` 换成条带（`toggle_panel` 里**先**算条带**再**切 `g_open`，切换面板时新旧两块都覆盖）；`ui_render()` 末尾 `g_panel_drawn = (g_open >= 0)` |
| `tray_icon.h/.c`（新增） | 纯 C、无 `windows.h`、不分配堆：归一化坐标画"深底圆角 + 白页面 + 蓝页眉 + 三条灰线"，4×4 超采样抗锯齿（只平均"有东西"的取样点，否则边缘发黑）；`tray_icon_rgba(size,out)` / `tray_icon_ico(sizes,count,out,cap)` 写**真 ICO 容器**（ICONDIR 6 字节 + 16 字节/条 + 每条 40 字节 BITMAPINFOHEADER + 32bpp BGRA 自下而上 + 1bpp AND 掩码按 4 字节对齐，`biHeight = 2*size`）；`tray_icon_default_ico()` 出 16/24/32/48 四张 |
| `tray.c` | `tray_make_icon()`（尺寸取 `SM_CXSMICON` 夹 16..48，`CreateDIBSection` 32bpp `biHeight=-size` 自顶向下 + RGBA→BGRA + 全 0 掩码 + `CreateIconIndirect`）；`tray_build_nid()` 用 `g_icon ? g_icon : LoadIconW(…IDI_APPLICATION)`（自绘失败才回落系统图标）；`WM_CLOSE` 里 `DestroyIcon`；`tray_selftest_ico()` 逐字段验 ICO + 建 HICON 探测 + `NIM_ADD`，三者全过才返回 1，并把 ICO 落盘 `build\mini-ele.ico` |
| `main.c` | `--selftest-ui` 加两条脏区断言（开面板 `dy0==0 && dy1==32 && dx1==width`；收面板 `dy1 >= 原面板底边 && dy1 <= 底边+1 && dy1 < height`） |
| `CMakeLists.txt` | 执行块加 `src/tray_icon.c`（一个 TU） |

**为什么"开面板"能只脏 32 px**：面板是**不透明**的 → 展开时往下盖住的那块页面像素上一帧还是干净的，页面**不用**重画；
收起时"被撤销的面板"必须还给页面，而它的矩形上一帧量过（`g_panel_*`）。所以脏区仍是"渲染完就干净"，没有跨帧补账。

### 3. 两个真坑

1. **`static` 大数组会进 `.data`，直接把 exe 顶高 256 KB**：`ico_build()` 原写 `static unsigned char rgba[256*256*4]`，首次构建 **10,265,102** 字节（比第三片多 303,104；`size.exe` 显示 `.data 262144`、`.bss` 只有 17,868）。改成栈上 `rgba[64*64*4]`（同时把尺寸上限从 256 收到 64），自检缓冲 `buf[24*1024]` 也从 static 挪到栈上 → 体积回到 **9,978,894**。辨别"是不是 strip 没剥"的办法：`strip --strip-all` 拷一份对比，大小不变 ⇒ 本来就没符号，涨的是数据。
2. **DIB 行序自下而上**：取样断言最初按"自顶向下"算行号，两次都读到页眉蓝（`B226 G144 R74`）。ICO 里 `biHeight = 2*size`（含掩码），像素行要按 `dib_row = size-1-top_row` 反着取；改对后 48 px 第 36 行读到白色页面 `B247 G244 R242 A255`。

（第三个算交互坑，记在 R46：真窗口点菜单项要点在 item 矩形里，点客户区第 0 行只会脏一条、不开面板。）

### 4. 验收（本轮实跑）

| 项 | 结果 |
| --- | --- |
| `--selftest-ui` | 全部通过：`开面板脏区 = (0,0)-(900,32)`、`收面板脏区 = (0,0)-(900,132)（原面板底边 132）` |
| `--selftest-tray` | 通过：`ICO 容器 = 17542 字节`、四张条目与 DIB 头全 OK、`48px 取样（自顶向下第 36 行）= B247 G244 R242 A255`、`OK 自绘图标 → HICON（16x16）`、`OK Shell_NotifyIcon(NIM_ADD)` |
| `--selftest-js` / `--selftest-tabs` | 130 OK / 25 条全通过 |
| `--selftest-dirty` | 九页 `483 / 482 / 479×6 / 480`，**不一致 0**（与第二片、第三片逐字相同） |
| 老基线 | 十张 `stage15d_chk_*.png` 与 `stage15c_chk_*` SHA256 **全 SAME** |
| PiP 窗口态 | `stage15d_win_open.png` 面板展开、`stage15d_win_close.png` 收起后页面完好；日志 `重绘 #3 0,0 900x32（脏区）` / `重绘 #4 0,0 900x132（脏区）`，**没有一条 900x700**（第三片以前每次点菜单都是一次整窗） |
| PiP 托盘 | 日志 `[tray] 自绘托盘图标：16x16 已生成（CreateIconIndirect）`、`[tray] 托盘图标已添加（Shell_NotifyIcon NIM_ADD 成功）`；图标样貌用 `stage15d_tray_icon_render.png`（把落盘的 48 px 条目用 GDI+ 读出来放大 4×） |
| 体积 | **9,978,894** 字节（63.44%，余量 5,749,746），比第三片 +16,896；`deps\` 零新增、第三方源码零改动 |

**量化**：整窗 900×700 = 630,000 px。开面板 28,800 px（**-95.4%**）、收面板 118,800 px（**-81.1%**）。面板常开常关的写法（点菜单项、点"关于"、点面板外空白）现在都只付这一条。

### 5. 本片没做 / 已知取舍

- **托盘图标只在启动时按 `SM_CXSMICON` 建一次**，不响应 DPI 变化 / `WM_SETTINGCHANGE`（换显示器缩放要重启）；
- `.ico` 文件只在 `--selftest-tray` 时落盘当证据，运行时不读它（图标是内存里现画的，不依赖资源文件）；
- **通知区里的图标没拍到**：PiP 里新图标落在溢出区，点 `^` 展开的浮层抓不到（`stage15d_tray_popup*.png` 里既没有浮层也没有图标），这一条和第三片的 OS 拖拽一样属于"CU 抓不到的窗口"；
- 面板条带的判据是"上一帧真画过"，所以**面板被迫重画时**（页面整屏重绘、窗口尺寸变化）仍然按页面脏区走，不额外收紧。

## 阶段 16（第一片）：Unicode / IME 文本输入 + 码点光标（2026-11-14）

阶段 15 收干之后，回到**阶段 12 第三片遗留清单**，挑"最影响实际可用性"的一项开工：光标/插入/删除的口径
从**字节**换成**码点**，并接上 SDL 的 `TEXT_INPUT` 通道。没有这一片，中文用户根本打不进字——
`SDL_EVENT_TEXT_INPUT` 在事件泵里连分支都没有，`edit_apply_key` 也只认 `0x20..0x7E`。

### 1. 目标与边界

1. **字符通道**：`SDL_EVENT_TEXT_INPUT`（已提交字符）+ `SDL_EVENT_TEXT_EDITING`（组合态）接进事件泵，
   中文 / 全角标点 / emoji / 带音标的字母都能进 `<input>`；
2. **码点口径**：光标内部仍存**字节偏移**（插入/删除直接 `std::string` 字节操作最省事），但"挪一格 / 删一个"
   按码点走（`u8_prev / u8_next`）；JS 侧 `selectionStart` / `setSelectionStart` 暴露的是**码点下标**；
3. **IME 候选窗贴光标**：`SDL_StartTextInput` / `SDL_SetTextInputArea` 只在焦点在输入框时开，位置取光标矩形；
4. 只碰 `page.h` / `page_litehtml.cpp` / `js_dom.cpp` / `main.c` + 新增 `tests/text.html`，
   **不动任何第三方源码**（R1），零新依赖。

### 2. 实现

| 文件 | 改动 |
| --- | --- |
| `page.h` | `page_key` 之后加四个接口：`page_text_input(page, utf8)`、`page_text_editing(page, utf8, sel_start, sel_len)`、`page_editing(page)`、`page_caret_rect(page, &x, &y, &w, &h)`（**视口坐标**，不是文档坐标） |
| `page_litehtml.cpp` | `page` 结构加 `edit_preedit` / `preedit_sel_start` / `preedit_sel_len` / `edit_key_char`；新增 UTF-8 六函数 `u8_len / u8_next / u8_prev / u8_count / u8_byte_of_cp / u8_cp_of_byte`；`edit_apply_key` 的 Backspace/Delete/←/→/Home/End 改码点语义，ASCII 插入时把字符记进 `edit_key_char`；`page_text_input`（去重 → 插入 → 清 preedit → 写 DOM → 标脏 → 派 `input` → `rebuild_if_dirty`）；`page_text_editing`（**只存不写 DOM**）；`draw_edit_caret` 加 preedit 分支（白底 `0xFFFFFFFF`、字 `0xFF37291F`、蓝下划线 `0xFFE2904A`），光标按 `preedit_sel_start` 偏移；`host_get_caret` / `host_set_caret` 做码点↔字节换算；`edit_begin` / `edit_end` / `host_set_value` / `page_tick` 清 preedit 与 `edit_key_char` |
| `js_dom.cpp` | 加 `utf8_cp_count()`；`selectionStart` 未聚焦时的回退从"字节长度"改成"码点个数" |
| `main.c` | 事件泵加 `SDL_EVENT_TEXT_INPUT`（`page_text_input(page, e.text.text)`）与 `SDL_EVENT_TEXT_EDITING`（`page_text_editing(...)`）两个分支；主循环里加 IME 块（`page_editing` → `SDL_StartTextInput`，`page_caret_rect` 换窗口像素后 `SDL_SetTextInputArea`，光标没动就不重复调；不在编辑态 → `SDL_StopTextInput`）；`k_input_page` 自检加 8 条 Unicode 断言；新增 `--ime-demo <组合串>`（离屏画一遍组合态，取证用） |
| `tests/text.html`（新增） | 阶段16 验收页：`#ti` 初值 `你好ab`、`#t2` 空、四行读数（值 / 光标（码点）/ 值长度（UTF-16）/ input 次数 / change 次数）、中文 hint |

### 3. 三个关键取舍（都写进代码注释了）

1. **去重**：同一次按键 SDL 会**同时**给 `KEY_DOWN` 和 `TEXT_INPUT`。所以 ASCII 仍由按键路径插一次，
   `page_text_input` 收到单字节 ASCII 时按"大小写不敏感匹配 + 就地替换"处理：字符相同就**吞掉**（不重复插），
   只是大小写不同就**就地改**（这正是老的"Shift 打不出大写"的根因——按键路径只有小写 key 名）。
2. **preedit 只画不写 DOM**：写进去 JS 在 `input` 里会读到拼音，还要处理"提交时替换哪一段"。现在组合串
   画在光标处、带蓝色下划线，`element.value` 里始终只有已提交的字符，也**不派** `compositionstart/update/end`。
3. **JS 侧 `selectionStart` 是码点下标**（浏览器是 UTF-16 码元）：中文两者相同，emoji 会差 1（`值长度 7 / 光标 6`）。

### 4. 一个真发现：MS 拼音只给"提交结果"，不给组合态

先说结论：**`SDL_EVENT_TEXT_EDITING` 在这台机器上一条都没来。**

- 实测（`stage16a_pip2.log` 全文 15 行）：切到微软拼音、打出 `zhong`、候选条（1中 2种 3钟…）正常弹出、
  `element.value` 一动不动（前置 0 次 `input`），但日志里**只有** `[ime] 焦点进入输入框 → 打开 SDL 文本输入`，
  一条 `TEXT_EDITING` 都没有；提交时才由 `TEXT_INPUT` 落进 DOM。
- 查 SDL 源码确认这不是我们没接线：`SDL_SendEditingText` 由 `SDL_windowskeyboard.c` 在 `WM_IME_COMPOSITION`
  里调（`ImmGetCompositionStringW` 读 `GCS_COMPSTR`）。但微软拼音走的是 **TSF**，这台机器（Win11 24H2）
  上 IMM32 那一层拿不到组合串，SDL 的 Windows IME 支持就只剩"提交字符"这一半。
- 因此**组合态的像素证据改由 `--ime-demo zhong` 出**（`stage16a_preedit.png`）：直接把一条 preedit 喂给页面层，
  画出来是"`你好ab` + 光标 + 带蓝下划线的 `zhong`"，读数仍 `值：你好ab`、`input 事件：0 次` —— 证明确实只画不写 DOM。
- 顺带一条：`cu.type()` 是 Unicode 注入（`KEYEVENTF_UNICODE`），**只走 `TEXT_INPUT`**，所以它现在能直接打中文；
  而 `cu.press("x")` 是虚拟键，中文模式下会被输入法吃掉当拼音前缀（日志里连 `[ime]` 去重行都没有）。

### 5. 验收（本轮实跑）

| 项 | 结果 |
| --- | --- |
| `--selftest-js` | **138 OK**（上一片 130，本片 +8），全部通过：`TEXT_INPUT 插中文 → abZ汉字`、`selectionStart 是码点 5（不是字节 9）`、`Backspace 删一个码点 → abZ汉 / 光标 4`、`← 跨过中文字符 → 3`、`多字节 é 插进光标处`、`JS 设 selectionStart=2 后插 X → abXZé汉`、`程序化值 '中文' 未聚焦回退=码点 2`、`i8` 计数 |
| `--selftest-ui` / `--selftest-tabs` / `--selftest-tray` | 49 / 22 / 14 条全通过（`ICO 容器 = 17542 字节`） |
| `--selftest-dirty` | 九页 `483 / 482 / 479×6 / 480`，**不一致 0** |
| 老基线 | 十张 `stage16a_chk_*.png` 与 `stage15d_chk_*` SHA256 **全 SAME**（含 `input.png` —— 顺手清掉了 `tests/input.html` 尾部残留的 `</content>` / `</Write>`，`</html>` 之后的内容 lexbor 不渲染，基线没动） |
| PiP 窗口态 | `stage16a_win_cn.png`（`你好ab中文`、光标 6/6、input 2 次，日志两条 `DOM 重建`）；`stage16a_win_ascii.png`（`Shift+a` 出大写 `A` + 按一次 `x` 只得一个 x，光标 8/8、input 4 次，日志 `[ime] 按键给的是 'a'，TEXT_INPUT 给的是 'A' → 按后者纠正大小写`）；`stage16a_win_emoji.png`（emoji → `光标 6 / 值长度 7`）；`stage16a_win_emoji_del.png`（退格一次整颗消失 → 5/5、input 9 次） |
| 组合态 | `stage16a_pip_12.png`（候选条弹出、`值：你好ab` 不动）+ `stage16a_preedit.png`（离屏 preedit 带下划线、`input 0 次`） |
| 体积 | **9,987,598** 字节（9.52 MB，63.5%，余量 5,741,042），比第四片 +8,704；`deps\` 零新增、第三方源码零改动 |

### 6. 本片没做 / 已知取舍

- **选区**（range / 拖动选字 / `select()`）、**密码框圆点**、**多行 `<textarea>`**、**光标闪烁**、
  **点选落点定位光标**（现在点进输入框恒在末尾）、**`maxlength` / `readonly` / `disabled`** 都还留在
  阶段 12 第三片的清单里，本片只做了"先把它建在码点口径上"这一步；
- **组合态依赖 IME 的实现**：真机上微软拼音不给 `TEXT_EDITING`，代码路径有、像素证据也有（离屏喂的），
  但"用户真的用拼音打字时能看到我们画的拼音"这一条**无法在本机确认**；换一个走 IMM32 的旧输入法（如部分
  第三方五笔/全拼）才可能看到，暂记为已知缺口；
- **`selectionStart` 是码点而非 UTF-16 码元**：与浏览器不同，emoji 场景会差 1（本片是有意选的，换 UTF-16 会让
  "删一个"和"挪一格"又退回按码元走，与 `u8_prev/u8_next` 打架）；
- 没有 `compositionstart / compositionupdate / compositionend` 事件（preedit 不写 DOM 的直接后果）。

## 阶段 16（第二片）：点击聚焦 + 点选落点 + 选区（2026-11-14）

第一片把"字能打进来"打通之后，剩下的按可用性排序是三件事：**点一下能不能开始打字**、**点在哪就落在哪**、
**能不能选中一段再整体改**。开工前先核了一遍现有代码，发现第一件根本不是"体验不佳"，而是**压根没做**。

### 0. 起手事实：从来没有"点击聚焦"

- `page_mouse_down` 只做 `on_lbutton_down` + 命中 + 派 `mousedown`，**一行都没碰焦点**；
- `focus_node` 只有两条入口：JS 的 `element.focus()` 与 Tab / Shift+Tab；
- 于是阶段 12 / 16 窗口态里"点一下输入框就能打字"全是**假象**——`tests/text.html`、`tests/input.html`
  的页尾自己调了 `ti.focus()`。用户真写的网页点进去是打不了字的，只会在末尾插字（`edit_caret` 恒在末尾）。

这条记进 `RULES.md` R47：**验收页不许替被测代码做事**，能用"页面自己的脚本"绕过的缺口，
一定要留一条"什么都不预设、直接点"的路径去验。

### 1. 目标与边界

1. **点击聚焦**：`mousedown` 命中 `<input>`（或它的任意子节点）就先 `page_focus_set(p, node)`，
   点击 x 换算成光标（最近字符边界）；点别处（包括页面空白/别的元素）在 `mousedown` 阶段就
   `page_focus_set(p, nullptr)` 失焦——**时机跟浏览器一致**，不是等 `mouseup`；
2. **点选落点**：光标位置由"点击 x 落在哪个字符的左右半区"决定（逐码点量宽取最近边界），
   不再恒在值末尾；
3. **选区**：`Shift + ←/→/Home/End` 扩选、`Ctrl+A` 全选、按住左键拖选、有选区时
   ←/→ 落到选区两端、打字与 `Backspace/Delete` 整段替换；
4. **JS 侧**：`selectionStart/End` 走码点（`get_sel/set_sel`），新加 `setSelectionRange()` 与 `select()`；
5. 只碰 `page.h` / `js_dom.h` / `lexbor_bridge.h/.cpp` / `page_litehtml.cpp` / `js_dom.cpp` / `main.c`
   + 新增 `tests/select.html`，**不动任何第三方源码**（R1），零新依赖。

### 2. 实现

| 文件 | 改动 |
| --- | --- |
| `page.h` | `page_caret_rect` 之后加 `page_mouse_drag(page, x, y)`（左键压着时每次 MOTION 调一次，动了返回 1）、`page_sel_cp(page, &a, &b)`（选区两端码点，无选区返回 0）、`page_sel_text(page)`（选中的 UTF-8 文本） |
| `js_dom.h` | `js_host` 加 `get_sel / set_sel`（**码点口径**；`-1` 表示"不在编辑态"，此时两端都写 `-1`） |
| `lexbor_bridge.h/.cpp` | 加 `lexbor_node_parent(node)`（`page_litehtml.cpp` 里 Lexbor 是不透明类型，写不了 `node->parent`） |
| `page_litehtml.cpp` | `edit_sel_anchor`（锚点字节；活动端仍用 `edit_caret`，所以"有没有选区"= 锚点非 `-1` 且不等于光标）；`edit_sel_range`（两端字节区间，自动排序）；`edit_box_metrics` / `edit_metrics` / `edit_text_w` / `edit_caret_rect` 重构成一套度量；`edit_byte_at_x`（逐码点累加宽度，取最近字符边界）；`draw_edit_selection`（铺底色 + 选段文字同色重绘）；`draw_edit_caret` 先铺选区、三个调用点不变；`edit_apply_key` 重写（`Ctrl+A` 在修饰键闸门之前、`Shift` 扩选、非 Shift 移动清选区、有选区 ←/→ 落两端、`Backspace/Delete` 删整段、插入前先删选区）；`page_text_input` 插入前删选区；`page_mouse_down` / `page_mouse_up` 做点击聚焦/失焦/click 放宽；新增 `page_mouse_drag` / `page_sel_cp` / `page_sel_text`；`host_get_sel` / `host_set_sel` 并挂到 `p->js_host`；`edit_begin` / `edit_end` 清锚点 |
| `js_dom.cpp` | `selectionStart/End` 的 getter 改走 `get_sel`、setter 收成"移光标"（`set_sel(v, v)`，已知偏差）；新增 `element.setSelectionRange(start, end)` 与 `element.select()`，注册在 `focus`/`blur` 之后；两者必须用**无 magic** 的 `JS_NewCFunction` 签名 |
| `main.c` | 加 `int mouse_left_down` 跟踪：`BUTTON_DOWN` 置位、`BUTTON_UP` 清位；`SDL_EVENT_MOUSE_MOTION` 分支里 `if (mouse_left_down && page_mouse_drag(page, mx, my)) dirty = 1;`；`--selftest-js` 加 28 条断言（指针名 `slp`，`sp` 已被占用），**每次点击前先 `page_mouse_move`**（见 §3 第 3 条） |
| `tests/select.html`（新增） | `#ti` 初值 `你好abcdef`（8 码点）；五行读数：`值 / 选区（码点）/ 光标（码点）/ input 次数 / 拖动次数`；`click` → `paint()`、`mousedown` → `nDrag++`；页尾 `ti.focus(); ti.setSelectionRange(6, 8); paint();`（注释写明"越界会夹到 8，别写 9"）；F3 = `select()`、F6 = `value='abcdef'; setSelectionRange(1,4)`、F7 = `setSelectionRange(0,2)` |

### 3. 三个真问题（都在代码里修掉了）

**① 选区底色把字盖住了。** `render_fill_rect` 是**实色覆盖、没有 alpha 混合**，铺完 `ef` 整段就没了。
修法：铺底之后用 `render_draw_text` 把选段**同色重绘**一遍（`0xFF37291F`）。排障期间发现
`draw_edit_caret` 在一次 `--dump` 里被调用**两次**（同一个 ctx），一度以为是"后一遍覆盖前一遍"，
最后定位到真正原因其实是第 ② 条——坐标算错时字根本不在蓝块下面，重绘本身从头就是有效的。

**② 光标与选区整体右偏 8 px（从第一片就带着）。** `edit_box_metrics` 把 `get_placement()` 当成**边框盒**，
又补了一遍 `border + padding`。实测 `box=(25,80,320,30)`、`border=1`、`padding=8/4`，而文字实际笔位
在 x≈25–26。改成"`get_placement()` 就是**内容盒**"——`content_x = box.x`、`content_h = box.height`、
`text_y = box.y + (content_h - fh)/2`——之后：`tests/input.html` 的光标从"文字末尾右 7 px"变成"紧贴末尾"，
`tests/select.html` 的选区块从"落在 `ef` 右边的空白"变成**正好盖住 `ef` 且字可见**（像素实证：蓝块
x=74..84，正文 ink 26..86）。这就是十张基线里 `input` 那张 DIFF（52,845 → **52,825**）的唯一原因，**属修正不是回归**。

**③ 自检里首次点击收不到 click。** `hit_node` 依赖 litehtml 的"当前悬停元素"（`get_over_element()`），
没有 MOTION 时返回 `nullptr`。真窗口里 SDL 的 MOTION 总在按键之前，所以自检里改成每次点击前先
`page_mouse_move`——**与真实事件序列一致**，不是自检特有的捷径。`tests/select.html` 的首帧读数也顺势
从 6-9 改成 **6-8**（值 8 个码点，越界会被夹到 8）。

### 4. 窗口态（PiP）取证与一条反证

- 起窗成功：窗口 `(508,138)-(1408,860)`，客户区视口原点约 `(508,158)`，页面 900×700；
- **点框左端 → 选区 0-0 / 光标 0**（点选落点 + 清选区成立）；
- **`Ctrl+A` → 选区 0-8 / 光标 8，整段浅蓝底且文字仍可见**；
- **点文字中段（落在"你好"之后）→ 光标 2**（按 x 落点成立）；
- **点框外 → 光标线消失、读数回落到值末尾（8）**（失焦成立）。
- **拖选在真窗口里验不出来**：`cu.drag` 只 warp 指针、不产生 `SDL_EVENT_MOTION`，两次尝试
  （`拖动次数` 从 1 涨到 7）选区始终 `0-0`。拖选的证据只有离屏 `--selftest-js` 里的两条
  `page_mouse_drag` 断言——与第三片的 OS 拖拽、第四片的通知区图标同属"CU 抓不到"的一类。
- 另一条反证：`cu.hotkey("shift","left")` / `("shift","end")` 会走**小键盘**路径（app 的 `kp_map`
  把 `KP_4` → `"4"` + ArrowLeft、`KP_1` → `"1"` + End），结果把 `1`、`4` 真插进输入框。误伤后重开页面取证，
  所以**窗口态 `Shift+←/End` 扩选未取证**（离屏自检覆盖了 `[4,6]` 且原文 `ef`）。

### 5. 验收（本轮实跑）

| 项 | 结果 |
| --- | --- |
| `--selftest-js` | **166 OK / 0 FAIL**（上一片 138，本片 +28）：点击聚焦并置 `activeElement`、点最左=码点 0、点右侧空白=末尾 8、点中间落在中间、`Shift+←` 两次=`[4,6]` 且原文 `ef`、不带 Shift 移动清选区且光标落左端、`Ctrl+A`=`[0,8]`、有选区打字顶掉整段、`setSelectionRange(1,4)`=`bcd`、`Backspace`/`Delete` 删整段、`select()`、拖动=`[0,8]`、拖回原处选区塌掉、点框外失焦 |
| `--selftest-ui` / `--selftest-tabs` / `--selftest-tray` | 49 / 22 / 通过（`ICO 容器 = 17542 字节`） |
| `--selftest-dirty` | 九页 `483 / 482 / 479×6 / 480`，**不一致 0** |
| 老基线 | 十张 `stage16b_chk_*.png` 与 `stage15d_chk_*`：events / js_gap / scroll_top / geometry / keyboard / focus / storage / fetch / blit **SHA 全 SAME**；`input` **DIFF**（52,845 → 52,825，即 §3 ② 的光标修正） |
| 离屏证据 | `stage16b_select.png`（**71,689**，`你好abcdef` + 浅蓝盖住 `ef` + 读数"选区 6-8 / 光标 8 / input 0 次"）、`stage16b_select_zoom.png`（3× 放大：选中的 `ef` 清晰可读、光标紧贴其后） |
| PiP 窗口态 | `stage16b_pip_2.png`（点左端：选区 0-0 / 光标 0）、`stage16b_pip_5.png`（`Ctrl+A`：选区 0-8 全蓝底）、`stage16b_pip_mid.png`（点中段：光标 2）、`stage16b_pip_blur.png`（点框外：光标线消失、读数回落 12）、`stage16b_pip_drag.png`（拖选反证：`拖动次数 7` 而选区仍 `0-0`）；复核一组 `stage16b_pip_recheck_{left,ctrla,mid2,blur}.png`（0 / 0-8 / 2 / 8） |
| 体积 | **9,998,862** 字节（9.54 MB，**63.6%**，余量 5,729,778 ≈ 5.46 MB），比第一片 +11,264；`deps\` 零新增、第三方源码零改动 |

### 6. 本片没做 / 已知取舍

- **真窗口拖选未取证**（CU 的 `cu.drag` 不发 MOTION），**窗口态 `Shift+←/End` 扩选未取证**（CU 的
  `hotkey("shift", …)` 走小键盘）；两条都只有离屏自检盖着，等哪天换一条能发 MOTION 的自动化路径再补；
- **`selectionStart/End` 的 setter 只移光标**（浏览器是"设起点后终点跟着变"，我们收成 `set_sel(v, v)`）；
  真选区请用 `setSelectionRange()`。这是有意的化简，记在 RULES 里当**已知偏差**；
- 仍是**码点口径**而非 UTF-16 码元（emoji 差 1，沿第一片的取舍）；
- 密码框圆点、多行 `<textarea>`、光标闪烁、`maxlength / readonly / disabled` 还在阶段 12 第三片的清单里，
  **本片只做了"选区 + 点选落点"这两项**；
- 没有双击选词 / 三击选段 / 选中后拖动文本 / 复制粘贴（`Ctrl+C/V` 仍未接剪贴板）。

## 阶段 17（第一片）：外链 `<script src>` + 异常 stack（2026-11-14）

### 0. 起手事实：探路 Vue 拿到的第一条死因

路线拍板「**能装别人前端项目**」之后，第一件事不是写代码，是拿一个**真实框架产物**去撞现有引擎：

- `vue@3.5.13` 的 `vue.global.prod.js` = **157,924 字节**；内联进探路页（`<script>` 直塞源码 + `createApp({...}).mount("#app")`，
  页面带 `v-for` / `:key` / `@click` / 字符串 template 编译），`--dump` 出图只有标题条；
- stderr 三行：`[js] 脚本执行出错：TypeError: not a function` → `[probe] Vue 版本 = 未定义` →
  `[probe] 挂载抛异常：cannot read property 'createApp' of undefined`；`[main] 文档高度 = 75 px`；
- 加上 stack 之后（见 §2 第 3 条）才看清：`at <anonymous> (<script>:9:15898)`，位置落在 Vue 自己的函数体里；
- 对着 `vue.runtime.global.js`（可读版）逐行找，命中 **L10437**：
  `const templateContainer = doc && doc.createElement("template")` —— **模块顶层常量**。
  这台引擎的 `document` 只有 `getElementById / querySelector / addEventListener / removeEventListener`
  与 `documentElement / body / activeElement / scrollingElement / title`，**没有 `createElement`**。

结论：**"装别人项目"的第一道门不是脚本加载，而是 DOM 核心 API**。即便把 `<script src>` 做成，
Vue 仍会在同一行死掉。所以本片只做"门轴"（脚本加载 + 诊断），把 DOM 核心 API 留给下一片。

### 1. 目标与边界

- 目标：`<script src>` 能读**本地**文件、按**文档顺序**执行、与外链/内联**共用一个全局**；
  跳过的三类（`type="module"` / `http(s)` / 读不到）各自留一条日志并汇总计数；
  JS 异常带 `stack`，为后续"逐个 API 补齐再跑"提供定位能力。
- 边界：**不做** ESM（`import` 解析、模块图、循环依赖）、**不做**网络脚本（缓存/超时/顺序/失败回退都未定）、
  **不做** `defer`/`async` 语义（当前一律同步执行，与浏览器"解析器阻塞脚本"的默认行为一致，够用）。

### 2. 实现表

| 位置 | 改动 |
|---|---|
| `src\js_dom.cpp` `script_block` | 新增 `src`（原样地址）、`module`（`type` 大小写不敏感认 `module`）；`external` 由 `src` 非空决定 |
| `src\js_dom.cpp` `collect_scripts` | 一处收集 `src` / `type`；内联仍零分配读文本（`lexbor_node_text`） |
| `src\js_dom.cpp` `script_base_dir()` | 从 `host->page_url`（`file:///C:/dir/`）剥前缀与尾斜杠 → `C:/dir`；空则相对路径解析失败（日志点明） |
| `src\js_dom.cpp` `js_run_document_scripts` | 外链走 `mini_ele_file_request(base_dir, src, …)`（与 `fetch` 同一条读取路径，不新开 IO 面）；读到字节后与内联**同一行 `JS_Eval(JS_EVAL_TYPE_GLOBAL)`**；`type="module"` / `http(s)` / 读失败三支各 `continue` 并计数 |
| `src\js_dom.cpp` `js_exception_text()` | 异常对象的 `stack` 拼进日志（`stack` 已含消息则不重复拼）；只改**日志文本**，不改执行语义 |
| `tests\script_src.html` + `tests\script_src_lib.js` | 三段脚本：外链（改 `#r1` + 设 `globalThis.__s17`）→ 内联（读该全局改 `#r2`）→ `type="module"`（只留跳过日志） |

### 3. 三个决定

1. **外链读文件复用 `fetch` 的读取路径**，不新写一个 `read_text_file`：`mini_ele_file_request` 已经处理了
   `file:///`、绝对路径、相对 `base_dir`、UTF-8、错误文本，多一个入口就多一套错误口径（R2 的"接口只有一处"）。
2. **`type="module"` 明确跳过而不是"当普通脚本硬跑"**：硬跑会在 `import` 那行抛 `SyntaxError`，
   让人以为页面自己写错了；跳过 + 一条说明，才是"能力边界"该有的报法。
3. **异常先补 `stack` 再补 API**：探路时只有 `not a function` 一句话，连"哪个对象"都不知道；
   补了 stack 才定位到 Vue 的模块顶层常量。这条对后面几百个 API 的补齐是**基础设施**，不是顺手活。

### 4. 验收（2026-11-14 实测）

| 项 | 结果 |
|---|---|
| 外链执行（同目录） | `外链 1：2 + 3 = 5` 出现在 `#r1`（`build\stage17a_script_src.png`，34,257 字节） |
| 外链执行（子目录 `lib/a.js`） | 探路页验证通过（临时页 `s1.html`，未入库） |
| 外链与内联共用一个全局 | `内联脚本读到：外链一设的全局变量` |
| 执行顺序 | 文档顺序（先外链、后内联），日志 `执行了 2 段脚本（内联 1 / 外链 1），DOM 变更 = 是` |
| 读不到的文件 | `外链脚本读取失败（missing.js）：fetch：打不开本地文件 …（错误 2）` |
| 网络地址 | `跳过网络脚本（只支持本地 <script src>）：https://…` |
| `type="module"` | `跳过 type="module" 脚本（ESM 尚未接入）：（内联）` + 末尾 `跳过 1 段脚本` 汇总 |
| 异常 stack | `TypeError: not a function` + `at <anonymous> (<script>:9:15854)` |
| `--selftest-js` | **166 OK / 0 FAIL**（本片没往自检里加断言，新能力由验收页覆盖） |
| `--selftest-ui` / `--selftest-tabs` / `--selftest-tray` | 49 / 22 / 通过（`ICO 容器 = 17542 字节`） |
| 九页 `--selftest-dirty` | 483/482/479×6/480，**全 0 不一致** |
| 十张基线 `--dump` | 与 `stage16b_chk_*` **SHA 全 SAME** |
| 体积 | 9,998,862 → **10,002,446**（+3,584，63.6%，余量 5.46 MB） |

### 5. 没做

- ESM / 网络脚本 / `defer`·`async`（见 §1 边界）；
- **DOM 核心 API**：`createElement / createTextNode / appendChild / insertBefore / removeChild / cloneNode`、
  `children / childNodes / parentNode / firstChild / nextSibling`、`innerHTML`、`querySelectorAll`、
  `classList`、`dataset`、`getBoundingClientRect / scrollIntoView`、`getComputedStyle`；
- 表单控件家族（password / textarea / checkbox / radio / select / file）——阶段 12 第三片的清单原样留着。

### 6. 下一片（M1 主体，按"能跑起来 → 能跑对"排序）

1. **DOM 核心 API 第一组（能建节点）**：`createElement / createTextNode / appendChild / insertBefore /
   removeChild / textContent（已有）/ nodeType / tagName / parentNode / childNodes / firstChild / nextSibling`；
   底层直接用 Lexbor 的 `lxb_dom_document_create_element`、`lxb_dom_node_insert_child`、
   `lxb_dom_node_remove`，改完标 `js_mark_dirty` 让既有重建链路接管（**不需要新写一套渲染树**）。
2. **属性与类名**：`classList`（add/remove/toggle/contains，落到 `class` 属性）、`dataset`（`data-*`）、
   `innerHTML`（setter 用 Lexbor 的 fragment 解析；getter 先只支持"序列化子树"）。
3. **查询与几何**：`querySelectorAll`（Lexbor 自带 CSS 选择器引擎）、`matches / closest`、
   `getBoundingClientRect`（取渲染项 `get_placement()`，与 `offset*` 同源）。
4. **验收页**：一个 **Vue 3 UMD + 手写 TodoMVC**（不引构建工具，UMD 直接 `<script src>` 进来），
   要求增 / 删 / 勾选 / 计数四件事都在离屏 `--dump` 里看得见。
5. 之后再谈 ESM（QuickJS 的 `JS_SetModuleLoaderFunc` 能接，但先把 DOM 这层补齐更有信息量）。

## 阶段 17（第二片）：DOM 核心 API + 构造器占位 + 按坐标命中（2026-11-14）

### 1. 起手事实

- 第一片收尾时探路页的结论是：Vue 3 UMD **求值阶段**就死在 `document.createElement("template")`
  （`vue.runtime.global.js` L10437 的模块顶层常量），所以第二片不是"再补几个访问器"，而是**把节点层建出来**。
- 逐行核对了 Vue runtime 的 `nodeOps`（`vue.runtime.global.prod.js` L10437-10500）真正要的 API：
  `createElement / createTextNode / createComment / insertBefore / parentNode / removeChild /
  nextSibling / previousSibling / nodeValue / textContent / templateContainer.innerHTML + .content /
  cloneNode / setAttribute / querySelector`，外加 `nodeType===1`（`normalizeContainer`）与三处裸引用
  `HTMLElement` / `SVGElement`（L2906 有 `typeof` 守卫、L4283 与 L12151 没有）。
- 引擎现有 `document` 只有 `getElementById / querySelector / addEventListener / removeEventListener`
  + `documentElement / body / activeElement / scrollingElement / title`；`element` 有属性组、事件组、
  `focus / blur / setSelectionRange / select / getContext` 与一组访问器。**一个建节点的能力都没有。**

### 2. 目标与边界

目标：**Vue 3 UMD 能挂载、按状态增删并重绘**，且增删走的是引擎自己的 DOM（不是另建一棵影子树）。

边界（本片明确不做）：ESM / 网络脚本（第一片的边界原样留着）；`createElementNS`（SVG / MathML 分支）、
`querySelectorAll`、`classList`、`dataset`、`getBoundingClientRect / scrollIntoView`、`MutationObserver`、
`CustomEvent`、`getComputedStyle`、`element.attributes`、`insertAdjacentHTML`、`outerHTML`。

### 3. 实现（全部在 `src\js_dom.cpp`，另动 `src\page_litehtml.cpp` 一处）

| 块 | 做法 |
|---|---|
| 节点工厂 | `document.createElement` → `lxb_dom_document_create_element(doc, name, len, nullptr)`（HTML 文档自动带 XHTML 命名空间，标准是 `document.createElement` 而非 NS 版本）；tag 一律转小写；`tag=="template"` 时另 `create_document_fragment` 并登记进旁表。`createTextNode / createComment` 走对应 Lexbor 函数 |
| `<template>.content` | 存在 `js_engine::fragments`（`lxb_dom_node_t* → lxb_dom_node_t*` 旁表），**片段不挂进文档树**——挂进去模板内容会被 litehtml 当正文渲染出来 |
| 插入 / 移除 | `appendChild` 与 `insertBefore` 复用同一实现：child 是 `DOCUMENT_FRAGMENT` 就逐个搬子节点（Vue 的 `insertStaticContent` 靠这条），否则 `lxb_dom_node_insert_before(ref,node)` / `insert_child(parent,node)`；`removeChild` 用 `lxb_dom_node_remove` 并**故意不 destroy** |
| 访问器 | 统一 `define_accessor` + magic 分派：`parentNode(0)/firstChild(1)/lastChild(2)/nextSibling(3)/previousSibling(4)` 走 `element_get_relation`（父是 document 时返回 null）；`childNodes(0)/children(1)` 返回**快照数组**；`nodeType`(1/2/3/4/8/9/11)、`nodeName`（元素转大写、文本 `#text`）、`nodeValue`（get 用 `lexbor_node_text`，set 用 `lxb_dom_node_text_content_set`） |
| `innerHTML` | setter：先清空目标（template 则目标是它的 content 片段，移除不销毁），`lxb_html_document_parse_fragment(doc, context_el, html, len)`，把返回 node 的子节点逐个 `append_child` 搬进目标，最后 `lxb_dom_node_destroy(fragment)`——与官方 `lxb_html_element_inner_html_set` 同款；getter 递归序列化（标签 + 属性 + 文本转义 `&<>` + 注释） |
| DOM 构造器占位 | 全局定义 `Element / HTMLElement / SVGElement / Node / Text / Comment / DocumentFragment` 为 C 函数，真判定靠 `@@hasInstance`（`Symbol.hasInstance` 原子在 quickjs.h 未导出，从运行时 `Symbol` 对象取再 `JS_ValueToAtom`）；本工程元素一律算 HTML 命名空间、`SVGElement` 恒假（让库走 HTML 分支）；Text / Comment / Fragment 按 `nodeType` 判 |
| 事件后 drain | `dispatch_event` 末尾加一次 `drain_jobs(engine, 64)`——浏览器是"每个 task 结束跑微任务"，Vue 的 `Promise.then(flushJobs)` 挂在这条上；不加就得等下一帧 |
| 命中测试（`page_litehtml.cpp`） | 原 `hit_node` 只信 `doc->get_over_element()`，而它只有真 hover（MOTION）才刷新：自动化 `Warp` 出的点击、脚本刚建的节点，命中目标全落到 `body`（`[probe] mousedown target=BODY` 的来源）。改成按坐标 `root_render()->get_element_by_point(x, y+scroll_y, x, y, nullptr)` 自己取最深元素（litehtml `on_mouse_over` 同款 API），失败再回落传入的 element |

三个连环坑（按踩到的顺序）：① 构造器必须是 `JS_CFUNC_constructor_magic`，否则 `class X extends HTMLElement`
抛 `parent class must be constructor`；② C 函数没有 `.prototype` 属性，要手动 `JS_SetPropertyStr(fn,"prototype",…)`，
否则 `parent prototype must be an object or null`；③ `dom_ctor_stub` 的签名必须带 magic 形参，否则
`JS_NewCFunction` 与 `JS_CFUNC_constructor_magic` 对不上。

两处诚实取舍：

- **移除节点只摘链不销毁**：JS 侧可能还握着同一个 `lxb_dom_node_t*` 的包装，销毁会让指针悬空；代价是反复增删的节点内存留到关页面（注释已写在代码里）。
- **`<template>.content` 用旁表**：见上表，不挂树。

### 4. 验收

| 验收项 | 结果 |
|---|---|
| Vue 版本（`tests\dom_core.html` 离屏） | `[dom_core] 版本 = 3.5.13`（**Vue 3.5.13 UMD 求值 + 挂载成功**） |
| 纯 DOM API 读数 | `子节点 5｜innerHTML 59→16｜template 1`（createElement / createTextNode / createComment / cloneNode / insertBefore / innerHTML 往返 / `template.content` 全过） |
| 状态驱动 patch | `Vue patch 后 6 个 <li>：?/乙/丙/丁/戊/?`——删「甲」、追加「丁」「戊」都落了地（两端 `?` 是 Vue 的锚点节点） |
| 离屏出图 | `build\stage17b_dom_core.png`（**51,349**，900×780，文档高 340 px） |
| 第一片复跑 | `build\stage17b_script_src.png`（**34,257**，逐字节未变） |
| 窗口态 | `stage17b_win_a.png`（4 条、还没点过、340 px）→ `win_b.png`（连点两次「加一项」：6 条、已点 2 次、378 px）→ `win_c.png`（7 条、已点 3 次、397 px）→ `win_d.png`（「删最后一项」：6 条、已点 4 次、378 px） |
| 命中测试旁证 | `stage17b_probe_1.png`（`探针就绪，按钮 = BUTTON#b`）→ `stage17b_probe_2.png`（`mousedown/mouseup/click target=BUTTON#b`、`DOM 重建 #1: 变化 1`、`重绘 #2 14,94 592x17（脏区）`） |
| `--selftest-js` | **166 OK / 0 FAIL**（本片没往自检里加断言，新能力由验收页覆盖） |
| `--selftest-ui` / `--selftest-tabs` / `--selftest-tray` | 49 / 22 / 通过（`ICO 容器 = 17542 字节`） |
| 九页 `--selftest-dirty` | 483/482/479×6/480，**全 0 不一致** |
| 十张基线 `--dump` | 与 `stage16b_chk_*` **SHA 全 SAME**（57739/80299/76722/80347/70762/68339/52825/67498/70223/70899） |
| 体积 | 10,002,446 → **10,019,342**（+16,896，63.7%，余量 5,709,298 ≈ 5.44 MB） |

### 5. 没做

- `createElementNS`（SVG / MathML 真分支；本片 `SVGElement` 只当占位且恒假）；
- `querySelectorAll`、`matches / closest`、`classList`、`dataset`、`element.attributes`、`outerHTML`、`insertAdjacentHTML`；
- `getBoundingClientRect / scrollIntoView`、`getComputedStyle`、`MutationObserver`、`CustomEvent`、`queueMicrotask`；
- ESM / 网络脚本 / `defer`·`async`（第一片的边界原样留着）；
- **命中粒度**：小尺寸行内元素（例如 `<li>删</li>` 里的行内 `<button>`）本次没做专项验证——两次点击都点偏了几像素，
  既不能证明"行内能点中"，也不能证明"行内点不中"，所以验收改用块级按钮；这一条留到下一片和 `getBoundingClientRect` 一起做。

### 6. 下一片（M2 起手，按"能跑起来 → 能跑对"排序）

1. **查询与几何**：`querySelectorAll`（Lexbor 自带 CSS 选择器引擎）、`matches / closest`、
   `getBoundingClientRect`（取渲染项 `get_placement()`，与 `offset*` 同源）、`scrollIntoView`。
2. **属性家族**：`classList`（add/remove/toggle/contains → 落 `class` 属性）、`dataset`（`data-*`）、
   `element.attributes`、`outerHTML`、`insertAdjacentHTML`。
3. **异步与观察者**：`queueMicrotask`、`MutationObserver`（可以先只报"子树变了"，不做 record 精确化）、`CustomEvent`。
4. **ESM**：QuickJS 的 `JS_SetModuleLoaderFunc` 能接，先只支持本地相对路径 + 静态 `import`。
5. **验收页**：从 `dom_core.html` 升级成"Vue + 列表增删改查 + 条件渲染 + 事件修饰符"的一页，再加一页
   **真实项目片段**（例如某个后台页的表格 + 分页），用来暴露 `classList`/`dataset`/`getBoundingClientRect` 这类缺口。

## 阶段 17（第三片）：ESM（`type="module"` + 静态 `import`）（2026-11-14）

### 1. 起手事实

- 用户问"UMD 是什么"之后给的口径是 **"按照兼容性最好的实现"**：不要只走 IIFE / global 这条最省事的通道。
  于是"兼容性最好"被落成三条通道：**classic `<script>`（当场执行）/ `<script type="module">`（deferred + 静态 import）/
 UMD·CJS 产物落全局**。CJS 的 `require` 不做——浏览器里本来就没有它，产物也是 bundler 改写的，不是运行时读的。
- 顺手纠正一处文档口径：**Vue 3 没有真正的 UMD 产物**，`vue.global.prod.js` 是 IIFE + global 挂载（Vue 2 才有标准 UMD）。
  第二片写的"UMD"已按这个说法改口，能力不变（IIFE 那支本来就是靠全局对象进来的）。
- QuickJS 的模块接口早已就位：`JS_SetModuleLoaderFunc(rt, normalize, loader, opaque)`（`quickjs.h` L1254）、
  `JSModuleNormalizeFunc` / `JSModuleLoaderFunc` 的签名在 L1203 / L1211，官方实现见 `quickjs-libc.c` L886-952。

### 2. 目标与边界

目标：**首个"现代项目"的第三方库换成 ESM 版也能挂载**（Vue 3.5.13 的 bundled ESM 当最小证据），
并且 `classic` 与 `module` 的执行顺序和浏览器一致。

边界（本片明确不做）：网络模块（http/https 的 `import`）、动态 `import()`、`import map`（裸模块名）、
JSON / 文本 import attributes、顶层 `await`、CJS `require`。

### 3. 实现（全部在 `src\js_dom.cpp`，没动页面层）

| 块 | 做法 |
|---|---|
| 路径工具 | `path_forward / path_normalize / path_dirname / path_resolve`：纯字符串，折叠 `.`/`..`/重复斜杠，认盘符与 `file:///`；`spec_is_url` / `spec_is_bare` 判 specifier 种类 |
| 模块名约定 | **模块名 = 绝对路径（正斜杠）**，例如 `C:/…/tests/vendor/vue.esm-browser.prod.js`。QuickJS 拿它当模块缓存的键，绝对路径天然唯一，不需要额外状态 |
| normalize | `mini_ele_module_normalize`：裸模块名、网络 specifier 各抛一条中文 `ReferenceError`（"没有 import map" / "只读本地文件"）；其余以**引用方模块所在目录**为基准解析，`js_malloc` 返回 |
| loader | `mini_ele_module_load`：`mini_ele_file_request("", abspath, …)` 读字节（绝对路径可用）→ `JS_Eval(…, JS_EVAL_TYPE_MODULE \| JS_EVAL_FLAG_COMPILE_ONLY)` → `JS_VALUE_GET_PTR` → `JS_FreeValue` 丢句柄；与 `quickjs-libc.c` 的 `js_module_load` 同款流程 |
| 注册 | `js_engine_create` 在 `JS_NewRuntime/JS_NewContext` 成功后立刻 `JS_SetModuleLoaderFunc(engine->rt, …, engine)`，opaque 传引擎（normalize 要用页面目录） |
| 两趟执行 | `js_run_document_scripts` 先收集、再按 `classic` / `modules` 两组各跑一趟：classic 按文档顺序**当场**跑，module 全部排在其后（deferred），组内仍按文档顺序。每趟内联与外链混排。模块用 `JS_EVAL_TYPE_MODULE`，外链模块名 = `path_resolve(base_dir, src)`，内联模块名 = `base_dir + "/<inline-module-N>"` |
| 页面目录 | `script_base_dir` 里加一步：相对目录（CLI 传 `..\tests\x.html` 时就是相对的）用 `_fullpath` 折成绝对路径，再统一正斜杠。**不改页面层算 base_dir 的口径**（R2：身份只在一处定义） |
| 日志 | 汇总行改 `执行了 N 段脚本（classic a / module b，其中外链 c）`；跳过行改 `（网络地址 / 读取失败）`；异常按 `script.module ? "模块" : "脚本"` 前缀区分 |

两个编译期问题（都是"命名空间 / 手误"级别，记在这里免得再撞）：① `script_base_dir` 的前向声明落进匿名命名空间后，
与真实定义（`mini_elem` 作用域）构成重载歧义 → 把**定义本身**上移到匿名命名空间内（原处删掉），一处解决；
② 改循环体时误写 `std::std::string`。

### 4. 验收

| 验收项 | 结果 |
|---|---|
| ESM 求值 + 挂载 | `[esm] module 脚本开始（classic 的全局 = 经典脚本先跑）`——classic 先跑、module 后跑，顺序与浏览器一致 |
| 静态 import | `[esm] sum(2,3) = 5｜tag = esm_lib.js｜deep = 42`（`deep` 来自 `esm_lib2.js`，即 `export … from` 又把 import 往下走了一层） |
| 状态驱动 patch | `[esm] patch 后 li 数 = 3`（`vm.items.push('三')` + `nextTick` 后从 DOM 的 `innerHTML` 数 `<li>`，3 项落地） |
| 汇总行 | `执行了 2 段脚本（classic 1 / module 1，其中外链 0），DOM 变更 = 是` |
| 失败路径（`tests\esm_fail.html`） | 裸模块名 → `ReferenceError: 裸模块名「vue」暂不支持（没有 import map）：请写成 ./xxx.js 或绝对路径`；缺文件 → `模块读取失败（C:/…/tests/vendor/nope.js）：fetch：打不开本地文件 …（错误 2）`；网络模块 → `网络模块暂不支持（只读本地文件）：https://…`；末尾 classic 照常执行（`执行了 4 段脚本（classic 1 / module 3）`） |
| 离屏出图 | `build\stage17c_esm.png`（**35,171**，900×520，文档 223 px）、`build\stage17c_esm_fail.png`（**36,723**，900×300） |
| 窗口态 | `build\stage17c_win_esm.png`（620×420，标题栏 `阶段17 第三片：ESM 模块（classic 先跑 / module 后跑）`、顶栏 `620 x 420 文档 223 px 滚动 0 px`，画面与离屏一致，控制台同一串日志） |
| 前两片复跑 | `stage17c_dom_core.png` 与 `stage17b_dom_core.png` **同 SHA**（51,349）；`stage17c_script_src.png` 与 `stage17a/b_script_src.png` **同 SHA**（34,257） |
| `--selftest-js` | **166 OK / 0 FAIL** |
| `--selftest-ui` / `--selftest-tabs` / `--selftest-tray` | 49 / 22 / 通过（`ICO 容器 = 17542 字节`） |
| 九页 `--selftest-dirty` | 483/482/479×6/480，**全 0 不一致** |
| 十张基线 `--dump` | 与 `stage16b_chk_*` **SHA 全 SAME**（57739/80299/76722/80347/70762/68339/52825/67498/70223/70899） |
| 体积 | 10,019,342 → **10,029,070**（+9,728，63.8%，余量 5,699,570 ≈ 5.44 MB） |

### 5. 没做

- 网络模块（`import "https://…"`）：明确拒绝并报错。要做得先定缓存、超时、失败回退，另立一片；
- 动态 `import()`：没有返回值语义、没有 `import()` 的 Promise 就位，也影响不到主流构建产物（它们打到静态 import 上）；
- `import map`：裸模块名（`import "vue"`）直接报错。真接需要 `<script type="importmap">` 的解析与优先级，属于"再一层规范"；
- JSON / 文本 import attributes、顶层 `await`、CJS `require`；
- 模块的 **deferred 时点**只做到"排在 classic 之后"，没有做"等 DOMContentLoaded / 等所有依赖加载完"的更细时序（本工程脚本执行发生在文档解析完、render 之前，实际差异不可见）；
- `import.meta`（`quickjs.h` 有 `JS_GetImportMeta`，本片没用；Vue 的 prod ESM 产物里 0 处 `import.meta`，暂无需求）。

### 6. 下一片

1. **查询与几何**（第二片欠的账，优先级最高）：`querySelectorAll`（Lexbor 自带选择器引擎）、
   `matches / closest`、`getBoundingClientRect`（取渲染项 `get_placement()`）、`scrollIntoView`；
   顺带把"行内小按钮能否命中"补证。
2. **属性家族**：`classList`（add/remove/toggle/contains → 落 `class` 属性）、`dataset`、`element.attributes`、
   `outerHTML`、`insertAdjacentHTML`。
3. **异步与观察者**：`queueMicrotask`、`MutationObserver`、`CustomEvent`。
4. **验收页**：一页真的现代项目片段（Vue + 条件渲染 + 列表增删 + 事件修饰符 + `classList` 切换），
   用来暴露"库能挂，但组件库的边角 API 还缺"的真实边界。

## 阶段 17（第四片）：查询与几何（`querySelectorAll` / `matches` / `closest` / `getBoundingClientRect` / `scrollIntoView`）（2026-11-14）

### 1. 起手事实

- 第二片欠的两笔账一起还：**查询**（原来 `document.querySelector` 只认 `#id` / `.class` / `tag`，
  遇到空格、`>`、`[` 直接往 stderr 打一行就返回 null）和**几何**（只有 `offsetWidth` 那一组，没有 `getBoundingClientRect`）。
- 第三笔：第二片遗留的"**行内小尺寸元素能否命中**"——`<li>` 里的行内 `<button>` 两次点击都点偏 8~15 px，
  既没证明能点中也没证明点不中，当时改用块级按钮取证。这一片一并补掉。
- 关键发现：**Lexbor 自带完整 CSS 选择器引擎，而且已经编进现有的 `liblexbor_static.a`**。
  `nm` 查到 `lxb_css_parser_init`、`lxb_css_selectors_create/parse`、`lxb_selectors_find`、`lxb_selectors_match_node`
  全部是 `T`（已定义）。所以这一片**零新依赖、零第三方源码改动**，直接拿到浏览器级选择器。

### 2. 目标与边界

目标：库里真会用的那几支查询 API 有据可依（组合符、属性、伪类都能认），几何能给出视口坐标，
`scrollIntoView` 能把元素滚进视口。

边界（本片不做）：`elementFromPoint` / `elementsFromPoint`、`offsetParent`、`getClientRects()`（多矩形外接框的逐框列表）、
容器的 `scrollIntoView`（只做页面级滚动）、`scrollTo/scrollBy/scrollX/scrollY` 这几个 window 方法、
`window.matchMedia`、`ResizeObserver/IntersectionObserver`。

### 3. 实现（全部在 `src\js_dom.cpp`，没动页面层）

| 块 | 做法 |
|---|---|
| 两个对象别混用 | CSS 解析状态是 `parser->selectors`（`lxb_css_selectors_t*`），**匹配**引擎是 `lxb_selectors_t*`，两者不是同一个类型，混了编译期就报 `cannot convert`。引擎上挂两个 `void*`：`css_parser`、`css_matcher`，都懒建 |
| 释放顺序 | `lxb_css_parser_selectors_destroy(parser)` 必须在 `lxb_css_parser_destroy(parser, true)` **之前**——后者不碰选择器模块；`lxb_selectors_destroy(matcher, true)` 单独放 |
| 选择器列表的释放 | 用 `lxb_css_selector_list_destroy(list)`（节点还给 `parser->memory` 的池子，池子留着复用）。**不能用** `lxb_css_selector_list_destroy_memory`：它 `lxb_css_memory_destroy(list->memory, true)` 会把 parser 记着的那块池子一起销毁，`parser->memory` 立刻悬空，下一次查询就踩野指针 |
| `querySelectorAll` | `css_find(engine, root, selector, stop_after)`：`lxb_css_selectors_parse` → `lxb_selectors_find`（默认不含 root，这与 `element.querySelectorAll` 的语义天然对上）→ 结果转成 JS **数组**（快照语义，与 `childNodes` 一致） |
| `querySelector` | 同一个函数，`stop_after = 1`，回调收够一个返回 `LXB_STATUS_STOP` 让引擎收手 |
| `matches` / `closest` | `lxb_selectors_match_node` 只判一个节点；`closest` 从自己沿 `parent` 往上走，走到 `#document` 停 |
| 文档侧 | `document.querySelectorAll`、`getElementsByClassName`（空格分隔 → `.a.b`，即"同时含这两个类"）、`getElementsByTagName`（`*` 也能走） |
| 几何 | 新增 `metric_of(node, which)` 当**唯一出口**：文档滚动元素按视口 + `scroll_max` 算，普通元素问宿主 `elem_metric`；`clientWidth` 那一组访问器与 `getBoundingClientRect` 都改走它，免得两处各算一遍 |
| `getBoundingClientRect` | 视口坐标 = `offsetLeft/offsetTop` − 页面 `scroll_y`；字段给齐 `x/y/left/top/width/height/right/bottom` |
| `scrollIntoView` | 默认顶对齐，传 `true` 垂直居中；落地为 `host->set_scroll_y`，`<0` 夹到 0 |

两个编译期问题：① `lxb_selectors_find` 的第一个形参要的是 `lxb_selectors_t*`，我一开始把 `parser->selectors` 递了进去，
四处的 `cannot convert` 全指向这一处认知错误；② `is_document_scroller` 定义在焦点那一节（更后面），
本片新代码在它之前用到了它，得先补一条**不加 `static`** 的前向声明（加了反而和后面的定义冲突）。

### 4. 验收

| 验收项 | 结果 |
|---|---|
| 选择器断言（`tests\query_geometry.html`） | **17 项全过**：`li`=3、`#list > li.item`=3、`.item, .tag` 分组=4、`div[data-k="v"]`=1、`ul li:nth-child(2)`=1、`#list li:last-child`=1、`section .inner span`=1、`li + li`=2、`element.querySelectorAll('.mini')`=3、`element.querySelector('li')` 不含根、`matches` 真/假各一、`closest('section')` / `closest('.inner, .nope')`、老口径 `#id` / `.class` / `tag` 仍认 |
| 几何断言 | 共 **24 项断言 0 失败**。`pick rect: left=24 top=262 w=852 h=13 right=876 bottom=275`；页面滚 200 后 `rect.top = 62`（`offsetTop` 仍 262，减得干净） |
| `scrollIntoView` | `scrollTop 200 -> 285`：目标位置其实是 `#go.offsetTop = 304`，被 `scroll_max` 夹到了 285（文档高 − 视口），说明夹取也在起作用，不是没滚到位 |
| 失败路径 | `::: ` / `>>>` 各打一条 `[js] 选择器解析失败：…` 并返回空数组 / null；`.nope` 返回空数组 |
| 容器滚动 | 子元素 `rect.top` 107 → 47（**-60，与浏览器一致**）；但 `offsetTop` 392 → 332 也跟着变了——本工程的 `offsetTop` 是"当前视觉位置"，不是浏览器那种"布局位置"。这不是 bug，是口径差异：rect 反而因此是对的 |
| 行内小按钮命中（补第二片的账） | `tests\inline_hit.html` 带一块 `#ff00ff` 校准块（页面 `left=10 top=59` → 截图 `620,415`，`dx=610 dy=356`，不靠窗口矩形估算）。点击页面 `(68,103)` 命中 **#1**、`(64,120.5)` 命中 **#2**，日志 `[hit] 行内小按钮 #1/#2 被点中`。**行内小按钮能命中** |
| 顺带量到的一处偏差 | 同一个行内按钮 `rect` 报 `left=60 w=8 h=11`，而点击落在 `x=68`（rect 右界之外 1 px）**仍然命中** → 行内元素的 rect **比真实框窄**（按首个布局盒报）。命中走的是布局树，所以点击准；但"拿 rect 当可视框用"的调用方会偏。记在这里，暂不改 |
| 离屏出图 | `build\stage17d_query_geo.png`（**63,636**，900×700：三块读数 + 被查的树 + 容器滚动区）、`build\stage17d_inline_hit_off.png`（**18,355**，700×320） |
| 窗口态 | `build\stage17d_win_hit_0/1/2.png`（700×320，标题栏 `阶段17 第四片：行内小按钮命中探针`、顶栏 `700 x 320 文档 199 px 滚动 0 px`），`build\qg_click.log` 里三条 `[hit]` |
| 前三片复跑 | `stage17d_dom_core.png` 51,349 / `stage17d_script_src.png` 34,257 / `stage17d_esm.png` 35,171，**与 `stage17c_*` 同 SHA** |
| `--selftest-js` | **166 OK / 0 FAIL**（未变） |
| `--selftest-ui` / `--selftest-tabs` / `--selftest-tray` | 49 / 22 / 通过（`ICO 容器 = 17542 字节`） |
| 十页 `--selftest-dirty` | 483 / 482 / 479×7 / 480，**全 0 不一致** |
| 十张基线 `--dump` | 与 `stage16b_chk_*` **SHA 全 SAME**（57739/80299/76722/80347/70762/68339/52825/67498/70223/70899） |
| 体积 | 10,029,070 → **10,283,022**（**+253,952**，65.4%，余量 5,445,618 ≈ 5.19 MB） |

### 5. 体积这笔账（要说清楚）

`+253,952` 是这一片最扎眼的一项，占 15 MB 硬线的 1.7 个百分点。买来的是**浏览器级选择器**：
CSS 语法 tokenizer + 选择器解析状态机 + 匹配引擎（含 `:nth-child` / `:not` / 属性 / 组合符）。
自己写一套"只够用"的选择器大约能省 200 KB，但边界错法会以"某个组件悄悄选不到元素"的形式散在页面里，
排查成本远高于这 200 KB；而且 Lexbor 已经在链接里（HTML 解析用它），再加的只是它自己的 `css/*` 与 `selectors/*` 目标码。
现状 10.28 MB / 15 MB（65.4%），余量 5.19 MB，仍够后面几片（属性家族、异步与观察者）用。

### 6. 没做

- `elementFromPoint` / `elementsFromPoint`：页面层有 `get_element_by_point`，但没有对 JS 暴露成"给坐标取节点"的钩子，另立一片；
- `offsetParent`、`getClientRects()`（返回逐框列表；本片的 rect 是"首个布局盒"，行内元素会窄，见上表）；
- 容器的 `scrollIntoView`（`scrollIntoView` 只滚页面；容器内滚动仍要靠 `scrollTop` 赋值）；
- `window.scrollTo / scrollBy / scrollX / scrollY`：本片没加，验收页用的是 `document.documentElement.scrollTop`；
- `querySelectorAll` 返回的是**数组**而不是 `NodeList`：`length` / 下标 / `forEach` 都在，缺 `item()` 与 `NodeList.prototype`；
- 选择器里的 `:hover` / `:focus` / `:checked` 这类**动态伪类**：Lexbor 的匹配引擎按静态树判，不会跟随交互状态；
- 属性选择器大小写、`namespace|tag` 这类冷门语法未逐条验。

### 7. 下一片

1. **属性家族**：`classList`（add/remove/toggle/contains → 落 `class` 属性）、`dataset`、`element.attributes`、
   `outerHTML`、`insertAdjacentHTML`。
2. **异步与观察者**：`queueMicrotask`、`MutationObserver`、`CustomEvent`。
3. **`elementFromPoint` + `window.scrollTo/scrollX/scrollY`**（把几何这一族补齐，顺带把"行内 rect 偏窄"改成多框外接）。
4. **验收页**：一页真的现代项目片段（Vue + 条件渲染 + 列表增删 + 事件修饰符 + `classList` 切换）。

## 阶段 17（第五片）：属性家族（`classList` / `dataset` / `attributes` / `outerHTML` / `insertAdjacentHTML`）（2026-11-14）

### 1. 起手事实

- 第四片"下一片"里排第一的就是它：组件库（Element Plus / Ant Design Vue / 各类 UI 库）除了查询，
  第二高频的写法就是属性操作——`classList.toggle('is-active')`、`dataset.xxx`、`el.outerHTML`、
  `container.insertAdjacentHTML('beforeend', ...)`。这一片全落在 `src\js_dom.cpp`，页面层一行没动。
- 顺手挖出一个**从阶段8 就在、一直没被撞到**的旧 bug：`set_attr_string` 用"读出来的值等于要写的值"
  判"没变化"，而"读不到"和"读到空串"返回值都是 `""` → `setAttribute('hidden', '')`、
  `toggleAttribute('hidden')` **根本加不上属性**。验收页 A11 撞出来的。
- 又挖出一个更硬的：`outerHTML = ...` 写进页面直接**卡死**（进程 CPU 64 s 不退出、无 png）。
  根因不是本工程的循环写错，是对 Lexbor 的插入 API 语义理解错了，见第 5 节。

### 2. 目标与边界

目标：组件库里"改属性/改类/改数据集/换整段 HTML"这几组调用有据可依，且**行为是活的**
（绕开 classList 直接改 `className`、绕开 dataset 直接改 `data-*`，两边必须立刻互相看见）。

边界（本片不做）：`insertAdjacentElement`、`attributes` 的 NamedNodeMap 全套
（`getNamedItem` / `setNamedItem` / `item()` 的原型方法）、`classList` 的 `entries/keys/values/forEach`、
`dataset` 写 `data-foo` 这种带前缀的键的拦截、`<template>` 的 `outerHTML` 序列化口径的逐条验收。

### 3. 实现（全部在 `src\js_dom.cpp`）

| 块 | 做法 |
|---|---|
| `has_attr` | 用 `lxb_dom_element_attr_by_name` 判"在不在"，把"有但值是空串"和"根本没有"彻底分开；`getAttribute` / `hasAttribute` / `setAttribute` / `toggleAttribute` 全改走它 |
| `set_attr_string` | 判"值没变"改成 `has_attr(...) && get_attr_string(...) == value`——先问在不在，再比值 |
| `classList` | 独立 JS 类 `g_classlist_class`（`DOMTokenList`）：`length` / `value` / `toString` / `item` / `add` / `remove` / `toggle`（含 force）/ `replace` / `contains`。**每次读写都当场拆/拼 `class` 属性**，不留 token 缓存——页面 `el.className = ...` 改的必须马上看得见 |
| `dataset` | `JS_NewProxy` + 一个 handler，traps 用 magic 区分 `get` / `set` / `has` / `deleteProperty` / `ownKeys` / `getOwnPropertyDescriptor`；`func_data[0]` 带元素对象（`JS_NewCFunctionData2` 内部会 `js_dup` 复制，外面可以自由释放）。键名驼峰 ↔ `data-kebab` 双向转换 |
| `element.attributes` | 返回**快照数组**：每项 `{name, nodeName, localName, value, specified}`；与 `getAttributeNames()` 同源 |
| `outerHTML` 读 | 重构出 `serialize_element()`：void 元素不写尾标签、属性值转义 `& " < >`、`<template>` 序列化它的 content 子节点 |
| `outerHTML` 写 | 解析片段 → 逐个插在自己前面 → 摘掉自己（见第 5 节） |
| `insertAdjacentHTML` | 四个位置 `beforebegin` / `afterbegin` / `beforeend` / `afterend`；非法位置先返回，不留半截插入；`beforebegin` / `afterend` 的解析上下文取**父元素**（片段语法环境要跟父级一致） |
| `insertAdjacentText` | 同一套位置规则，插文本节点 |

两处编译期错误：`cl_to_string` 与 `element_get_attribute_names` 我按带 magic 的签名写了，却用
`JS_NewCFunction` 注册 → `invalid conversion from 'JSValue(*)(...,int)' to 'JSValue(*)(...)'`。
这两个函数本来就不需要 magic，改成标准 `JSCFunction` 签名即可（带 magic 的必须走
`JS_NewCFunctionMagic` + `JS_CFUNC_generic_magic`）。

### 4. 验收

| 验收项 | 结果 |
|---|---|
| `tests\attrs.html` 断言 | **48 项全过 / 0 失败**：A 组属性存在性 13 项、B+C 组 classList / dataset 20 项（累计 33）、D+E+F 组 outerHTML / insertAdjacent 15 项（累计 48） |
| 属性存在性 | `data-e=""` 读成 `""` 而不是 `null`；`nope` 读成 `null`；`hasAttribute('data-e')` 真、`hasAttribute('nope')` 假；`title=""` 读成 `""`；`attributes.length = 6` 且 `getAttributeNames()` 个数一致；`toggleAttribute('hidden')` 加上返 `true`、`toggleAttribute('hidden', false)` 去掉返 `false` |
| classList（活视图） | `length=2` / `item(0)='a'` / `add('c','d')` → 4 / `remove('b')` → 3 / `toggle('a')` 返 `false` / `toggle('a', true)` 返 `true` / `replace('c','cc')` 返 `true` / `value` 与 `className` 一致 / 写 `classList.value='p q'` 落到 `className` / **改完 `className='r s'` 后 `classList.contains('r')` 立刻为真、`length=2`** |
| dataset（Proxy） | `k='v'`、`num='7'`、裸 `data-flag` 读成 `""`；写 `dataset.fooBar='hello'` 落到 `data-foo-bar`；`'fooBar' in dataset` 真；`Object.keys()` 只数 `data-*`（4 个）；`delete` 之后属性真的没了 |
| outerHTML 读 | `<div ...></div>` 首尾对；带 `data-k="v"`；`title='a"b&c'` 序列化成 `a&quot;b&amp;c`；行内元素 `mid.outerHTML === '<span id="mid">中</span>'` |
| outerHTML 写 | `holder.outerHTML = '<p id="holderNew">新</p>'` → 新元素在、旧元素没了、内容 `"新"` |
| insertAdjacent | `beforebegin` 的新节点 `nextSibling` 正好是宿主；`afterbegin` 成为 `firstChild`；`beforeend` 成为 `lastChild`；`afterend` 的宿主 `nextSibling` 正好是它；`childNodes` 3 → 5；`insertAdjacentText` 再 +1 且进了 `textContent`；位置写 `nope` 时**不插、不炸** |
| 离屏出图 | `build\stage17e_attrs.png`（**46,996**，900×700，文档 436 px：三块读数 + 被改的元素 + `前/头宿主中尾尾/后` + 替换出来的 `新`） |
| 前四片复跑 | `stage17e_dom_core.png` 51,349 / `stage17e_script_src.png` 34,257 / `stage17e_esm.png` 35,171 / `stage17e_query_geo.png` 63,636，**与 `stage17b/17a/17c/17d` 同 SHA** |
| `--selftest-js` | **166 OK / 0 FAIL**（未变） |
| `--selftest-ui` / `--selftest-tabs` / `--selftest-tray` | 49 / 22 / 通过（`ICO 容器 = 17542 字节`） |
| 十页 `--selftest-dirty` | 483 / 482 / 479×7 / 480，**全 0 不一致** |
| 十张基线 `--dump` | 与 `stage16b_chk_*` **SHA 全 SAME**（57739/80299/76722/80347/70762/68339/52825/67498/70223/70899） |
| 体积 | 10,283,022 → **10,305,038**（**+22,016**，65.5%，余量 5,423,602 ≈ 5.17 MB） |

### 5. 那条死循环：Lexbor 的两层插入 API（本片最大的坑）

**症状**：`old.outerHTML = '<p id="new">新</p>'` 之后进程 CPU 一路烧到 64 s 不退出、没有 png；
加临时打印后看到 `insert 1..N: child=` 后面永远是**同一个指针**——`while(fragment->first_child)
lxb_dom_node_insert_before(node, fragment->first_child)` 永远退不出去。

**根因有两层，都是我对 Lexbor 的假设错了**：

1. `lxb_dom_node_insert_before(to, node)` / `lxb_dom_node_insert_child(to, node)` 是**裸链接**：
   只改 `prev/next/parent` 指针，**不负责把 node 从原来的父节点上摘下来**（`dom\interfaces\node.c:405`、
   `:424`）。所以 `fragment->first_child` 一直还指着刚搬走的那个节点。
   会"先摘再插"的是另一层：`lxb_dom_node_insert(parent, node, child, suppress)`（`pre_insert` 系列，
   内部先 `lxb_dom_node_adopt`），`append_child` / `replace_child` 走的都是它。
2. `lxb_html_document_parse_fragment(...)` 返回的**不是 DocumentFragment**，而是"上下文元素"
   （`type = ELEMENT`，解析出来的孩子挂在它下面）。Lexbor 自己的 `inner_html_set` 就是
   `while(node->first_child) { remove(child); insert_child(root, child); }` 再 `destroy(node)` 的写法。
   拿它当 fragment 递给 `lxb_dom_node_insert`，会把**这一个包装元素**整个插进树里。

**修法**（本片落地）：

- 新增 `dom_insert(parent, node, ref)` = `lxb_dom_node_insert(parent, node, ref, false)`，全工程搬节点统一走它；
- 新增 `dom_move_children(container, parent, ref)`：一次搬一个，**搬完检查 `container->first_child` 有没有变**，
  没变就立刻停（防"插失败还死等"这类二次事故）；
- `element_set_outer_html` 改用 `dom_move_children`（原来是裸循环）；
- `insert_adjacent` 四个位置全部改走 `dom_move_children`，`beforebegin` 传 `(节点父, ref=节点)`、
  `afterbegin` 传 `(节点自, ref=first_child)`、`beforeend` 传 `(节点自, null)`、`afterend` 传 `(父, ref=next)`；
- 顺带把 `insertBefore` / `replaceChild` 也改成走 `dom_insert`：原来的裸链接语义下，
  `a.insertBefore(b, ref)` 会**留下旧链**（b 同时挂在两个地方），Vue 的 patch 移动节点迟早踩到。

### 6. 没做 / 已知边界

- `attributes` 是**快照数组**而不是 NamedNodeMap：没有 `getNamedItem` / `setNamedItem` / `removeNamedItem`；
- `classList` 每次访问都新建对象（身份不稳定：`el.classList === el.classList` 为假），未做缓存；
- `classList.add` 不校验 token 合法性（浏览器会抛 `InvalidCharacterError` 的那几种字符，这里照收）；
- `dataset` 允许直接写 `data-foo` 形式的键（会同时出现 `data-data-foo` 之类的怪键，浏览器也拦，这里不拦）；
- `insertAdjacentElement` 未做；`<template>` 的 `outerHTML` 序列化口径没有逐条验收；
- `outerHTML` 改写无父元素时的退化路径（拿自己当上下文解析）只做了"不炸"，没有严格语义；
- `classList` 的 `entries / keys / values / forEach` 未做。

### 7. 体积与下一片

`+22,016`（0.14 个百分点），几乎全部是 JS 侧包装（Proxy handler、DOMTokenList 类、序列化器），
没有引入任何第三方代码——R1 依旧是"第三方源码零改动"。现状 10,305,038 / 15,728,640（65.5%），余量 5.17 MB。

下一片（阶段17 第六片）候选：

1. **异步与观察者**：`queueMicrotask`、`MutationObserver`（借现有的 dirty 标记点做回调队列）、`CustomEvent`；
2. **`elementFromPoint` + `window.scrollTo/scrollX/scrollY`**（把几何这一族补齐，顺带把"行内 rect 偏窄"改成多框外接）；
3. **`attributes` 补成 NamedNodeMap**（`getNamedItem` 一族 + `length/item` 已有的快照语义改成活视图）；
4. **`insertAdjacentElement` 与 `<template>` 序列化口径**（小口，随手就能补）。

## 阶段 17（第六片）：异步与观察者（`queueMicrotask` / `MutationObserver` / `CustomEvent`）（2026-11-15）

### 1. 起手事实

- 上一片"下一片候选"排第一的就是它。理由很直接：组件库（Vue 3、Element Plus、Pinia）的派发链
  **不只有同步 `dispatchEvent`**——Vue 的 `nextTick` 默认走 `Promise.then`，DOM patch 之后靠微任务收尾；
  观察者则决定了"第三方库自己接管 DOM 变更"这条通道能不能通（很多组件在 `MutationObserver` 上做
  自适应尺寸、做 v-show 的可见性兜底）。
- 勘察结论（动手前已核实）：`drain_jobs(engine, budget)`（`JS_ExecutePendingJob` 循环）是全工程**唯一**
  跑 QuickJS pending job 的出口，原来只在"脚本执行完 / `dispatch_event` 末尾 / `js_tick` 末尾"各调一次；
  `add_listener` / `remove_listener` 按 Lexbor 节点存 `{type, fn}`、只按 type 字符串匹配；
  `dispatch_event` 是手工 `JS_NewObject` 造事件 + 沿 `node->parent` 冒泡，末尾自己 drain。
- 全部改动仍只在 `src\js_dom.cpp` 一个文件里，**R1 未破**（第三方源码零改动），也没有新依赖。

### 2. 目标与边界

目标：三个东西同时成立且**互相咬合**——① `queueMicrotask` 排的函数与 `Promise.then` 属于同一个检查点，
② `MutationObserver` 的回调在检查点里跑、拿到的是**真记录**（`addedNodes` / `removedNodes` / `attributeName` /
`oldValue` / `target`），③ `CustomEvent` 能带 `detail`、能冒泡、`preventDefault` 与 `stopPropagation` 有真语义。

边界（本片不做）：

- `stopPropagation` / `prevented` 仍是**引擎级全局旗**：监听器里再 `dispatchEvent` 会清掉外层的旗（浏览器用事件路径栈）；
- `MutationObserver` 只支持**元素**目标（不支持 `observe(document)`）；
- `queueMicrotask` 传非函数**静默忽略**（浏览器抛 `TypeError`）；
- observer 的 `self` 由 C 侧强引用：页面 `new` 出来又丢掉的 observer，要等引擎销毁才回收（未接 WeakRef）；
- 微任务预算 64 轮：超出就带着剩余队列回主循环，下一 tick 继续（不追求"一轮清空整个宇宙"）。

### 3. 实现（全部在 `src\js_dom.cpp`）

| 块 | 做法 |
|---|---|
| `js_engine` 新增字段 | `std::vector<JSValue> microtasks`、`std::vector<mut_observer*> observers`、`bool cancelable`（前置声明 `struct mut_observer;`） |
| **变异账本（纯 C，不调 JS）** | `mut_record{kind,target,added[],removed[],attr_name,old_value,has_old}`、`mut_target{node,child_list,attributes,char_data,subtree,old_value}`、`mut_observer{engine,self,targets,active,pending}`；`node_in_subtree()` 沿 `parent` 走 |
| 记账入口 | `mut_note_nodes(e,target,added,removed,attr,old,kind)` 逐个 observer **按每个 target 自己那份选项**筛，命中才进 `pending`；`mut_note(...)` 是单节点包装。记账全程不碰 JS，避免"改 DOM 时回调重入" |
| 记账挂点 | `set_attr_string`（先存 `had/old` 再写）、`remove_attr_string`（有才摘、带旧值）、`element_insert_before`（搬前存 `old_parent` 与 fragment 孩子，搬后旧父记 removed、新父记 added）、`element_remove_child`、`element_replace_child`（一条记录同时带 added 与 removed）、`element_set_inner_html`（先存老孩子→摘→解析→存新孩子→**一条**记录）、`element_set_text`、`element_set_node_value`（characterData 带旧值）、`element_set_outer_html`（先存 `parent` 与 fragment 孩子，摘自己后记录挂原父）、`insert_adjacent`（按 where 决定 owner 是 `node` 还是 `node->parent`） |
| `queueMicrotask` | `js_queue_microtask` 只收函数，`JS_DupValue` 后 push；检查点跑完一批就释放 |
| **检查点 `drain_microtasks(engine)`** | 定义在 `drain_jobs` 之后，最多 64 轮：每轮 `mut_flush` → 跑完当前 `microtasks` 批 → `drain_jobs(engine,64)`；`!progress && microtasks.empty()` 才 break。三处调用点（脚本执行完、`dispatch_event` 末尾、`js_tick` 末尾）从 `drain_jobs` 换成它 |
| `Event` / `CustomEvent` | `new_event_object()` 造普通对象（`type/detail/bubbles/cancelable/defaultPrevented` + `stopPropagation` / `preventDefault`）；`event_constructor` 读 `argv[1]` 的 `detail/bubbles/cancelable`，两个名字注册同一个函数（`JS_NewCFunction2` + `JS_CFUNC_constructor`） |
| `dispatchEvent` | `dispatch_js_event(engine,target,ev)` 读事件字段、复位 `stop/prevented`、**按事件的 `cancelable` 设 `engine->cancelable`**、设 `target`，沿父链按 type 调监听器（每次调用前刷新 `defaultPrevented`），`engine->stop` 时同节点剩余监听器也不调；末尾 `drain_microtasks` + 回写 `defaultPrevented`，返回"是否被取消"；`element_dispatch_event` / `document_dispatch_event` 返回 `!prevented` |
| `preventDefault` 认 `cancelable` | `event_prevent_default` 改成 `if(g_engine && g_engine->cancelable)`；旧派发路径（鼠标/键盘/滚动）显式置 `cancelable = true`，点击/滚动行为一字不变 |
| `MutationObserver` | 自建 JSClass（`g_observer_class`）：`observe(target,options)` / `disconnect()` / `takeRecords()`；`mut_flush` 把 `pending` 打包成 JS 数组回调，返回 bool 供收敛判断，**回调前对指针做"还在表里"复核**（防回调里 `disconnect` 把自己摘了） |

### 4. 两个真坑（都是"我写错了"，不是第三方的问题）

**坑 A：double free，进程在退出路径上崩（exit `-1073741819`）。**
最初 C 侧同时持 `callback` 与 `self` 两个强引，`js_engine_destroy` 里两边都 `JS_FreeValue`，
而对象的 finalizer 又放一遍 → 释放两次。修法是把**所有权收成一条线**：回调挂在 `self` 的属性
`__mocb` 上（由 JS 对象自己持有），C 只持 `self`；销毁时先 `ob->engine = nullptr`（让 finalizer
别再回头改那张表），再 `JS_FreeValue(self)` 让 refcount 归零，finalizer 只 `delete ob`。

**坑 B：一个 observer 的选项被写成了全局一份（B15 撞出来的真语义缺口）。**
原先 `subtree` / `childList` / `attributes` / `characterData` / `oldValue` 存在 `mut_observer` 上，
所以 `ob.observe(a,{attributes:true})` 之后再 `ob.observe(b,{childList:true})`，第二套会把第一套**冲掉**
（结果只收到 `childList`，`attributes` 静默丢失）。浏览器是"每个目标各带一套"，改成
`std::vector<mut_target>`，同节点再 `observe` 更新它自己那份、新节点追加；`mut_note_nodes` 按每个
target 自己的开关判，`oldValue` 取"命中的那几个目标里有人要就带"。

### 5. 验收

| 验收项 | 结果 |
|---|---|
| `tests\async_observe.html` 断言 | **37 项全过 / 0 失败**：A 组微任务 5 项、B 组观察者 16 项、C 组事件 13 项、D+E+F 组 3 项 |
| 微任务 | 同步代码先于微任务；同一检查点内排完（含"微任务里再排的微任务"）；此时 `setTimeout` 尚未跑；`Promise.then` 与 `queueMicrotask` 同批 |
| 观察者 | 回调恰跑一次；`takeRecords` 同步已拿到记录、再取为空；`addedNodes` 指向新元素；三种类型齐；`attributeName`；`attributeOldValue`；`characterDataOldValue`；回调第二参数是 observer 自己；一批多记录（`batch>=8`）；`innerHTML` 一条同时带 added+removed；`disconnect` 后不记账不回调；一 observer 两目标都生效；`removedNodes` 出现过 `n2`；无 `subtree` 时深层不报 |
| 事件 | 冒泡 `inner → host → doc`；`detail` 原样；返回 `true`/`false`；`target`；`bubbles` 默认 false；`preventDefault` 后返回 false 且后一个监听器见 `defaultPrevented`；`stopPropagation` 只留目标；`document.dispatchEvent` 可用；`Event` 的 `detail` 为 `null`、`bubbles` 为 false；构造 `options` 生效；分离节点可派发；`cancelable=false` 时 `preventDefault` 空操作 |
| 组合 | 微任务里改 DOM 已落地；观察者回调里排的微任务同批跑完；无异常并打印汇总 |
| 离屏出图 | `build\stage17f_async.png`（**151,064**，900×700，文档 407 px：三行读数 + 37 条逐项结果） |
| 第五片复跑 | `stage17f_attrs.png` 46,996 与 `stage17e_attrs.png` **同 SHA**；`attrs.html` 仍 48/0 |
| `--selftest-js` / ui / tabs / tray | **166 / 49 / 22 / 通过**（未变） |
| 十页 `--selftest-dirty` | 483 / 482 / 479×7 / 480，**全 0 不一致** |
| 十张基线 `--dump` | 与 `stage16b_chk_*` **SHA 全 SAME**（57739/80299/76722/80347/70762/68339/52825/67498/70223/70899） |
| 体积 | 10,305,038 → **10,328,590**（**+23,552**，65.7%，余量 5,400,050 ≈ 5.15 MB） |

### 6. 验收页自己也踩了四处（写在这里省得下次再踩）

1. `#p1` 根本不在这棵树的祖先链上——冒泡/停播的断言必须**现造一个内层元素**（`#inner`）再发；
2. `B5/B6` 取"最后一条 attributes 记录"，但后面 `data-e` 的写入把最后一条覆盖了——回调里只记 `attributeName === "data-k"` 那条；
3. `B13` 第二遍 `takeRecords` 必须**紧接**在第一遍之后，中间任何 DOM 改动都会让"账已清空"变成假；
4. `E1` 的观察者在微任务里 `new`、其 pending 要到**下一轮 flush** 才发，它排进来的微任务又排在更后面——
   断言必须挪到"第三格里再排第四格"，否则看到的是"回调还没发"而不是"回调里的微任务没跑"。
5. `C12` 原来要求 `ev7.target === lone`（分离节点）——本工程从第二片起就只缓存**挂在树上**的包装对象
   （摘下来的节点指针可能失效），所以分离节点的对象身份不稳定。这是早先写下的边界，本片不修，断言改成
   "能派发、能拿到 `target`、返回值对"。

### 7. 体积与下一片

`+23,552`（0.15 个百分点），全部是 JS 侧包装与 C 记账结构（`mut_record` / `mut_target` / 回调打包），
零第三方改动。现状 **10,328,590 / 15,728,640（65.7%）**，余量 5,400,050 ≈ 5.15 MB，硬线仍远。

下一片（阶段17 第七片）候选：

1. **网络模块的深水区**：动态 `import()`（`import("相对路径")` 返回 Promise）、`import map`、`import attributes`；
   `import "https://…"` 与顶层 `await` 仍按"不做"记账（R40 口径：同步阻塞的 `fetch` 已接受）；
2. **`elementFromPoint` + `window.scrollTo/scrollX/scrollY`**（把几何这一族补齐，顺带把"行内 rect 偏窄"改成多框外接）；
3. **`attributes` 补成 NamedNodeMap**（活视图 + `getNamedItem` 一族）；
4. **`insertAdjacentElement` 与 `<template>` 序列化口径**（小口，随手就能补）。

## 阶段 17（第七片）：动态 `import()` / import map / 命中与滚动 / NamedNodeMap（2026-11-15）

### 1. 起手事实

上一片留下的四条候选被一次合成这一片做完（用户口径："这几条一起做完"）：

1. 动态 `import()` + `import map`；
2. `document.elementFromPoint` + `window.scrollTo / scrollX / scrollY`；
3. `attributes` 从快照数组升成 NamedNodeMap（活视图）；
4. `insertAdjacentElement` + 页面里 `<template>` 的序列化验收。

勘察结论（动手前核实，避免白写）：

- QuickJS **已经支持动态 import**：`quickjs.c` 有 `js_dynamic_import_job`，没有 `rt->dynamic_import` 回调时
  回退到 `JS_LoadModuleInternal`。本工程在 `js_engine_create` 里已经 `JS_SetModuleLoaderFunc(normalize, load)`，
  所以 `import("./x.js")` **本来就能走我们自己的模块加载**——这一片只补了 import map 与验收，
  没有另接一套加载器。
- `js_host` 原来只有页面滚动、元素滚动、元素几何、焦点、值、光标、选区这些钩子，**没有命中测试**；
  `page_litehtml.cpp` 的 `hit_node()` 已经用 `root->get_element_by_point(x, y + p->scroll_y, …)`，
  且带有"命中不到退到 el"的兜底。`elementFromPoint` 不能在页面上退到 el，需要单独一条钩子。
- `window` 只是 `global` 的别名（`JS_SetPropertyStr(ctx, global, "window", JS_DupValue(ctx, global))`），
  所以 `window.scrollY` 挂在 `global` 上就等于挂在 `window` 上。
- `<template>` 的 `outerHTML` 序列化分支**早已**写在 `serialize_element()` 里（有 `template_content_of` 就序列化 content），
  但 `template_content_of` 只查引擎旁表，而旁表只给 JS `createElement('template')` 填过——
  页面里解析出来的模板从来没登记，于是 `outerHTML` 是空壳、`.content` 是 `undefined`。本片补这一步。

### 2. 实现（三个文件 + 两个测试页）

| 块 | 做法 |
|---|---|
| `js_host`（`src\js_dom.h`） | 新增 `lxb_dom_node_t *(*hit_test)(void *user, int x, int y)`：入参是**视口坐标**（与 `getBoundingClientRect` 同口径），宿主自己加页面滚动，命中不到返回 NULL |
| 页面层（`src\page_litehtml.cpp`） | `host_hit_test()` 实现：`root_render()` → `get_element_by_point((pixel_t)x, (pixel_t)(y + p->scroll_y), (pixel_t)x, (pixel_t)y, nullptr)` → `lexbor_node_for_element(p->map, at.get())`；`page_create` 里挂到 `p->js_host.hit_test` |
| NamedNodeMap（`src\js_dom.cpp`） | 原 `element_get_attributes` 的快照数组实现整块替换：`JS_NewProxy` + `JS_NewCFunctionData2(...,1,&element_ref)` 造 Proxy；trap 六个（`get/set/has/deleteProperty/ownKeys/getOwnPropertyDescriptor`），`get` 拦 `length` 与数字下标、其余回落目标属性；方法四个（`item/getNamedItem/removeNamedItem/setNamedItem`）；`setNamedItem` 收本工程的普通 Attr 对象（`{name,value}`），`removeNamedItem` 真删属性并记一条变异 |
| `insertAdjacentElement` | 四位置先算 `parent/ref`，`node_in_subtree(child,parent)` 拦"把祖先搬进后代"，旧父记 removed、`dom_insert` 后新父记 added、`mark_dirty`；返回值改成 `JS_DupValue(ctx, argv[1])`（见坑 C） |
| `document.elementFromPoint(x,y)` | 走 `host->hit_test`，空白处返回 `null`；注册在 `document_obj` 上 |
| `window` 滚动 | `scrollY` / `pageYOffset` 是 getter（读 `host->scroll_y`），`scrollX` / `pageXOffset` 恒 0；`scrollTo` / `scrollBy` 用 `JS_NewCFunctionMagic`，同时支持 `(x,y)` 与 `{top:…}` 两种形态、负值夹到 0、`scrollBy` 先加当前值；最终都落到 `host->set_scroll_y`（页面层负责夹取、标脏、发 `scroll`） |
| import map | `js_engine` 新增 `std::map<std::string,std::string> import_map`；`script_block` 加 `importmap` 标志；`collect_scripts` 大小写不敏感认 `type="importmap"`；`js_run_document_scripts` 在分 classic/module 两趟之前先扫完全部 importmap 并 `parse_import_map()`（`JS_ParseJSON` + `JS_GetOwnPropertyNames`），之后这两类块**只登记不执行** |
| 裸名解析 | `mini_ele_module_normalize` 遇裸名先查 `resolve_import_map()`：精确键优先，其次最长前缀键（`"pkg/"` 形态把剩余片段拼在值后）；查到就换成实际 spec 继续按页面目录 `path_resolve`；查不到才抛 `ReferenceError`，并把"该怎么写映射"写进错误消息 |
| 模板登记 | `collect_template_fragments(engine, doc)` 在 `js_engine_create` 里扫一遍解析产物：`<template>` 的 `lxb_html_interface_template(node)->content` 登记进 `fragments` 旁表；只扫解析产物、不做惰性 cast（JS 创建的节点类型不同，硬 cast 会读到分配范围外） |
| 注释序列化 | `serialize_children` 的注释分支原来用 `lexbor_node_text`（只认文本/CDATA），注释永远序列化成 `<!---->`；改成直接取 `lxb_dom_interface_character_data(child)->data` |

### 3. 三处真坑

**坑 A：页面里的 `<template>` 一直是空壳。**
`tpl.outerHTML` 输出 `<template id="tpl"></template>`，`tpl.content` 是 `undefined`。
根因不是序列化器，而是旁表从来没被解析产物填过：Lexbor 按规范把模板孩子放进
`lxb_html_template_element_t::content`（不在元素下面），而本工程只在 JS `createElement('template')` 时建 fragment。
补 `collect_template_fragments` 后 `content` 有两个孩子（元素 + 注释）、`outerHTML` 完整。

**坑 B：注释序列化是空的。**
`lexbor_node_text()` 只处理 `TEXT` / `CDATA`，注释节点的正文在 `character_data.data` 里。
拿它读注释得到空串，于是 `<!-- c -->` 变成 `<!---->`。改成直接读字段（本文件本来就包含 Lexbor 完整类型）。

**坑 C：`insertAdjacentElement` 返回值不是传进去的那个对象。**
`wrap_element()` 只缓存**还挂在树上**的节点（分离节点指针可能失效，这是第二片起就有的边界）。
所以对刚 `createElement` 还没入树的元素，`el.insertAdjacentElement(where, x) === x` 会是假。
浏览器返回的就是原对象——改成 `JS_DupValue(ctx, argv[1])`，identity 与浏览器一致；
同时验收里所有"搬完再比对象"的断言改成比 `nodeName / parentNode / id`，不依赖分离节点的包装身份。

### 4. 验收

| 验收项 | 结果 |
|---|---|
| `tests\modern_api.html` 断言 | **39 项全过 / 0 失败**：A 命中 3、B 滚动 7、C NamedNodeMap 11、D 插入 7、E 模板 5、F 模块 5、G 汇总 1（另 4 项为各段合计） |
| 命中 | 探针中心命中 `#probe` 内的 `#probeText`；空白处不抛（元素或 null）；滚动 900 后按 `getBoundingClientRect()` 算出的点仍命中 `#lower` |
| 滚动 | `scrollTo(0,300)` → 300；`pageYOffset` 同值；`scrollX/pageXOffset` 恒 0；`scrollBy(0,-120)` → 180；`scrollTo({top:60})` → 60；负值 → 0 |
| NamedNodeMap | 不是数组；`length` 是活值；`[0]` 有 `name/value`；`getNamedItem` 取值；`item(0)` 与 `[0]` 同口径；`setAttribute` 后 map 自己变长；`setNamedItem({name,value})` 真写进 DOM 且变长；`removeNamedItem` 真删且变短；四个方法都在 |
| 插入 | `beforeend` 落成最后一个孩子；返回值同一对象；已挂树元素是搬家（旧父失去）；`beforebegin` / `afterend` 邻接正确；祖先搬进后代给 null；位置名不合法给 null |
| 模板 | `outerHTML` 以 `<template` 开头；含 `<span class="tx">T</span>`；含 `<!-- c -->`；`content.childNodes.length === 2`；首子是 `SPAN` |
| 模块 | 静态 `import {tag, twice} from "mymod"` 生效（`tag='mod-ok'`、`twice(21)=42`）；`import("mymod")` 兑现、同一份导出（`tag` 相同、`twice(50)=100`） |
| 离屏出图 | `build\stage17g_api.png`（**120,346**，900×700，文档 2165 px：读数行 + 39 条逐项结果） |
| 第五片复跑 | `stage17g_attrs.png` 46,996 **与 `stage17e_attrs.png` 同 SHA**，`attrs.html` 仍 **48/0** |
| 第三片复跑 | `stage17g_esm.png` 35,171 **与 `stage17e_esm.png` 同 SHA**（`esm_vue.html` 读数不变） |
| `--selftest-js` / ui / tabs / tray | **166 / 49 / 22 / 通过**（`ICO 容器 = 17542 字节`） |
| 十页 `--selftest-dirty` | 483 / 482 / 479×7 / 480，**全 0 不一致** |
| 十张基线 `--dump` | 与 `stage16b_chk_*` **SHA 全 SAME**（57739/80299/76722/80347/70762/68339/52825/67498/70223/70899） |
| 体积 | 10,328,590 → **10,339,342**（**+10,752**，65.7%，余量 5,389,298 ≈ 5.14 MB） |

### 5. 没做 / 已知边界

- import map 只认 `imports` 一张表：`scopes`、`integrity` 未做；外链 importmap（`src`）按规范禁止，这里只跳过并打日志；
- 映射值不能还是裸名（映回裸名会抛 `ReferenceError`）；网络模块（`import "https://…"`）、`import attributes`、顶层 `await` 仍未做；
- `document.elementsFromPoint` / `caretPositionFromPoint` 未做；
- `elementFromPoint` 的坐标是**视口坐标**；本工程只有页面纵向滚动，`scrollX` 恒 0，横向 `scrollTo(x,…)` 的 x 收了但不产生效果；
- `tagName` 仍返回小写（`nodeName` 是大写）：浏览器 HTML 文档给大写。改它会动到既有页面/断言的比较口径，这一片不改，先记账；
- `insertAdjacentElement` 遇非法位置 / 无父 / 祖先搬家一律返回 `null`，不抛 `DOMException`（与第五片 `insertAdjacentHTML` 的口径一致）；
- NamedNodeMap 的 `setNamedItem` 收普通对象而不是真 Attr 节点；没有 `NamedNodeMap.item` 以外的迭代器协议。

### 6. 体积与下一片

`+10,752`（0.07 个百分点），全部是 JS 侧包装（Proxy trap、滚动 getter、import map 解析），零第三方改动。
现状 **10,339,342 / 15,728,640（65.7%）**，余量 5,389,298 ≈ 5.14 MB。

下一片（阶段17 第八片）候选：

1. **`import map` 的 `scopes` + 模块解析缓存**（同 spec 多模块只归一化一次）；
2. **`elementsFromPoint` / `caretPositionFromPoint`**（命中这一族补齐）；
3. **`classList` 的 `entries / keys / values / forEach`**（第五片留下的口子）；
4. **`tagName` 大小写对齐浏览器**（要连带检查所有既有测试页的比较写法）。


## 阶段 17（第八片）：`elementsFromPoint` / `caretPositionFromPoint` / classList 迭代 / tagName 大写 / import scopes（2026-11-15）

用户口径：**"全做，全做完再停下来"** —— 把第七片末尾列的四条候选一次做完。本片没有新增依赖、没有改一行第三方源码（R1）。

### 1. 做了什么

| 能力 | 实现 | 落点 |
| --- | --- | --- |
| `tagName` 大写 | `element_get_tag()` 把 local name 的 ASCII 小写抬成大写（HTML 命名空间口径；`nodeName` 早已大写） | `src\js_dom.cpp` |
| `document.elementsFromPoint` | 用既有 `hit_test` 取最深节点，顺 `parentNode` 祖先链由内向外收元素；空白处给**空数组** | `src\js_dom.cpp` |
| `document.caretPositionFromPoint` | 编辑框（input/textarea）走宿主新钩子 `caret_at_x`（复用 `edit_byte_at_x`，按前缀宽度取最近码点边界），offset 与 `selectionStart` 同口径；非编辑元素退化首个子文本节点 + offset 0 | `src\js_dom.h`、`src\page_litehtml.cpp`、`src\js_dom.cpp` |
| `classList.entries/keys/values/forEach` | keys/values/entries 在 C 侧造数组，交**引擎级 JS 迭代器工厂**包成真迭代器（`next()` + `Symbol.iterator`）；`forEach` 走 C 循环 `JS_Call(cb, value, index, list)` | `src\js_dom.cpp` |
| `classList[Symbol.iterator]` | proto 建好后用一段固定 JS 把 `p[Symbol.iterator] = p.values` 挂上（QuickJS 的 C 属性 API 只吃 atom，符号键只能借 JS 挂） | `src\js_dom.cpp` |
| import map `scopes` | 解析时把 scope 键按**页面目录**折成绝对前缀；解析裸名时按"引用方模块 URL 最长前缀"选 scope，查不到回落顶层 `imports` | `src\js_dom.cpp` |
| import map 值的 base | 值在解析时就按**页面目录**折绝对路径（浏览器语义：相对文档 base URL，不是相对引用方模块） | `src\js_dom.cpp` |
| 模块归一化缓存 | `js_engine::module_cache`，键 = 引用方 + 原始 spec，值只存最终绝对路径；命中仍 `js_malloc` 新串交出去（QuickJS 会释放返回值，不能同指针给两次） | `src\js_dom.cpp` |

### 2. 三个真坑

1. **import map 的值相对谁**：第七片把映射值原样交给 `path_resolve(dir, spec)`，而 `dir` 在子目录模块里是 `tests/sub/` —— `scopes` 映射下来的 `"./modern_mod.js"` 被解析成 `tests/sub/modern_mod.js`，直接"模块读取失败"。浏览器解析 import map 用的是**文档 base URL**；改成解析时按页面目录折绝对路径，两个表都受益。
2. **符号键挂不上 C API**：`Symbol.iterator` 是符号，`JS_DefinePropertyValue` / `JS_SetPropertyStr` 只吃 atom，`JS_ValueToAtom` 对符号也不成立；只能在 proto 建好后 `JS_Eval` 一段 `(function(p){p[Symbol.iterator]=p.values;})` 并 `JS_Call` 一次。迭代器本身同理，写成固定 JS 工厂（按引擎缓存），C 侧只负责把数组填好。
3. **caret 不能硬编**：litehtml 没有给"某段文本第 x 像素是第几个字"，非编辑元素只能退化（首个文本节点 + offset 0）。编辑框那条是真映射（`edit_byte_at_x` 量每个前缀宽度取最近边界），因此 B3/B4 能断出 `0 → 6` 的递增；这条边界如实记，不假装浏览器全等。

### 3. 验收

- `tests\modern_api2.html`：**26 项断言 0 失败**；`build\stage17h_api.png` **131,570**（900×700，文档 669 px，逐项可见）。
- 断言分组：A 命中栈 5 / B caret 5 / C classList 迭代 6 / D tagName 3 / E 模块 6 / G 汇总 1。
- `tests\sub\scope_parent.js` 是放在子目录里的模块，它的裸名 `import "scoped"` 由 `scopes["./sub/"]` 命中；页面同时保留顶层 `imports` 的 `mymod`，证明回落路径没坏。
- 回归：`--selftest-js` **166 OK / 0 FAIL**（canvas 自检里 `ctx.canvas.tagName` 的期望从 `canvas` 改为 `CANVAS`）、`--selftest-ui` 49、`--selftest-tabs` 22、`--selftest-tray` 通过（`ICO 容器 = 17542 字节`）。
- 十页 dirty：events 483 / js_gap 482 / 其余 479×7 / blit 480，**全 `不一致 0`**；十张 `stage17h_chk_*.png` 与 `stage16b_chk_*` **SHA 全 SAME**；`attrs.html` 仍 48/0 且出图与第五片同 SHA；`esm_vue.html` 出图与第三片同 SHA（35,171）。
- 体积 10,339,342 → **10,356,238**（+16,896，65.8%，余量 5,372,402 ≈ 5.12 MB）。

### 4. 边界

- `elementsFromPoint` 只按**祖先链**收，不返回同一点上重叠的兄弟元素（需要 litehtml 给重叠栈才能补；当前 `get_element_by_point` 只给最深那个）；
- `caretPositionFromPoint` 的非编辑分支是近似（首个子文本节点 + offset 0），没有逐字宽度反查；编辑框 offset 给**码点下标**（与 `selectionStart` 同口径，不是 UTF-16 码元）；
- `classList` 的 token 合法性仍不校验（`add("")` / `add("a b")` 不抛 `DOMException`，`add("a b")` 按两个词处理）；
- import map 仍未做 `integrity`、外链 importmap、网络模块；`scopes` 只按字符串前缀匹配，不做 URL 规范化（`..` 段已在解析时折平）；
- `tagName` 只在 HTML 命名空间下大写；`createElementNS` 未做，SVG / MathML 分支还没有；
- 模块缓存只省"同一引用方 + 同一 spec"的重复计算，不做跨引用方的 spec 级缓存（相对 spec 会因目录不同而不同，跨引用方缓存是错的）。

### 5. 下一片候选

1. **`classList` 的 token 合法性 + `DOMException`**（把 `SyntaxError` / `InvalidCharacterError` 两个错误类做出来，顺带 `insertAdjacentElement` 的非法位置）；
2. **`caretRangeFromPoint` / `Range`**（选区对象化，`contenteditable` 的前置）；
3. **`elementsFromPoint` 的重叠栈**（要么让 litehtml 开一个"按点收集"的入口，要么自己按渲染树递归判盒）；
4. **`offsetParent` / `getClientRects` / `getComputedStyle`**（元素几何与样式只读的剩余三件）。

## 阶段 17（第九片）：网络脚本 / 网络模块 / classList 错误语义 / offsetParent + getClientRects（2026-11-15）

用户口径：「先把当前缺的能力补齐再测试」。这一片先补"跑真实前端项目会立刻撞到"的一层，不动 WPT。

### 实现

| 能力 | 落点 | 口径 |
| --- | --- | --- |
| `<script src="http(s)://…">` | `js_run_document_scripts` + 新 `fetch_script_bytes` | 与本地外链同一条通道；http(s) 走 `mini_ele_http_request`（WinHTTP），非 2xx 视为失败、不执行（404 页的 HTML 不会被当 JS 编译）；仍按文档顺序、classic 先于 module |
| 网络模块 | `mini_ele_module_normalize` / `mini_ele_module_load` | spec 是绝对 URL 时模块名就是 URL（QuickJS 的缓存键）；加载走 `fetch_script_bytes`；失败抛 ReferenceError 带原因 |
| 模块内相对 import | 新 `url_resolve(base, spec)` | 引用方是 URL 时按 URL 规则解析（origin + 目录 + `.`/`..` 段折叠），不走 `path_resolve`；裸名仍查 import map |
| `classList` token 校验 | `class_token_valid` + `throw_dom_exception` | 空串 → `SyntaxError`；含 ASCII 空白（空格 / `\t` / `\n` / `\f` / `\r`）→ `InvalidCharacterError`；`add/remove/toggle/replace/contains` 先整批校验再动 DOM；`add("a b")` 不再按空格拆词 |
| `offsetParent` | `element_get_offset_parent` | 近似：最近的祖先元素；根元素给 null（litehtml 不暴露定位链） |
| `getClientRects()` | `element_get_client_rects` | 退化为单元素数组（一个 bounding rect）；够组件库判断"有没有尺寸/可不可见" |

### 三个真坑

1. **`do_file()` 只认本地路径**：`mini_ele_file_request` 会把 `http://…` 当文件名去 `fopen`，返回"文件不存在"。网络脚本/模块必须分派到 `mini_ele_http_request`；顺带定下"非 2xx 不执行"，否则 404 的 HTML 会被当 JS 编译，只剩一行语法错。
2. **网络模块的相对 import 不能掉进 `path_resolve`**：那会把 `https://host/a/b.js` 当目录切，拼出 `https:/host/...`。新增最小 `url_resolve`，只处理 origin + path 段，不碰 query。
3. **`classList.add("a b")` 的旧行为与浏览器相反**：以前按空格拆成两个词，浏览器其实抛 `InvalidCharacterError`。改成整批校验后再落库——这条会影响"传数组 join 后一把加"的写法，属于该修的兼容性。

### 验收

- `tests\net_api.html`（本地 `python -m http.server 8000` 供 `tests\` 目录）**12 项断言 0 失败**；`build\stage17i_net.png` **79,510**（900×700，文档 340 px）。
- 404 实验（`build\_net404.html`）：缺失的 `missing.js` 打出 `HTTP 404（脚本未执行）`，后面的内联脚本照常执行。
- `--selftest-js` **166 OK / 0 FAIL**；ui 49；tabs 22；tray 通过（`ICO 容器 = 17542 字节`）。
- 十页 dirty **483/482/479×7/480 全 0 不一致**；十张 `stage17i_chk_*.png` 与 `stage16b_chk_*` **全 SHA SAME**。
- `attrs.html` 48/0 且 `stage17i_attrs.png` 与 `stage17e_attrs.png` 同 SHA；`esm_vue.html` 35,171 同 SHA；`modern_api.html` 39/0、`modern_api2.html` 26/0。
- 体积 10,356,238 → **10,361,870**（+5,632，65.9%，余量 ≈ 5.12 MB）。

### 边界（本片明确不做）

- 不做 `defer` / `async` 的执行顺序差异：本工程所有脚本本来就在解析后跑，语义上等价于 deferred；`async` 没有并发取字节，强行模拟只会制造假语义。
- 不做 import attributes（`with { type: "json" }`）、顶层 `await`、CJS `require`、`integrity`。
- 不做网络请求缓存 / 重试 / 超时配置（现在是每次现取，15 s 超时）。
- `getClientRects` 不给逐行内盒；`offsetParent` 不区分 `position: fixed` / 定位祖先。
- 仍明确不做：`getComputedStyle`、`Range` / `Selection`、`contenteditable`、Shadow DOM / Custom Elements、`IntersectionObserver` / `ResizeObserver`。

### 下一片候选

1. `getComputedStyle`（需要宿主按 litehtml 的 `css_properties` 暴露属性，成本最大，但对组件库价值最高）。
2. `Range` / `Selection` 对象（当前只有输入框的 `selectionStart` 一组）。
3. 原生桥最小闭环（`miniEle.invoke` + 文件对话框 + 通知 + 多窗口）——这条属于"发出去"，与页面能力分开算。

## 阶段 17（第十片）：`getComputedStyle`（2026-11-15）

### 做了什么

1. **宿主钩子**：`js_host` 新增 `computed_style(user, node, prop, buf, cap)`；`page_litehtml.cpp` 新增 `host_computed_style`，按 kebab-case 名读 litehtml `css_properties`，认不得的名字返回 -1。这一层只做"翻译"，不缓存、不猜值。
2. **字段清单（30 个）**：`display / position / visibility / overflow / overflow-x / overflow-y / z-index / color / background-color / font-size / line-height / text-align / width / height / margin-{top,right,bottom,left} / padding-{…} / border-{top,right,bottom,left}-width / top / right / bottom / left / opacity / transform`。
3. **取值口径**：
   - 枚举按 litehtml 的枚举名逐项翻译（`display_inline_text → inline`、`element_position_*`、`overflow_no_display/no_content → hidden`、`text_align_*`、`visibility_*`）。
   - 颜色统一 `rgb(r, g, b)` / `rgba(r, g, b, a)`：`web_color::alpha == 255` 走前者，否则后者（alpha 按字节除以 255）。
   - 长度不再用 `css_length::to_string()`（它给的是 `200.000000(px)` 这种调试格式），改成按 `val()` + `units()` 拼：`200px` / `50%` / `1.5em`；`is_predefined()` 给 `auto`。
   - `width` / `height` 优先读 `render_item::width()/height()`（布局后的像素），拿不到才回落 `css_width/css_height` 的声明值。
   - `opacity` / `transform`：litehtml 既不解析也不绘制，渲染事实就是初始值，给 `1` / `none`——比给空串更贴近"用户看到的是什么"。
4. **JS 层**：全局 `getComputedStyle(el[, pseudo])` 返回一个样式对象：
   - 驼峰属性（`backgroundColor` / `fontSize` / `marginTop` / `borderTopWidth` …）与 `getPropertyValue("background-color")` 两条读法；
   - 额外挂 `cssText = ""`、`length = 0`、`item()`（组件库偶尔会探测这几个）；
   - **内联 `style` 优先**：元素 `style` 属性里声明过的属性直接给声明值，颜色把 `#123456` / `#abc` 归一成 `rgb(...)`。原因是本工程"改 DOM → 脚本结束后才重建渲染树"，不这么做的话 `el.style.color = "red"; getComputedStyle(el).color` 会读到旧值，与浏览器行为不一致；
   - 其余字段问宿主；宿主给 -1 的字段（`font-family` / `font-weight`）给空串。
5. **快照语义**：每次调用都是新快照，不随 DOM 自动更新。浏览器返回的是 live `CSSStyleDeclaration`；本项目跨帧持有并期待它自己变的场景（组件库里几乎没有），边界写在下面。

### 验收

`tests\computed_api.html` 28 项断言全过（`[computed] 汇总：通过 28 项，失败 0 项`，`build\stage17j_computed.png` 900×700，文档 490 px）：

- A 组 19 项：返回对象、display、颜色两处、font-size、width/height、padding 两处、margin、border-width、position、left、z-index、text-align、line-height、`getPropertyValue` 同口径、font-family 空串、未知属性空串；
- B 组 2 项：改 `style` 后旧快照不变、重新调用读到新值；
- C 组 1 项：没有内联样式的元素也能读；
- D 组 4 项：值完全来自 `<style>` 规则（inline-block / 颜色 / 字号 / margin-left），证明宿主那条路不依赖内联覆盖；
- E 组 2 项：`opacity = 1`、`transform = none`。

回归：`--selftest-js` 166 / 0、`--selftest-ui` 49、`--selftest-tabs` 22、托盘 ICO 17,542 字节；十页 dirty 483/482/479×7/480 全 0 不一致；十张基线 `stage17j_chk_*` 与 `stage16b_chk_*` 全 SHA SAME；attrs 48/0、ESM 35,171、api7 39/0、api8 26/0、net 12/0（需本地 HTTP）全部同 SHA。体积 10,361,870 → **10,366,478**（+4,608，65.9%，余量约 5.11 MB）。

### 边界（本片明确不做）

- `font-family` / `font-weight`：litehtml 没有 getter（私有字段，R1 不碰库），给空串；需要它们的场景（等宽字体测量、粗体探测）目前只能读声明或走 `element.style`。
- `getComputedStyle(el, "::before")` 的伪元素参数忽略：litehtml 的伪元素没有可查询的计算样式对象。
- **不解析 CSS 变量**：`var(--x)` 在 litehtml 里可能已展开，但 `getPropertyValue("--x")` 给空串。
- `width` / `height` 在**行内元素**上按 `render_item` 的首个盒报，和 `getBoundingClientRect` 的已知偏差同源；`width:50%` 等百分比在**尚未重建**时给声明值 `50%`，重建后才可能给像素。
- 不返回 `min-width` / `max-width` / `box-sizing` / `white-space` / `vertical-align` / `float` / `clear`（宿主有 getter，本片未接；加它们只是往字段表里添行）。
- 快照不是 live：`var cs = getComputedStyle(el); el.style.color = "red"; cs.color` 仍是旧值（浏览器会变）。

### 下一片候选

1. 表单视觉补齐：密码框圆点、textarea 软换行断行、光标闪烁。
2. `contenteditable` 富文本化（行内标签保留、`execCommand` / `beforeinput`）。
3. 页面级 Selection 的视觉高亮（把任意 DOM 选区画出来，需要逐字符盒）。
4. 原生桥最小闭环（`miniEle.invoke` + 文件对话框 + 通知 + 多窗口）与分发（用户明确押后）。

## 阶段 17（第十一片）：`Range` / `Selection`（2026-11-15）

### 做了什么

1. **C 侧 `js_range`**：四个字段 `{start, start_off, end, end_off}`；偏移口径与既有 `selectionStart` 一致——字符数据（text/cdata/comment）按**码点**，元素容器按**子节点下标**。结构放在 `js_engine` 里，`Range` 对象各自持有一份副本。
2. **边界比较**：`range_cmp_point` 把两个节点各拉一条"根→节点"路径，分叉处比兄弟下标；祖孙关系时看祖先的 offset 落在哪个孩子之前。`commonAncestorContainer` 复用同一条路径。文本抽取沿起节点那棵树收文本节点，按"落在区间里的那一段"拼串。
3. **Range 方法**：`setStart/setEnd`（越界抛 `IndexSizeError`）、`setStartBefore/After`、`setEndBefore/After`、`selectNode`、`selectNodeContents`、`collapse`、`cloneRange`、`detach`、`toString`、`compareBoundaryPoints`（0–3 四种）、`deleteContents`、`cloneContents`、`extractContents`、`insertNode`、`surroundContents`；属性 `startContainer / endContainer / commonAncestorContainer / startOffset / endOffset / collapsed`。
4. **Selection**：`window.getSelection()` 与 `document.getSelection()` 返回**同一个**惰性单例（`selection_obj` 缓存、引擎销毁时释放）；方法 `removeAllRanges / addRange / getRangeAt / collapse / collapseToStart / collapseToEnd / selectAllChildren / deleteFromDocument / containsNode / toString`；属性 `anchorNode / focusNode / anchorOffset / focusOffset / rangeCount / isCollapsed / type`。
5. **DOM 写入走既有安全口径**：搬节点一律 `dom_insert`（先摘再插），删节点 `lxb_dom_node_remove` 只摘链不销毁，写完 `mark_dirty` + `mut_note`，MutationObserver 照常收记录。

### 验收

`tests\range_api.html` **34 项断言全过**（`[range] 汇总：通过 34 项，失败 0 项`，`build\stage17k_range.png` 900×760，文档 712 px）：

- A 组 5：基本边界、`toString`、容器身份、两个 offset、`collapsed`；
- B 组 3：`collapse(true/false)` 两个方向；
- C 组 3：`selectNodeContents` 跨 `<span>` 取 `HelloWorld`、公共祖先、元素容器的子下标；
- D 组 1：`cloneRange` 截短不影响原 Range；
- E 组 2：`compareBoundaryPoints` 的 START_TO_START / END_TO_END；
- F 组 2：`deleteContents` 删中段、删完折叠；
- G 组 3：`insertNode` 在文本中间劈开、插入的是元素、Range 落到插入点之后；
- H 组 2：`extractContents` 取出 `234`、原容器剩 `15`；
- I 组 2：`cloneContents` 不删原内容；
- J 组 11：Selection 的 `rangeCount / type / addRange / toString / getRangeAt / anchorNode / collapseToStart / selectAllChildren / 单例身份 / containsNode`。

回归：`--selftest-js` 166 / 0、`--selftest-ui` 49、`--selftest-tabs` 22、托盘 ICO 17,542 字节；十页 dirty **483/482/479×7/480 全 0 不一致**；十张基线 `stage17k_chk_*` 与 `stage16b_chk_*` 全 SHA SAME。体积 10,366,478 → **10,393,102**（+26,624，66.1%，余量约 5.09 MB）。

### 边界（本片明确不做）

- **不画选区高亮**：本工程的文字是按 litehtml 的盒整段绘制的，没有逐字符盒，任意 DOM 选区的视觉高亮要等行内盒暴露；输入框内选区仍在 `page_litehtml.cpp` 自己画。
- `deleteContents` / `cloneContents` / `extractContents` 只处理**文本节点**：区间里的元素子树不删除、不克隆（浏览器会整棵搬）。`surroundContents` 是近似实现；`insertNode` 要求起点容器是文本或元素。
- Selection 没有方向：`anchorNode/anchorOffset` 恒等于 `start`、`focusNode/focusOffset` 恒等于 `end`；没有 `extend / setBaseAndExtent / modify`。
- 偏移是码点不是 UTF-16 码元，emoji 等增补平面字符与浏览器差 1（与 `selectionStart` 同一条边界）。

## 阶段 17（第十二片）：`contenteditable` / 表单约束 / 剪贴板（2026-11-15）

### 做了什么

1. **编辑链扩到 contenteditable**：`node_is_contenteditable` 认空属性、`true`、`plaintext-only`；`node_is_editable = input/textarea || contenteditable`，`input_ancestor`、`page_focus_set`、`edit_begin` 全部改走它。点击、Tab、打字、Backspace/Delete、选区都复用输入框那一套。
2. **多行编辑**：`line_start_of / line_end_of / line_column_of / line_at_column / line_move_vertical` 只认硬换行 `\n`；Enter 在 textarea/contenteditable 插换行；↑/↓ 跨行落到同列，Home/End 到行首/行尾。`edit_box_metrics` 多行时首行贴内容盒顶部，`edit_caret_rect` 按"光标前有几个 `\n`"算 y。
3. **表单约束**：`disabled` / `readonly` 阻止修改；`maxlength` 按码点拦（`edit_over_max`），按键与 `page_text_input` 都先查；`Tab` 跳过 disabled 的 input/button/select/textarea。`change` 只对 input/textarea 派发（contenteditable 只发 `input`，与浏览器一致）。
4. **JS 访问器**：`contentEditable`（无属性 `inherit`、空串归一 `true`）、`isContentEditable`、`tabIndex`（显式属性优先，否则可 Tab 给 0、其余 -1；只读）。
5. **剪贴板与点选**：主循环 `Ctrl+C` 把编辑框选区写进 SDL 剪贴板、`Ctrl+V` 读出来交给 `page_text_input`；单行输入框粘贴多行时丢掉 `\r\n`；`page_mouse_down_clicks` 按 SDL 的 `clicks` 双击选词、三击选行。
6. **顺带修的底层 bug**：Lexbor 的布尔属性（`readonly` / `disabled` / `checked` / `hidden`）`attr->value == NULL`，旧 `lexbor_node_attr` 用 `lxb_dom_element_get_attribute` 拿到 NULL 就当"属性不存在"。改成 `lxb_dom_element_attr_by_name` 判存在、`lxb_dom_attr_value` 取值（空串合法）。这条一修，`getAttribute('readonly')` 与 `disabled` 过滤才真的生效。

### 验收

`tests\contenteditable_api.html` **20 项断言全过**（`build\stage17l_edit.png` 900×760，文档 488 px）：

- A 组 9：`contentEditable` / `isContentEditable` / 空属性归一 / `plaintext-only` / `false` / 无属性 `inherit` / `getAttribute`；
- B 组 4：`readonly` / `disabled` 布尔属性存在且 `.value` 不变；
- C 组 4：`maxlength` / `TEXTAREA` / textarea 两行 / `tabIndex`；
- D 组 3：contenteditable 初值、`textContent` 写回、Range 选整棵。

宿主侧 `--selftest-js` 166 → **181**（+15）：点 contenteditable 聚焦、打字/退格/input 计数、Tab 到 textarea、Enter 换行、↑ 跨行同列、readonly 拒改、maxlength 到顶/超限、双击选词、三击选行。

回归：`--selftest-ui` 49、`--selftest-tabs` 22、托盘 ICO 17,542 字节；十页 dirty **483/482/479×7/480 全 0 不一致**；十张基线 `stage17l_chk_*` 与 `stage16b_chk_*` 全 SHA SAME。体积 10,393,102 → **10,404,878**（+11,776，66.1%，余量约 5.08 MB）。

### 边界（本片明确不做）

- 密码框圆点：没有按元素类型改绘制文字；`type="password"` 仍按原文显示。
- textarea 的软换行视觉断行：litehtml 的换行位置拿不到，行号只按 `\n` 切；长行不会自动折行。
- contenteditable 是**纯文本编辑**：每次输入把整棵文本重写进元素，内部 `<span>` 等行内标签会被抹平；不处理富文本、不处理 `<br>` 作为换行。
- `tabIndex` 只读，写 `el.tabIndex = n` 还没接；正数排序仍不做（Tab 顺序按 DOM）。
- 剪贴板只覆盖编辑框内选区（页面级 Selection 还没画高亮）；不带 HTML 剪贴板格式。
- 双击的"词"按 ASCII 字母数字/下划线/非 ASCII 连续段切，不认语言分词。

## 阶段 17（第十三片）：`ResizeObserver` / `IntersectionObserver`（2026-11-15）

### 做了什么

两个观察者没有进 C 注册表，而是在引擎创建末尾 eval 一段固定 JS（`define_layout_observers`）：

1. `ResizeObserver`：`observe` 时入表并排 100 ms `setTimeout` 轮询；每轮读 `getBoundingClientRect()`，宽高变了才交付 entry（`contentRect` / `borderBoxSize` / `contentBoxSize`）。`unobserve` / `disconnect` 停表。
2. `IntersectionObserver`：`root` 为空时用 `window.innerWidth/innerHeight` 当视口；`rootMargin` 支持 `px` 与 `%`；`threshold` 接受数字或数组（只有存下来，交付判据用 ratio>0）。每轮算目标与 root 的相交矩形，`isIntersecting` / `intersectionRatio` 变了才交付，entry 带 `boundingClientRect` / `intersectionRect` / `rootBounds` / `time`。
3. 不在 `rAF` 里跑：rAF 会逼页面每帧重绘，懒加载场景不需要。`setTimeout(100)` 的代价是首帧最多晚 100 ms，文档里写明。

### 验收

`tests\observers_api.html` **20 项全过**（`build\stage17m_observers.png` 900×760，文档 1,444 px）：A 组 9（构造 / 首轮两条 / `contentRect` / 重复不交付 / 300 宽 / `unobserve` / `disconnect`）、B 组 9（构造 / 视口内 / ratio=1 / `rootBounds` / 边界矩形 / 视口外 / ratio=0 / `takeRecords` / disconnect）、C 组 2（`rootMargin` / threshold 数组）。页面里用 `_tick()` 测试钩子跳过 100 ms，避免离屏 dump 等异步。

宿主 `--selftest-js` 181 → **185**（+4）用真假时钟验轮询：0 → 150 ms 首轮给 200，改样式后逼一次重建，350 ms 第二轮给 300，共两次；Intersection 同时报 `hit=true`。

### 边界

- 不是浏览器那种"布局完成即回调"：最坏 100 ms 延迟，且页面隐藏/后台不会自动降频。
- `intersectionRatio` 按目标自身面积算，不做 root 裁剪面积/目标面积之外的细节；`threshold` 只影响存储，不按阈值分段交付。
- 没有 `root` 为元素时的滚动容器交叉、没有 `scrollMargin`、没有 `takeRecords` 的真实队列（恒空数组）。

## 阶段 17（第十四片）：Custom Elements / Shadow DOM（2026-11-15）

### 做了什么

1. **原型真接上**：`Element` / `HTMLElement` / `SVGElement` 的 `prototype` 改成 `define_element_class` 建的真实元素原型（此前是空对象），`class X extends HTMLElement` 的实例才继承 `addEventListener` / `appendChild` / `setAttribute`。`instanceof` 仍走 `Symbol.hasInstance` 的 opaque 检查。
2. **注册表**：`customElements.define/get/whenDefined/upgrade`；名字必须带 `-` 且全小写；重复 define、非法名抛错。`define` 后扫全文档把同名元素升级。
3. **升级**：`Object.setPrototypeOf(el, ctor.prototype)`（原型链已含元素方法）；再 `new ctor()` 一次，把它自有字段复制到既有节点——浏览器是"在既有节点上跑构造器"，QuickJS 的 C 构造器 stub 做不到，复制字段是近似。升级后若在文档里就调 `connectedCallback`。
4. **生命周期**：包 `appendChild` / `insertBefore` / `replaceChild` / `removeChild` / `remove`；`setAttribute` / `removeAttribute` 调 `observedAttributes` 过滤后的 `attributeChangedCallback(name, old, new)`。`isConnected` 补成 C 访问器（沿 parent 走到文档节点）。
5. **Shadow DOM**：`attachShadow({mode})` 在宿主里建一个 `div` 容器当影子盒，返回 `ShadowRoot`（`host/mode/innerHTML/appendChild/insertBefore/removeChild/querySelector/querySelectorAll/getElementById/children/childNodes`）；`host.shadowRoot` 只对 open 给对象，closed 给 null；重复 attach 抛错。

### 验收

`tests\webcomponents_api.html` **34 项全过**（`build\stage17n_wc.png` 900×760，文档 666 px）：A 6（注册表 / 解析期升级 / 构造字段 / 连接回调 / 元素方法 / instanceof）、B 8（动态创建 / 未连接 / 插入 / 属性新旧值 / 未观察属性 / removeChild 断开 / 仍能 appendChild）、C 5（重复 define / 非法名 / 后定义升级 / whenDefined 返回 Promise / upgrade 扫子树）、D 10（attach / shadowRoot / host·mode / innerHTML / querySelector / appendChild / 容器挂宿主 / children / 重复 attach / closed）、E 2（slot 存在可查）、F 3（tabIndex 写 2 / 写 -1 / 默认 -1）。

### 边界

- 影子盒是宿主里的真实 `div`：样式**不封闭**（影子里的 `<style>` 也会作用到整页），`<slot>` 不做投影（light DOM 与影子内容同时渲染），`host.children` 会多出这个容器。
- 构造器不在既有节点上执行：`new ctor()` 只用来复制自有字段；构造函数里直接读写 DOM 的副作用会丢在临时对象上。
- 没有 `adoptedCallback`、没有 `:defined` 选择器、没有 `customElements.getName`、没有 `ElementInternals`、没有 `attachInternals` / 表单关联。
- ShadowRoot 没有 `mode: closed` 的内部访问入口（closed 时 `host.shadowRoot` 为 null，但 attach 返回值仍可用）。

## 阶段 17（第十五片）：表单视觉与选区剪贴板的收尾（2026-11-15）

### 做了什么

1. `tabIndex` 从只读改成可写：写 `[-1, 32767]` 夹取，落到 `tabindex` 属性，Tab 链读同一个来源。
2. 新增 `js_selection_text`（页面级 Selection 的纯文本，内部复用 Range 的 `range_text`）与 `page_selection_text`；主循环 `Ctrl+C` 先取编辑框选区，取不到再回落到 `window.getSelection()`。

### 验收

`tests\webcomponents_api.html` F 组 3 项覆盖 `tabIndex` 写入与默认值；页面级 Selection 的纯文本由 `js_selection_text` 单测路径覆盖（Range 页 34 项已证 `toString` 同源）。回归十页全 SAME、`--selftest-js` 185 / 0。

### 边界

- 密码框圆点、textarea 软换行视觉断行、contenteditable 富文本仍未做（这三项都要改绘制层，不是接线）。
- 页面级 Selection 没有视觉高亮，所以 `Ctrl+C` 只能复制"JS 里建过的选区"，鼠标拖选仍只发生在编辑框内。

## 阶段 17（第十六片）：真实 Vue + Element Plus 后台页准入（2026-11-15）

### 做了什么

1. **`document` 可被 `MutationObserver.observe`**：Vite 的 modulepreload polyfill 在模块顶层写
   `new MutationObserver(...).observe(document, ...)`；原来只认元素，非元素直接抛异常，导致整个 ESM 模块求值中止。
   给 `document_obj` 加不可枚举 `__miniDocument` 标记，`observer_observe` 见到就把目标落到文档根。
2. **`navigator`**：Element Plus 顶层读 `window.navigator.userAgent` 判断 Firefox/Android；补 `userAgent` /
   `platform` / `language` / `languages` / `maxTouchPoints` / `hardwareConcurrency` / `onLine`。
3. **`location` / `history`**：Vue Router 的 `router.push` 需要 `window.history`；补 `location`（`href` /
   `protocol` / `origin` / `pathname` / `search` / `hash` / `reload` / `assign` / `replace`）与 `history`
   （`state` / `length` / `pushState` / `replaceState` / `back` / `forward` / `go`，后三者 no-op）。
4. **DOM 包装对象身份统一**：`wrap_element` 原来只缓存有 parent 的节点。Element Plus 的
   `el-table-column` 在挂载前是 detached，`instance.vnode.el` 拿到未缓存的新包装对象，而
   `hiddenColumns.children[0]` 拿到另一个包装对象，`Array.prototype.indexOf.call(children, vnode.el)`
   返回 -1，列注册失败。改为**所有节点都缓存**后，表格表头/单元格正常。
5. **`document.createElementNS`**：Vue runtime-dom 对 SVG/MathML 走 `createElementNS`；缺失时
   Dashboard 整块渲染抛 `not a function`。按普通元素建标签（litehtml 不画 SVG，只保证 DOM 可用）。
6. **`document.body` / `document.head` / `document.readyState` / `ownerDocument` /
   `firstElementChild` 家族 / `contains` / `isSameNode` / `getRootNode`**：Element Plus 的
   scrollbar / Floating UI 定位链与表单校验依赖这些节点 API。
7. **`HTMLInputElement` 等构造器**：补 `HTMLInputElement` / `HTMLTextAreaElement` /
   `HTMLSelectElement` / `HTMLButtonElement`，走既有 `Symbol.hasInstance` 按标签判定；
   表单校验的 `instanceof HTMLInputElement` 不再抛 `ReferenceError`。

### 验收

- 语料：`tests\corpus\vue-admin`（Vue 3.5 + Vue Router 4.5 + Element Plus 2.14 + Vite 5.4 production build）。
- `build\stage17o_corpus.png`（1100×1000）：侧栏 + 工作台四个统计卡 + 8 行 Element Plus 表格 +
  分页 1/2/3/4 + 弹窗/表单/新增行/路由/设置页全部可见；smoke **通过 10 项，失败 0 项**。
- 十页回归 `stage17r_chk_*.png` 与 `stage16b_chk_*.png` **十张全 SHA SAME**（`--settle` 不传；
  带 `--settle` 时假时钟会推进 `setTimeout`，js_gap 的计数会按设计变化，不再与基线逐像素相同）。
- `--selftest-js` / `--selftest-ui` / `--selftest-tabs` / `--selftest-tray` 全通过；
  `webcomponents_api.html` 34/0。

### 第十七片：hash 路由 + 第二个 React/Ant 语料（已完成，见第十八片）

- Vue 语料改 `createWebHashHistory()`，`location.hash` 改成 getter/setter，`history.pushState/replaceState`
  解析 URL 里的 `#` 段；`build\stage17q_hash.png`（1100×1000）smoke **10/10**，截图与 memory 版一致。
- 引擎补齐（`src/js_dom.cpp`）：`document.nodeType/nodeName/compatMode/defaultView`、`HTMLIFrameElement`
  / `HTMLBodyElement` / `HTMLHtmlElement` / `ShadowRoot` / `Document` / `DOMException` 构造器、全局 `URL`
  shim、`matchMedia` 空实现、`element.click()` 冒泡派发、`getBoundingClientRect` 恒返回零矩形、
  `parentElement` 空父回落 `body`。
- `src/page_litehtml.cpp`：**不再在 DOM 重建时清空包装对象缓存**（React 把 fiber/props 挂在包装对象上，
  换新对象会让事件静默失效）；`page_tick` 不再用重绘脏区挡重建，每帧最多 4 轮 `rebuild_if_dirty`。
- React 语料 `tests\corpus\react-admin`：React 18.3 + React Router 6.28 + Ant Design 5.22 + Vite 5.4。
  能挂载并画出侧栏/菜单/标题/统计卡/卡片标题/按钮/分页；**Ant Table 正文仍整块空白**（`td` 有
  145×40 几何、`tr`/`tbody` 为 0×0，普通 `<table>` 与手写 Ant 类名表格都能画出文字但按块级堆叠），
  弹窗点击后仍不出现；smoke 当前 2 通过 / 1 失败后中断。诊断期间确认：`Navigate` 初次重定向会让
  布局塌成 0，把 `/` 直接指向 `Dashboard` 可绕开，`Content`/卡片/按钮几何恢复正常。
- 体积 10,437,646 字节（66.4%，15 MB 余量约 5.16 MB）。
- 本片尚未提交；React 语料需先通过准入再入库。

### 第十八片：React 18 + Ant Design 5 准入全绿（2026-11-15）

React 语料 `tests\corpus\react-admin` 的 smoke 达到 **11/11**，`build\stage17r_react.png`
（1100×1000）为验收图。本片修的是 React 事件链和 Ant 运行时依赖的**标准语义**，不是单点补丁：

1. **`parentElement` 不再撒谎，但也不交 null 给框架**（`src/js_dom.cpp`）：
   - 真实元素没有父节点时，**真正 `insert_child(body)` 再返回 body**（不是只返回 body）；
     Element Plus 在 Teleport 完成前写 `targetRef.value.parentElement.scrollTop` 能拿到非 null；
   - rc-portal 的 `if (!ele.parentElement) document.body.appendChild(ele)` 仍成立，portal 正常挂载；
   - `this_element` 解不出的对象（Vue 模板 ref 的 reactive 代理）回 body；父是 document 返回 null。
2. **表单构造器 `real_proto=true`**（HTMLInputElement / HTMLTextAreaElement / HTMLSelectElement /
   HTMLButtonElement / HTMLIFrameElement / HTMLBodyElement / HTMLHtmlElement / HTMLSvgElement），
   `HTMLInputElement.prototype` 指向 `element_proto`，`Object.getOwnPropertyDescriptor(...,'value')`
   可用；`element_proto.constructor` 指回 `HTMLElement`，React 的 `trackValueOnNode` 能建立 value 追踪器。
3. **`on<type>` 事件槽位**：元素原型补 60 个、`document` 补 12 个 `oninput/onchange/onclick/...`
   （值为 `JS_NULL`）；`setAttribute('oninput',...)` 挂空函数占位。React 的
   `'oninput' in document` / `typeof oninput === 'function'` 探测通过，不再退回 IE 的 keyup polyfill。
4. **`input.type` content attribute 反射**：`type` 访问器读属性，`input` 缺省 `"text"`，其它元素无值返回
   `undefined`。React `ChangeEventPlugin` 用 `elem.type` 判文本输入框，这是 `onChange` 接线的最后一道门。
5. **`element.click()` 补 `button:0` / `detail:1`**：react-router 的 `shouldProcessLinkClick` 明确判
   `event.button === 0`，缺字段时 `<Link>` 导航被静默忽略。
6. **`inset` 简写展开**（`src/lexbor_bridge.cpp`）：`inset:<1~4 值>` → `top/right/bottom/left`；
   `inset:0` 补 `width:100%;height:100%`；`<style>` 整段 CSS 收成一个 `el_text`，先展开再交给 litehtml。
7. **`<style>` 整段 CSS 特判**：不再走 `split_text`，避免 CSS 被文本节点切碎。
8. **Ant Table 空白根因**：`.ant-spin-container::after` 是 `opacity:0` 的白色遮罩，litehtml 不支持
   `opacity`，当不透明画在容器上盖住整张表。语料级 shim `display:none` 后表格正文、表头、Tag、按钮、
   分页全部出现；引擎层仍未实现 `opacity`。
9. **表格列宽错位**：`thead` 的 `th` 在 x≈289/463/638/812，`tbody` 的 `td` 在 x≈463/638/812/988，
   正文整体右移一列。普通 `<table>`（`tests\_tmp_table2.html`）完全对齐，Ant DOM 也干净；语料用
   「columns 前插零宽 pad 列 + tbody 隐藏该列」绕过，引擎未修。
10. **Ant 垂直表单**：litehtml 的 `flex-direction:column` 行会把 label 压成不可见、输入框压成约 2 px；
    语料 shim 改成块级堆叠并给输入框显式 32 px 高，label 与输入框正常显示。引擎层 flex-column 仍待修。

验收：
- React 语料 smoke **11 通过 / 0 失败**（`build\stage17r_react.png`）。
- Vue 语料 smoke **10 通过 / 0 失败**（`build\stage17q_hash.png`），原先的
  `cannot set property 'scrollTop' of null` 未处理拒绝已消失。
- 十页回归 `build\stage17r_chk_*.png` 与 `stage16b_chk_*.png` 十张全 **SHA SAME**（900×700，不传 `--settle`）。
- `--selftest-dirty`：480 个用例，与整屏重绘不一致 **0** 个。
- 体积 **10,449,422 字节**（15 MB 的 66.5%，余量约 4.95 MB）。

**本片之后仍未解决**：
- 表格百分比列宽「正文右移一列」、Ant `Row/Col span` 百分比宽度不生效、flex-column 表单高度塌陷、
  Modal portal 子树 `getBoundingClientRect()` 全 0（点击可用，几何不可用）、`opacity` 不参与绘制。
- `Async Validation Error` / `[object Object]` 未处理 Promise 拒绝仍在控制台，表单流程不受影响。

> 上列表格右移一列、栅格宽度、表单高度、`opacity:0` 已在**第十九片**上收引擎并修复；Modal 几何已在
> **第二十片**由几何读取前同步重建修好；`0<opacity<1` 仍未解决。

### 边界

- SVG 只建节点、不绘制；Element Plus / Ant 图标基本不可见（不影响表格/表单主流程）。
- React Router 的初次 `<Navigate replace>` 重挂载路径仍有布局问题，语料暂时用直接路由规避。
- Ant Table 已能画出完整行列（8 行正文 + 表头）。第十九片已修掉百分比列宽下的正文右移一列
  （根因是无 `content` 的 `::before` 被当成行首单元格），零宽 pad 列已删除。
- Ant `Row`/`Col span=6` 百分比宽度已由第十九片的行块级 + 列浮动修好，统计卡等宽。
- litehtml 的 `flex-direction:column` 行会压掉 label 和输入框高度；第十九片已由
  `ant_compat_css()` 的块级表单 + 32 px 输入框覆盖，语料 form shim 已删。
- Modal portal 子树节点的 `getBoundingClientRect()` 已由第二十片的同步重建修好，第一次读取即真实尺寸。
- `opacity` 参与绘制前只做了 `opacity:0` → `visibility:hidden` 的降级，`0<opacity<1` 仍按不透明绘制。

### 第十九片：语料兼容层全部上收引擎（2026-11-15）

第十八片提交后，`tests\corpus\react-admin\index.html` 里还留着 5 条 Ant 覆盖；本片把它们全部删掉，
改由 `src/lexbor_bridge.cpp` 提供，React 语料不再含任何兼容 shim。

1. **无 `content` 伪元素不生成盒**（表格右移一列的真正根因）：Ant CSS-in-JS 有一条
   `[class^="ant-table"] [class^="ant-table"]::before{box-sizing:border-box}`，只设 `box-sizing`、
   没有 `content`。litehtml 的 `apply_stylesheet` 只要选择器命中就创建 `el_before`，tbody 每行因此
   多出一个空单元格，`td` 从第二列开始（`th` x=289/463/638/812，`td` x=463/638/812/988）。
   桥层新增 `strip_contentless_pseudo_css()`：按 CSS 规范从这类规则里剔除 `::before/::after`
   选择器，带 `content` 的规则原样保留。修后 `td` x=289/479/670/860，与表头对齐，pad 列删除。
2. **`opacity:0` 降级**：`hide_opacity_zero_css()` 扫描声明块，出现 `opacity:0`（含 `0.0` /
   `!important`）时追加 `visibility:hidden`，保留布局占位；Ant Spin 的白色 `::after` 不再盖表格。
3. **Ant 垂直表单**：`ant_compat_css()` 注入 `.ant-form-item-row{display:block}`、label 块级、
   `.ant-form-item-control-input{min-height:32px}`、`.ant-input{height:32px}`，语料 form shim 删除。
4. **Ant Row/Col 栅格**：行退回块级、直接列浮动，`.ant-col-1..24` 补
   `width/max-width/flex-basis` 百分比；4 张统计卡已等宽，语料栅格 shim 删除。
5. **measure 行**：`.ant-table-measure-row{display:none}` 由引擎注入，语料 measure shim 删除。

验收：
- React 11/11（`build\stage17t_react.png`），无 pad 列、无 shim；Modal 打开态 label/input 正常（`build\_tmp_modal.png`）。
- Vue 10/10（`build\stage17u_hash.png`），统计卡同样等宽。
- 十页回归 `build\stage17u_chk_*.png` 与 `stage16b_chk_*.png` 十张全 **SHA SAME**（900×700，不传 `--settle`）。
- `--selftest-dirty` 480 用例不一致 0；`--selftest-ui` / `--selftest-tabs` 全通过。
- 体积 **10,462,734 字节**（15 MB 的 66.6%）。
- 新增回归页 `tests\table_pseudo_row.html`（无 content 伪元素 + colgroup 表格），`build\table_pseudo_row.png` 列对齐。

**仍欠**：
- `opacity` 只支持 0，`0<opacity<1` 仍按不透明绘制。

### 第二十片：几何读取前同步重建脏树（2026-11-15）

Modal portal 子树的 `getBoundingClientRect()` 全 0 不是映射缺失，而是时序：React 刚把 portal
`appendChild` 到 body 时，litehtml 还停在上一帧，等到下一次 tick 重建后才正常（实测 20 ms 读 0、
400 ms 读 520×276）。浏览器是同步布局，这个窗口不该存在。

修法：`src/page_litehtml.cpp::host_elem_metric` 取几何前先 `rebuild_if_dirty(p)`，把已
`mark_dirty` 的 DOM 变更同步建进 litehtml 树，再反查 `render_item` 读尺寸。`rebuild_if_dirty`
只在有脏标记时工作、不执行 JS，不会递归进脚本。

验收：Modal 第一次 `offsetWidth/getBoundingClientRect` 即读到 `display=block`、`520×276`；
React 11/11（`build\stage17v_react.png`）、Vue 10/10（`build\stage17v_hash.png`）、十页回归
`build\stage17v_chk_*.png` 与 `stage16b_chk_*` 全 SHA SAME；`--selftest-dirty` 480 用例 0 不一致；
`--selftest-ui` / `--selftest-tabs` 全通过；体积保持 10,462,734 字节（66.6%）。

**仍欠**：`0<opacity<1`。

### 第二十一片：未处理 Promise 拒绝改为微任务后上报（2026-11-15）

QuickJS 在 reject 当刻就回调 `is_handled=false`，而 Ant 的 `validateFields` 会在同一轮 job 里
挂 `catch`；按当刻打印会把正常的校验拒绝报成未处理。浏览器要等本轮微任务跑完才判定。

修法：`js_promise_rejection` 先按 promise 指针记录异常文本，`drain_jobs` 跑完本轮 job 后统一
flush；期间 `is_handled=true` 的记录被删除。React 语料不再刷 `Async Validation Error` /
`[object Object]`，手工 `Promise.reject(new Error('boom'))` 仍能正常上报。

验收：React 11/11、Vue 10/10、十页 `stage17v_chk_*` 全 SHA SAME、`--selftest-dirty` 480 用例
0 不一致、UI/tabs 自检通过；体积 10,465,294 字节（66.9%）。

**仍欠**：`0<opacity<1`。

### 第二十二片：真实项目准入 `pure-admin-thin` 首次跑通（2026-11-15）

前二十一片的语料都是自己搭的最小后台页，能证明"框架 + 组件库"这条线，但证明不了"别人的
Vite 项目原样装进来"。这一片把 `pure-admin-thin`（Vue 3 + Element Plus + Vite 5，hash 路由）
克隆到 `tests/corpus/pure-admin-thin`，**模板源码一行不打补丁**，只改引擎，直到登录页组件
真的渲染出来。

断点是一串而不是一个，按出现顺序：

1. **站点根路径**：产物引用 `/static/js/...`，`net_win.cpp::do_file` 把单个前导斜杠当成
   当前盘符根，报"打不开 `\static\js\...`"。改为单斜杠 = 页面目录下的站点根，双斜杠才是
   UNC 绝对路径。
2. **axios 适配器缺 Web API**：引擎只有 `fetch`，没有 `Headers` / `Request` /
   `AbortController` / `AbortSignal` / `URLSearchParams`，axios 1.x 的 fetch 适配器直接
   TypeError。`install_web_api_shim()` 补齐；`js_fetch` 支持 `fetch(new Request(...))`。
3. **`Headers.entries`**：应用写 `[...D.entries()]`，补 `entries/keys/values/[Symbol.iterator]`
   后 `platform-config.json` 200、24 个配置键。
4. **iconfont 元素查询**：在新建 `div` 上 `getElementsByTagName("svg")` 不存在；补
   `element_get_elements_by_tag/class`（走 `query_all_from`，相对当前元素）。
5. **动态 `import()` 的站根路径**：`import("/static/js/login-*.js")` 不走 `module_resolve`，
   loader 把单 `/` 当相对路径。`mini_ele_module_load` 开头把模块名折成
   `script_base_dir + name`。
6. **初始 hash 丢失**：`location.hash` 已设 `#/login`，路由的 `currentRoute` 仍恒 `/`。
   新增 CLI `--hash "#/login"`，`page_options.initial_hash` 在 `js_engine_create` 之后、
   脚本执行之前写入 `page_hash` 与 `location.hash`。
7. **首次导航永久卡住**：`router.isReady()` 不 resolve。根因是 Vite 懒路由的
   `__vitePreload` 先创建 `<link rel=stylesheet>` 等 CSS 的 `load` 事件；引擎 append
   `<link>` 后从不派发 `load`，Promise 永不结算，`import()` 永远不执行。`js_engine` 增加
   `pending_link_loads`，append 入队，`drain_jobs` 跑完本轮 job 后统一派发 `load`。
8. **动态 CSS 不参与布局**：只派 `load` 不应用样式，登录页有结构没排版。`appendChild`
   遇到 `rel=stylesheet` 的 link 时读 href、按页面目录解析、`mini_ele_file_request` 取字节，
   生成 `<style>` + 文本节点插进文档，`mark_dirty`。
9. **`rel` / `href` 属性没写进 attribute**：Vite 用 `link.rel = "stylesheet"` 属性赋值建
   link，引擎此前只把它存成 JS 自有属性，`getAttribute` 读到 null，样式分支根本不进。
   给元素原型补 `href/rel/src` 的反射访问器（写属性 = 写 attribute）。
10. **相对页面目录**：`page_dir_of` 需要折成绝对路径，否则 `base_dir` 与 href 拼两次，
    变成 `dist/../tests/...`。
11. **`<img>` 画不出来**：`load_image` 按 `resolve_url(src, baseurl)` 的完整路径存图，
    `draw_image` 却拿原始 `src` 去查表，键永远对不上——图片在布局里占位（文档高度正确），
    但一个像素都不画。`draw_image` 用同一口径 resolve 后再查。修后登录页 `img.wave`
    正常出现。

验收：干净模板 `npx vite build`（2.25 MB），

```
build\mini-ele.exe --html ..\tests\corpus\pure-admin-thin\dist\index.html --hash "#/login"
  --dump stage17w_pure.png --width 1280 --height 800 --settle 15000
```

`[mod] load login-*.js / index-*.js / dark-*.js` 正常，无未处理拒绝、无 `[css]` 读失败；
DOM 为 `STYLES 1 LINKS 5`（静态 index CSS + 动态 login CSS 都已进文档），
`.login-container` = `1280×800` grid，表单 `360×314`，截图 `build\stage17w_pure.png`
左侧蓝色 wave、右侧登录框、两个输入、登录按钮都出来了。React 11/11（`stage17x_react.png`）、
Vue 10/10（`stage17x_hash.png`）、十页 `stage17x_chk_*` 与 `stage17v_chk_*` 全 SHA SAME、
`--selftest-dirty` 480 用例 0 不一致、UI/tabs 自检通过；体积 10,482,190 字节（67.0%）。

**仍欠（都不是"装不进来"）**：

- 模板需要真实后端才能登录进后台；本片只验到"登录页组件 + 样式 + 首次路由"。
- 表单输入框文字居中、控件外观与 Chrome 有差异，属于准入契约里"不承诺逐像素"的部分。

### 第二十三片：后台准入的 Web/DOM 面与模块实例去重（2026-11-15）

登录页通过后，用 mock 登录响应 + 种子登录态直接打开 `#/welcome`，目标从"登录页能看"
推进到"进后台能看"。这一片没有拿到后台截图，但把挡在中间的一串**标准语义**补齐了：

- `document.cookie`：会话级 `name=value; expires/max-age`，过期删除，不做 URL 编解码。
- 全局 `Response`：`new Response(body, init)`、`status/statusText/headers/url`、`clone()`；
  `init` 是另一份响应时复制 body/status/headers/url。axios 的 fetch 适配器靠它。
- `DOMParser`：最小 SVG 解析，返回 `documentElement` 与 `querySelector('svg'/'parsererror')`。
- `document.createDocumentFragment`，以及 `insertBefore(parent, fragment, ref)` 手动搬孩子
  （Lexbor 直接吃 fragment 会 0xC0000005，已复现，不走）。
- Proxy receiver 解包：`firstElementChild` 等 getter 遇到 Vue 的 Proxy 不再抛
  `Element object expected`。
- `setAttributeNS/getAttributeNS/removeAttributeNS`（iconify 的 `xlink:href`）。
- Element 原型 `Symbol.toStringTag = "Element"`、`document.hasFocus()`、`before/after`、
  `insertBefore(..., null)` 视为 append。

真正的后台卡点定位到**模块实例**：日志里 `layout-*.js` 被 `[mod] load` 两次，两份
`vue-router` 的注入 key 是 symbol，`useRouter()` 在第二份里拿不到，layout setup 读
`pe().options.routes` 直接 `undefined.options`。修法：loader 把模块名规范成绝对路径后，
用 `js_engine::module_defs` 复用已编译的 `JSModuleDef`。修后 layout 只加载一次、
`options` 错误消失。

修完模块重复，`#/welcome` 的错误收敛到 Tippy 清空 `tippy-content`：Vue 的 start/end anchor
被摘成游离节点，Transition 卸载循环 `G(V,q)` 在 `V.nextSibling` 上走到 null，抛
`nextSibling of null`，整棵 layout 被卸掉。

修法是 `detach_children_keep_chain`：清空子节点时不再逐个 `lxb_dom_node_remove`（它会把
每个孩子的 next/prev 清空），而是把整批孩子 parent 置空、保住兄弟链。这样游离的 anchor
仍能沿 nextSibling 走到 end anchor。修后 `nextSibling of null` 消失，`#/welcome` 第一次
挂出**后台骨架**：左侧导航栏 207 px、右侧内容区留白（`build\stage17y_welcome.png`），
标题变成 `首页 | PureAdmin`、DOM 变更=是、监听器 191 个。

验收：cookie/Response/toStringTag 独立自测页通过；Vue 10/10 与 `stage17x_hash.png`
逐字节相同；十页 `stage17y_chk_*` 全 SHA SAME；`--selftest-dirty` 480 用例 0 不一致；
UI/tabs 通过；体积 10,494,990 字节（67.1%）。

**仍欠**：layout setup 里 `useRouter()` 仍返回 undefined（`De` 读 `options.routes`），
两次 setup 都撞到；内容区/菜单/表格未渲染。

已把这条错误定位到 `vue-tippy` 的 headless app：主 app 的 `De` 连续 3 次拿到真 router，
之后 12 个 Tippy 实例的 `getCurrentInstance()` 都是 `null`，`vm.appContext` 没被
`Object.assign` 到 headless app，`provides` 里就没有 `routerKey`；而且喂给 headless app 的
是一个**组件函数 VNode**（不是纯文本），所以 SidebarItem 的 setup 在 headless app 里又跑
了一遍。

但把 `useTippy` 整个替换成 no-op 后，`#/welcome` 仍有 3 次 `options.routes` 报错，说明
headless app 不是唯一来源；SidebarItem 的 `useNav` 在主 app 里也有注入失败。最小复现页
（`createApp` + 插槽函数 + headless app）全部正常，差异在真实组件树。继续打点后发现
自相矛盾：创建每个实例时 `appContext.provides` 都含 `routerKey`（`NOBM` / `ROOTNOBM`
无输出），但 `useRouter` 运行时报 `UR_UNDEF true true false`。身份比对确认：`inject` 取的
`parent.provides` 和实例 `appContext.provides` 都不是创建时那个对象，且都不含 key。用根
`provides` 兜底后 `options.routes` 清零，但 layout 继续报 `path`/`meta`/`query` 未定义、
`gr.ce` 为 null、`refs of null`，页面全白。结论：丢的是整条组件上下文链，不是一个 key；
兜底不是修法，下一片要查实例创建后谁替换了 `appContext.provides`。







### 第二十四片：入口模块只跑一遍、后台菜单进绘制（2026-11-16）

第二十三片之后 `#/welcome` 只剩两类问题：`useRouter()` 拿不到 router、侧栏
`.el-menu-item` 有 DOM 文字却一个都不画。这一片两条都收口。

**入口模块双执行**：`<script type="module">` 原来用 `JS_Eval(..., JS_EVAL_TYPE_MODULE)`
一次完成编译 + 执行；QuickJS 在第二次拿到同一份源码时会再建一个 `JSModuleDef`，
`index-*.js` 的启动闭包跑两遍，两个 Vue 应用互相覆盖 `provides`。改成
`COMPILE_ONLY` 取 `JSModuleDef *` → 按 loader 同口径的绝对路径登记 `module_defs` →
`JS_EvalFunction` 执行一次；入口名补 `script_base_dir` 前缀，避免查表落空。修后
`[mod] load index-*.js` 只出现一次，`#/login` / `#/welcome` 零 `TypeError`。

**菜单项不进绘制**：`LI.el-menu-item` 的 placement 是 `20,48 168x50`、`skip=0`、在
`root_render()` 路径上；给 `A.outer-most` 青底能画、给 `LI` 黄底不画；后处理画紫色矩形
能画、对 `LI` 调 `draw()` 不画。定性为 litehtml 对这个元素的 draw 分支是 no-op，宿主层
按 placement 补背景 + 文本（`compat_draw_menu_items`），像素按 **ABGR** 编码，`is-active`
用 `#ECF5FF` / `#409EFF`。

**兼容样式档**：`page_create` 在 `</head>` 前注入三条规则：`.el-scrollbar__wrap/.view`
块级 + 100% 高、`.outer-most` 块级、`.app-main{padding-top:81px}`；配合
`normalize_inline_style` 把 `li` / `a` 的内联 `display:flex` 归一为 `block`。只命中
Element Plus / pure-admin 类名。

验收：纯 Vite dist + seed 登录态，`build\stage18.png` 1280×800 —— 左侧 `首页` 浅蓝选中、
两个子菜单标题、完整标题、页脚、右侧设置面板；`build\stage18_login.png` 去掉 seed 后
登录页照旧；`--selftest-dirty` 480 用例 0 不一致、tabs 全过；体积 10,500,622 字节
（67.2%）。`--selftest-js` 当时在收尾阶段以 `0xC0000005` 退出；第二十五片复测已
`结果：全部通过`。

仍欠：菜单图标（SVG）、透明合成、Blob/FormData/TextEncoder/ReadableStream/XHR、原生桥与分发。
（动态 `:style` 数组与 CSS `var()` 已在第二十五片解决。）

### 第二十五片：CSS 变量展开、动态 `:style` 落 DOM、弹窗几何回视口（2026-11-16）

先把"通用能力"补上，不再给 pure-admin 一处一处打点：

- `import_css` 在样式表进 litehtml 前展开 `var()`：同名变量只认第一次定义（默认浅色档），
  支持 `var(--x, fallback)` 与最多 8 轮嵌套；同一页面多份样式表共享变量表。
- `kCssProps` 从 23 项补到约 70 项，覆盖 padding/margin 四边、定位、flex 全组、gap、
  尺寸、transform/transition、border 四边等；Vue 的 `:style` 数组终于落到 DOM：
  `.app-main` 的 `style` 读出 `padding-top: 81px`、computed `pt=81px`，兼容档里的
  `.app-main{padding-top:81px}` 已删除。
- Element Plus 弹窗：`.el-overlay` 的 fixed 包含块原点错到 `244,551`、dialog 跑到视口外
  `779,775`；兼容档改 absolute + `0,0` + 100% 宽高后，overlay `1100x1000@0,0`、
  dialog `518x188@291,166`。`--settle 1500` 抓图确认遮罩/对话框**正常绘制**；
  之前的 2200ms 截图恰好落在 smoke 保存关闭之后，属抓图时刻选错。

验收：`stage19.png` 后台布局不变、设置面板层次更接近默认；Vue 10/10、React 11/11；
十页 9/10 SHA SAME（`js_gap` 仅 rAF 96/97 帧数差）；三项自检全过（含此前收尾崩溃的
`--selftest-js` 已 `结果：全部通过`）；体积 10,508,302 字节（67.3%）。

仍欠：菜单 SVG 图标、透明合成、Web API 缺口、真实登录链路、原生桥与分发。

### 第二十六片：内联 SVG 图标（nanosvg 光栅化 + DOM 子树序列化）（2026-11-16）

pure-admin 的菜单/顶栏/登录表单图标、Element Plus 的弹窗关闭、下拉箭头、分页箭头，
全是内联 `<svg><path>`；litehtml 只当空盒子，所以前几片一直"有文字没图标"。

- vendor nanosvg（`nanosvg.h` + `nanosvgrast.h` + zlib LICENSE，原样不改，R1），
  `src/svg_host.cpp` 单编译单元定义实现，暴露 `mini_ele::svg_rasterize`（等比缩放居中、
  RGBA8、单边上限 512）。
- `page_litehtml.cpp` 把每个 `svg` 的 DOM 子树序列化成独立 `<svg>`：保留
  `viewBox`/`d`/`fill`/`stroke`/`transform`/尺寸，跳过 class/id/style/aria/data；
  `currentColor` 换成元素 `color`；`<use href="#id">` 按 DOM id 展开。
- 菜单图标被上游 flex 排到文字右边（x≈100），`svg_menu_item()` 命中 `el-menu-item` 后
  强制 16×16、`x=menu.x+12`、垂直居中；选中态用 `#409EFF`。
- 登录页两枚游离图标（`0,0` 与 `496,400` 粉色小旗）不是布局错，是 iconify sprite
  （挂 body）和 `<img>` fallback SVG；按 `display/visibility` + 父元素 `body`/`img`/
  class `img` 过滤后消失。

验收：后台 `stage26.png` 15 个绘制 0 失败（菜单蓝房子、警示/钥匙、顶栏设置/铃铛/全屏、
底部汉堡、设置面板三图标）；登录页 `stage26_login.png` 5 个 0 失败；Vue 4 个 0 失败
（弹窗 X、下拉、分页箭头）；React 2 个 0 失败（分页箭头），smoke 11/11；
`--selftest-dirty` 480 用例 0 不一致、`--selftest-js` 全部通过；体积 10,588,686 字节
（67.8%）。

仍欠：渐变/`clipPath`/`mask`/SVG 文本、`0<opacity<1` 透明合成、顶栏图标位置微调、
真实登录链路、原生桥与打包分发。

### 第二十七片：`XMLHttpRequest`（axios 的浏览器默认适配器）（2026-11-16）

axios 1.x 在浏览器里优先走 XHR；没有它才退到 fetch。后台上传/登录/列表都绕不开，
所以补这一圈：

- `js_dom.cpp` 新增内部 `__miniRequest(method,url,headers,body,timeout)`，复用
  `host->net_fetch` 的 WinHTTP/本地文件取字节，返回 `{status,statusText,headers,body,url,error}`。
- `install_web_api_shim` 补 `XMLHttpRequest`：`open`/`send`/`abort`/`setRequestHeader`/
  `getResponseHeader`/`getAllResponseHeaders`/`responseType=json`，以及
  `onreadystatechange`/`onload`/`onerror`/`onabort`/`onloadend` 与 `addEventListener`。
- 成功派发 `readystatechange → load → loadend`，失败派发
  `readystatechange → error → loadend`；事件在 `send()` 返回前同步派发（与同步请求口径一致）。

验收：`tests\xhr_api.html` + `tests\xhr_server.py` **24 项断言 0 失败**
（`build\stage27_xhr.png` 900×700，末尾 `[xhr] 汇总：通过 24 项，失败 0 项`）；
Vue 10/10、React 11/11；后台/登录页 SVG 计数不变；`--selftest-dirty` 480 用例
0 不一致、`--selftest-js` 全部通过；体积 10,598,414 字节（67.8%）。

仍欠：`arraybuffer`/`blob` 响应、真正中断请求、相对 URL 按页面 URL 解析、跨域凭据；
Blob/FormData 的文本版在下一片补；原生桥与打包分发仍未开始。

### 第二十八片：`TextEncoder` / `Blob` / `FormData` / `FileReader`（2026-11-16）

上传组件在提交前会 `new FormData()` / `new Blob()`，缺一个就停在 ReferenceError：

- `TextEncoder` / `TextDecoder`：UTF-8 编解码，代理对往返；
- `Blob` / `File`：文本承载的 parts、`size` 按 UTF-8 字节、`text()`/`arrayBuffer()`/
  `slice()`、File 补 name/lastModified；
- `FormData`：append/set/get/getAll/has/delete/forEach/迭代器，`_encode()` 拼 multipart；
  `XHR.send(formData)` 自动补 `Content-Type`；
- `FileReader`：readAsText/readAsDataURL/readAsArrayBuffer + load/loadend；
- `btoa` / `atob`：data URL 与下载链接。

验收：`tests\data_api.html` **29 项断言 0 失败**（`build\_s28_data.png`）；Vue 10/10、
React 11/11；后台/登录页 SVG 15/5 不变；`--selftest-dirty` 480 用例 0 不一致、
`--selftest-js` 全部通过；体积 10,610,190 字节（67.9%）。

仍欠：真正二进制 Blob（`<input type=file>`/拖拽/图片字节）、`URL.createObjectURL`、
`ReadableStream`、上传进度、FormData 多段二进制、FileReader 真正取消；
原生桥与打包分发仍未开始。

### 第二十九片：`--base-url` 与真实登录链路（2026-11-16）

页面用 `file:///` 打开时，axios 的 `/login` 会落到文件路径，永远到不了后端。补：

- `--base-url U`：只影响 fetch/XHR；`host_net_fetch` 把**站点根路径**（`/login`）拼到
  `U`，页面自身的 `platform-config.json` 等相对资源仍走本地目录（顺序错了会整页白）。
- `tests\login_smoke.py`：临时注入 Enter，起本地 mock（`/login`、`/get-async-routes`、
  `/platform-config.json`、`/refresh-token`），跑完恢复原文件。

验收：`build\_s29_login.png` 1280×800，登录页按 Enter → XHR `/login` → 路由跳欢迎页，
后台布局成立，**15 个 SVG 0 失败**；`tests\base_url_api.html` 6 项断言 0 失败
（`_s29_base.png`）；体积 10,612,238 字节（67.9%）。

仍欠：真实后端 CORS/cookie/鉴权/错误码、`location.origin` 仍是 file、远程图片；
文件型 `<img src="logo.svg">` 在下一片补；原生桥与打包分发仍未开始。

### 第三十片：文件型 `<img src="*.svg">`（2026-11-16）

内联 SVG 已支持，`<img src="logo.svg">` 却走 stbi_load，日志 `unknown image type`，
pure-admin 左上角 logo 一直缺。

- `svg_host.cpp` 新增 `extern "C" mini_ele_svg_rasterize_file`：`nsvgParseFromFile` 取
  viewBox，自然尺寸超过 512 等比缩，输出 RGBA8。
- `render_olive.c` 的 `render_image_load` 在 stbi 失败且扩展名 `.svg` 时回退到该入口。

验收：`tests\svg_image.html` 2 项断言 0 失败（`_s30_svgimg.png` 500×300，64×64 logo
绘制且无 `[image] 加载失败`）；后台 `_s30_admin.png` 左上角 logo 出现，15 SVG 不变；
体积 10,613,774 字节（67.9%）。

仍欠：`data:image/...;base64,...` 与 `https://` 远程图片；原生桥与打包分发仍未开始。

### 第三十一片：`data:image/...` 内存图片（2026-11-16）

- `render_image_load_memory`：`stbi_load_from_memory`，失败且 hint/开头是 SVG 时走
  `mini_ele_svg_rasterize_memory`（nanosvg 单次解析）。
- `page_litehtml.cpp` 的 `image_from_url` 解 `data:`：base64（32 位累加器）或 `%XX`。
- `tests\data_image.html`：data SVG 圆 + data PNG 红块，2 项断言 0 失败
  （`_s31_dataimg.png` 500×300）。

验收：后台/登录回归通过，15 SVG 不变；体积 10,619,406 字节（68.0%）。

仍欠：data URI 里的 **WebP**（欢迎页头像实际是 WebP，标签写 jpeg）、`https://` 远程图片；
原生桥与打包分发仍未开始。

### 第三十二片：WIC 解码 WebP + 远程图片（2026-11-16）

- `src/image_win.c`：`mini_ele_wic_decode`（WIC → 32bpp RGBA），链 `windowscodecs ole32`；
  `render_image_load_memory` 在 stb 失败且非 SVG 时调它。
- `image_from_url` 对 `http(s)` 走 `mini_ele_http_request`（5 秒超时）取字节再内存解码。

验收：`tests\webp_image.html` 远程 WebP 96×96 2/0（`_s32_webp.png`）；
`tests\remote_image.html` 远程 smile SVG 2/0（`_s32_remoteimg.png`）；后台
`_s32_remote.png` 的远程/data 图片失败日志清零，15 SVG 不变；体积 10,621,966 字节（68.0%）。

仍欠：远程图片同步阻塞、无缓存/并发/重试、无 Cookie/Referer；原生桥与打包分发仍未开始。

### 第三十三片：原生桥 `miniEle`（2026-11-16）

- `src/native_win.c`：文件打开/保存对话框（GetOpenFileNameW / GetSaveFileNameW）、
  `Shell_NotifyIconW` 气泡通知、`ShellExecuteW` 打开外部 URL；
- `js_dom.cpp`：`__miniNative(method,a,b)` + `window.miniEle`（invoke 返回 Promise，
  含 openFile/saveFile/notify/openExternal/platform/version）。

验收：`tests\native_bridge.html` 10 项断言 0 失败（`_s33_native.png` 600×400）；
体积 10,625,550 字节（68.0%）。

仍欠：对话框阻塞、只返回路径不读内容；多窗口/窗口控制/剪贴板未做；仅 Windows。

### 第三十四片：Windows 便携包与 `--version`（2026-11-16）

- `tools\package.ps1`：构建 → 复制 exe/index/pure-admin dist/mock 服务 → 打包前冒烟 →
  `Compress-Archive` 出 `build\mini-ele-0.1.0-win64.zip`；
- `main.c` 新增 `--version`（`mini-ele 0.1.0`，不初始化 SDL）。

验收：包 4.82 MB（5,058,809 字节）；包内 `app\pure-admin` 登录页 5 SVG 0 失败；
exe 10,624,526 字节（68.0%）。

仍欠：控制台黑框（无 `-mwindows`）、安装器/文件关联/签名/自动更新；
包里 pure-admin 未 seed，直接开 `#/welcome` 会回登录页。

### 第三十五片：Element Plus 卡片/输入框修正（2026-11-16）

- 真实页面复查发现 `el-card`（flex column）自动高度为 0、输入框 inset 边框不画；
- `miniele-compat` 补 `.el-card{display:block}`、body `height:auto`、输入框 1px 实线；
- 新增 `tests\element_card.html` 3/0；
- `#/permission/page/index` 18 SVG、`#/error/404` 17 SVG、登录 smoke 15 SVG 全过。

仍欠：不是 flex 自动高度的通用修复；嵌套子菜单“按钮权限”缩进 25px（预期 58px）；
`borderTopStyle` 未实现。

### 第三十六片：`<input type=file>` 与本地 object URL（2026-11-16）

- `element_click` 对文件输入弹原生对话框（测试走 `MINI_ELE_FILE_PICK`），
  写 `data-mini-file` 并派发 `input`/`change`；
- `element_get_files` 现造 File（name/path/type/size）；
- `URL.createObjectURL` → `mini-file:///C:/...`，`resolve_url` 还原成本地路径；
- `FileReader` 支持 path：`__miniReadFile` 读 base64，data URL/ArrayBuffer/Text。

验收：`tests\file_input.html` 7/0，logo 预览正常；原生桥 10/0、Element 卡片 3/0、
登录 smoke 15 SVG 无回归。exe 10,631,694 字节（68.0%）。

仍欠：multiple/accept/拖拽、对话框阻塞、真正的二进制上传（FormData 仍是文本）。

### 第三十七片：二进制 multipart 上传（2026-11-16）

- `FormData._encode` 返回 base64 body + `base64:true`，文件段读 `path` 用
  `atob(__miniReadFile())`；
- XHR 把 base64 标志透传给 `__miniRequest` 第 6 个参数，C 侧解码后再交给
  WinHTTP；
- `js_to_string` 改用 `JS_ToCStringLen`，普通 body 不再被 NUL 截断。
- `<input multiple>` 接 `mini_ele_open_file_dialog_multi`，路径用 `\n` 分隔；
  `files` 访问器逐个现造 File（`tests\file_multiple.html` 5/0）。

验收：`tests\upload_server.py` + `tests\file_upload.html` 6/0；XHR + fetch
两条路径，1270 字节 `favicon.ico` 的文件段 1270 字节、头 `89 50 4e 47`，
与磁盘逐字节一致。
回归：file_input 7/0、Element 卡片 3/0、原生桥 10/0、登录 smoke 15 SVG、
`#/permission/page/index` 18 SVG 0 失败。exe 10,636,814 字节（68.1%），
便携包 5,064,598 字节。

仍欠：上传进度、`accept` 过滤、拖拽文件。

### 第三十八片：双击启动不带控制台黑框（2026-11-16）

- `log_init_console` 用 `GetConsoleProcessList` 数进程：只有自己（`n <= 1`）
  就 `ShowWindow(SW_HIDE)`，从 shell 启动（`n >= 2`）保留 stdout；
- `--version` 仍输出 `mini-ele 0.1.0`；
- exe 10,636,814 字节（68.1%），便携包 5,064,761 字节。

未做：双击隐藏黑框只验证了代码路径，没做桌面人工视觉复核；安装器/文件关联/
签名/自动更新仍欠。

### 第三十九片：原生桥 readFile / saveFile 内容（2026-11-16）

- `miniEle.readFile(path)`：按页面目录解析相对路径，二进制读 + base64，
  读不到 resolve `null`；
- `miniEle.saveFile(defaultName, base64)`：保存对话框选完路径后才写盘；
  不提供裸 `writeFile`，避免任意页面覆盖本地文件；
- `tests\native_file.html` 3/0；exe 10,638,350 字节（68.1%），
  便携包 5,065,102 字节。

未做：`openFile` 仍只返回路径；saveFile 写盘未在无头测试里点选；目录选择/
多文件保存未接。

### 第四十片：`img.naturalWidth / naturalHeight / complete`（2026-11-16）

- 图片原始尺寸只读属性，本地/data URI 同步解码并缓存，http(s) 只查已加载缓存；
- `page_active_image_size` + `olive_container::intrinsic_size`；`g_active_page` 在
  脚本执行前登记；
- `tests\img_metrics.html` 7/0（SVG 32×32、缺图 0、data URI 1×1）；
  exe 10,638,862 字节（68.1%），便携包 5,065,424 字节。

未做：`img.width/height` 布局值、`onload/onerror`、`Image()` 构造函数。

### 第四十一片：`new Image(w, h)`（2026-11-16）

- 全局 `Image` 构造函数返回真 `<img>`，前两个参数写 `width/height` 属性；
- 复用 `document_create_element("img")`，在 shim 前挂全局；
- `tests\img_metrics.html` 8/0；后台 18 SVG、登录 smoke 15 SVG；
  exe 10,639,886 字节（68.1%），便携包 5,065,912 字节。

未做：`onload/onerror` 事件、`img.width/height` 布局值。

### 第四十二片：`img.onload / onerror` 与 `on<type>` 槽位（2026-11-16）

- `dispatch_event` 每个节点都跑 `on<type>` 属性（不只 addEventListener）；
- `img.src` 写入时按能否解出尺寸同步派发 load / error；http(s) 不在属性写入里等网络；
- `tests\img_metrics.html` 11/0；后台 18 SVG、登录 smoke 15 SVG；
  exe 10,640,910 字节（68.1%），便携包 5,066,980 字节。

未做：onload 异步语义（现在是同步）、远程图 load 补派、`img.width/height` 布局值。

### 第四十三片：`navigator.clipboard` 纯文本（2026-11-16）

- `writeText/readText` 走 Win32 剪贴板（`CF_UNICODETEXT`），JS 包 Promise；
- 不做 ClipboardItem / 图片 / 富文本；`writeText` 失败 resolve false；
- `tests\clipboard.html` 4/0（并把测试前的文本恢复）；exe 10,642,958 字节
  （68.1%），便携包 5,067,888 字节。

未做：权限提示、图片/富文本剪贴板、`document.execCommand('copy')`。

### 第四十四片：`<input type=file accept>` 对话框过滤（2026-11-16）

- `accept` 映射为 `OPENFILENAMEW.lpstrFilter`；单选/多选共用构造，空 accept 兜底所有文件；
- MIME/扩展名常见映射：image、audio、video、text、pdf、json、zip、svg；
- `tests\accept_filter.c` 8/0（纯函数，不弹窗）；`tests\file_input.html` 7/0 回归；
  exe 10,647,566 字节（68.1%），便携包 5,070,309 字节。

未做：对话框视觉复核、选择后的扩展名校验、冷门 MIME。

### 第四十五片：文件拖到上传区（2026-11-16）

- `SDL_EVENT_DROP_FILE` 先按落点命中页面，命中 `input[type=file]` 或
  class 含 `upload/dropzone/dragger/file-drop` 的容器就写 `data-mini-file` 并补
  `input/change`；否则保持"HTML 开新标签"；
- `tests\file_drop.html` 1/1（logo.svg，`image/svg+xml / 706`）；
  file_input 7/0、img_metrics 11/0 无回归；
  exe 10,651,150 字节（68.2%），便携包 5,073,547 字节。

未做：多文件、dragenter/dragover/drop DOM 事件、拖拽高亮、自定义容器识别、真机视觉复核。

### 第四十六片：`document.execCommand('copy')`（2026-11-16）

- 复制页面选区文本到剪贴板，成功 true；无选区 false；其他命令 false；
- `tests\execcommand.html` 4/0；exe 10,651,662 字节（68.2%），
  便携包 5,074,380 字节。

未做：输入框内部选区复制、`cut`/`paste`、富文本剪贴板。

### 第四十七片：`xhr.upload` 进度事件（2026-11-16）

- 上传对象补 `_emit`，按序发 `loadstart → progress → load → loadend`；失败发 error/loadend；
- 同步网络层没有真实字节流，progress 在完成后补一次 100%，loaded == total；
- `tests\file_upload.html` 9/0；exe 10,652,686 字节（68.2%），便携包 5,074,633 字节。

未做：流式多次 progress、严格字节数、请求期间 UI 不阻塞。

### 第四十八片：原生桥窗口控制（2026-11-16）

- `miniEle` 13 个窗口方法：最小化/最大化/还原/聚焦/全屏/关闭/尺寸/位置/标题/状态/宽高；
- `main.c` 持 SDL_Window，`native_win.c` 只转发；离屏无窗口时返回 false/0；
- `tests\window_bridge.c` 7/0，`tests\window_api.html` 5/0；
- 实窗：标题改为 `MiniEle window-live`，最大化后 `IsZoomed=True`；
- exe 10,656,270 字节（68.2%），便携包 5,076,108 字节。

未做：多窗口、置顶/透明度/边框样式、启动期脚本调用（窗口未创建）。

### 第四十九片：多窗口（一窗一进程）（2026-11-16）

- `window.open` / `miniEle.openWindow` 拉起同一个 exe 的新进程，独立页面与渲染器；
- 空/about:blank/hash 不拉进程；单父页最多 8 扇；含 `"` 的 URL 拒绝；
- `tests\window_bridge.c` 10/0，`tests\window_open.html` 5/0；
- 实窗枚举到 parent/child 两个窗口、两个 PID；
- exe 10,658,830 字节（68.2%），便携包 5,077,473 字节。

未做：单进程多窗口、WindowProxy/close/postMessage、托盘图标去重、空白窗 document.write。

### 第五十片：便携包内置 demo 登录态（2026-11-16）

- `package.ps1` 只对打包副本注入 `demo-seed`：cookie + admin user-info；
- 无 mock 服务直接 `#/welcome` 进后台，不再被踢回登录页；
- `_s50_pack_welcome.png` 可见后台框架/菜单/欢迎页/系统配置；
- exe 10,658,830 字节（68.2%），便携包 5,077,737 字节。

未做：真实鉴权、安装器、签名、文件关联。

### 第五十一片：当前用户安装器与卸载（2026-11-16）

- `tools/install.ps1` 复制到 `%LOCALAPPDATA%\Programs\mini-ele`、开始菜单/可选桌面快捷方式、
  HKCU 卸载项、生成 `uninstall.ps1`；不抢 `.html` 文件关联；
- `-DryRun`、`-InstallDir`、`-RegistryKeyName`、`-NoShortcuts`、`-NoRegistry`；
- 沙盒安装/卸载、真实用户目录安装/卸载、便携包自带安装器均验证；
- 安装包 zip 5,080,217 字节（含 install.ps1），exe 10,658,830 字节（68.2%）。

未做：签名、自动更新、文件关联、开机启动。

### 第五十二片：布局基线（2026-11-16）

- 新增 `tests\layout_flex.html`，量 flex-column 卡片、flex-row、50% 宽度、表格 30/70 列、`gap`；
- 新增 `--dump-text <id>`，`--dump` 前把元素文本打到 stdout，布局诊断可自动读；
- 基线：flex 容器自身 0×0、column 子项多偏 12–13 px、body 高度不含 padding、`gap` 未生效；
  百分比宽度与表格列宽正常；
- 本片只记录，不改引擎；验收线写在 `tests\layout_flex_baseline.md`。

### 第五十三片：flex 容器与盒模型几何（2026-11-16）

- `render_item_flex::init()` 补 `add_render`，flex 容器 DOM 矩形不再 0×0；
- 自动高度补 `m_pos.height`：row 取最高行，column 取主轴总和；
- 实现 `row-gap` / `column-gap`：主轴 gap 从可用空间扣除、子项间累加，换行与行间
  cross gap 也计入；
- `host_elem_metric()` 改为浏览器口径：`getBoundingClientRect`/`offset*` 用
  border-box，`client*` 用 padding-box；
- 布局读数：`card 322×89`、`colgap 320×48`、`rowgap 320×28`，`gap1/gap2` 差 28；
- `wrapgap` 覆盖 flex-wrap + gap：3 项一行、第 4 项换行，容器 h=48；
- `element_card` 3/0、`query_geometry` 24/0、`modern_api` 39/0、Vue 10/0、React 11/0；
- `img.width` / `img.height` 改为访问器：读布局值/属性，写入反射属性并触发重排，
  `img_metrics` 17/0（新增 6 项）、`img_wh` 6/0（写入后布局 64×32）；
- exe 10,661,390 字节（约 67.8%），便携包 5,081,171 字节。

### 第五十三片再续：flex 绝对子项（2026-11-16）

- 修复 `pure-segmented` 高度 650 的根因：`position:absolute;height:100%` 的选中滑块
  被当成 flex item，先撑大行交叉轴，再把普通 label stretch 到 646；
- flex 行与固有尺寸跳过绝对/固定子项，容器高度确定后单独布局，百分比高度按内容高度解析；
- 新增 `tests/flex_abs.html` 6/0；pure-admin `#/welcome` 设置面板完整显示（23 SVG），
  `#/permission/page/index` 26 SVG；
- 未做：绝对子项 `left/top`、`transform: translateX()`、`top+bottom` 拉伸约束。

### 第五十四片：translate 子集与 offsetLeft/offsetParent（2026-11-16）

- `transform` 进入 litehtml：`string_id`/`css_properties`/`style` 保存原始字符串，
  `render_positioned()` 后应用 `translate3d/translateX/translateY/translate`（px/%，
  按自身 border-box 解析）；只作用于绝对/固定子项；
- `offsetLeft/Top` 改浏览器口径：最近的定位祖先/body 作为 offsetParent，坐标相对
  其外边框；元素自己的 transform 位移从 offset 读数里扣掉；
- `getBoundingClientRect` 走文档坐标（含 transform），`offsetParent` 走宿主回调；
- 新增 `tests/transform_translate.html` 11/0（含 class transform、offsetParent、
  offset 不受 transform 影响）；
- pure-admin 设置面板选中滑块从 x=2324 回到 x=1022，停在“浅色”；
- `query_geometry` 24/0、`element_card` 3/0、`flex_abs` 6/0、`modern_api` 39/0、
  `img_metrics` 17/0、`img_wh` 6/0、Vue 10/0、React 11/0；
- 未做：`rotate/scale/matrix/skew`、普通流元素 transform、完整表格 offsetParent 链；
- exe 10,664,462 字节（约 67.8%），便携包 zip 5,082,544 字节。

### 第五十五片：input.checked / label 激活 / color-scheme（2026-11-16）

- `Element.prototype.checked` / `defaultChecked` 只对 `<input>` 暴露；读写 `checked`
  属性，radio 赋值按 `name` 清同组选中；
- `click` 未被 `preventDefault()` 时执行默认动作：checkbox/radio 切换并补 `input`/
  `change`；`label.click()` 转发到内部或 `for=` 指向的 input；
- litehtml 解析 `color-scheme`：`dark` 时默认文字色为白（显式 `color` 仍优先），
  修复 pure-admin 深色欢迎页黑字；
- 新增 `tests/label_activation.html` 10/0、`tests/color_scheme.html` 3/0；
- pure-admin 主题切“深色”成功：`root=dark`、滑块 `translateX(66px)`、x=1088、
  欢迎页标题变白；
- 回归 `transform_translate` 11/0、`query_geometry` 24/0、`element_card` 3/0、
  `flex_abs` 6/0、`modern_api` 39/0、`img_metrics` 17/0、`img_wh` 6/0、
  `native_bridge` 10/0、`data_image` 2/0、Vue 10/0、React 11/0；
- 未做：`indeterminate`、form reset、radio 按 form 作用域分组、`color-scheme: light dark`
  跟随系统偏好；checked 仍以属性为唯一存储，没有 dirty checkedness；
- exe 10,669,070 字节（约 67.8%），便携包 zip 5,086,498 字节。

### 第五十六片：菜单选中态走 CSS 计算值（2026-11-16）

- `compat_draw_menu_items()` 去掉选中项硬编码的 `#ecf5ff`/`#409eff`；背景和文字全部
  读 `element::css()`，深色侧栏首项不再残留浅蓝底；
- 新增 `tests/css_variables.html` 6/0：`html.dark` 覆盖 `:root`、运行时 class 切换、
  子元素继承、局部变量覆盖、局部引用根变量；
- pure-admin `#/welcome` 浅色/深色菜单选中态均与计算样式一致；
- 回归 label_activation 10/0、color_scheme 3/0、transform 11/0、query_geometry 24/0、
  element_card 3/0、flex_abs 6/0、modern_api 39/0、img 23/0、native 10/0、
  data_image 2/0、Vue 10/0、React 11/0；
- exe 10,669,070 字节（约 67.8%）。

### 第五十七片：根级 filter grayscale / invert（2026-11-16）

- litehtml 解析 `filter` 原始字符串；`page_litehtml` 在页面内容画完后对根级
  `grayscale(t)` / `invert(t)` 做像素后处理；
- pure-admin 设置面板的“灰色模式/色弱模式”真正改变画面；
- 新增 `tests/filter.html` 3/0，像素取证红块 `(93,93,93)`、绿块 `(134,134,134)`；
- pure-admin 登录页与 `#/welcome` 灰色模式截图 `_s57_admin_grey.png`；
- 回归 css_variables 6/0、label 10/0、color_scheme 3/0、transform 11/0、
  query 24/0、card 3/0、flex_abs 6/0、modern 39/0、img 23/0、native 10/0、
  data_image 2/0、Vue 10/0、React 11/0；
- 边界：仅根级 `grayscale` / `invert`，其它 filter 函数与非根元素 filter 未实现；
- exe 10,672,142 字节（约 67.8%），便携包 zip 5,086,498 字节。

### 第五十八片：opacity 子集（2026-11-16）

- litehtml 解析 `opacity`，计算自身值 × 父级有效透明度；文字、纯色背景、边框按
  alpha 混合；
- `background::draw_layer()` 增加 `opacity` 参数；`getComputedStyle().opacity`
  返回自身值；
- 新增 `tests/css_opacity.html` 4/0，像素取证 50% 红块 `(255,128,128)`、
  `opacity:0` 完全不可见；
- 边界：不是离屏组透明度，重叠子元素合成与浏览器有差异；图片/SVG/canvas 暂未接入；
- 回归 filter 3/0、css_variables 6/0、label 10/0、color_scheme 3/0、transform 11/0、
  query 24/0、card 3/0、flex_abs 6/0、modern 39/0、img 23/0、native 10/0、
  data_image 2/0、Vue 10/0、React 11/0；
- exe 10,672,654 字节（约 67.8%），便携包 zip 5,086,498 字节。

### 第五十九片：opacity 覆盖图片 / SVG / canvas（2026-11-16）

- `background_layer` 增加 `opacity`；`html_tag` 背景层、`el_image` 图片层写入
  有效透明度；
- `render_draw_image()` / `render_blit_rgba()` 增加 opacity 参数，`<img>`、背景图、
  内联 SVG、`<canvas>` 统一按 alpha 混合；
- 菜单兜底背景/文字改为 `CSS alpha × 有效透明度`，不再写死 `0xFF`；
- 新增 `tests/css_opacity_assets.html` 4/0，四类资源 50% 白底叠色 `(241,155,153)`；
- 回归 css_opacity 4/0、filter 3/0、css_variables 6/0、label 10/0、color_scheme 3/0、
  transform 11/0、query 24/0、card 3/0、flex_abs 6/0、modern 39/0、img 23/0、
  native 10/0、data_image 2/0、Vue 6/0、React 11/0；pure-admin `#/welcome` 正常；
- 边界：仍是逐层 alpha，不是离屏组透明度；`background-blend-mode` 未实现；
- exe 10,672,654 字节（约 67.8%），便携包 zip 5,086,606 字节。

未做：一元素多 render item 的几何归并；row-gap 百分比按高度解析；`offsetTop` 跟随容器滚动。

### 第六十片：box-shadow 子集（2026-11-16）

- litehtml 只存原始字符串，`document_container::draw_box_shadow()` 非纯虚默认 no-op；
- 页面解析第一条外阴影（offset/blur/spread/颜色），只画盒子外侧 8 层环带；
- `inset`、多阴影、`var(...)`/`currentColor`/未知颜色跳过，避免回退成黑色涂灰；
- 新增 `tests/box_shadow.html` 4/0；
- 修复首版整块填充导致 pure-admin 激活 tab、左下折叠按钮灰块；`#/welcome` 恢复；
- 回归 css_variables 6/0、filter 3/0、css_opacity 4/0、css_opacity_assets 4/0、
  label_activation 10/0、color_scheme 3/0、transform 11/0、query 24/0、card 3/0、
  flex_abs 6/0、modern 39/0、img_wh 6/0、native 10/0、data_image 2/0；
  Vue 10/0、React 11/0；
- 边界：只第一条外阴影；环带是近似不是高斯；不跟圆角；阴影只画外侧；
- exe 10,680,846 字节，zip 5,090,216 字节，hash `9E7204090F176BBE`。

### 第六十一片：outline 子集（2026-11-16）

- litehtml 增加 `outline` / `outline-offset` 原始字符串，容器 `draw_outline()` 默认 no-op；
- 块级盒在边框后绘制外/内环带，支持 px 宽度、px 偏移、solid/dashed/dotted（按实线）、
  hex/rgb/rgba/named 颜色；`none`、`hidden`、`auto`、`var(...)` 跳过；
- 新增 `tests/outline.html` 4/0；
- 回归 css_variables 6/0、filter 3/0、css_opacity 4/0、css_opacity_assets 4/0、
  box_shadow 4/0、label_activation 10/0、color_scheme 3/0、transform 11/0、query 24/0、
  card 3/0、flex_abs 6/0、modern 39/0、img_wh 6/0、native 10/0、data_image 2/0；
  pure-admin `#/welcome` 正常；
- 边界：行内盒不画；不跟圆角；dashed/dotted 按实线；不支持 auto；
- exe 10,686,478 字节，zip 5,092,839 字节，hash `8F2C172EE1798F2E`。

### 第六十二片：object-fit 子集（2026-11-16）

- `background_layer` 增加 `object_fit`；`el_image` 写入 CSS 值，页面按
  fill/contain/cover/none/scale-down 计算居中目标矩形，cover 超出部分裁掉；
- 新增 `tests/object_fit.html` 3/0；40×20 红蓝图在 120×40 盒内取证；
- 回归 css_variables 6/0、filter 3/0、css_opacity 4/0、css_opacity_assets 4/0、
  box_shadow 4/0、outline 4/0、label_activation 10/0、color_scheme 3/0、transform 11/0、
  query 24/0、card 3/0、flex_abs 6/0、modern 39/0、img_wh 6/0、native 10/0、data_image 2/0；
  pure-admin `#/welcome` 正常；
- 边界：object-position 未做，全部居中；只作用于 `<img>`；未按圆角裁剪；
- exe 10,688,526 字节，zip 5,093,177 字节，hash `AD5FB02FB25A6866`。

## 兼容性准入契约：明确支持一个子集（2026-11-15）

### 一句话

目标不是"任意站点都能开"，而是**一类项目能开**：Vue 3 或 React 18 + 常见组件库的中后台页面，
用 Vite production build 出静态产物，双击 `mini-ele.exe --html dist/index.html` 就能用。
满足下面的准入清单，才算"支持"；不满足的，明确写"不支持"，不拿"大部分能看"充数。

### 支持范围（准入清单）

**框架与构建**

- Vue 3.x（`vue` / `vue-router` / `pinia` 可选）或 React 18.x（`react` / `react-dom` / `react-router` 可选）。
- Vite 5+ 的 `build` 产物：`index.html` + 相对路径 `assets/*.js` + `assets/*.css`，ESM (`<script type="module">`)。
- 不使用 Node/Electron 原生模块、不使用 Vite 插件在运行时注入 Node API。
- 路由用 **hash history**（`createWebHashHistory`，已接入）或 memory history；`createWebHistory` 的服务器回退不承诺。

**页面能力**

- 组件库：Element Plus 2.x 或 Ant Design 5.x 的常规后台组件（布局、菜单、表格、分页、表单、输入、选择、
  弹窗、抽屉、标签页、开关、提示）。
- 数据：`fetch` 同步实现（GET/POST JSON）、`localStorage` / `sessionStorage`、静态 JSON。
- 交互：点击、输入、焦点、键盘、表单校验、弹窗开关、表格增删行、路由切换。
- 样式：Flex/Grid、常规盒模型、边框/背景/圆角/阴影、CSS 变量、媒体查询的桌面档位。
- 脚本：ESM 静态/动态 `import`、`Promise`/`async`、`MutationObserver`/`ResizeObserver`/`IntersectionObserver`、
  `Custom Elements` / `Shadow DOM` 的基础用法。

**明确不支持（写死，不当作 bug）**

- 任意公网站点 / Chrome 扩展 / DevTools 协议 / Service Worker / WebSocket / SSE。
- Node API、Electron IPC、原生文件对话框、通知、多窗口（原生桥押后）。
- Web Worker、IndexedDB、WebGL、Canvas 3D、PDF 内嵌、`<iframe>` 跨文档。
- WebAssembly 已从本清单移出：阶段19 接入 WAMR 2.4.5，阶段20 补齐
  memory/table/global 导入、独立 `WebAssembly.Memory/Table/Global` 与
  `instantiateStreaming`；仍不支持 WASI、SIMD、GC、shared memory、memory64、
  多模块与线程。
- 完整 CSS：动画/过渡只做静态终态，`filter`/`backdrop-filter`/`mask`/`clip-path` 不保证；
  复杂 `position: sticky`、多列、容器查询不保证。
- 完整 SVG 绘制、媒体播放、富文本 `contenteditable` 的行内标签保留。
- 像素级还原：字体、滚动条、表单控件外观按本引擎口径，不承诺与 Chrome 逐像素一致。

### 准入测试（每个候选项目都跑）

1. 在项目根执行 `npm install`、`npm run build`，产物落在 `dist/`。
2. 用 `build\mini-ele.exe --html <dist\index.html> --dump <shot.png> --width 1100 --height 1000 --settle 9000`
   离屏打开；需要交互的，页面内置 `smoke.js`，按真实用户路径走一遍并把结果写在页面上。
3. 判定线：
   - smoke **全通过**，且页面下方结果面板可见；
   - 控制台没有 `Uncaught TypeError` / `ReferenceError` / 组件渲染中止；
   - 截图里主内容（表格/表单/弹窗/路由页）真的出现，不是只有外壳；
   - 十页老回归仍全 SAME。
4. 不满足的，先归因到"引擎缺口 / 语料自身 / 明确不支持"三档，只有第一档才进开发队列。

### 维护规则

- 新增能力先进 `tests\corpus\` 的语料，再改引擎；语料是准入证据，不是演示页。
- 语料版本钉在 `package.json`，升级组件库视为一次新的准入测试。
- 每个准入项目至少留一张离屏截图 + 一份 smoke 结果；截图进 `build/`，源码进 `tests/corpus/`。
- 体积硬线仍是 15 MB：超了先报，不擅自放宽。

## 附：跨平台移植清单（记录，**未立项**，2026-11-14）

起因：阶段13 第二片用了 WinHTTP，被问"WinHTTP 是跨平台的吗"。答案是不跨，但**这一片的接口是跨平台的**。
这一节把"真要出 macOS / Linux 版时动哪些文件"写下来，免得以后重新摸一遍。

### 现状（说实话）

- 只在 Windows 上构建、只在 Windows 上验收过（MinGW 14.2 + CMake + 单文件 `-static` exe）。
- **渲染内核本身全是跨平台源码**：litehtml、Lexbor、olive.c、stb、QuickJS、Clay、SDL3。
- Windows 专属代码被压在**三个文件**里（不是满地 `#ifdef`）：`net_win.cpp`、`storage_win.cpp`、`tray.c`；
  外加一处硬编码字体路径。`main.c` 虽然 include 了 `windows.h`，但只有两处用途（切控制台代码页、
  `psapi` 读工作集），**两处都已经在 `#ifdef _WIN32` 里**，移植时直接跳过即可，不构成障碍。

### 逐项

| 文件/位置 | 用到的 Windows 能力 | 换平台的替代 | 体积/工作量 |
| --- | --- | --- | --- |
| `src\net_win.cpp` | `WinHttpOpen/Connect/OpenRequest/...`、`MultiByteToWideChar`、`GetLastError` | 新增 `net_posix.cpp` 满足**同一组** `mini_ele_http_request` / `mini_ele_file_request` / `mini_ele_bytes_free`；socket 自己写，TLS 选 mbedTLS | **最大不确定项**：mbedTLS 约 200 KB（含根证书还要再塞一份 CA bundle），OpenSSL 静态 400 KB~1 MB。工作量 2~3 天（含证书校验与超时） |
| `src\storage_win.cpp` | `%LOCALAPPDATA%`、`CreateDirectoryW`、`MoveFileExW`（原子替换） | `XDG_DATA_HOME` / `~/.local/share`、`mkdir -p`（0700）、`rename()` + 目录 `fsync` | 半天，体积变化可忽略 |
| `src\tray.c` | `Shell_NotifyIconW`（SDL3 没有托盘 API，当初就是因此单开一个文件） | macOS `NSStatusItem`；Linux GTK `StatusIcon` 或 libayatana-appindicator。或者**降级为不提供托盘**（菜单里给"最小化到后台"） | 1~2 天；不引新库的话可以降级 |
| `src\render_olive.c` 的字体查找 | 硬编码 `C:/Windows/Fonts/msyh.ttc`、`Deng.ttf`、`msyhbd.ttc` | Linux fontconfig、macOS `CTFontManager`；或随包带一个开源字体（+几 MB，不推荐，会吃掉 canvas 预算） | 半天 + 需要重定字体基线 |
| `CMakeLists.txt` | 链接 `winhttp shell32 user32 psapi`、`-static` 参数 | 按平台分支 `if(WIN32) … elseif(APPLE) … else() …` | 半天 |
| `main.c` 的 HiDPI | SDL 已经处理了缩放，只有"窗口坐标 → 帧缓冲坐标"那处自己算 | 无需改，SDL 在三平台口径一致 | 0 |

### 一条必须先说清的验收后果

现有六张老基线是**逐字节比对 PNG**（`BB5E47D4…` 这一套）。字体光栅化在三个平台**必然不同**，
所以移植那天这些 hash 一定会"变"，而那不是回归。做移植时必须：

1. 基线按平台分组（`baseline/windows/…`、`baseline/apple/…`、`baseline/linux/…`），不要共用一套 hash；
2. 自检的口径从"与 Windows 逐字节一致"改成"同平台两遍逐字节一致 + 关键读数（几何/脏区计数）跨平台一致"；
3. `--selftest-dirty` 的**计数**（477/474 这类）是跨平台可比的，像素 hash 不是——保留计数断言，放宽像素断言。

### 结论（为什么不立项）

1. 15 MB 硬线是为"Windows 单文件双击能跑"定的。为还没出现的第二平台先背几百 KB TLS，会挤掉 canvas 的预算。
2. 用户实际场景是 Windows 桌面外壳；跨平台属于"以后可能"，不是"现在需要"。
3. 接口已经留好：真到那天，`net_win.cpp` 复制成 `net_posix.cpp`、`storage_win.cpp` 换 POSIX 落盘、
   `tray.c` 换原生或降级，`js_dom` / `page_litehtml` **一行不用动**。这就是 R39/R40 分层的直接收益。

### 第六十三片：object-position 子集（2026-11-16）

- litehtml 增加 `object-position` 原始字符串与 `background_layer::object_position`，
  `el_image` 写入，`style.cpp` raw 分支保留空格；
- 页面在 object-fit 目标矩形上应用关键词/px/百分比偏移；单值纵向关键词只改 y，
  两值支持 `top left` 交换，默认居中；
- computed host、style camelCase、getComputedStyle 三处映射补齐；
- 新增 `tests/object_position.html` 3/0；像素取证 top/center/bottom 三档；
- 回归 18 项全绿，Vue 10/0、React 11/0；
- 边界：只 `<img>`；不跟圆角；`calc()` 回退居中。
### 第六十四片：图片圆角裁切（2026-11-16）

- 渲染层新增 `render_draw_image_rounded`，按元素盒 + 四角半径做 4×4 超采样 alpha 裁切；
- `page_litehtml::draw_image()` 读取 `layer.border_radius`，有半径走圆角路径，否则走旧路径；
- 修掉首版重排 RGB 通道导致红蓝互换的 bug（`MKE_RGBA` 是 r 在低字节）；
- 新增 `tests/rounded_image.html`，50% / 8px 两档像素取证；
- 回归 18 项全绿，Vue 10/0、React 11/0，pure-admin `#/welcome` 正常；
- 边界：只 `<img>`；父容器 `overflow:hidden` 的通用圆角裁剪仍未做。
### 第六十五片：通用圆角裁剪（2026-11-16）

- 裁剪栈升级为“矩形 + 可选 rr_geom”，新增 `render_push_clip_rounded`；
- `blend_px` 对当前所有圆角层乘覆盖率，文字/图片/canvas/色块统一生效；
- `set_clip` 接入 litehtml 的 `border_radiuses`；多层圆角逐层相乘；
- 新增 `tests/rounded_clip.html` 4 个容器、JS 8/0、像素取证；
- 20 项回归全绿，Vue 10/0、React 11/0，pure-admin `#/welcome` 正常；
- 边界：只影响绘制掩码，不改布局/滚动；不支持 `clip-path` / `mask`。### 第六十六片：文字样式（2026-11-16）

- litehtml 增加 `text-shadow` / `letter-spacing`，容器新增带默认实现的
  `text_width_with_letter_spacing` / `draw_text_with_style`；
- 文本按字距逐字推进，阴影支持第一条、硬阴影和 9 点近似软阴影；
- 新增 `tests/text_style.html` 6/0，字距三档、红硬阴影、软阴影取证；
- 21 项回归全绿；
- 边界：只取第一条阴影，blur 非高斯，`letter-spacing` 不做百分比。
### 第六十七片：表格 fixed 布局（2026-11-16）

- `table-layout` 按 raw 字符串读取，避开关键字解析的 `map::at` 崩溃；
- `calc_table_width` 增加 fixed 分支：指定列按表宽百分比，auto 列均分剩余；
- 新增 `tests/table_fixed.html` 5/0，table=300、列 80/102/120；
- Vue Element Plus 50 行 / React Ant Design 8 行表格正常；
- 22 项回归全绿；
- 边界：表宽必须明确；不重新分摊 `colspan`；不做 `border-collapse` 补偿。
### 第六十八片：遗留边界收口（2026-11-16）

- `color-scheme: light dark` 跟随 `SDL_GetSystemTheme()`，深色系统默认白字；
- `filter` 从根级扩展到任意元素矩形，按深度从深到浅处理嵌套；
- `transform: translate` 从定位元素扩展到普通流，百分比按 border-box，补 computed matrix；
- 新增 `tests/transform_flow.html` 9/0、`tests/filter_nested.html` 3/0、
  `tests/color_scheme_light_dark.html` 3/0；
- 24 项回归全绿；
- 边界：filter 仅 grayscale/invert 且非离屏组；transform 仅 translate；
  `prefers-color-scheme` 媒体查询仍不支持。
## 阶段21：WebAssembly SIMD 与 GC（2026-11-17）

### 1. 目标与结论

用户要求“开始 simd 和 gc”，不是只做评估。本阶段把两者真正接入默认构建，
同时保留阶段20 的解释器路径、15 MiB 包体约束和现有 wasm 回归。

结论：SIMD 与 GC 都已在 `build` / `build_both` 中启用并跑过验收；
交付 exe（strip 后）11,193,870 字节，便携包 5,335,312 字节，均在 15 MiB 内。

### 2. SIMD：Windows Fast 解释器必须用 SIMDe

阶段20 的结论“SIMD 不支持”不完整。WAMR Fast 解释器的 SIMD 代码由
`WASM_ENABLE_SIMDE` 控制；`runtime_lib.cmake` 在 Windows 上主动
`WAMR_BUILD_SIMDE=0`，而本项目手工组装源清单，只设 `WAMR_BUILD_SIMD=1`
时宏从没进 `wasm_interp_fast.c`，所以运行时报 `unsupported opcode`。

做法：

1. 从 GitHub 取 SIMDe v0.8.2，落到 `deps/simde`；删 `.git`、测试、CI，
   只留 `simde/` 头文件、`COPYING`、`README.md`（469 文件 / 8,577,938 字节）。
2. 根 `CMakeLists.txt` 新增 `MINIELE_WAMR_SIMD`（默认 ON）。
3. `cmake/wamr/CMakeLists.txt`：开启时 `WAMR_BUILD_SIMD=1`、include
   `deps/simde`、给 `wamr` target 加 `WASM_ENABLE_SIMDE=1`。

验收模块（`build/_make_simd_suite.py` 生成，hex 内嵌 `tests/wasm_simd.html`）：

| 模块 | 字节 | 断言 | 结果 |
| --- | --- | --- | --- |
| `simd_i32.wasm` | 76 | `i32x4.add + extract_lane` = 7 | OK |
| `simd_mem.wasm` | 72 | `v128.store/load + extract_lane` = 3 | OK |
| `simd_f32.wasm` | 76 | `f32x4.add + extract_lane` = 5 | OK |
| `simd_shift.wasm` | 60 | `i32x4.shl + extract_lane` = 8 | OK |
| `simd_splat.wasm` | 48 | `i32x4.splat + add + extract_lane` = 10 | OK |

首版两个模块错：`v128.store` 压栈顺序反了（`expect v128 but got other`）；
`f32x4.extract_lane` 返回 f32 而结果类型写成 i32（`expect i32 but got other`）。
修正后 10/0。

### 3. GC：CMake 变量、编译宏、源清单三件都要到位

`WAMR_BUILD_GC=1` 只是变量；`wasm_loader.c` 看 `WASM_ENABLE_GC`。真正的
定义在 `deps/wamr/core/iwasm/common/gc/iwasm_gc.cmake`，本项目手工源清单没有
include 它，所以只改变量时 loader 仍走 `WASM_ENABLE_GC == 0` 的
`flag != 0x60` 分支，报 `invalid type flag`。

做法：

1. GC 开启时 include `iwasm_gc.cmake`，把 `${IWASM_GC_SOURCE}` 加进
   `WAMR_SOURCES`；WAMR 与宿主都加 `WASM_ENABLE_GC=1`。
2. `iwasm_gc.cmake` 的 `add_definitions` 只作用于子目录，根 `CMakeLists.txt`
   再给 `mini-ele` 加 `target_compile_definitions(mini-ele PRIVATE WASM_ENABLE_GC=1)`。
3. `src/wasm_host.cpp` 的导入预扫描支持 GC 类型：新增 `skip_sleb` /
   `skip_valtype` / `skip_storage_type` / `skip_type_entry`，认 `0x60` 函数、
   `0x5f` struct、`0x5e` array、`0x50` sub、`0x4e` rec；`type_is_func`
   与类型数组保持索引对齐，非函数类型不能当导入函数类型。
4. GC 下 table 元素是 `wasm_func_obj_t*` 指针，不是函数索引。`table_get` 按
   `void**` 读、空指针返回 null、非空用 `wasm_func_obj_get_func_idx_bound`；
   `table_set` 用 `wasm_func_obj_new_with_typeidx` 创建引用。函数类型索引来自
   预扫描新增的 `func_type_indices`（导入函数 + 函数节定义函数），存在
   `module_box` 里。

GC 测试模块：WABT 1.0.42 的 `wat2wasm --enable-gc` 不认 `struct.new`，
改用 `wasm-tools 1.263.0 parse`，得到 `build/wasm-test/gc.wasm`（199 字节），
`wasm-tools validate` 通过。四个导出：`struct_field`=9、`struct_set_get`=42、
`array_get`=5、`i31_get`=42；`tests/wasm_gc.html` 加 validate 共 5/0。

### 4. 体积与构建

| 构建 | exe 字节 | 说明 |
| --- | --- | --- |
| `build`（交付） | 11,193,870 | SIMD+GC，Release 后 `strip --strip-all` |
| `build_simd` | 15,444,209 | 仅 SIMD，未 strip |
| `build_gc` | 15,493,855 | 仅 GC，未 strip |
| `build_both` | 15,553,037 | SIMD+GC，未 strip |

`build` 的 CMake 缓存 `MINIELE_WAMR_SIMD=ON`、`MINIELE_WAMR_GC=ON`，
`libwamr.a` 1,003,096 字节。默认 option 已改 ON，`build.ps1` 也显式传两个
`-D`，避免旧缓存重配后回落。交付包 5,335,312 字节，dist 44 文件
13,604,653 字节；哈希见 `RELEASE.md` / `ARCHITECTURE.md` §8.97。

### 5. 验收

- 主构建 `build`：SIMD 10/0、GC 5/0、`wasm_host` 17/0、`wasm_host_ext` 31/0。
- `build_both`：同四页全过。
- `build_simd` / `build_gc`：各自旧页 17/0 + 31/0，GC 单独 5/0。
- 便携包 `build/dist` 内 exe：SIMD 10/0、GC 5/0。
- 未重跑 `--selftest-js` / `--selftest-tabs` / `--selftest-ui` 全套；本轮改动
  集中在 WAMR 构建选项、`wasm_host.cpp` 的 wasm 解析/table 路径，未碰页面/JS/DOM。

### 6. 未做 / 后续

- SIMD 只验证五类指令；relaxed SIMD、f64x2、i64x2 未覆盖。
- GC 的 JS 边界只有数值导出；struct/array/anyref/externref 不作为 JS 值，
  `WebAssembly.Struct` 等构造器不存在。
- GC table 只处理本实例导出函数引用；任意 JS 函数、跨实例引用、`table.grow`
  的 GC 语义未做。
- WASI/JIT/AOT/shared memory/Atomics/memory64/multi-memory/多模块/线程仍关闭。
\n## 阶段22 第一片：文件下载闭环（2026-11-17）

### 1. 目标与边界

Electron 差距第①组里先做文件下载，不碰 Node/npm 与 Chromium 架构。交付
`miniEle.download(url, defaultName)` 与标准 `<a download>` 两条入口，要求：
http(s) 流式落盘、本地文件复制、`Content-Disposition` 取名、保存对话框、
404/写盘失败明确报错、用户取消返回 `null`。

### 2. 代码

- `src/net_win.h`：新增 `mini_ele_http_download(...)`，返回 0 成功 / 1 取消 / -1 失败。
- `src/net_win.cpp`：新增 `do_http_download`、`sanitize_filename`、
  `filename_from_disposition`、`resolve_local_path`、`winhttp_ptr` / `handle_ptr`；
  WinHTTP GET + 302 跟随 + 2xx 检查 + `Content-Disposition` + 保存对话框 +
  64 KiB 块写盘 + 512 MB 上限 + 失败删半截文件；本地分支 `CopyFileW`。
- `src/js_dom.cpp`：`js_mini_native` 新增 `download` 分支；
  `g.miniEle.download`；document 捕获阶段拦截 `<a download>`；
  `element.click()` 改用 `new_event_object`（补 `preventDefault` /
  `stopPropagation`，修复合成 click 一调就 TypeError 的旧 bug）。
- `tests/download.html`、`tests/download_server.py`：9 项验收页与本地 HTTP 服务。
- `tools/package.ps1`：包内 README 的 miniEle 能力加 `download`。

### 3. 验收

- 下载页 **9/0**：1 MiB 普通、`Content-Disposition` 的 `filename` / `filename*` 两种文件名、相对路径本地复制、
  **12 MiB** 流式、404 reject、302 跟随、`<a download>` 点击、汇总。
- 12 MiB 文件完整 12,582,912 字节，证明没有复用 `fetch` 的 8 MB 内存上限。
- `plain-test.bin` / `redirect.bin` / `anchor.bin` 三个 1 MiB 文件 SHA256 同为
  `06B7BBFB…A286`；`big-stream.bin` SHA256 `4A7408B8…173A`。
- 包内 `build/dist/mini-ele.exe` 同页 **9/0**。
- 四页 wasm 无回归：SIMD 10/0、GC 5/0、`wasm_host` 17/0、`wasm_host_ext` 31/0；
  `--selftest-ui` 全部通过。

### 4. 体积与分发

`build/mini-ele.exe` 11,212,302 字节（+18,432），SHA256
`6EA704316A456B9906F3660536B92BCC6FAC6DA89CC0BDF6F719E4950D645765`；
zip 5,344,640 字节，SHA256
`B054748D3269A58DAC1907E1501A5BB89EB47A5A26BDB71440184173832CC04B`；
`build/dist` 44 文件 13,623,094 字节。

### 5. 未做

- 同步下载：没有进度条、取消按钮、断点续传；大文件/慢网仍是“点了等”。
- 无 Cookie/登录态/CORS 语义；`data:` / `blob:` / FTP 不支持。
- `Content-Disposition` 仅按 UTF-8 `filename*` 与普通 `filename=` 解析。
- 保存对话框路径沿用已有 `GetSaveFileNameW`；无头验收走
  `MINIELE_TEST_DOWNLOAD_DIR` 跳过对话框，对话框本身未自动点击。

## 阶段23 第一片：DevTools 控制台与 F12 抽屉（2026-11-17）

### 1. 目标与边界

差距清单第①组的 DevTools/诊断。先做“能读、能看、能导”的最小闭环，不做
CDP、不做 eval、不做断点。开源 `chrome-devtools-frontend` 只解决前端壳，
后端要 QuickJS 调试器；官方发布版没有，换 forked QuickJS 属于换引擎级别，
本阶段不碰。

### 2. 代码

- `src/js_dom.cpp`：`js_engine` 加 `console_line` / `console_lines` /
  `console_version`；`console_push` / `console_emit`；六类未捕获异常写入；
  `js_flush_rejections(js_engine*)`；`js_console_count/line/clear/version`
  放在匿名命名空间之外。
- `src/js_dom.h` / `src/page.h` / `src/page_litehtml.cpp`：公开与转发声明。
- `src/ui_shell.h` / `src/ui_shell.c`：`ui_set_console`、`ui_console_is_open/
  y0/height/scroll`、`build_console_pane`（Clay 浮层、贴底 42%、150–300 px、
  分级着色）、命中归属、脏区、滚轮一格一行。
- `src/main.c`：`--dump-log`、`--ui-console`、`console_to_ui`、F12/Esc、
  滚轮归属、版本同步、抽屉打开时 `page_set_top_inset`、`--selftest-ui` 10 条。
- `tests/devtools_log.html`、`tests/devtools_scroll.html`。

### 3. 验收

- `--dump-log` 6 条：log / info / warn / error / Promise 拒绝 / setTimeout 抛错，
  级别 0/0/1/2/2/2。
- 离屏 `--ui-console` 抽屉 6 行、分级着色；`build/_s23_console.png`。
- 真窗口：`--ui-console` 起窗即开；F12 关（日志 `[devtools] 控制台面板 关闭`）、
  再 F12 开；121 行页面滚轮上滚 5 格，抽屉从 `line-105…tail-error` 变为
  `line-102…line-117`。
- `--selftest-ui` 49 → **59/0**。
- 包内 exe 同页 6 条 + 抽屉正常。
- 四页 WASM 10/0、5/0、17/0、31/0；下载页 9/0。

### 4. 体积与分发

`build/mini-ele.exe` **11,906,062** 字节（+693,760），SHA256
`963603BFCE3EE95167B05662869247DAF28C5B00A8CC47EF78A32797EDC91B65`；
zip 5,354,891 字节，SHA256
`937046664ED27571731357A95A23064548C0944989A93F5C9969FEEE71BD25CD`；
`build/dist` 44 文件 14,317,223 字节。

### 5. 未做

- 没有 `Runtime.evaluate`、断点/单步、DOM/样式检查器、网络面板、Sources。
- 日志 600 行、单行 2000 字节封顶，更早的淘汰；只在内存，退出即丢。
- 抽屉不接管键盘；打开时整页滚动走整屏重绘，低配会掉帧。
- 崩溃报告（`SetUnhandledExceptionFilter`、报告落盘、minidump）还没开始。

## 阶段24：Eruda 3.4.3 接管 F12（2026-11-17）

阶段23 的 Clay 抽屉只是"日志看得见"，Electron 对标的是一整套面板。用户拍板
**采用 Eruda 3.4.3**（"虽然大一点，但是值得"），目标是"打开任意页面按 F12 就能
用、每个面板都点得动"。

### 1. 决策

- `chrome-devtools-frontend` 只是壳，后端要 CDP（`Runtime.evaluate`、`Debugger.*`、
  `HeapProfiler`、`Network.*`），发布版 QuickJS 没有调试器支持，等于换引擎。
- Eruda 是页面注入型面板：同一 JS 世界、纯 DOM/CSS，不需要第二进程或协议。
  代价 488 KB minified + 一批 DOM/CSS 能力要求（后者正好补引擎）。
- vConsole 同类但面板少，未采用。

### 2. 代码路径

- `assets/eruda.js`（499,928 字节，SHA256 `332F95B1…`）经 objcopy 内嵌，
  `src/eruda_asset.h/.cpp` 提供 `eruda_asset_data()/size()`。
- `page_litehtml.cpp` 新增 `devtools_eval` / `devtools_inject` /
  `page_devtools_show` / `page_devtools_hide` / `page_devtools_toggle`。
- `page_devtools_toggle` 首注入后**不再翻转可见性**（`devtools_inject` 内部已
  `eruda.show()` 并置 `devtools_visible=1`，再翻一次会立刻 `hide()`，
  现象是"F12 只闪一下悬浮球"）。
- F12 归 Eruda 总开关；阶段23 的 Clay 抽屉挪到 **Ctrl+Shift+D**。
- `--devtools` 仍是离屏直开入口。

### 3. 引擎补的两块

1. **`Node` 常量**：`luna-dom-viewer` 用 `node.nodeType === Node.ELEMENT_NODE`
   判可展开，引擎没写静态常量 → 恒 `undefined` → 树不展开。`js_dom.cpp` 补 9 个
   nodeType 和 6 个 `DOCUMENT_POSITION_*`，**构造器与 `Element.prototype` 各写一份**
   （`initTpl` 在实例侧读）。
2. **`pointer-events`**：eruda 的 `._container` 是 `pointer-events:none` 的整屏层、
   `._container *{pointer-events:all}` 再把控件接回来，`.eruda-notification` 是
   `none` 的整屏通知层。引擎完全没有这条属性 → 点面板命中通知层 → tab 点不动。
   vendored litehtml 端到端补上（`string_id.h` / `css_values.h` /
   `css_properties.h/.cpp` / `style.cpp` / `render_item.cpp`）：
   - 走 visibility 那套**关键字索引**（`m_valid_values`），
     `get_property<int>` + `static_cast`；用 `get_property<std::string>` 读枚举成员
     会在父元素偏移上构造 `std::string`，读垃圾指针 → `std::bad_alloc`，启动即崩。
   - `none` **只屏蔽自身**，后代写 `auto/all` 仍可点（第一版直接跳整棵子树，
     面板照样点不动）。
   - `all` 必须认（eruda 用的就是 `all`，等价于 `auto`）。

### 4. 验收

- 离屏：`--devtools` 跑 `tests/eruda.html`，console 4 条（`_s24_console.png`）；
  `--hash elements` 后点面板 tab、`tool.select(document.body)` + 子项 `.expand()`，
  树到 `<h1>` / `<p class="lead">` / `#panel-a` / `#panel-b` / `<script>`
  （`_s24_elements5.png`）。
- 窗口态：F12 起面板，页面在上方仍可见、文档高度 439 → 1200
  （`_s24_win_elements.png`）；console 在面板开→收→点页面按钮→再开之后
  收到两条日志（`_s24_win_console2.png`）；network / resources / sources /
  info / snippets / settings 六个 tab 逐个点开都有内容
  （`_s24_win_*.png`）。
- 回归：Vue 4/0、React 11/0、pure-admin 登录页正常。

### 5. 体积

`build/mini-ele.exe` **12,420,110** 字节（阶段23 为 11,906,062，**+514,048**），
SHA256 `1DE193D1252C35C60D1EBC1957C872A9C01DDD29CE4C3C33006C79909B978F03`；
占 15 MiB 硬线 79.0%，余量 3,308,530 字节。

### 6. 未做

- 没有 `@font-face`：eruda 的图标字体是 tofu，三角/面包屑图标显示成 "□"/"_"/"-"。
- `sources` 取不到源码（无网络栈），`network` 字段 `undefined`（无 Resource Timing）。
- 没有 CDP：无 `Runtime.evaluate`、断点、堆快照、远程连接。
- 初始化期仍有 `MutationObserver` 回调的 `cannot read property 'get' of undefined`，
  不阻塞面板构建。

### 7. 下一步候选

- `@font-face` + base64 WOFF 解码（让 eruda 图标正常，也让真实站点的图标字体不再 tofu）。
- Network 面板数据源（把 `fetch`/`XHR` 的请求-响应记进宿主表，喂给 eruda）。
- 崩溃诊断主线（`SetUnhandledExceptionFilter` + 报告落盘 + minidump）。

## 阶段25：`@font-face` + WOFF1 → sfnt（puff）（2026-11-17）

阶段24 把 Eruda 接进来了，但九个图标字体一个都没加载：元素树的展开/折叠三角、
tab 图标、"选择元素"图标全是 6px 的 tofu 方块，看得见、点位偏窄、点起来像"没反应"。
这一片把 `@font-face` 补上。

### 1. 定位

- litehtml **完全不认** `@font-face`（`document_container` 里没有这个概念，`font`
  只能按 family 去 `create_font` 拿系统字体）。
- `import_css` 只在 `<link>`（`el_link.cpp:26`）与 `@import`（`stylesheet.cpp:266`）
  被调，**内联 `<style>` 不走它**，"在 `import_css` 里扫字体"这条路走不通。
- 扫描点因此放在 `src\lexbor_bridge.cpp` 的 `build_children()` 里
  `tag == "style"` 分支，用 `collect_text` 拿到的 **CSS 原文**喂
  `font_face_scan_css()`（必须在 `expand_inset_shorthand` 等改写之前，
  改写可能动到 base64）。

### 2. 代码

- 新文件 `src\font_face.h` / `font_face.cpp`（C API）：
  `font_face_scan_css(css, len)` / `font_face_lookup(family, &bytes, &len)` /
  `font_face_generation()` / `font_face_clear()` / `font_face_stats(&reg, &skip)`。
- family 归一化：去引号、小写、压空白、去掉 `!important`；声明切分按
  **括号深度 + 引号状态**（data URI 里那个分号会切断按裸 `;` 的解析器）。
- **WOFF1 → sfnt 重建**：44 字节头 + n×20 目录（大端）读出每个表的
  `offset/compLength/origLength/origChecksum`；`compLength < origLength` 的用
  `puff()` 解，其余原样；拼 12 字节 sfnt 头 + n×16 目录 + 4 字节对齐表体，
  checksum 直接抄 `origChecksum`；`looks_like_sfnt()` 认
  `0x00010000` / `'OTTO'` / `'true'` / `'typ1'`。
- 同 family 同字节**重复登记不推进 generation**（每轮 DOM 重建都会重扫 CSS，
  每次推进会把字体缓存全作废，等于每帧重建字体）。
- `src\render_olive.c`：新增 `font_blob_acquire_mem(key, bytes, sz)`
  （进 `g_font_blobs` 引用计数、按 key 去重、`malloc` 拷贝、日志
  `[font] 载入 @font-face 字节 …`）；把 `render_font_load` 后半段抽成
  `font_from_blob()`；新增公开 `render_font_load_memory(key, bytes, len, size, bold)`。
- `src\page_litehtml.cpp`：`font_for()` 签名加 `family`，缓存键从 `"%d:%d"`
  改成 `family + ":size:bold:g<generation>"`；先按逗号切 family 列表逐个查注册表，
  命中走 `render_font_load_memory("face:<family>", …)`，全不中再回落系统字体链；
  `create_font` 传 `descr.family`。
- 新依赖 **puff 2.3**（`deps/puff/puff.c` 37,891 字节 + `puff.h` 1,415 字节，
  zlib 许可，Mark Adler），原样入库、未改一行；`puff.h` 没有 `extern "C"` 守卫，
  `font_face.cpp` 里用 `extern "C" { #include "puff.h" }`。

### 3. 四个坑

1. `@font-face` 是 **10 个字符**：写成 `pos + at + 11` 会跳过它自己的 `{`，
   抓到后面的 `[class*=…]` 规则块（family 还带 `!important`），全部报"没有 src"。
2. data URI 里的分号（`…;charset=utf-8;base64,`）会切断按裸 `;` 切声明的解析器。
3. `puff()` **只吃裸 deflate、不剥 zlib 头**：直接喂 `rc=-2`、0 字节。要先校验
   zlib 头（`CM==8`、`(CMF<<8|FLG)%31==0`、不许带 FDICT），`src += 2; src_len -= 2`
   再 `puff()`，接受 `rc >= 0` 且 `dest_len == orig_len`。
4. `puff.h` 没有 `extern "C"` 守卫 → 链接报 `undefined reference to 'puff'`。

### 4. 验收

- 离屏 `tests\eruda_geom.html`（900×700，`--devtools`）：九条
  `[font-face] 登记 …（woff N 字节 → sfnt）` 齐全；
  `[font] 载入 @font-face 字节 face:eruda-icon（6896 字节）` 等三条；
  几何 `icon[1] … caret-down x=0 y=230 w=12 h=16`，caret **6 → 12 px**。
- 离屏 `tests\eruda.html --hash elements`（1000×720）：树完整、行首三角是真字形
  （`_s25_elements.png`）。
- **窗口态**（诊断版真窗口 1000×720）：按 F12 调起抽屉（`_s25_w2.png`）→
  点 elements tab 切面板（`_s25_w3.png`）→ 点 `<html>` caret 展开出
  `head`/`body`（`_s25_gw3.png`）→ 点 `head` caret 展开出
  `meta`/`title`/五段 `style`（`_s25_gw5.png`）→ 点 `body` caret 展开出
  `h1`/`div.card`/`script`（`_s25_w6.png`）。
- 回归：`--selftest-ui` 全过、`--selftest-tray` 通过、`--selftest-js` 全过；
  语料 React **11/0**、Vue **10/0**、pure-admin 登录页正常；React 与 pure-admin 的
  dump 与阶段24 基线**逐字节相同**（Vue 页因为页内 smoke 面板的行数变化而不同，
  断言仍是 0 失败）。
- 包内 exe（`build\dist\mini-ele.exe`）离屏 console 4 条 + 8 tab，
  日志里九个字体照常登记（`_s25_pkg_console.png`）。

### 5. 体积

`build/mini-ele.exe` **12,458,510** 字节（阶段24 为 12,420,110，**+38,400**），
SHA256 `6153BD067F7D7CDDC600B6460A3AFEB955905E1B8009A474AB13BEBB53695FBE`；
占 15 MiB 硬线 79.2%，余量 3,270,130 字节。便携包 `mini-ele-0.1.0-win64.zip`
**5,350,568** 字节（SHA256 `05454648…`），`build/dist` 46 文件 14,872,177 字节，
`licenses/` 14 个文件（新增 `puff-zlib-LICENSE.txt`）。

### 6. 未做

- 只支持**内联 `data:` URI** 的 ttf / otf / woff1；外部 `url()` 字体文件不下载。
- **woff2 不支持**（Brotli 压缩 glyf 等表，要另引 Brotli 解码器）。
- 不解析 `@font-face` 里的 `font-weight` / `unicode-range` / `font-display`。
- 树的**方向键展开/折叠**上游就没有：Eruda 3.4.3 的 `luna-dom-viewer` 源码里
  没有 `ArrowRight` / `ArrowLeft`（整个 bundle 只有 hotkey 模块的 3 处 `keydown`），
  只能点箭头。
- `sources` / `network` / 崩溃诊断三条老缺口不变。

### 7. 下一步候选

- Network 面板数据源（把 `fetch`/`XHR` 的请求-响应记进宿主表，喂给 eruda）。
- 崩溃诊断主线（`SetUnhandledExceptionFilter` + 报告落盘 + minidump）。
- woff2（Brotli）支持，等真有站点需要再立。

## 阶段26：Network 面板的数据源（2026-11-17）

阶段25 之后 network 面板仍然一行 `undefined`。这一轮先查清"数据到底从哪来"，再补齐
缺的接口，没有动 eruda 资产本身（还是 3.4.3 那份 `assets/eruda.js`）。

### 1. 定位：面板不 hook 请求，全靠 chobitsu 的 CDP 事件

- `assets/eruda.js` 里 network 插件（偏移 ~245,186）只做
  `Jt.domain("Network").enable()` + 订阅 5 个事件
  （`requestWillBeSent` / `responseReceivedExtraInfo` / `responseReceived` /
  `loadingFinished` / `loadingFailed`）；`Jt` 是内嵌的 **chobitsu**（bundle 里 17 处）。
- 真正 hook 请求的是 chobitsu 的 `Network.enable()`（~334,820）：patch
  `XMLHttpRequest.prototype` 的 `open/send/setRequestHeader`、`window.fetch`、`WebSocket`。
- 所以数据是"引擎 API 够不够"的问题，不是面板的问题。

### 2. 三处缺失（`tests/s26_netapi.html` 实测）

| 依赖点 | 修之前 |
|---|---|
| `<a>` 的 `protocol/host/hostname/pathname/search/hash/origin` | 全 undefined，chobitsu 的 `fullUrl()` 拼出 `undefined//undefined…` |
| `Response.headers.forEach` | undefined → fetch 的 `.then` 抛 `TypeError: not a function`（`vendor/eruda.js:2:157741`），请求只剩一条 error 空壳 |
| XHR `readyState` | `1 → 4` 一步到位，2 永不出现 → `responseReceivedExtraInfo` 永不触发 |

### 3. 改动（四片）

1. `src/page_litehtml.cpp`：`page_url` 的目录先 `_fullpath()` 补绝对再拼
   `file:///`，`location.href` 从 `file:///../tests/` 变成
   `file:///C:/Users/…/tests/`（`opts->base_dir` 本身不动）。
2. `src/js_dom.cpp` 新增 `install_element_url_shim()`：在 `Element.prototype` 上补
   8 个 URL 拆解 getter（按 `document.baseURI` / `location.href` 折绝对后拆分），
   `href` 本身仍是属性原值。
3. `src/js_dom.cpp` 新增 `headers_enumerate()`：`headers` 补 `has` 与
   `forEach(value, name, headers)`；`js_response` 加 `type`（`basic`）/`redirected`，
   `clone()` 与 `new Response()` 一并复制。
4. `src/js_dom.cpp` 的 XHR `send()`：响应到手后 `2` → `3` → `4` 逐个派发
   `readystatechange`（宿主仍是一次同步请求）。

### 4. 验收

- `tests/s26_netapi.html`：`protocol=file:` / `pathname=/C:/Users/…/net_panel.json`
  / `type=basic` / `headers.forEach=function` / XHR `states=2,3,4`。
- `tests/net_panel.html`（离屏 `--devtools` 1000×720）：fetch + XHR + 缺文件三条进面板，
  表格列全有值，详情显示响应头 `content-type: application/json` 与响应体全文，
  缺文件那条是 `status=0 type=unknown` 红行（`_s26_net4.png`）。
- 面板内部账本 `eruda.get('network')._requests` 3 条，字段
  `name/url/status/type/subType/size/method/time/resTxt/resHeaders/done` 齐全。
- **窗口态**（`_s26_w2..w4.png`）：`MiniEle Net` 快捷方式起真窗口 → F12 调抽屉 →
  点 network tab → 表格 8 行 `net_panel.json GET 200 json 92 51ms…`；窗口日志无报错。
- 回归：`--selftest-ui` 全过、`--selftest-tray` 通过、`--selftest-js` 全过；
  语料 React **11/0**、Vue **10/0**、pure-admin 正常，三份 dump 与阶段25 基线**逐字节相同**。

### 5. 体积

`build/mini-ele.exe` **12,467,214** 字节（阶段25 为 12,458,510，**+8,704**），
SHA256 `F3A3F35D7127CD1A8C34F7D74D96621D7C3B3496C7112BBD9DA2CB7AAAFC08AE`；
占 15 MiB 硬线 79.3%，余量 3,261,426 字节。

### 6. 未做 / 边界

- 请求头一律 `Empty`：chobitsu 的 `requestWillBeSent` 用 `request.headers`，
  我们的 fetch/XHR 没把请求头回填进事件。
- `size` 是"content-length 或文本长度 + 中文补偿"，不是真实字节数；`time` 是
  `Date.now()` 差值。
- `--hash` 不是 eruda 能力：`assets/eruda.js` 全文没有 `location.hash`；
  `--hash elements` 是 `tests/eruda.html` 页内脚本自己判 hash 再点 tab 的，
  `--hash network/info/zzz` 都停在 console。离屏要验别的面板只能页内
  `eruda.get(name).show()` + 点 `.luna-tab-item`。
- 仍然不是 CDP：没有断点/单步/堆快照/远程连接。

### 7. 下一步候选

- 崩溃诊断主线（`SetUnhandledExceptionFilter` + 报告落盘 + minidump）。
- `sources` 面板 `Sorry, unable to fetch source code:(`（eruda 用 `ajax` 取 `location.href`，
  宿主得给"取源码"的口子）。
- 请求头回填 + `data`（postData）补全，让详情里的 Request Headers 不再是 Empty。

## 阶段27：崩溃诊断：落盘报告 + minidump + 符号化（2026-11-17）

阶段26 收尾后，Electron 差距清单里只剩"进程死了怎么办"这一条完全没有基础设施：
全仓 `SetUnhandledExceptionFilter` / `MiniDumpWriteDump` / `__try` 零命中，一次
0xC0000005 就是窗口消失、什么也没留下。这一轮把这条链路从"装过滤器"一路打通到
"偏移 → 函数名 → 源文件"。

### 1. 做了什么

新模块 `src/crash.h` / `src/crash.cpp`：

1. `crash_install()` 装顶层 `SetUnhandledExceptionFilter`，进程内任何线程的未处理
   异常都进 `crash_filter`；
2. 过滤器写 `crash-<时间>-<pid>.txt`（UTF-8+BOM、人读：时间/进程/命令行/存活秒/
   **阶段**/异常代码/故障地址/异常地址/主模块基址/线程/16 寄存器/调用栈/dump 大小/
   怎么用）与同名 `.dmp`（`MiniDumpWriteDump` + `MiniDumpNormal`）；
3. 写 `pending.txt` 指向报告；下次启动提示一次，`crash_ack()` 改名 `seen.txt`。

主流程接线（`src/main.c`）：`main()` 第一行 `crash_install()` +
`crash_set_phase("启动：解析参数")`；`load_page()` 末尾写
`页面已加载：<path>`，并弹一次"上次崩溃"提示（stderr + 控制台缓冲 level 2 +
窗口态原生对话框）。三个 CLI：`--crash-test`（立刻崩）、`--crash-test-late`
（页面加载完再崩，验阶段）、`--crash-last` / `--crash-ack`。

符号化：`CMakeLists.txt` 加 `-Wl,-Map=build/mini-ele.map`；
`tools/crash_symbolize.ps1` 读报告 + map，把 `mini-ele.exe+0x偏移` 翻成函数名与
源文件。

### 2. 三个坑

- **GCC/MinGW x64 不支持 C++ `__try/__except`**：去掉 SEH，`MiniDumpWriteDump`
  直接调用、失败返回 0；用 `InterlockedExchange` 的重入闸门保证只有一条线程写报告。
- **MinGW 宽字符 `swprintf` 的 `%s` 按窄串解释**：`L"%s%s"` 把宽路径截成 `C`，
  目录没建、报告落空。新增 `utf8_to_wide()` + `wpath_join()`，所有路径拼装改走它。
- **exe 没有符号表**：`objdump -t` → `no symbols`、`addr2line` 全 `??:0`。改用
  "链接期 map 当符号服务器"；map 里地址是链接期 VA（ImageBase + RVA），基址从 PE
  头读（不能用最小符号地址下取整——会被 0 地址条目带成 `0x0`）。

### 3. 验收

- `--crash-test`：退出码 **-1073741819**，crash 目录出现 `.txt`（1,724 字节）/
  `.dmp`（76,655 字节）/ `pending.txt`；`--crash-last` 打印
  `异常代码 0xC0000005 (ACCESS_VIOLATION…)`、`故障 写 0x10`、
  `阶段 启动：解析参数`、`主模块基址 0x…`、16 寄存器、6 帧调用栈。
- `--crash-test-late --html ..\tests\eruda.html`：阶段变成
  `页面已加载：..\tests\eruda.html`，栈里出现 `load_page`。
- `tools\crash_symbolize.ps1`：
  `#00 +0x705ECC → crash_test_null（src/crash.cpp）`、
  `#01 +0x71CBC7 → load_page（src/main.c）`、
  `#02 +0x7CD914 → main（src/main.c）`、`异常地址 → crash_test_null`。
- 启动提示：stderr 一行；`--dump-log` 里 `[console:2] [崩溃] …`；窗口态弹
  `_s27_notice_gui.png` 的对话框（"是"打开报告目录）。第二次启动提示行数 **0**。
- 回归：`--selftest-ui` 59/0、`--selftest-tray` 14/0、`--selftest-js` 185/0；
  三份语料 dump 与阶段26 基线**逐字节相同**（Vue `83D1041F…`、React `5324BF3B…`、
  pure-admin `FD33C0CF…`），窗口日志零 `TypeError`。

### 4. 体积

`build/mini-ele.exe` **12,515,854** 字节（阶段26 为 12,467,214，**+48,640**），
SHA256 `9C152CBE0757A9A9264A80758A021FB7881393179C5DD8536669A66CFB5AB0F4`；
占 15 MiB 硬线 **79.6%**，余量 3,212,786 字节。
zip 重打 **5,362,390** 字节，SHA256
`8F1DE5F5D4E7BC6F71BF72E83A4670B9E067698A606C1AE4A37BA3E3871823DE`；
`build/dist` 46 文件 14,929,521 字节；zip 条目 47；licenses 14。
`build/mini-ele.map`（10,962,072 字节）只留在构建目录，**不进包**。

### 5. 未做 / 边界

- `.dmp` 是 `MiniDumpNormal`：线程栈 + 模块 + 上下文，不含堆内存。
- 符号化依赖**同一次构建**的 `build/mini-ele.map`；包里没有 map，用户只能看到
  模块名 + 偏移，开发机拿自己那次的 map 才能翻函数名。
- 只覆盖进程级崩溃；JS 异常仍是 Eruda console 的事，不落盘。
- 运行期日志仍是内存 600 行封顶；这一轮只解决"崩溃那一刻落盘"。

### 6. 下一步候选

- `sources` 面板 `Sorry, unable to fetch source code:(`：eruda 用自己的 ajax 取
  `location.href`，宿主得给"取源码"的口子。
- 请求头回填 + `data`（postData）补全，让 Network 详情里的 Request Headers 不再是
  `Empty`。
- 运行期日志落盘（滚动文件），把 600 行内存缓冲的"事后无据"补上。
- 初始化期 `MutationObserver` 的 `cannot read property 'get' of undefined`。

## 阶段28：运行期日志落盘——600 行内存缓冲接上磁盘（2026-11-17）

阶段27 的「下一步候选」第一条就是它：常规日志只在内存，进程一退全丢。

### 1. 做了什么

- 新模块 `src/logsink.h` / `src/logsink.cpp`（C 接口）：
  `%LOCALAPPDATA%\mini-ele\logs\mini-ele.log`，每行
  `YYYY-MM-DD HH:MM:SS.mmm [console:N] 文本`，1 MiB 滚动，
  `mini-ele.log → mini-ele.1.log → mini-ele.2.log`（只留两份旧的）。
- `console_push()` 写完环形缓冲后同步落盘——所有 console 与未捕获异常自动双写，
  各调用点不用改。
- `main()` 在 `crash_install()` 之后立刻 `log_sink_init()`，启动期输出也进同一条时间线。
- 崩溃报告新增 `日志文件: <路径>`，把阶段27 的"现场"和这份"历史"连起来。
- 新口子 `--log-path`（打印路径，不开窗口），`--help` 已列。

### 2. 踩坑

- 异常栈里的换行会把"一行一条"打碎：折成 ` ↵ `（UTF-8 `\xE2\x86\xB5`）。
- 滚动必须先把当前文件 rename 再重开，不能先删：`DeleteFile(.2)` →
  `MoveFile(.1 → .2)` → `MoveFile(当前 → .1)` → 重开当前。
- 初版放在 `namespace mini_ele` 里，`main.c` 是 C 没法调——改成 `extern "C"` 的
  C 接口（`log_sink_init/line/path/dir/close`），C++ 侧直接调同名函数。

### 3. 验收

- `--log-path` → `C:\Users\…\AppData\Local\mini-ele\logs\mini-ele.log`。
- eruda 页 4 条 console 全部落盘，error 的栈折成单行。
- 预填 1,100,000 字节后启动：旧文件 → `mini-ele.1.log`，新文件 379 字节；
  再预填一次 → `.1` 推成 `.2`，内容确认是上一轮。
- `--crash-test-late --html ..\tests\eruda.html`：退出码 -1073741819；
  报告 `阶段: 页面已加载：…`、`日志文件: …\logs\mini-ele.log`；
  日志末尾仍是崩溃前 4 条；`crash_symbolize.ps1` 照旧通
  （`#00 crash_test_null` / `#01 load_page` / `#02 main`）。
  （注：这一轮的符号化结果里 `#02` 显示为 `text.startup.main`，是 c++filt 对
  `main` 段符号的还原形式，不影响定位。）
- 自检 59/0、14/0、185/0；三语料 dump 与阶段26/27 **逐字节相同**
  （Vue `83D1041F…`、React `5324BF3B…`、pure-admin `FD33C0CF…`），零 `TypeError`。

### 4. 体积

`build/mini-ele.exe` **12,521,486** 字节（阶段27 为 12,515,854，**+5,632**），
SHA256 `1E67C8B140A55E82F60FD5248A09FA327F22F9DA80C1C9D955B9F6CAB93111AC`；
占 15 MiB 硬线 **79.6%**，余量 3,207,154 字节。
zip 重打 **5,365,057** 字节，SHA256
`41CDFC3A1B20E65D99BF2C8DC0D12C2131795014874E9D66B2D05E47C5C28DA0`；
`build/dist` 46 文件 14,935,153 字节；zip 条目 47；licenses 14（无新增第三方）。

### 5. 未做 / 边界

- 不按天切分、不压缩、不做远程上报；滚动按大小不按日期。
- 只记 console/异常通道；宿主的 `[net]账本` 这类 stderr 诊断行不进日志文件。
- 同目录多实例同时写没有文件锁（单实例是常态），可能夹行。

### 6. 下一步候选

- `sources` 面板 `Sorry, unable to fetch source code:(`：给宿主一个"取源码"口子。
- Network 详情里的 Request Headers / `data`（postData）仍空。
- 初始化期 `MutationObserver` 的 `cannot read property 'get' of undefined`。

## 阶段29：`sources` 面板取源码（`location.href` 改成文档 URL）

### 1. 根因

`assets/eruda.js` 的 `_renderDef` 用 `bo()({url: location.href, … dataType:"raw"})`
取源码；阶段26 起宿主喂的 `location.href` 是**目录**（`file:///…/tests/`），
文件读取必然失败，面板只能显示 `Sorry, unable to fetch source code:(`。

### 2. 改法

把"目录"和"文档"分开，不改变既有语义：

- `page_options` 新增 `document_url`；`fill_page_options()` 用 `_fullpath` 求绝对
  路径、`\`→`/`、拼成 `file:///C:/dir/page.html`（`path` 为空不填）。
- `page` 新增 `document_url` 字段；`page_create()` 只收 `file:///` / `http://` /
  `https://` 前缀，没填就退回 `page_url`。
- `js_host` 新增 `document_url` 钩子；`location.href` 优先用它。
  `base_dir` / `page_url`（相对资源、锚点、`storage` 身份、脚本基址）一律不动。

### 3. 验收

- `tests/s29_source.html`：`location.href = file:///…/tests/s29_source.html`；
  XHR `status=200 len=887`、`fetch status=200 len=887`，响应体是源文件原文。
- `tests/s29_sources.html`（`--devtools`）：点 `sources` tab 后错误文案消失，
  整页源码铺满（探针页 48 行全部带行号，`<!DOCTYPE html>` 到 `</html>`）。
- `tests/s29_long.html`（本页 160 行）：内部 `.luna-text-viewer` 的
  `scrollHeight=2208` / `clientHeight=719`，`scrollTop=400` 回读 400，滚动后
  顶行约第 34 行——长文件能滚动阅读。
- 旧结论已证伪：之前记的“只铺首屏几行 / `scrollTop` 写回 0”不是布局边界，而是
  `eruda.get('sources').show()` 绕过 tab 切换，`eruda-console` 与 `eruda-sources`
  同时 `display:block`，console 把源码盖住；真实点 tab 走 `DevTools.showTool()`，
  先隐藏其它 active tool，源码完整。`#eruda-sources` 的 `scrollHeight` 等于
  `clientHeight`，因为滚动容器是内部 `.luna-text-viewer`。
- 自检 59/0、14/0、185/0；三语料 dump 与阶段26–28 **逐字节相同**
  （Vue `83D1041F…`、React `5324BF3B…`、pure-admin `FD33C0CF…`）。

### 4. 体积

`build/mini-ele.exe` **12,524,046** 字节（阶段28 为 12,521,486，**+2,560**），
SHA256 `1431F07477F4966B1CB140101C445CA82D7E68D32008A9983800B2071AF9C51E`；
占 15 MiB 硬线 **79.6%**，余量 3,204,594 字节。
zip 重打 **5,365,719** 字节，SHA256
`1DA6B907342C6A3884AD52634E61C7CEF09108B0DF0EA648C90406F5A6FF8CDF`；
`build/dist` 46 文件 14,937,713 字节；zip 条目 47；licenses 14（无新增第三方）。

### 5. 未做 / 边界

- `location.href` 的 `pathname` / `search` / `hash` 仍写死为 `"/"`，没有按
  真 URL 拆。
- `--devtools` 下 sources 面板的「文件树 / 多文件」仍只有当前文档一个 def。
- 用 `插件.show()` 程序化切面板仍会与 console 叠层（真实 UI 点 tab 不受影响）；
  要脚本化切 tab，得点 tab 节点或走 `DevTools.showTool()`。
- `getBoundingClientRect()` 对 `display:table-row` 的 div 高度报 0，几何探针
  不能拿行高判断“画没画出来”。

### 6. 下一步候选

- `location.pathname / search / hash` 按文档 URL 拆真值。
- Network 详情：注入之后发起的请求，`reqHeaders` 实测有值（
  `{"X-Probe":"yes","Accept":"text/html"}`、`{"X-Fetch-Probe":"yes"}`）；
  页面加载期（eruda 注入前）的请求不在表里，别再按“Headers 永远 Empty”记。
  POST 的 `data`（postData）在本地 file 协议下还没法验。
- 初始化期 `MutationObserver` 的 `cannot read property 'get' of undefined`。

## 阶段30：`location` 的 pathname / search / hash 拆真值

### 1. 问题

阶段29 只换了 `location.href`，`pathname` / `search` / `hash` 仍写死；SPA 的
路由基址、eruda 的 URL 判断、按目录拼相对路径的库拿不到真实分段。

### 2. 改法

- `src/js_dom.cpp` 新增 `split_document_url()`：`#` → `?` → `scheme://authority`
  逐段切；file URL 的 `origin=file://`、`pathname=/C:/…`，http(s) 另给
  `host/hostname/port`；`about:` / `data:` 只填 protocol + pathname。
- location 创建时填入 `protocol/origin/pathname/search/host/hostname/port`；
  文档 URL 自带 `#…` 且没给 `--hash` 时作为初始 hash。
- 不做百分号解码与 `..` / `.` 归一（与浏览器 `location.pathname` 原样一致）。

### 3. 验收

- `tests/s30_location.html`（文件 URL）：八字段全对——
  `protocol=file:`、`origin=file://`、
  `pathname=/C:/Users/…/tests/s30_location.html`、`search=`、`host=`、`hostname=`、
  `port=`；与 `new URL(location.href)` 的 `pathname` / `origin` 一致。
- `--hash "#/x"`：`hash=#/x`。
- 自检 59/0、14/0、185/0；三语料 dump 与阶段26–29 **逐字节相同**
  （Vue `83D1041F…`、React `5324BF3B…`、pure-admin `FD33C0CF…`）。

### 4. 体积

`build/mini-ele.exe` **12,525,582** 字节（阶段29 为 12,524,046，**+1,536**），
SHA256 `C0C1D83615D03476D41C80F06C0EC7157312A638D63AAD1AA3A61BF27F5A7DEF`；
占 15 MiB 硬线 **79.6%**，余量 3,203,058 字节。
zip 重打 **5,366,874** 字节，SHA256
`7D2C30CBA24456054F6CB04FC02D53754DC9108ACD23398EBFFEB7337E34DA04`；
`build/dist` 46 文件 14,939,249 字节；zip 条目 47；licenses 14（无新增第三方）。

### 5. 未做 / 边界

- `pathname` 不做百分号解码，也不解析 `..` / `.`（原样保留）。
- `location.assign/replace/reload` 仍是 no-op；`search` 只读，写它不改 `href`。
- http(s) 分支没有离线实测（本机没有可用的 http 站点）。


## 阶段31：Network 详情闭环（POST data / 响应体 / Type 列）

### 1. 问题

阶段26 只验了 GET：列表有 URL / 状态 / 大小，但 POST 的 `data` 标为未验证；
网络表 Type 列空着。

### 2. 结论与改法

能力本来就在 chobitsu 链路里（XHR `send(body)` → `postData`；`responseText` →
`getResponseBody`）。缺的是响应头大小写：eruda 用
`resHeaders["content-type"]` 判类型，宿主给的是 `Content-Type`。

- `headers_enumerate` 的 `forEach` 键改小写（Fetch 规范）。
- XHR `getAllResponseHeaders()` 输出的头名改小写（值不动）。

### 3. 验收

`tools/net_echo.py`（127.0.0.1:18765 回显）+ `tests/s30_net_post.html`：
XHR / fetch 各发一次 POST，账本 `data` 是原文、`resTxt` 是回显全文、
req/res headers 有值；详情面板四段齐全；Type 列 `json`，Size 117 / 121；
点真实表格行 `tr.luna-data-grid-node` 能选中并展开详情。
自检 59/0、14/0、185/0；三语料 dump 逐字节不变。

### 4. 体积

exe **12,525,582** 字节（不变），SHA256
`EBF1361CB6F5C4CE71715D6505EA71F912406A5B09CBAA4A478CB728CA07697B`；
zip **5,366,893** 字节（+19），SHA256
`552748EE0BF688B75C3EE8E6D363C13DFE6D7130ECB4C786A3057FF7C2D67EFB`；
`build/dist` 46 文件 14,939,249 字节；无新增第三方（`tools/net_echo.py` 只是
测试用的 Python 回显服务，不进包）。

### 5. 边界

注入前（页面加载期）的请求仍不在表里；Size 不是网络层真实字节数；
没有瀑布图；`file://` 不能 POST，所以走回环 HTTP。


## 阶段32：eruda 初始化期 MutationObserver 报错的复核

### 1. 问题

阶段24 起 ADMISSION 挂着一条：eruda 初始化期会打
`cannot read property 'get' of undefined`（MutationObserver 回调里），不阻塞面板。

### 2. 复核

当前构建逐场景搜 stderr / `--dump-log`：简单页 4 个 settle 点、net_panel、
s29_sources、async_observe、React / pure-admin 语料、隐藏窗口态、hide/show 各两次，
**全部 0 命中**。eruda 全局只有 1 个 MutationObserver；带 `.get` 的候选
`elements._rmCfg()` 走不到未定义的那一拍。旧口径已过期。

### 3. 改动

不改 vendored eruda。`mut_flush()` 的回调异常从只写 stderr 改为
`console_push`：带 stack 进 eruda console，同时落运行日志，复发时可定位。

### 4. 验收

- 8 个场景 0 命中，日志文件里也搜不到。
- 自检 59/0、14/0、185/0；三语料 dump 逐字节不变。
- 体积 12,525,582 → **12,526,094**（+512），zip 5,366,815，
  dist 46 文件 14,939,761。

### 5. 边界

不能证明所有页面永不出现；保留 console/日志通道作为复发时的现场。


## 阶段33：location / history 真栈

### 1. 问题

`location.assign/replace/reload` 一直是 no-op，`history.pushState` 只写
`state` 不改地址，`back/forward/go` 也是 no-op。hash 路由能跑，web history
的 `router.push` 不生效。

### 2. 改法

- `js_engine` 加 history 栈（state + URL + 当前下标），初始条目是文档 URL。
- `location.href/search/hash` 改成 getter/setter，真值放引擎。
- `pushState/replaceState` 维护栈并同步地址；`back/forward/go` 切条目后派
  `popstate`，hash 变化再派 `hashchange`。
- `assign/replace` 走同一套；同文档按 `protocol+host+pathname` 判。
- 跨文档导航与 `reload()` 在 console 报明原因，不改地址。

### 3. 验收

`tests/s33_history.html`：init / push×2 / back / forward / go(-2) /
replaceState / assign / replace / search / hash / 跨文档，全部按预期；
带 `--devtools` 0 异常。自检 59/0、14/0、185/0；三语料 dump 逐字节不变。
体积 12,526,094 → **12,542,990**（+16,896），zip 5,372,371，
dist 46 文件 14,956,657。

### 4. 边界

`popstate/hashchange` 同步派发；`history.state` 只读；跨文档导航与 `reload`
不承诺。

## 阶段34：锚点 + 跨文档导航 + reload

### 1. 问题

阶段33 的 history 真栈只覆盖同文档：`<a href="other.html">`、跨文档
`location.assign/replace` 都停在原地，`location.reload()` 没有宿主钩子；
跨文档后新页面的 `location` 也拿不到 `?query#hash`。

### 2. 改法

- `js_host` 加 `request_navigation` / `request_reload`；JS 只发意图，绝不
  在自己的调用里销毁页面。
- `<a href>` 统一走 `js_engine_request_navigation()`：同文档 push/replace +
  `hashchange`，跨文档把绝对 URL 交给宿主。
- `page` 记 `pending_nav*` / `pending_reload*`；宿主只收 `file:///`，把 URL
  拆成本地路径 + 完整 URL 两份。
- 主循环下一帧用 `load_page_doc()` 重建，`document_url` 保留 `?query#hash`。
- `reload()` 用 `js_engine_get_href()` 抓当前 `location.href`，不回到启动参数；
  `--hash` 只作用于第一页。

### 3. 验收

真窗口 A/B 探针：锚点 A→B、B→A、同文档 `#/foo`、`assign` 带 query、
`replace` 带 query、`reload` 带 `#/foo` 全部通过；初始 `--hash` 不再串到 B 页。
自检 59/0、14/0、185/0；三语料 dump 逐字节不变。
体积 12,542,990 → **12,546,574**（+3,584），zip 5,372,712，
dist 46 文件 14,960,241。

### 4. 边界

只认本地 `file:///` 跨文档；`http(s)://`、`target=_blank` 新标签、文档级后退栈
仍未做；跨文档重建没有复制 `load_page()` 的崩溃上下文段；`popstate/hashchange`
仍是同步派发。

## 阶段35：跨文档后退栈

### 1. 问题

阶段34 的跨文档导航只解决“去”，没解决“回”：新文档的 JS history 栈只有自己一条，
`back/forward/go` 退不回上一份 HTML；`history.length` 也只报本页条数。

### 2. 改法

- `js_host` 加 `request_history_go` / `history_length`；页内栈能走就本地走，
  越界把 delta 交给宿主。
- 每个标签一条最多 16 条的文档 URL 栈：`assign` 压栈、`replace` 替换并截断前进、
  `reload` 保当前条；跳转复用唯一的重建段，`hist_hop` 防止二次压栈。
- `history.length` 按“文档条数 + 本页条数 - 1”计算；条数在 `page_create` 前传入，
  首段脚本就能读到。
- 同页 `pushState/hash` 的 URL 每帧回写当前条；跨文档回退保留 `?query#hash`。
- 顺带修 F5/菜单重载丢 `?query#hash`。

### 3. 验收

真窗口 A→B→C：back 两次、forward 两次、`go(-2)`、`go(+2)`、`replace` 截断前进、
F5 保留 query、`pushState` 后跨文档回退保留 URL，全部通过。
自检 59/0、14/0、185/0；三语料 dump 逐字节不变。
体积 12,546,574 → **12,550,670**（+4,096），zip 5,374,461，
dist 46 文件 14,964,337。

### 4. 边界

只存 URL，旧文档 `history.state` 与同页多条 `pushState` 不恢复；跨文档恢复不补发
`popstate`；每标签 16 条上限；`http(s)://`、`target=_blank` 仍未做。

## 阶段36：`target=_blank` 同进程新标签

### 1. 问题

阶段34/35 的跨文档导航只解决同标签：点 `target="_blank"` 会把当前页覆盖掉，新旧页面
共用一条文档历史；`window.opener` 也没有 noopener 语义。

### 2. 改法

- `js_host` 加 `request_new_tab`；JS 层把 `href` 折绝对、只收 `file:///`，页面层
  只记 `pending_new_tab / pending_new_tab_url`。
- `on_anchor_click` 对 `_blank` 先发新标签意图，成功就不走同标签导航；其它 target
  保持原语义。
- 主循环消费后在活动标签右侧插空白标签并切过去，URL 写进 `g_pick_path`，下一帧由
  唯一重建段载入；`fresh_tab_pending` 让新标签首载的 `history.length=1`。
- 新标签全局显式 `window.opener = null`，等同 noopener；`window.open` 保持独立进程
  窗口不改。

### 3. 验收

真窗口 A `target=_blank` → B 新标签：B `?from=blank`、`length=1`、`opener=null`；
B 按钮 assign → C：C `?from=b`、`length=2`、标签标题变 C；C `history.back()` 回 B
仍是 `length=2`；切回 A 仍是 `length=1`。
自检 185/0、59/0、14/0；三语料 dump 逐字节不变。
体积 12,550,670 → **12,554,254**（+3,584），zip 5,375,495，
dist 46 文件 14,967,921。

### 4. 边界

只认本地 `file:///`；标签满 6 个不打开；`window.open` 仍是独立进程窗口；
没有 WindowProxy / `postMessage`，`window.opener` 恒 `null`；`_top`/`_parent`/
命名窗口仍按当前标签处理。

## 阶段37：HTTP(S) 顶层文档

### 1. 问题

阶段34–36 的跨文档导航、文档历史与新标签都只认 `file:///`。WinHTTP 的字节层
（fetch、远程图片、网络脚本）已经存在，但顶层文档仍只 `read_file()`；`base_dir` /
`document_url` 也按本地路径推导，HTTP URL 会被 `_fullpath` 折坏。

### 2. 改法

- `main.c` 的 `read_document()` 分流：本地 `read_file()`，`http(s)` 走
  `mini_ele_http_request()`（15 s、只收 2xx、剥 `#片段`）；`fill_page_options()`
  对 HTTP 文档推 URL 目录、保留完整 `document_url`。
- `page_create()` 的 `page_url` 在 HTTP 基准下直接用 URL；`resolve_url()` 做
  URL 拼接（根路径拼 origin）；`import_css()` 加 HTTP 分支，外链 CSS 与 `@import`
  可加载；`host_net_fetch()` 把相对 fetch 落到文档目录。
- `js_dom` 的 `page_dir_of()` / `script_base_dir()` 不再把 HTTP 目录交给
  `_fullpath`；`fetch_script_bytes()` 先折绝对 URL；`target=_blank` 放行 `http(s)`。
- 文档历史/新标签用 `doc_target_for_url()`，HTTP URL 原样保留，只有 `file:///`
  才走本地路径解码。

### 3. 验收

离屏 `--html http://127.0.0.1:8123/s37_http.html`：标题、`location.href`、外链 CSS、
外链 JS、相对 fetch、相对图片全通过。真窗口：同标签 A→B、B `history.back()` 回 A、
A `target=_blank` 新标签 `length=1`、新标签 `location.assign` 回 A `length=2`、
切回原标签历史仍独立。真实 `https://example.com/` 取回标题与正文。
自检 185/0、59/0、14/0；三语料 dump 逐字节不变。
体积 12,554,254 → **12,560,398**（+6,144），zip 5,378,332，
dist 46 文件 14,974,065。

### 4. 边界

只做 GET；没有 cookie / 鉴权 / POST / 缓存 / 离线；重定向最终 URL 不回写；
不主动解 gzip、不按 charset 转码；网络文档里的相对 `type=module` 未按 URL 归一化（阶段41 已修）；
`color-scheme` / `light-dark()` 未完整实现；`window.open` 仍是独立进程窗口。

## 阶段38：HTTP 文档元数据（最终 URL + charset）

### 1. 问题

阶段37 能载入 HTTP 顶层文档，但 301/302 后的最终 URL 没写回，`base_dir` 仍按旧目录，
跨目录重定向后相对资源会 404；GBK/GB18030 文档按 UTF-8 解析会整页乱码。

### 2. 改法

- `net_win` 增加可选 `out_final_url`：`WinHttpReceiveResponse()` 后用
  `WINHTTP_OPTION_URL` 取最后一跳，处理 `ERROR_INSUFFICIENT_BUFFER`，交回 UTF-8。
- `main.c` 的 `read_document()` 返回最终 URL（保留原 `#片段`）；`load_page()` /
  `load_page_doc()` 用最终 URL 推 `base_dir` / `document_url`，本地文档仍保留
  `?query#hash`。
- charset：`Content-Type` 优先，其次扫前 4 KB `<meta charset>`；GBK/GB2312 → 936、
  GB18030 → 54936、Big5 → 950、Shift_JIS → 932、EUC-KR → 949、
  Windows-1252/ISO-8859-1 → 1252，转 UTF-8 后再解析；未知编码保留原字节。

### 3. 验收

`tests/s38_server.py`：`old/` 302 → `new/` 后最终 URL、相对 CSS/图片/fetch 全对；
GBK 响应头 345 → 383 字节、GBK meta 198 → 222 字节，中文标题与正文正常。
真窗口 1000×720 两条都过。三套自检全过；三语料 1280×800 与阶段37 基线逐字节一致。
体积 12,560,398 → **12,562,958**（+2,560），zip 5,380,386，
dist 46 文件 14,976,625。

### 4. 边界

只认响应头/前 4 KB meta 的 charset，不做自动探测；ISO-8859-1 按 1252 处理；
重定向后的外链 CSS/脚本仍按请求 URL 算基准；没有 cookie / 鉴权 / gzip / POST；
`window.open` 仍是独立进程窗口。

## 阶段39：`light-dark()` 与 `color-scheme` 默认色

### 1. 问题

`https://example.com/` 只写 `html { color-scheme: light dark; background:
light-dark(#eee, #222) }`，没有显式 `color`。阶段38 后页面仍白字浅底：litehtml 不认
`light-dark()`，而 `color-scheme` 被解析成紧凑串 `lightdark`，默认色判断只匹配带空格的
`light dark`，把 `dark` 误当成强制深色，正文默认色给成白色。

### 2. 改法

- `web_color.cpp` 增加 `parse_light_dark_func()`，`light-dark(a,b)` 按
  `container->is_dark_mode()` 选分支，分支内递归 `parse_color()`；`parse_func_color`
  改为接收 `document_container*`，`parse_color` 透传。
- `css_properties.cpp` 的 `color-scheme` 判断补上 `lightdark` / `darklight` 紧凑写法，
  与 `light dark` / `dark light` 一样按"跟随系统"处理。

### 3. 验收

`tests/s39_lightdark.html` 离屏 1000×700：浅灰底、黑正文、蓝标题；
`https://example.com/` 离屏与 1000×720 真窗口都恢复浅底黑字、正文可读。
三套自检 185/59/14 全过；三语料 1280×800 与阶段38 基线逐字节一致。
体积 12,562,958 → **12,566,030**（+3,072），zip 5,381,952，
dist 46 文件 14,979,697。

### 4. 边界

`light-dark()` 只跟系统主题，元素级 `color-scheme` 局部强制未实现；系统深色分支
未在浅色主题机器上实测；`light-dark()` 在 `background` 简写、边框、渐变里的组合
还没有逐一造夹具；`example.com` 的 `/s.js` `TypeError` 与本阶段无关。

## 阶段40：HTTP cookie / 会话

### 1. 问题

阶段37/38 已能取网络文档，但 `do_http()` 每个请求 `WinHttpOpen` 一次。WinHTTP 的
cookie jar 是 session 级，新建 session 就把 `Set-Cookie` 丢掉：登录页下发的 session
cookie 带不到图片 / CSS / fetch，也带不到 302 链的下一跳。

### 2. 改法

- `net_win.cpp` 增加 `http_session()`：进程级静态 `HINTERNET`，`AUTOMATIC_PROXY` 失败
  回退 `DEFAULT_PROXY`，不关闭，进程退出回收。
- `do_http()` 与 `do_http_download()` 共用该 session；错误分支只关 request / connect；
  302 链与后续请求的 `Cookie` 交给 WinHTTP 自动处理。

### 3. 验收

`tests/s40_server.py` 127.0.0.1:8130：`/s40_cookie.html` 的图片请求带 `sid=abc123`；
`/s40_redir` 的 302 链依次带 `hop=one`、`hop2=two; hop=one`；最终页与 1000×720 真窗口
都显示 `Cookie: hop2=two; hop=one`。三套自检 185/59/14 全过；三语料 1280×800 与
阶段39 基线逐字节一致。体积 12,566,030 → **12,566,030**（+0），zip 5,381,952 →
**5,381,958**（+6），dist 46 文件 14,979,697。

### 4. 边界

cookie 只在进程内，退出即丢；`document.cookie` 仍是 JS 侧独立内存表，与 WinHTTP jar
不互通；HttpOnly / Secure / SameSite / Domain / Path 未单独造夹具；下载共用 session，
但没有鉴权下载夹具。

## 阶段41：网络文档的相对 `type=module`

### 1. 问题

阶段17 第九片能让模块 loader 取 `http(s)` 字节，阶段37 让网络文档的外链脚本可加载；
但网络文档的入口模块仍走 `path_resolve(base_dir, src)`，`path_normalize()` 把 `http://`
折成 `http:/`，loader 按本地文件读，入口模块加载不出来。根路径动态 `import` 也会被拼成
页面目录下的 `/app/static/...`，不是站根 `/static/...`。

### 2. 改法

- 入口模块：网络文档 + 相对 `src` 用 `url_resolve(base_dir + "/", src)`；绝对 URL 原样；
  本地文档仍走 `path_resolve()` 并补站根路径。
- loader：前导 `/` 的模块名在 `page_url` 是 URL 时用 `url_resolve(page_url, name)`，
  解析到 origin；本地仍拼 `script_base_dir()`。

### 3. 验收

`tests/s41_server.py` 127.0.0.1:8131：`s41_module.html` 入口 `./s41_entry.js`、静态
`./s41_dep.js`、动态 `import('/s41_dyn.js')`；离屏与 1000×720 真窗口都显示
`静态模块：dep-ok` / `动态模块：dyn-ok`。三套自检 185/59/14 全过；三语料 1280×800 与
阶段40 基线逐字节一致。体积 12,566,030 → **12,566,542**（+512），zip 5,381,958 →
**5,381,994**（+36），dist 46 文件 14,980,209。

### 4. 边界

裸模块名仍需 import map；`import "https://…"` 没有 SRI；网络模块没有独立超时/重试/缓存；
只验证同源，跨源 CORS 仍按 WinHTTP 直接 GET，不模拟预检。

## 阶段42：gzip 响应解压

### 1. 问题

所有请求都没有 `Accept-Encoding`，服务器只能回 identity；坚持 gzip 的站点会把压缩体
直接交给 HTML 解析器，页面乱码。`deps/puff` 只做裸 deflate，不认 gzip 包装。

### 2. 改法

- `do_http()` 没有显式 `Accept-Encoding` 时补 `gzip`；下载仍 identity。
- 响应读完取 `Content-Encoding`；exact `gzip` / `x-gzip` 时剥 gzip 头、可选字段、
  trailer，用 ISIZE 分配输出，再调 `puff()` 解裸 deflate。
- 解压失败整次请求失败并报错，不把压缩字节当正文。

### 3. 验收

`tests/s42_server.py` 127.0.0.1:8132 把 HTML / CSS / JS / JSON 全用 gzip 回；
离屏 1000×700、真窗口 1000×720、包内 exe 都显示 `页面：gzip-ok` / `fetch：json-ok`；
服务器日志四行 `accept-encoding='gzip'`。三套自检 185/59/14；三语料 1280×800 与
阶段41 基线逐字节一致。体积 12,566,542 → **12,573,198**（+6,656），zip 5,381,994 →
**5,385,891**（+3,897），dist 46 文件 14,986,865。

### 4. 边界

只认 gzip / x-gzip；br / deflate / 多编码未接；多成员 gzip 未拼接；只作用于 `do_http()`，
下载不声明 gzip；压缩体与解压体各受 8 MB 上限。
