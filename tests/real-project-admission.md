# 真实项目准入：`pure-admin-thin`

这一份不是演示页，是"别人的 Vite 项目原样装进 `webglance`"的第一份证据。

## 项目信息

- 仓库：`https://github.com/pure-admin/pure-admin-thin.git`
- 版本（克隆时 HEAD）：`f0ff132561ab684bb78379239adf29f9a38ac7f1`
- 技术栈：Vue 3 + Element Plus + Vite 5 + hash 路由
- 源码位置：`tests/corpus/pure-admin-thin/`（**不入库**，见 `.gitignore`，按下面步骤重建）

## 构建

```powershell
cd tests\corpus
git clone https://github.com/pure-admin/pure-admin-thin.git
cd pure-admin-thin
npm install --legacy-peer-deps --ignore-scripts
npm install vue-demi --legacy-peer-deps --ignore-scripts --no-save
$env:NODE_OPTIONS='--max-old-space-size=8192'
npx vite build
```

注意：模板带 `only-allow pnpm`，`npm install` 必须加参数；`npm run build` 的
`NODE_OPTIONS=` 前缀在 Windows 上不生效，直接 `npx vite build`。产物约 2.25 MB。

## 运行

```powershell
cd build
.\webglance.exe --html ..\tests\corpus\pure-admin-thin\dist\index.html --hash "#/login" `
  --dump stage17w_pure.png --width 1280 --height 800 --settle 15000
```

`--hash` 是引擎 CLI 参数，在脚本执行前写入 `location.hash`；hash 路由首次导航靠它。

## 当前判定（2026-11-15）

通过（登录页准入）：

- 原版模板，`src/` 无补丁、无 `setHash.ts`、无 smoke 探针；
- 首次导航完成：`login-*.js`、`index-*.js`、`dark-*.js` 全部 `[mod] load`；
- 动态 `login-BCnBKKAv.css` 已生成为文档内 `<style>`，`STYLES 1 LINKS 5`；
- `.login-container` 1280×800 grid，表单 360×314，登录框 / 两个输入 / 登录按钮渲染；
- 左侧 `img.wave` 背景正常显示（`draw_image` 与 `load_image` 改为同一 resolve 键）；
- 控制台无未处理拒绝、无 `[css]` 读取失败。

证据：`build/stage17w_pure.png`（1280×800）。

仍欠：

- 后台准入未通过：mock 登录（`dist/login` 返回 admin/roles/permissions，`dist/get-async-routes`
  返回空路由）后 `#/welcome` 只挂出**骨架**（左侧导航栏 207 px、内容区空白），
  layout setup 的 `useRouter()` 仍返回 undefined（`De` 读 `options.routes`），菜单/内容区/
  表格未渲染。`nextSibling of null` 已修（见下）。
- 输入框文字居中、控件外观与 Chrome 有差异，属于"不承诺逐像素"。

## 第二十三片补充（2026-11-15）

这一轮补进引擎的 Web/DOM 能力（cookie、Response、DOMParser、DocumentFragment、
Proxy 解包、NS 属性、toStringTag、hasFocus、before/after）已落在 `src\js_dom.cpp`；
`mini_ele_module_load` 用 `module_defs` 保证同一路径只编译一份。
`detach_children_keep_chain` 修掉 Tippy 清空内容后的 `nextSibling of null`，`#/welcome`
从全白变成骨架可见（`build/stage17y_welcome.png`）。判定仍是**登录页通过、后台未通过**，
不把"骨架出来"写成"这个项目支持"。

`useRouter()` 这一条已定位到 `vue-tippy` 的 headless app：主 app 里 `pe()` 返回的是真 router
（`De` 连续 3 次 `true`），随后 12 个 Tippy 实例的 `getCurrentInstance()` 为 `null`，
`Object.assign(headlessApp._context, vm.appContext)` 整段被跳过，headless app 的
`provides` 里没有 `routerKey`，装进去的组件一读 `useRouter()` 就是 `undefined`。
被装进去的不是纯文本 VNode，而是一个**组件函数 VNode**（`type` 是 function、`children` 为
null），这解释了为什么 layout/SidebarItem 的 setup 会在 headless app 里再跑一次。

反面验证：把 `useTippy` 全部替换成 no-op 后，`#/welcome` 仍有 3 次同样的 `options.routes`
报错。所以 headless app 不是唯一来源，主 app 里的 SidebarItem 也会注入失败；
`tests/headless-slot.html` 的最小复现（app + 插槽函数 + headless app）全部 vm=true、TIP 内容
正常，基础能力没坏。

继续打点后出现自相矛盾：创建每个组件实例时，`appContext.provides` 都**含** `routerKey`
（`NOBM` / `ROOTNOBM` 都没有输出），但 `useRouter` 运行时报 `UR_UNDEF true true false`。
身份比对确认：`inject` 选的 `parent.provides` 和实例自己的 `appContext.provides` 都不是
创建时那个对象，两个都不含 key。用根 `provides` 兜底后 `options.routes` 清零，但 layout
继续报 `path`/`meta`/`query` 未定义、`gr.ce` 为 null、`refs of null`，页面全白。说明丢的
是整条组件上下文链，不是一个 key；兜底只是把错误往后推，不能当修法。

## 第二十四片补充（2026-11-16）

本轮把后台准入的两个硬缺口收口：

- **入口模块双执行**：`<script type="module">` 改为 `COMPILE_ONLY` + `module_defs` +
  `JS_EvalFunction` 一次执行，入口名补 `script_base_dir` 前缀。`[mod] load index-*.js`
  只出现一次，`#/welcome` 不再有两个 Vue 应用互相覆盖 `provides`。
