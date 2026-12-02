/* WPT 结果上报（替换官方 testharnessreport.js）。
 * 逐条打一行，避免 console 环形缓冲对超长行截断：
 *   WPTT\t{"f":<url path>,"n":<name>,"s":<status>,"m":<message>}
 *   WPT_END\t{"f":...,"total":N,"pass":M}
 * status: 0 PASS / 1 FAIL / 2 TIMEOUT / 3 NOTRUN / 4 PRECONDITION
 */
(function () {
  var initialElements = null;
  if (typeof add_completion_callback !== 'function') {
    console.log('WPT_END\t{"error":"no testharness"}');
    return;
  }
  add_completion_callback(function (tests, harness_status) {
    var f = (typeof location !== 'undefined' ? location.pathname : '');
    var pass = 0;
    for (var i = 0; i < tests.length; i++) {
      var t = tests[i];
      if (t.status === 0) pass++;
      console.log('WPTT\t' + JSON.stringify({
        f: f, i: i, n: t.name.slice(0, 128), s: t.status, m: (t.message || '').slice(0, 120)
      }));
      if (t.status !== 0 && t.stack) {
        console.log('WPTS\t' + JSON.stringify({ f: f, i: i, stack: String(t.stack).slice(0, 240) }));
      }
    }
    console.log('WPT_END\t' + JSON.stringify({
      f: f, total: tests.length, pass: pass,
      hs: harness_status.status, hm: (harness_status.message || '').slice(0, 120)
    }));
    if ((pass !== tests.length || harness_status.status !== 0) &&
        typeof document !== 'undefined') {
      try {
        var nodes = document.querySelectorAll('*'), all = document.all;
        var dom = { f: f, initial: initialElements, queryCount: nodes.length, query: [], allCount: null, all: [] };
        for (var j = 0; j < nodes.length && j < 40; j++)
          dom.query.push(String(nodes[j].localName).slice(0, 12));
        if (all !== null && all !== undefined) {
          dom.allCount = all.length;
          for (var k = 0; k < dom.allCount && k < 40; k++)
            dom.all.push(String(all[k].localName).slice(0, 12));
        }
        console.log('WPT_DOM\t' + JSON.stringify(dom));
      } catch (e) {
        console.log('WPT_DOM_ERROR\t' + String(e).slice(0, 120));
      }
    }
  });
  if (typeof setup === 'function') {
    // Testharness defaults 10s file level timeout; 132 uses the single-action page for approximately 13.2s.
    // Lifting to 15s will still contain it before settle 20000 and will normally end by overtime.
    // testharness 默认 10s 文件级超时；132 用例的 single-activation 页需要约 13.2s。
    // 抬到 15s 仍能在 settle 20000 前收敛，挂死用例照常按超时结束。
    try { setup({ output: false, single_test: false, timeout: 4000, timeout_multiplier: 1.5 }); } catch (e) {}
  }
  if (typeof document !== 'undefined') {
    try {
      var initialNodes = document.querySelectorAll('*');
      initialElements = [];
      for (var i = 0; i < initialNodes.length && i < 40; i++)
        initialElements.push(String(initialNodes[i].localName).slice(0, 12));
    } catch (e) {
      console.log('WPT_DOM_ERROR\t' + String(e).slice(0, 120));
    }
  }
})();
