# 布局基线（第五十二片，2026-11-16）

页面：`tests/layout_flex.html`，视口 600×900，`--settle 800`。
读数：`build\webglance.exe --html tests\layout_flex.html --dump build\_s52_layout.png --dump-text out --width 600 --height 900 --settle 800`

## 实测（修复前）

```
card       x=0   y=0   w=0   h=0   display=flex
cardHeader x=25  y=21  w=296 h=32  display=block
cardBody   x=25  y=74  w=296 h=14  display=block
row        x=0   y=0   w=0   h=0   display=flex
rowFixed   x=12  y=101 w=80  h=40  display=block
rowGrow    x=92  y=101 w=240 h=40  display=block
pct        x=12  y=141 w=320 h=24  display=block
pctChild   x=12  y=141 w=160 h=24  display=block
table      x=12  y=165 w=320 h=18  display=table
td30       x=13  y=166 w=94  h=16  display=table-cell
td70       x=108 y=166 w=222 h=16  display=table-cell
colgap     x=0   y=0   w=0   h=0   display=flex
gap1       x=12  y=183 w=320 h=20  display=block
gap2       x=12  y=203 w=320 h=20  display=block
```

## 结论（修复前）

1. **flex 容器自身的 DOM 矩形是 0×0**：`card`、`row`、`colgap` 都是 `display:flex`，
   边框/背景能画、子项也有盒子，但 `getBoundingClientRect()` 读到 0。根因是
   `render_item_flex::init()` 覆盖了 `render_item_block::init()`，却没有调用
   `src_el()->add_render()`，元素 `m_renders` 为空，`get_render_item()` 返回 null。
2. **flex 容器自身高度恒 0**：`render_item_flex::_render_content()` 只写
   `m_pos.width`，从不写 `m_pos.height`；自动高度没有兜底。
3. **子项位置/尺寸是 content-box 口径**：`host_elem_metric()` 直接返回
   `ri->pos().width/height` 和 `get_placement()`。所以带 padding 的
   `cardHeader` 读到 x=25、body h=14；浏览器 `getBoundingClientRect()` 应是
   border-box。
4. **`gap` 未生效**：litehtml 解析了 `row-gap` / `column-gap`，但 flex 布局从未使用；
   `colgap` 两项只差子项高度 20。
5. **百分比宽度和表格百分比列宽是对的**：`pctChild` 160/320 = 50%。

## 修复后实测（第五十三片）

命令同上，输出 `build/_s53_layout.png`（新增 `rowgap` 用例测 row 主轴 gap）：

```
card       x=12  y=12  w=322 h=89  display=flex
cardHeader x=13  y=13  w=320 h=49  display=block
cardBody   x=13  y=62  w=320 h=38  display=block
row        x=12  y=101 w=320 h=40  display=flex
rowFixed   x=12  y=101 w=80  h=40  display=block
rowGrow    x=92  y=101 w=240 h=40  display=block
pct        x=12  y=141 w=320 h=24  display=block
pctChild   x=12  y=141 w=160 h=24  display=block
table      x=12  y=165 w=320 h=18  display=table
td30       x=12  y=165 w=96  h=18  display=table-cell
td70       x=107 y=165 w=224 h=18  display=table-cell
colgap     x=12  y=183 w=320 h=48  display=flex
gap1       x=12  y=183 w=320 h=20  display=block
gap2       x=12  y=211 w=320 h=20  display=block
rowgap     x=12  y=231 w=320 h=28  display=flex
rowgapA    x=12  y=231 w=60  h=28  display=block
rowgapB    x=80  y=231 w=252 h=28  display=block
wrapgap    x=12  y=259 w=320 h=48  display=flex
wpA        x=12  y=259 w=101 h=20  display=block
wpB        x=121 y=259 w=101 h=20  display=block
wpC        x=230 y=259 w=101 h=20  display=block
wpD        x=12  y=287 w=100 h=20  display=block
```

## 第五十三片验收线

- `card`、`row`、`colgap`、`rowgap` 的 `getBoundingClientRect()` 宽高非 0：
  `card w>=300 h>=80`，`row w>=300 h>=38`，`colgap w>=300 h>=44`；
- `cardHeader` 的 left 与 `card` 的 left+1 相差不超过 2 px，top 同理；
- `cardBody h>=24`（至少含 padding 和一行文字）；
- `colgap` 的 `gap1`/`gap2` 顶边差 `>=26`（20 + 8 左右）；
- `rowgap` 中 `rowgapA` 60 + 8 + `rowgapB` 252 = 320，`rowgapB` left = 80；
- `wrapgap` 3 个 100px 子项 + 2 个 8px gap 排第一行，第 4 个换到第二行：
  `wpB` left = 121、`wpD` top = 287、容器 h = 48；
  （`wpA/wpB/wpC` 读数 101 是 flex 主轴余量 4px 的舍入，不影响 gap 位置）
- `pctChild` 仍为 160（50% 不回退）；
- `td30`/`td70` 比例仍在 28%–32% / 68%–72%；
- `tests/element_card.html` 3/0 不回归。