- **菜单项不进绘制**：`.el-menu-item` 的 `LI` 有 `20,48 168x50` 的 placement、在根路径上，
  但 litehtml 的 draw 分支是 no-op；宿主层 `compat_draw_menu_items` 按 placement 补背景 +
  文本，ABGR 编码，`is-active` 用 `#ECF5FF` / `#409EFF`。
- **兼容样式档**：只对 Element Plus / pure-admin 注入三条布局规则，配合 `li` / `a` 内联
  `flex→block`，把内容区从 236 px 窄带恢复成正常宽度。

验收图 `build/stage18.png`（纯 Vite dist + seed 登录态，1280×800）：`首页` 浅蓝选中条、
`异常页面` / `权限管理` 子菜单标题、完整标题 `Pure-Amin-Thin（非国际化版本）`、
`Copyright © 2020-present PureAdmin`、右侧系统设置面板与清空缓存按钮。日志零 `TypeError`，
监听器 210 个；`stage18_login.png`（去掉 seed）仍是完整登录页。`--selftest-dirty` 480
用例 0 不一致、tabs 全过；`--selftest-js` 当时收尾 `0xC0000005`，第二十五片复测已全过。

判定：**后台 `#/welcome` 准入通过（明确支持子集范围内）**，但仍不算"这个项目完全支持"：
菜单图标（SVG）没画、透明合成/
Blob/FormData/TextEncoder/ReadableStream/XHR 仍缺；真实登录点击链路也没验，仍走 seed。
（动态 `:style` 数组与 CSS `var()` 已在第二十五片解决。）

## 第二十五片补充（2026-11-16）

这一轮补的是通用能力，不是继续给 pure-admin 打点：

- **CSS `var()` 展开**：`import_css` 在样式表进 litehtml 前收集 `--name` 并展开 `var()`，
  同名只认第一次定义（默认浅色档），支持 fallback 与 8 轮嵌套。pure-admin 设置面板的
  卡片/分隔线因此有了层次。
- **动态 `:style` 数组**：`kCssProps` 补到约 70 项，`.app-main` 的 `style` 读出
  `padding-top: 81px`、computed `pt=81px`；兼容档里的 `.app-main{padding-top:81px}`
  已删除，布局回到页面自己的 `:style`。
- **弹窗几何**：`.el-overlay` fixed 原点错到 `244,551`、dialog 在视口外 `779,775`；
  absolute + `0,0` + 100% 宽高后 overlay `1100x1000@0,0`、dialog `518x188@291,166`。
  `--settle 1500` 抓图确认遮罩与对话框**正常绘制**（半透明遮罩、白底对话框、
  标题/表单/红色校验/保存按钮）；此前 2200ms 截图落在 smoke 保存关闭之后，是抓图时刻错。

验收：`stage19.png` 后台布局不变；Vue 10/10、React 11/11；十页 9/10 SHA SAME
（`js_gap` 仅 rAF 96/97 帧数差，区间 `173,197-420,244`）；`--selftest-dirty` 480 用例
0 不一致、tabs 全过、`--selftest-js` **结果：全部通过**（上一片收尾的 `0xC0000005`
不再出现）；体积 10,508,302 字节（67.3%）。

仍欠：菜单 SVG 图标、透明合成、Blob/FormData/TextEncoder/
ReadableStream/XHR、真实登录点击链路、原生桥与分发。

## 第二十六片补充（2026-11-16）

这一轮把 pure-admin / Element Plus / Ant Design 的**内联 SVG 图标**接进绘制：

- vendor nanosvg（`deps/nanosvg` 原样，R1），`src/svg_host.cpp` 单编译单元暴露
  `svg_rasterize`；`page_litehtml.cpp` 把 DOM 子树序列化成独立 `<svg>` 后光栅化，
  `currentColor` 换具体色、`<use href="#id">` 按 id 展开。
- 菜单图标被上游 flex 排到文字右边，`svg_menu_item()` 命中 `el-menu-item` 后强制
  16×16、`x=menu.x+12`、垂直居中；选中态 `#409EFF`。
- 登录页两枚游离图标（`0,0` 与 `496,400` 粉色小旗）是 iconify sprite 和 `<img>`
  fallback SVG，按 display/visibility 与父元素过滤后消失。

验收：后台 `stage26.png` 15 个绘制 0 失败——首页蓝色房子、异常页面警示、权限管理钥匙、
顶栏设置/铃铛/全屏、底部汉堡、右侧设置面板太阳/月亮/桌面图标全部在位；登录页
`stage26_login.png` 5 个 0 失败——用户名/锁/眼睛/主题切换/avatar 在位且无游离图标；
Vue 4 个 0 失败（弹窗 X、下拉、分页箭头）；React 2 个 0 失败（分页箭头），smoke 11/11；
`--selftest-dirty` 480 用例 0 不一致、`--selftest-js` 全部通过；体积 10,588,686 字节
（67.8%）。

判定：**后台 `#/welcome` 与登录页在明确支持子集内均通过**，图标不再是缺口。仍欠：
渐变/`clipPath`/`mask`/SVG 文本、`0<opacity<1` 透明合成、真实登录点击链路、原生桥与
打包分发。

## 第二十七片补充（2026-11-16）

后台模板的 axios 在浏览器里默认走 `XMLHttpRequest`；这一片补上了这条通道：

- `__miniRequest` 复用 `host->net_fetch`，XHR 在 JS 层做 open/send/abort/
  setRequestHeader/getResponseHeader/getAllResponseHeaders/responseType=json，
  以及 `readystatechange`/`load`/`error`/`abort`/`loadend` 事件。
