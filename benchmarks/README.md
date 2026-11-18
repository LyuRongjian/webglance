# 基准页

## `jit_page_load.html`

页面加载 A/B 基准：head 里记 `window.__benchT0`，页面内跑 60 次 `benchSum(100000)`（共 6M 次数值循环），再动态建 600 行表格并强制读一次布局，最后把 `page-load-ms` / `js-ms` / `sum` / `rows` 写进标题和 `#out`。

同一二进制，只切换 JS JIT：

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File .\tools\bench_jit_page.ps1 -Runs 5
```

本机 5 次中位数：JIT 关闭 `page-load-ms=138`、`js-ms=126`；默认开启 `page-load-ms=48`、`js-ms=38`。两种模式 `sum=299997299997`、`rows=600` 一致。

注意：上表取页内 `Date.now()` 计时；`ProcessMs` 含自检固定泵事件，不代表真实首屏时间。一次 `webglance.exe --html benchmarks\jit_page_load.html --dump ...` 离屏整链路墙钟为 JIT 关 414 ms、默认 326 ms（含字体加载和 PNG 导出，单次样本）。

## `jit_regex_selector_page.html`

正则 / 选择器 JIT 分别 A/B：1200 个平铺元素，120000 轮正则、300 轮 `.x` 全树查询、2000 轮 `#nN` 单点查询、2000 轮 `div` 标签查询。两侧都设 `WEBGLANCE_JIT_JS=0`，只切换 `WEBGLANCE_JIT`。

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File .\tools\bench_jit_regex_selector.ps1 -Runs 5
```

本机 10 次中位数：正则 3172 ms → 2220 ms（约 1.43x）；选择器 43 ms → 40 ms（约 1.08x）；`n=240000`、`m=364000` 一致。

## `jit_mixed_page.html`

非数值冷启动门控成本：页面生成 300 个字符串/对象小函数，各调用 8 轮，第 3 次会尝试一次数值编译后失败并标记，之后直接解释执行。默认开与 `WEBGLANCE_JIT_JS=0` 的 `mixed-ms` 都是 1–2 ms，`acc=22240` 一致，没有可测回退。

```powershell
$env:WEBGLANCE_JIT_JS='0'; .\build\webglance_embed_host.exe --selftest .\benchmarks\jit_mixed_page.html
Remove-Item Env:WEBGLANCE_JIT_JS
.\build\webglance_embed_host.exe --selftest .\benchmarks\jit_mixed_page.html
```
