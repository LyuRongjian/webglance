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
`IMG:onload 1024x384 nat=1024`，`sprites` 从全黑变为 1,505,294 字节的粒子画面。

## 2. 19 个入口结果

| 入口 | PNG 字节 | 结果 |
| --- | ---: | --- |
| hello-webgl | 40,361 | 通过：黑底 RGB 渐变三角形 |
| sv-clear | 19,730 | 通过：整屏品红 |
| blob | 127,725 | 通过：多个 blob 与地面 |
| field | 175,374 | 通过：草地、天空、UI 滑块（修复前 RangeError，空白） |
| imagesphere | 82,045 | 通过：球面图片墙与滑块（修复前整屏红） |
| persistence | 211,369 | 通过：彩色立方体阵列与 settings 面板（修复前仅面板） |
| multiple-views | 262,106 | 通过：多视图彩色模型 |
| caves | 1,262,483 | 通过：沙地洞穴、蓝色能量线 |
| city | 955,887 | 通过：夜间城市楼群与窗光 |
| fishtank | 1,002,592 | 部分：鱼缸/沙底可见，背景反射有纵向拉伸伪影 |
| dynamic-cubemap | 752,039 | 通过：室内反射球 |
| electricflower | 715,699 | 通过：粉紫花瓣与辉光 |
| spacerocks | 1,129,449 | 通过：地球、星空与蓝色线框球（`gl.LINES` 路径） |
| sprites | 1,505,294 | 通过：asteroid/爆炸/星星/飞船 atlas 粒子满屏（修复前黑屏） |
| toon-shading | 156,691 | 通过：彩色卡通茶壶与调参面板 |
| book | 24,145 | 部分：书页几何可见，封面/内容纹理未出 |
| video | 41,349 | 部分：场景与播放按钮可见，视频纹理未播放 |
| electroshock | 19,598 | 未通过：`HTMLImageElement` 已补，rAF 内仍有 `TypeError: not a function` |
| halo | 19,598 | 未通过：黑屏；FBO + 双纹理过渡路径待查 |

统计：14 个通过 + 1 个部分（`fishtank`，有反射伪影）+ 2 个部分（`book`/`video`）
+ 2 个未通过（`electroshock`/`halo`），共 19 个。`spacerocks` 的蓝色线框球验证了
新加入的 `GL_LINES` 光栅路径，`sprites` 验证了 `img` 纹理上传与点精灵路径。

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

- `electroshock`：`HTMLImageElement` 的 `ReferenceError` 已消除，但 rAF 回调持续抛
  `TypeError: not a function`，错误对象无可用 stack，需继续定位缺失 API。
- `halo`：FBO 离屏渲染链路。`gl.drawElements` 前后清错后返回 0，但 FBO 内容不可见；
  双纹理 `TEXTURE1` / 过渡 shader 待查。
- `book` / `video`：纹理与 `<video>` 播放未接上。
- `fishtank`：反射纹理纵向拉伸，查 cubemap / 纹理坐标。

## 5. WPT 回归

最终二进制 `701084E0E93A67B5`（含 ownerDocument、`document.write` 队列、
`HTMLImageElement`、`img.width/height` 回落）跑满 143 文件 / 70,763 断言，
结果 `build\_suites\wpt_accept_v1_webgl_width.json`：

| 指标 | 上一轮 `wpt_accept_v1_owner.json` | 本轮 `wpt_accept_v1_webgl_owner.json` |
| --- | ---: | ---: |
| PASS | 68,636 | 68,637 |
| FAIL | 2,127 | 2,126 |
| 断言通过率 | 97.0% | 97.0% |
| 全过文件 | 127 | 127 |
| `no_result` / `timeout` / `crash` | 3 / 0 / 0 | 3 / 0 / 0 |

逐文件比较只有 `html/dom/idlharness.https.html` 变化：1,782/2,026 →
1,783/2,025，即新增 `HTMLImageElement` 多通过 1 条接口断言，无任何回退。
`img.width/height` 的回落与上一轮二进制逐文件完全一致（`DIFF_FILES=0`）。
`--selftest-js` 在本轮二进制上全部通过。