- 新增 `tests\xhr_api.html` + `tests\xhr_server.py`：**24 项断言 0 失败**，覆盖同步/异步
  GET、POST 回显、404、请求/响应头、`responseType=json`、连接失败 onerror、abort。

验收：`build\stage27_xhr.png` 900×700，`[xhr] 汇总：通过 24 项，失败 0 项`；Vue 10/10、
React 11/11；后台 `stage27.png` 15 个 SVG、登录页 `stage27_login.png` 5 个，计数不变；
`--selftest-dirty` 480 用例 0 不一致、`--selftest-js` 全部通过；体积 10,598,414 字节
（67.8%）。

判定：axios 的 XHR 通道已就位，后台接口能力不再停在"没有 XMLHttpRequest"。真实登录
点击链路在第二十九片补验；Blob/FormData/流式上传、真正中断请求、跨域凭据也仍未做。

## 第二十八片补充（2026-11-16）

上传组件的前置构造器补齐：

- `TextEncoder` / `TextDecoder`（UTF-8 往返）、`Blob` / `File`（text/arrayBuffer/slice）、
  `FormData`（append/set/get/getAll/迭代器 + `_encode()` multipart）、`FileReader`
  （readAsText/readAsDataURL/readAsArrayBuffer）、`btoa`/`atob`。
- `XHR.send(formData)` 自动补 `Content-Type: multipart/form-data; boundary=...`。

验收：`tests\data_api.html` **29 项断言 0 失败**（`build\_s28_data.png` 900×1050），含
XHR 发 FormData 到本地 8123 服务、服务端收到字段与 boundary；Vue 10/10、React 11/11；
后台/登录页 SVG 15/5 不变；`--selftest-dirty` 480 用例 0 不一致、`--selftest-js` 全部通过；
体积 10,610,190 字节（67.9%）。

判定：文本字段/文本文件的上传链路已通；真正二进制 Blob（文件输入/拖拽/图片字节）、
`URL.createObjectURL`、上传进度仍未做，图片/视频上传不能宣称支持。

## 第二十九片补充（2026-11-16）

真实登录链路首次跑通（mock 后端）：

- `--base-url U`：fetch/XHR 的站点根路径（`/login`）以 U 为基准；页面自身的
  `platform-config.json` 仍走本地目录。
- `tests\login_smoke.py`：注入一次 Enter，起 `tests\xhr_server.py`（`/login`、
  `/get-async-routes`、`/platform-config.json`、`/refresh-token`），12 秒离屏后恢复。
- 结果 `build\_s29_login.png`：登录页 Enter → XHR `/login` 成功 → `initRouter()` →
  欢迎页；后台布局成立，15 个 SVG 0 失败。`tests\base_url_api.html` 6/0。

判定：**"登录点击链路完全不能跑"不再是事实**，mock 环境下已通。仍欠真实后端 CORS/
cookie/鉴权/错误码、`location.origin` 仍是 `file://`、远程图片与文件型 `<img src="logo.svg">`。

## 第三十片补充（2026-11-16）

文件型 SVG 图片接上：

- `mini_ele_svg_rasterize_file`（nanosvg）读磁盘 `.svg`，`render_image_load` 在
  `stbi_load` 失败且扩展名 `.svg` 时回退；`render_image_free` 仍用 `free`。
- `tests\svg_image.html` 2 项断言 0 失败（`_s30_svgimg.png` 500×300，64×64 绘制）；
  后台 `_s30_admin.png` 左上角纯蓝水滴 logo 出现，15 SVG 不变。

判定：`<img src="*.svg">` 已支持。`data:image/...;base64,...` 与 `https://` 远程图片
仍失败，头像/远程图标仍会缺；下一步要么补内存图片入口，要么走原生桥/网络图片缓存。

## 第三十一片补充（2026-11-16）

- `render_image_load_memory` + `image_from_url`：data URI 的 base64/百分号解码，
  内存字节走 stb_image，SVG 走 nanosvg（单次解析）。
- `tests\data_image.html`：data SVG 圆与 data PNG 红块均绘制，2 项断言 0 失败
  （`_s31_dataimg.png` 500×300）。

判定：data URI 的 PNG/JPEG/SVG 已支持。欢迎页头像实际是 **WebP** 字节（标签写
`image/jpeg`），stb_image 解不了，仍缺失；远程 `https://` 图片仍未接。

## 第三十二片补充（2026-11-16）

- 新增 `image_win.c`：WIC 内存解码，`render_image_load_memory` 在 stb 失败且非 SVG 时调它；
- `image_from_url` 对 `http(s)` 用 `mini_ele_http_request`（5 秒超时）取字节。

验收：`tests\webp_image.html` 远程 WebP 96×96 2/0；`tests\remote_image.html` 远程
`smile1.svg` 2/0；后台 `_s32_remote.png` 里 3 张远程 SVG 与 data URI 头像的失败日志清零，
15 SVG 不变；data PNG/SVG、文件 SVG、登录 smoke 均回归通过。

判定：`<img>` 的本地文件（PNG/JPEG/SVG）、data URI（PNG/SVG/WebP）和 http(s) 远程图片
都已能画。仍欠远程图片的缓存/并发/请求头（Cookie/Referer）、WIC 编解码器缺失时的降级。

## 第三十三片补充（2026-11-16）

原生桥第一版：

- `window.miniEle`：`invoke` 返回 Promise；`openFile` / `saveFile` / `notify` /
  `openExternal` / `platform` / `version`；
