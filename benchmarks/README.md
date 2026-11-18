# 基准页

## `jit_page_load.html`

页面加载 A/B 基准：head 里记 `window.__benchT0`，页面内跑 60 次 `benchSum(100000)`（共 6M 次数值循环），再动态建 600 行表格并强制读一次布局，最后把 `page-load-ms` / `js-ms` / `sum` / `rows` 写进标题和 `#out`。

同一二进制，只切换 JS JIT：

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File .\tools\bench_jit_page.ps1 -Runs 5
```

本机 5 次中位数：JIT 关闭 `page-load-ms=164`、`js-ms=123`；默认开启 `page-load-ms=81`、`js-ms=37`。两种模式 `sum=299997299997`、`rows=600` 一致。阶段 54 曾测到 137 → 48 ms；本轮机器负载更高，绝对值上升，但默认开仍快约 2 倍。

注意：上表取页内 `Date.now()` 计时；`ProcessMs` 含自检固定泵事件，不代表真实首屏时间。一次 `webglance.exe --html benchmarks\jit_page_load.html --dump ...` 离屏整链路墙钟为 JIT 关 414 ms、默认 326 ms（含字体加载和 PNG 导出，单次样本）。

## `jit_regex_selector_page.html`

正则 / 选择器 JIT 分别 A/B：1200 个平铺元素，120000 轮正则、300 轮 `.x` 全树查询、2000 轮 `#nN` 单点查询、2000 轮 `div` 标签查询。两侧都设 `WEBGLANCE_JIT_JS=0`，只切换 `WEBGLANCE_JIT`。

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File .\tools\bench_jit_regex_selector.ps1 -Runs 5
```

本机 5 次中位数：正则 3423 ms → 2359 ms（约 1.45x）；选择器 44 ms → 26 ms（约 1.69x）；`n=240000`、`m=364000` 一致。

## `jit_selector_chain_page.html`

阶段 55 选择器链 A/B：600 行 div（class 交替 `x/y`、id `n0`～`n599`、`data-k` 交替 1/0），每行两个 `span.item`；查询覆盖 `.x`、`#nN`、`div`、`div.x > span.item`、`div.x span.item`、`div.x + div`、`div.x ~ div`、`[data-k="1"]`、`div:not(.x)`、`div span:first-child`、`div.x, #n1`。两侧都设 `WEBGLANCE_JIT_JS=0`，只切换 `WEBGLANCE_JIT`。

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File .\tools\bench_jit_selector_chain.ps1 -Runs 5
```

本机 5 次中位数：选择器 91 ms → 24 ms（约 3.79x）；`n=0`、`m=421250` 一致。脚本同时输出总计时，总计时含页面固定开销，判断 JIT 收益应看 `SelectorMs`。

## `jit_regex_advanced_page.html`

阶段 54 正则 ASCII 子集扩展 A/B：444000 字节文本，scan / class（`\d` `\w` `\s`）/ i 三段各 20 轮，所有 pattern 都故意不命中，让扫描跑满全文。两侧都设 `WEBGLANCE_JIT_JS=0`，只切换 `WEBGLANCE_JIT`。

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File .\tools\bench_jit_regex_advanced.ps1 -Runs 5
```

本机 5 次中位数：scan 375 → 7 ms（53.6x）、class 686 → 61 ms（11.3x）、i 184 → 11 ms（16.7x），合计 1245 → 79 ms（15.8x）；`n=0 m=0 k=40 len=444000` 一致。scan 的收益主要来自字面量前缀预过滤。

## `jit_mixed_page.html`

非数值冷启动门控成本：页面生成 300 个字符串/对象小函数，各调用 8 轮，第 3 次会尝试一次数值编译后失败并标记，之后直接解释执行。默认开与 `WEBGLANCE_JIT_JS=0` 的 `mixed-ms` 都是 1–2 ms，`acc=22240` 一致，没有可测回退。

```powershell
$env:WEBGLANCE_JIT_JS='0'; .\build\webglance_embed_host.exe --selftest .\benchmarks\jit_mixed_page.html
Remove-Item Env:WEBGLANCE_JIT_JS
.\build\webglance_embed_host.exe --selftest .\benchmarks\jit_mixed_page.html
```
