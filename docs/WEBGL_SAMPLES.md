# WebGLSamples 官方入口离屏验收（glanceasy 后端）

本轮目标是把 `WebGLSamples.github.io-master` 的 19 个官方入口逐页抓图，用真实画面定位
引擎缺陷，而不是只看“进程退出/有 PNG”。全部命令使用迁移后的
`build\webglance_glanceasy.exe`，窗口 800×600，`--settle 500`（假时钟），
单页墙钟上限 60–90 s。样本由 `python -m http.server 8123` 提供，根目录
`build\_webgl_samples\WebGLSamples.github.io-master`。

## 1. 本轮修复

### 1.1 `Document.ownerDocument` 指回自己导致 jQuery `trigger()` 无限递归

`document` 是对 Lexbor 文档根节点的包装对象，`Node.prototype` 上的
`ownerDocument` getter 对根节点返回它自己。规范里 `Document.ownerDocument` 必须是
`null`。jQuery 1.4.2 的 `trigger()` 用

```js
f = d.parentNode || d.ownerDocument;
...
if (!a.isPropagationStopped() && f) c.event.trigger(a, b, f, true);
```

向上冒泡：`div → body → html → document → document → …`，最终
`RangeError: Maximum call stack size exceeded`。这条链不是 `document.write`
依赖加载造成的；`field/imagesphere/persistence` 的报错点实际在
`$(sliderDiv).slider(...)` 创建 jQuery UI 滑块时，`$.data()` 内部先触发
`setData!` 事件。

修复：在 `js_engine_create` 里给 `document` 定义自有 `ownerDocument = null`
（`JS_DefinePropertyValueStr`，可写/可枚举/可配置），盖掉原型 getter。

### 1.2 `document.write` 脚本队列

`tdl/base.js` 的 `writeScriptTag_()` 用 `doc.write('<script src=…>')` 加载依赖。
原先在 `document.write` 内同步递归执行写入脚本，调用栈随依赖数线性增长。
改为引擎级 `pending_written_scripts` 队列：最外层一次排空，嵌套写入只入队，
顺序仍是“当前脚本之后”，与浏览器解析器行为一致。

### 1.3 补 `HTMLImageElement` 构造器

Three.js（electroshock）在纹理路径里做 `instanceof HTMLImageElement` 探测，
引擎只有 `Image` 构造器，`requestAnimationFrame` 回调持续抛
`ReferenceError: HTMLImageElement is not defined`。在 `define_dom_ctors` 补
`HTMLImageElement`（magic 20，`Symbol.hasInstance` 按 `<img>` 标签判定），
与 `Image` 共用真实元素原型。补完后该错误消失，剩余问题是另一处
`TypeError: not a function`，仍在 `requestAnimationFrame` 内。

### 1.4 `img.width/height` 在属性缺失时回落到原生 getter

`sprites` 的 atlas 用 `new Image()` 加载 `ship_fbmark.png`。最小页日志：

```text
IMG:onload 0x0
IMG:later complete=true w=0 nat=1024
```

`onload` 时 `naturalWidth` 已是 1024，`width/height` 却是 0。原因不是解码时序，
而是 `wgDefineReflectProps` 在 `HTMLElement.prototype` 上给 `width/height` 装了
数值反射 getter，属性缺失时返回空字符串，盖掉了 `element_get_dimension` 里
“游离图片取固有尺寸”的原生路径。修法：在反射 getter 里，`img` 且属性缺失时
回落到 `Element.prototype` 的原生 `width/height` getter。最小页随之为
`IMG:onload 1024x384 nat=1024`，`sprites` 从全黑变为 1,465,831 字节的粒子画面。

### 1.5 `uniformMatrix2fv` / `3fv` 被错误扩成 4×4