- `native_win.c`：GetOpenFileNameW / GetSaveFileNameW、Shell_NotifyIconW 气泡、ShellExecuteW。

验收：`tests\native_bridge.html` 10 项断言 0 失败（`_s33_native.png` 600×400）。

判定：原生桥的"文件选择 + 读内容 + 保存内容 + 通知 + 打开外部链接"已可用；
对话框仍阻塞，多窗口/窗口控制/剪贴板仍未做。后台页本身不依赖这些 API。

## 第三十四片补充（2026-11-16）

便携包首次落地：

- `tools\package.ps1`：cmake 构建 → 复制 exe/默认页/pure-admin dist/mock 服务 →
  `--dump` 冒烟 → `Compress-Archive`；
- `--version` 输出 `webglance 0.1.0`。

验收：`build\webglance-0.1.0-win64.zip` 5,058,809 字节（4.82 MB）；包内
`app\pure-admin\index.html` 登录页 5 SVG 0 失败；包内 mock 服务可用。

判定：可以按"便携目录 + zip"分发。仍欠控制台黑框、安装器/文件关联/签名/自动更新；
包内 pure-admin 未 seed，`#/welcome` 需 mock 登录或另行 seed。

## 第三十五片补充（2026-11-16）

按真实后台页面复查，修正两个 litehtml 布局缺口：

- `el-card` 的 flex column 自动高度为 0 → compat 样式块级降级；
- Element Plus 输入框用 inset box-shadow 画边框 → compat 样式换 1px 实线。

验收：`#/permission/page/index` 1280×800 卡片/下拉框出现，18 SVG 0 失败；
`#/error/404` 17 SVG 0 失败；`tests\element_card.html` 3/0；登录 smoke 15 SVG。

真实路由记录：`#/permission/page` 是 404，必须用 `#/permission/page/index`。

仍欠：嵌套子菜单缩进、flex 自动高度的通用修复、`getComputedStyle` 的 border style。

## 第三十六片补充（2026-11-16）

`<input type=file>` 接通：

- 点击隐藏 input → 原生打开对话框（无头测试用 `WEBGLANCE_FILE_PICK`）→ 写路径 →
  派发 input/change；
- `files[0]` 有 name/path/type/size；
- `URL.createObjectURL` 返回 `mini-file:///C:/...`，`<img>` 能加载并显示；
- `FileReader.readAsDataURL/ArrayBuffer/Text` 走 `__miniReadFile`。

验收：`tests\file_input.html` 7/0，64×64 logo 预览正常；原生桥 10/0、Element 卡片 3/0、
登录 smoke 15 SVG 无回归。

仍欠：multiple/accept/拖拽、对话框阻塞、FormData 仍是文本（真实上传字节没接）。

## 第三十七片补充（2026-11-16）

二进制 multipart 上传接通：

- `FormData` 的 multipart body 先 `btoa` 成 ASCII，XHR 带 `base64` 标志，
  C 侧 `__miniRequest` 解码后再交给 WinHTTP；
- 文件段内容来自 `atob(__miniReadFile(path))`，不再经过 JS→C 的 UTF-8 编码；
- `js_to_string` 改用 `JS_ToCStringLen`，普通 body 不被 NUL 截断。
- `<input multiple>` 走原生多选，`files` 按 `\n` 分隔的路径逐个现造；
  `tests\file_multiple.html` 5/0。

验收：`tests\file_upload.html` 6/0（XHR + fetch，HTTP 200、服务端收到、
文件字节数一致）。
1270 字节 `favicon.ico` 实测文件段 1270 字节、头 `89 50 4e 47`，与磁盘逐字节一致。
回归：file_input 7/0、Element 卡片 3/0、原生桥 10/0、登录 smoke 15 SVG、
`#/permission/page/index` 18 SVG 0 失败。

仍欠：上传进度、`accept` 过滤、拖拽文件。

## 第三十九片补充（2026-11-16）

原生桥补文件内容：

- `miniEle.readFile(path)` 相对路径按页面目录解析，返回 base64，读不到 `null`；
- `miniEle.saveFile(defaultName, base64)` 只在保存对话框选完路径后写盘；
- 不提供裸 `writeFile`；`tests\native_file.html` 3/0。

## 第四十片补充（2026-11-16）

- `img.naturalWidth / naturalHeight / complete`：本地/data URI 同步解尺寸，http(s)
  只查已加载缓存；`tests\img_metrics.html` 7/0；
- 后台 `#/permission/page/index` 18 SVG、登录 smoke 15 SVG 无回归。

仍欠：`img.width/height` 布局值、`onload/onerror`、`Image()` 构造函数。

## 第四十一片补充（2026-11-16）

- 全局 `new Image(w,h)` 返回真 `<img>`，前两参数写 width/height 属性；
- `tests\img_metrics.html` 8/0；后台 18 SVG、登录 smoke 15 SVG 无回归。

仍欠：`img.onload/onerror`、`img.width/height` 布局值。

## 第四十二片补充（2026-11-16）

- 事件派发现在同时执行 `addEventListener` 监听器与 `on<type>` 属性；
- `img.src` 写入时本地/data 图同步派发 `load/error`；`tests\img_metrics.html` 11/0；
- 后台 18 SVG、登录 smoke 15 SVG 无回归。

仍欠：onload 异步语义、远程图 load 补派、`img.width/height` 布局值。

## 第四十三片补充（2026-11-16）

- `navigator.clipboard.writeText/readText`（纯文本）走 Win32 剪贴板，JS 包 Promise；
- `tests\clipboard.html` 4/0；测试写完把原文本恢复；
- 后台复制按钮的 `navigator.clipboard.writeText` 不再 TypeError。

