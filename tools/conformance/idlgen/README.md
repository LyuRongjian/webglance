# WPT IDL layer generator

生成 `src/js/idl_layer_generated.h`，供 `src/js/js_dom.cpp` 的 `install_idl_layer()` 执行。

数据来源是冻结 WPT scope 的接口缓存：

- `build/_suites/wptcache/interfaces/html.idl`
- `build/_suites/wptcache/interfaces/dom.idl`
- `build/_suites/wptcache/interfaces/mathml-core.idl`
- `build/_suites/wptcache/interfaces/SVG.idl`

先确保 `npm install` 安装了 `webidl2@24.5.0`，再在仓库根目录执行：

```powershell
cd tools/conformance/idlgen
npm install
node gen.js
node gen_layer.js
```

`gen.js` 解析上述 IDL 文件，合并 `interface mixin` 与 `includes`，写出 `idl.json`；
`gen_layer.js` 把 `idl.json` 压成 `src/js/idl_layer_generated.h` 的 `kIdlLayerJS`，
将 WebIDL2 的数值常量节点转换为 JavaScript 数字，并拒绝不支持的常量格式。

生成的 JS 层负责：

- 构造器、`prototype`、`constructor`、`Symbol.toStringTag` 与全局接口属性；
- 元素标签到接口原型的映射；
- html.idl 来源接口的成员占位、参数个数检查和品牌检查；
- `Storage` 原型上的方法、接收者检查与原生存储长度桥接；
- 可关联表单控件的活 `labels` NodeList（实现位于 `labels.js`）；
- `popovertarget`、`commandfor` 的元素引用反射，复用 DOM 引用作用域逻辑；
- Document、map、datalist 和表格元素的实时 HTML 集合，以及 `document.all` 的实时集合和 HTMLDDA 桥接（实现位于 `document_collections.js`）；
- `Window` 全局原型、`Document/Location/History/Navigator/CustomElementRegistry` 的原生实例桥接；
- iframe `contentDocument`、canvas 2D/WebGL 上下文的原型接线。

`idlharness` 的计数会随接口暴露增加；验收以全量 WPT 的 FAIL 绝对数和逐文件回归为准。