`halo` 的 `view_transform` 是 `mat2`。JS 包装层把 4 个 float 补成 4×4 后仍调
`webgl_uniform_matrix4`，宿主再用 `glUniformMatrix4fv` 写到一个 **mat2 uniform
location** 上，GL 报 `GL_INVALID_OPERATION`，uniform 保持全零，所有顶点被压到
原点，整页只剩黑屏。修复：宿主新增 `webgl_uniform_matrix2/3`，分别调用
`glUniformMatrix2fv` / `glUniformMatrix3fv`；软件后端同步保存 4/9 个 float。
`halo` 从 19,598 字节黑屏变为 597,941 字节的多环彩色光晕画面。

### 1.6 `canvas.width/height` 反射 setter 不重设绘制缓冲区

`halo` 的 canvas 是 CSS 100% 尺寸，页面写 `canvas.width=800` 后
`drawingBufferWidth` 仍是默认 300×150。原因是通用数值反射 setter 只写属性，
盖掉了 `element_set_dimension` 里的 `canvas_resize`。修复：反射 setter 遇到
`canvas` 的 `width/height` 时先按 `u:300:0:2147483647` 归一，再调原生 setter；
原生 setter 负责重设绘制缓冲区，实际尺寸封顶 16384，避免 WPT 的 2^31 边界值
直接分配整块内存。修复后 `drawingBufferWidth=800×600`，`reflection-embedded`
9,429 条断言全过；`book` 的页面纹理也从 24,145 字节增加到 220,272 字节，
右页 Google 搜索页正常出现。

### 1.7 `uniform1fv` / `uniform1iv` 缺失

`electroshock` 的附加文字材质有 `float[6]` uniform 数组，Three 对数组走
`gl.uniform1fv`，而绑定表里只有 `uniform1f` / `uniform1i`，调用直接抛
`TypeError: not a function`，rAF 每帧中断。修复：补 `uniform1fv` / `uniform1iv`
的 JS 绑定与宿主 `glUniform1fv` / `glUniform1iv`；`getActiveUniform` 的 `size`
也从硬编码 1 改为回传 GL 实际数组长度。修完后 `electroshock` 的 rAF
`TypeError` 消失，加载链路继续跑通：7/7 texture pack、1/1 skybox、1/1 font
全部完成，`StateLoader.finalize` 返回真，页面切到 `mode=1`（Preview），
3 秒虚拟时间内执行 51 个 rAF，canvas 可见且为 400×300，scene 有 25 个
Mesh，相机在 `(0,50,0)`，无 JS 错误。但画布仍全黑，说明问题已不在
worker/资源加载，需继续查场景材质、bloom 与相机可见内容。

### 1.8 线光栅路径验证

额外最小页分别画 `gl.LINES`（红线）、`gl.LINE_STRIP`（绿色折线）和
`gl.LINE_LOOP`（蓝色闭合三角形），三种模式均正确出图；`spacerocks`
的蓝色线框球也保持通过。线宽目前为 1 像素，未实现 `lineWidth` 扩展。

## 2. 19 个入口结果

| 入口 | PNG 字节 | 结果 |
| --- | ---: | --- |
| hello-webgl | 40,361 | 通过：黑底 RGB 渐变三角形 |
| sv-clear | 19,730 | 通过：整屏品红 |
| blob | 127,725 | 通过：多个 blob 与地面 |
| field | 176,354 | 通过：草地、天空、UI 滑块（修复前 RangeError，空白） |
| imagesphere | 82,045 | 通过：球面图片墙与滑块（修复前整屏红） |
| persistence | 211,369 | 通过：彩色立方体阵列与 settings 面板（修复前仅面板） |
| multiple-views | 262,106 | 通过：多视图彩色模型 |
| caves | 1,262,483 | 通过：沙地洞穴、蓝色能量线 |
| city | 955,887 | 通过：夜间城市楼群与窗光 |
| fishtank | 1,002,592 | 部分：鱼缸/沙底可见，背景反射有纵向拉伸伪影 |
| dynamic-cubemap | 752,039 | 通过：室内反射球 |
| electricflower | 715,699 | 通过：粉紫花瓣与辉光 |
| spacerocks | 1,129,449 | 通过：地球、星空与蓝色线框球（`gl.LINES` 路径） |
| sprites | 1,465,831 | 通过：asteroid/爆炸/星星/飞船 atlas 粒子满屏（修复前黑屏） |
| toon-shading | 156,691 | 通过：彩色卡通茶壶与调参面板 |
| book | 220,272 | 部分：右页已出现 Google 搜索页纹理（canvas 缓冲区修复后），左页与封面仍空 |
| video | 81,791 | 部分：场景与播放按钮可见，视频纹理未播放 |
| electroshock | 19,598 | 未通过：`uniform1fv/1iv` 修复后无 JS 错误，资源 7/7 + skybox/font 全载入，已切 Preview、rAF 正常执行，但画面仍全黑 |
| halo | 597,941 | 通过：多环彩色光晕（修复前黑屏；mat2 uniform + canvas 绘制缓冲区） |