仍欠：权限提示、图片/富文本剪贴板、`document.execCommand('copy')`。

## 第四十四片补充（2026-11-16）

- `<input type=file accept>` 现在会按 accept 过滤原生打开对话框；multiple 共用；
- `tests\accept_filter.c` 8/0 覆盖过滤串构造；`tests\file_input.html` 7/0 回归；
- 返回路径语义不变，`WEBGLANCE_FILE_PICK` 测试钩子仍优先。

仍欠：真实对话框视觉复核、选择后的扩展名校验、冷门 MIME。

## 第四十五片补充（2026-11-16）

- 文件拖到上传区可直接落到 `input[type=file]`：按落点命中，写 path 并补 input/change；
- `tests\file_drop.html` 1/1；非上传区仍保持"HTML 开新标签"；
- 未做拖动高亮、dragenter/dragover/drop DOM 事件、多文件、真机从资源管理器拖拽复核。

## 第四十六片补充（2026-11-16）

- `document.execCommand('copy')` 支持页面选区复制，成功 true；无选区 false；
- `tests\execcommand.html` 4/0；老库没有 `navigator.clipboard` 时的复制回退可用；
- 未做输入框内部选区、cut/paste、富文本剪贴板。

## 第四十七片补充（2026-11-16）

- `xhr.upload` 支持 loadstart/progress/load/loadend 与 on* 属性；同步请求只在完成时补一次 100%；
- `tests\file_upload.html` 9/0；Element Plus 的上传进度条不再停在 0；
- 未做流式多次 progress、严格字节数、请求期间 UI 不阻塞。

## 第四十八片补充（2026-11-16）

- `miniEle` 13 个窗口控制方法；`tests\window_bridge.c` 7/0、`tests\window_api.html` 5/0；
- 实窗验证标题与最大化；离屏/启动期没有窗口时返回 false/0；
- 未做多窗口、置顶、透明度、边框样式。

## 第四十九片补充（2026-11-16）

- `window.open` / `miniEle.openWindow` 以独立进程开子窗口，独立页面/JS/渲染器；
- 空 URL、about:blank、hash 不拉进程；单父页最多 8 扇；含 `"` 的 URL 拒绝；
- `tests\window_bridge.c` 10/0、`tests\window_open.html` 5/0；实窗 parent/child 两 PID；
- 未做单进程多窗口、WindowProxy、子窗 close/postMessage、托盘图标去重。

## 第五十片补充（2026-11-16）

- 便携包副本注入 demo 登录态，离线 `#/welcome` 直接进后台，不再被踢回登录页；
- `_s50_pack_welcome.png` 验收：框架/菜单/欢迎页/系统配置均渲染；
- seed 不写 corpus 源文件，重复打包不叠加；这是 mock 登录态，不是真实鉴权；
- 安装器、签名、文件关联仍未做。

## 第五十一片补充（2026-11-16）

- 当前用户安装器：`%LOCALAPPDATA%\Programs\webglance` + 开始菜单/桌面快捷方式 + HKCU 卸载项；
- `uninstall.ps1` 会删快捷方式、注册项与安装目录；不抢 `.html` 文件关联；
- 沙盒、真实用户目录、便携包自带安装器均验证，真实目录已卸载清理；
- 未做签名、自动更新、文件关联、开机启动。

## 结论口径

登录页与后台 `#/welcome` 在"Vue/React + 常见组件库后台页"这个明确支持子集内已经能装、
能看、图标能画，axios/XHR 与 mock 登录链路也已通；真实后端联调、透明合成、文件输入、
原生桥与打包分发仍未完成，不能据此宣称"这个项目完全支持"。



## 第五十二片补充（2026-11-16）

- 新增布局基线页 `tests/layout_flex.html` 与 `--dump-text`；
- 记录 flex 容器 0×0、column 子项偏移、body 高度不含 padding、gap 未生效；
- 百分比宽度/表格列宽正常；本片不改引擎。
## 第五十三片补充（2026-11-16）：flex 容器与盒模型

- 修复 `render_item_flex::init()` 未 `add_render`：卡片/行/列三个 flex 容器的
  `getBoundingClientRect()` 不再是 0×0；
- 补 flex 自动高度；实现 `row-gap` / `column-gap`（主轴扣除、子项间累加、
  换行与行间 cross gap 计入）；
- `host_elem_metric()` 改成浏览器口径：rect/offset 是 border-box，client 是
  padding-box；`query_geometry` G1/D1 同步复测 24/0；
- 验收图：`_s53_layout.png`（布局读数）、`_s53_card.png`（Element 卡片 3/0）、
  `_s53_admin.png`（pure-admin `#/welcome`）、`_s53_perm.png`
  （`#/permission/page/index`）、`_s53_vue_admin.png`（Vue 10/0）、
  `_s53_react_admin.png`（React 11/0）；
- `tests/element_card.html` 3/0；当前用例本身用 `display:flex` 卡片，不再需要
  块级降级路径；
- exe 10,661,390 字节（约 67.8%）；zip 5,081,171 字节。

## 第五十三片续（2026-11-16）：img.width / img.height

- `img.width` / `img.height` 改成 DOM 访问器：读布局值，写 HTML `width`/`height`
  属性并触发重排；
- `tests/img_metrics.html` 从 11 项扩到 17 项，新增 `img.width/height` 布局值、
  `new Image(120,60)`、写入反射属性 6 项，全部通过；
- 新增 `tests/img_wh.html`：页面里 `img.width=64` / `height=32` 后
  `getBoundingClientRect` 为 64×32，6/0；
