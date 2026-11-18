# 基准页

## `jit_page_load.html`

页面加载 A/B 基准：head 里记 `window.__benchT0`，页面内跑 60 次 `benchSum(100000)`（共 6M 次数值循环），再动态建 600 行表格并强制读一次布局，最后把 `page-load-ms` / `js-ms` / `sum` / `rows` 写进标题和 `#out`。

同一二进制，只切换 JS JIT：

```powershell
pwsh -NoProfile -ExecutionPolicy Bypass -File .\tools\bench_jit_page.ps1 -Runs 5
```

本机 5 次中位数：JIT 关闭 `page-load-ms=138`、`js-ms=126`；默认开启 `page-load-ms=48`、`js-ms=38`。两种模式 `sum=299997299997`、`rows=600` 一致。

注意：上表取页内 `Date.now()` 计时；`ProcessMs` 含自检固定泵事件，不代表真实首屏时间。一次 `webglance.exe --html benchmarks\jit_page_load.html --dump ...` 离屏整链路墙钟为 JIT 关 414 ms、默认 326 ms（含字体加载和 PNG 导出，单次样本）。