统计：15 个通过 + 3 个部分（`fishtank` 反射伪影、`book` 左页空白、
`video` 纹理未播放）+ 1 个未通过（`electroshock`），共 19 个。`spacerocks`
的蓝色线框球验证了 `GL_LINES` 光栅路径，最小页额外验证了
`GL_LINE_STRIP` / `GL_LINE_LOOP`；`sprites` 验证了 `img` 纹理上传与点精灵路径，
`halo` 验证了 `mat2` uniform 与 FBO 双纹理路径。

## 3. 复跑单页

```powershell
cd C:\Users\LyuRongjian\Projects\webglance
python -m http.server 8123 --directory build\_webgl_samples\WebGLSamples.github.io-master
.\build\webglance_glanceasy.exe --html http://127.0.0.1:8123/field/field.html `
  --dump build\_gls_field.png --dump-log --settle 500 --width 800 --height 600
```

`--settle` 是假时钟毫秒数；重动画页面（field、persistence）用 500 ms 足够出第一帧，
用 20 s 会把几百帧全部模拟一遍，墙钟时间不可接受。

## 4. 未收口

- `electroshock`：`uniform1fv/1iv` 修复后资源加载已完成并进入 Preview，
  rAF 正常，但画面仍全黑；下一步查场景材质可见性、bloom 与相机取景，
  不再是 worker/资源加载问题。
- `book` / `video`：纹理与 `<video>` 播放未接上。
- `fishtank`：反射纹理纵向拉伸，查 cubemap / 纹理坐标。

## 5. WPT 回归

最终二进制 `BF556672B196A0F7`（含 ownerDocument、`document.write` 队列、
`HTMLImageElement`、`img.width/height` 回落、`uniformMatrix2/3`、canvas 反射
setter、`uniform1fv/1iv`）跑满 143 文件 / 70,763 断言，结果
`build\_suites\wpt_accept_v1_webgl_final2.json`：

| 指标 | 上一轮 `wpt_accept_v1_owner.json` | 本轮 `wpt_accept_v1_webgl_final2.json` |
| --- | ---: | ---: |
| PASS | 68,636 | 68,637 |
| FAIL | 2,127 | 2,126 |
| 断言通过率 | 97.0% | 97.0% |
| 全过文件 | 127 | 127 |
| `no_result` / `timeout` / `crash` | 3 / 0 / 0 | 3 / 0 / 0 |

逐文件与最优基线 `wpt_accept_v1_webgl_width.json` 比较 `DIFF_FILES=0`：
`html/dom/reflection-embedded.html` 从 9,423/6 恢复为 9,429/0，`idlharness`
新增的 `HTMLImageElement` 1 条通过也保持。canvas 反射 setter 先按 WebIDL
`ToUint32` 归一，再交给原生 setter 重设绘制缓冲区；实际缓冲区封顶 16384，
所以 WPT 的 2^31 边界值不会触发真实分配，也不会超时。
`--selftest-js` 在同一二进制上全部通过。