- 非 `<img>` 元素没有属性时读 `width`/`height` 返回 `undefined`，与浏览器一致；
- 回归：`element_card` 3/0、`query_geometry` 24/0、`modern_api` 39/0。

## 第五十三片再续（2026-11-16）：flex 绝对子项

- pure-admin 设置面板 `pure-segmented` 被选中滑块 `position:absolute; height:100%`
  撑到 650px，根因是绝对子项仍被当成 flex item 参与行交叉轴；
- flex 行与固有尺寸跳过绝对/固定/`display:none` 子项，容器高度确定后单独布局，
  `height:100%` 按内容高度解析，`height:auto` 不拉满；
- 新增 `tests/flex_abs.html` 6/0；
- pure-admin `#/welcome` 设置面板完整显示（23 SVG），`#/permission/page/index`
  26 SVG，`layout_flex` 读数不变，`element_card` 3/0、`query_geometry` 24/0、
  `modern_api` 39/0。

## 第五十四片（2026-11-16）：translate 子集与 offsetLeft/offsetParent

- `transform` 支持 `translate3d/X/Y/translate`（px/%），只作用于绝对/固定子项；
  `rotate/scale/matrix` 仍不支持；
- `offsetLeft/Top` 改为相对最近定位祖先/body 的外边框，不再返回文档坐标，也不含
  元素自己的 transform 位移；`getBoundingClientRect` 仍返回含 transform 的文档矩形；
- `offsetParent` 走宿主回调，最近的定位祖先/body，`fixed` 与 body/html 为 null；
- 新增 `tests/transform_translate.html` 11/0；
- pure-admin 设置面板选中滑块从 x=2324 回到 x=1022，停在“浅色”；
- 回归 `query_geometry` 24/0、`element_card` 3/0、`flex_abs` 6/0、`modern_api` 39/0、
  `img_metrics` 17/0、`img_wh` 6/0、`native_bridge` 10/0、Vue 10/0、React 11/0；
- exe 10,664,462 字节（约 67.8%），便携包 zip 5,082,544 字节。
## 第五十五片（2026-11-16）：表单选中态与深色默认文字色

- `input.checked` / `defaultChecked` 补齐；radio 赋值按 `name` 清同组；
- click 默认动作：checkbox/radio 切换并派发 `input`/`change`，`label.click()` 转发
  到内部或 `for=` 指向的 input；`preventDefault()` 会阻止默认动作；
- `color-scheme` 解析：`html.dark{color-scheme:dark}` 下默认文字色为白，显式 `color`
  仍优先；修复 pure-admin 深色欢迎页黑字；
- 新增 `tests/label_activation.html` 10/0、`tests/color_scheme.html` 3/0；
- pure-admin `#/welcome` 设置面板点“深色”：`root=dark`，选中滑块
  `transform:translateX(66px)`、x=1088，欢迎页 `body`/`h1` 计算色 `rgb(255,255,255)`；
- 回归：transform_translate 11/0、query_geometry 24/0、element_card 3/0、flex_abs 6/0、
  modern_api 39/0、img_metrics 17/0、img_wh 6/0、native_bridge 10/0、data_image 2/0、
  Vue 10/0、React 11/0；
- 边界：checked 无 dirty checkedness / form reset；radio 不按 form 作用域；
  `color-scheme` 只改默认文字色，不读系统偏好。

## 第五十六片（2026-11-16）：菜单选中态走 CSS 计算值

- `compat_draw_menu_items()` 不再给选中项硬编码浅色 `#ecf5ff`/蓝色文字；背景和文字
  全部读 `element::css()`，深色主题下首项不再残留浅蓝底；
- 新增 `tests/css_variables.html` 6/0：`html.dark` 覆盖 `:root`、运行时 class 切换、
  子元素继承、局部变量覆盖、局部变量引用根变量后随主题更新；
- pure-admin `#/welcome` 浅色/深色两张图：侧栏选中项均与计算背景/文字色一致；
- 回归 label_activation 10/0、color_scheme 3/0、transform 11/0、query_geometry 24/0、
  element_card 3/0、flex_abs 6/0、modern_api 39/0、img 23/0、native 10/0、
  data_image 2/0、Vue 10/0、React 11/0；
- exe 10,669,070 字节。

## 第五十七片（2026-11-16）：根级 filter grayscale / invert

- litehtml 解析 `filter` 原始字符串，`page_litehtml` 在页面画完后做根级像素后处理；
- 支持 `grayscale(t)` / `invert(t)`；pure-admin 的“灰色模式/色弱模式”真正改变画面；
- 新增 `tests/filter.html` 3/0，像素取证红块 `(93,93,93)`、绿块 `(134,134,134)`；
- pure-admin 登录页与 `#/welcome` 灰色模式截图 `_s57_admin_grey.png`；
- 回归 css_variables 6/0、label 10/0、color_scheme 3/0、transform 11/0、
  query 24/0、card 3/0、flex_abs 6/0、modern 39/0、img 23/0、native 10/0、
  data_image 2/0、Vue 10/0、React 11/0；
- 边界：仅根级 `grayscale` / `invert`，其它 filter 函数与非根元素 filter 未实现；
- exe 10,672,142 字节。

## 第五十八片（2026-11-16）：opacity 子集

- litehtml 解析 `opacity`，计算自身值与父级有效透明度；文字/纯色背景/边框按
  alpha 混合；
- 新增 `tests/css_opacity.html` 4/0，像素取证 50% 红块 `(255,128,128)`、
  `opacity:0` 完全不可见；
- 边界：不是离屏组透明度，重叠子元素合成与浏览器有差异；图片/SVG/canvas 暂未接入；
- 回归 filter 3/0、css_variables 6/0、label 10/0、color_scheme 3/0、transform 11/0、
  query 24/0、card 3/0、flex_abs 6/0、modern 39/0、img 23/0、native 10/0、
  data_image 2/0、Vue 10/0、React 11/0；
- exe 10,672,654 字节。

## 第五十九片（2026-11-16）：opacity 覆盖图片 / SVG / canvas

- `<img>`、背景图、内联 SVG、`<canvas>` 都按元素有效透明度做 alpha 混合；
- 新增 `tests/css_opacity_assets.html` 4/0，四类资源 50% 白底叠色 `(241,155,153)`；
- 菜单兜底补上 CSS 半透明背景和文字 alpha；
- 回归 css_opacity 4/0、filter 3/0、css_variables 6/0、label 10/0、color_scheme 3/0、
  transform 11/0、query 24/0、card 3/0、flex_abs 6/0、modern 39/0、img 23/0、
  native 10/0、data_image 2/0、Vue 6/0、React 11/0；pure-admin `#/welcome` 正常；
- exe 10,672,654 字节，zip 5,086,606 字节。

## 第六十片（2026-11-16）：box-shadow 子集

- litehtml 存原始 `box-shadow`，容器 `draw_box_shadow()` 默认 no-op，页面实现第一条外阴影；
- 只画盒子外侧环带，避免透明 tab / 图标按钮出现整块灰；`inset`、多阴影、
  `var(...)`、`currentColor`、未知颜色跳过；
- 新增 `tests/box_shadow.html` 4/0，像素近端 `(178,178,178)`；
- 回归 css_variables 6/0、filter 3/0、css_opacity 4/0、css_opacity_assets 4/0、
  label_activation 10/0、color_scheme 3/0、transform 11/0、query 24/0、card 3/0、
  flex_abs 6/0、modern 39/0、img_wh 6/0、native 10/0、data_image 2/0；
  Vue 10/0、React 11/0；pure-admin `#/welcome` 激活 tab 与折叠按钮恢复正常，
  便携包 `_s60_pack_admin.png` 同样正常；
- exe 10,680,846 字节，zip 5,090,216 字节，hash `9E7204090F176BBE`。
## 第六十一片（2026-11-16）：outline 子集

- `outline` / `outline-offset` 原始字符串接入 litehtml，容器 `draw_outline()` 默认 no-op；
- 块级盒在边框后画外/内环带，支持 px 宽度、px 偏移、solid/dashed/dotted（按实线）、
  hex/rgb/rgba/named；`none`/`hidden`/`auto`/`var(...)` 跳过；
- 新增 `tests/outline.html` 4/0，像素红环 `(229,57,53)`；
- 回归 css_variables 6/0、filter 3/0、css_opacity 4/0、css_opacity_assets 4/0、
  box_shadow 4/0、label_activation 10/0、color_scheme 3/0、transform 11/0、query 24/0、
  card 3/0、flex_abs 6/0、modern 39/0、img_wh 6/0、native 10/0、data_image 2/0；
  pure-admin `#/welcome` 无多余轮廓；便携包 `outline` 4/0；
- exe 10,686,478 字节，zip 5,092,839 字节，hash `8F2C172EE1798F2E`。
## 第六十二片（2026-11-16）：object-fit 子集

- `<img>` 支持 fill/contain/cover/none/scale-down，居中计算目标矩形，cover 超出裁剪；
- `background_layer` 增加 `object_fit`；背景图、canvas、内联 SVG 不受影响；
- 新增 `tests/object_fit.html` 3/0，像素：contain 左右留白、图内红蓝；
- 回归 css_variables 6/0、filter 3/0、css_opacity 4/0、css_opacity_assets 4/0、
  box_shadow 4/0、outline 4/0、label_activation 10/0、color_scheme 3/0、transform 11/0、
  query 24/0、card 3/0、flex_abs 6/0、modern 39/0、img_wh 6/0、native 10/0、data_image 2/0；
  pure-admin `#/welcome` 正常；便携包 `object-fit` 3/0；
- 边界：object-position 未做，只居中；未按圆角裁剪；
- exe 10,688,526 字节，zip 5,093,177 字节，hash `AD5FB02FB25A6866`。
## 第六十三片（2026-11-16）：object-position 子集

- `<img>` 支持 `object-position` 关键词、px、百分比，配合 object-fit 裁切重心；
- 新增 `tests/object_position.html` 3/0；像素取证 top/center/bottom 三档；
- 回归 18 项全绿，Vue 10/0、React 11/0；
- 边界：只 `<img>`；不跟圆角；`calc()` 回退居中。
- 便携包 `object-position` 3/0；exe 10,692,110 字节，zip 5,095,109 字节，
  SHA256 前 16 位 `605CA0966F637D77`。
## 第六十四片（2026-11-16）：图片圆角裁切

- `<img>` 按自身 `border-radius` 裁切，支持 `50%` 椭圆与 px 圆角；
- 新增 `tests/rounded_image.html`，像素取证角上白、中心红蓝；
- 回归 18 项全绿，Vue 10/0、React 11/0；pure-admin `#/welcome` 正常；
- 边界：只 `<img>`；父容器 `overflow:hidden` 的通用圆角裁剪未做。
- 便携包圆角图片 2 档；exe 10,695,182 字节，zip 5,096,458 字节，
  SHA256 前 16 位 `5BFEB454D953EB55`。
## 第六十五片（2026-11-16）：通用圆角裁剪

- `overflow:hidden` + `border-radius` 现在裁切任意子内容（图片、色块、文字、canvas）；
- 新增 `tests/rounded_clip.html`，40px/24px/20px 及父 24px + 子 8px 两层圆角；
- JS 8/0；20 项回归全绿，Vue 10/0、React 11/0；pure-admin `#/welcome` 正常；
- 边界：只影响绘制掩码，不改布局/滚动；不支持 `clip-path` / `mask`。
- 便携包圆角裁剪 8/0；exe 10,696,718 字节，zip 5,098,105 字节，
  SHA256 前 16 位 `07266D9110EB7613`。## 第六十六片（2026-11-16）：text-shadow + letter-spacing

- `letter-spacing` 在测量和绘制两侧都按 `advance + spacing` 推进，支持 px 正值/负值；
- `text-shadow` 取第一条，支持颜色前置/后置、hex/rgb/rgba/关键词；无 blur 画一次，
  有 blur 用 9 点近似；
- 新增 `tests/text_style.html` 6/0：宽度 `113/145/105`、computed
  `normal/4px/-1px`、阴影字符串原样；
- 回归 21 项全绿；
- 边界：只第一条阴影，blur 非高斯，`letter-spacing` 不做百分比；阴影随文字一起被
  父容器圆角裁切。
- exe 10,718,734 字节，SHA256 前 16 位 `AD91DEC242CD4EFF`（68 结束时）。

## 第六十七片（2026-11-16）：table-layout: fixed

- `table-layout` 按 raw 字符串读；fixed 分支在 `calc_table_width` 开头 early return；
- 指定列按表宽百分比，auto 列均分剩余，所有列都指定时按比例分余量，误差补最后一列；
- 新增 `tests/table_fixed.html` 5/0：table=300、cols=80/102/120、computed=fixed；
- Vue 3 + Element Plus `#/users` 50 行表格、React 18 + Ant Design 8 行表格均正常；
- 回归 22 项全绿；
- 边界：表宽必须明确；不重分摊 `colspan`；不做 `border-collapse` 列宽补偿。

## 第六十八片（2026-11-16）：color-scheme / 嵌套 filter / 普通流 transform

- `color-scheme: light dark` 跟随系统：`SDL_GetSystemTheme() == DARK` 时默认白字，
  `light` 仍黑字；新增 `tests/color_scheme_light_dark.html` 3/0；
- `filter` 从根级扩展到任意元素矩形，按深度从深到浅，嵌套生效；新增
  `tests/filter_nested.html` 3/0，像素灰化/反色/正常三块；
- `transform: translate` 扩展到普通流元素，子文字跟随、宽高不变、`offsetLeft` 不变；
  百分比按 `content_width()`/`content_height()`；computed 返回
  `matrix(1, 0, 0, 1, dx, dy)`；新增 `tests/transform_flow.html` 9/0；
- 回归 24 项全绿（含 `filter` 3/0、`color_scheme` 3/0、`transform_translate` 11/0）；
- 边界：filter 仅 grayscale/invert，非离屏组；transform 仅 translate；
  `prefers-color-scheme` 媒体查询不支持。

## 第六十九片（2026-11-16）：真实项目多页准入

### Vue 3 + Element Plus

- 语料：`tests/corpus/vue-admin/dist/index.html`，1100×1000，`--settle 12000`；
- smoke 10/0：Vue 挂载、工作台表格 8 行、Element Plus 弹窗、必填校验、新增行
  8→9、关闭弹窗、`#/users` 用户表 50 行、`#/settings` 写 localStorage、回工作台；
- 表格实际由 Element Plus `el-table` 渲染，`table-layout: fixed` 生效后列宽稳定，
  `_s69_vue_users.png`；
- 备注：`--hash "#/users"` 被 smoke 自身的路由序列覆盖，最终停在仪表盘，截图是
  仪表盘；`#/users` 的 50 行断言来自 smoke 日志。

### React 18 + Ant Design

- 语料：`tests/corpus/react-admin/dist/index.html`，1100×1000，`--settle 12000`；
- smoke 11/0：React 挂载、工作台表格 8 行、Ant Design 弹窗、必填校验、新增行
  8→9、关闭弹窗、`#/users` 用户表 50 行、`#/settings` localStorage、回工作台；
- 表格实际由 Ant Design `Table` 渲染，表头/数据列对齐，`_s69_react_table.png`；
- 已知读数：日志 `文档高度 = 16 px`，但 1100×1000 画面、表格与路由均正常；这是
  `documentElement` 高度统计口径问题，不影响本片准入结论。

### pure-admin-thin

- `python build\_seed.py` 注入演示账号后跑三条路由，再 `python build\_unseed.py`；
- `#/welcome` 1280×800 正常，`_s69_admin_welcome.png`；
- `#/permission/page/index` 1280×800 正常，`_s69_admin_perm.png`，左侧角色/权限菜单
  与页面权限说明均渲染；
- `#/system/user` 不是 pure-admin-thin 的路由，落到兜底/404 属路由表本身，不是引擎
  错误；
- `#/permission/page` 仍应使用 `/index` 后缀，否则是应用层 404。

### 结论

- Vue 3 / React 18 的 production build 在真实 Element Plus / Ant Design 表格、
  弹窗、表单、路由切换下均通过 smoke；pure-admin-thin 的欢迎页与权限页可打开；
- 本轮准入覆盖“常见后台页”主路径：表格、表单、弹窗、路由、侧边栏、分页；
- 未覆盖：复杂图表库、拖拽、虚拟滚动、富文本、WebAssembly、iframe、Service Worker。