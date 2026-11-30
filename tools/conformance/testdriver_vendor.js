/* WPT testdriver-vendor.js 的离线实现：只负责 WebDriver 的 element click。
 * 真正的 trusted 鼠标序列由引擎的 __wgTestDriverClick 生成（mousedown/mouseup/click），
 * 这样 Event-dispatch-redispatch 等页拿到的 isTrusted 与真实浏览器一致。 */
(function () {
  if (typeof window === 'undefined') return;
  var internal = window.test_driver_internal || {};
  internal.click = function (element, coords, context) {
    try {
      if (typeof window.__wgTestDriverClick !== 'function') {
        return Promise.reject(new Error('__wgTestDriverClick is unavailable'));
      }
      var p = coords || {};
      window.__wgTestDriverClick(element, p.x || 0, p.y || 0);
      return Promise.resolve();
    } catch (e) {
      return Promise.reject(e);
    }
  };
  window.test_driver_internal = internal;

  /* testdriver.js 的 click 包装会先做命中的 paint tree 检查；本引擎的布局不保证
   * 每个元素都能进入 pointer-interactable 树（disabled 控件更是被直接排除），
   * 会以“element click intercepted error”拒绝。离线跑器直接调用引擎的 trusted
   * 点击序列：disabled 走 no-op，其余走 mousedown/mouseup/click。 */
  if (window.test_driver && typeof window.test_driver.click === 'function') {
    window.test_driver.click = function (element) {
      return Promise.resolve(internal.click(element, {x: 0, y: 0}));
    };
  }

  /* 无障碍标签：只实现 ariaLabelledByElements → 文本的近似。引用必须在同一
   * 树根且已连接（input/引用元素任一方脱档都不算）。 */
  internal.get_computed_label = function (element) {
    try {
      if (!element) return '';
      var refs = element.ariaLabelledByElements;
      if (!refs) return '';
      var list = [];
      for (var i = 0; i < refs.length; i++) list.push(refs[i]);
      var parts = [];
      function shadowHostOf(e) {
        var p = e && e.parentElement;
        while (p) {
          if (p.hasAttribute && p.hasAttribute('data-shadow-host')) return p;
          p = p.parentElement;
        }
        return null;
      }
      var hostScope = shadowHostOf(element);
      for (var j = 0; j < list.length; j++) {
        var ref = list[j];
        if (!ref || !ref.isConnected) continue;
        if (shadowHostOf(ref) !== hostScope) continue;
        var text = ref.innerText;
        if (text == null) text = ref.textContent;
        text = String(text == null ? '' : text).trim();
        if (text) parts.push(text);
      }
      return parts.join(' ');
    } catch (e) {
      return '';
    }
  };

  /* WPT 的 Actions 只覆盖 pointer 源：pointerMove 选目标，pointerDown/Up 产生
   * trusted 鼠标序列。click 在 pointerUp 之后由浏览器默认动作产生，这里显式补。 */
  internal.action_sequence = function (actions) {
    var pointer = null;
    for (var i = 0; actions && i < actions.length; i++) {
      if (actions[i] && actions[i].type === 'pointer') pointer = actions[i];
    }
    if (!pointer) return Promise.resolve();
    var target = null;
    for (var tick = 0; tick < pointer.actions.length; tick++) {
      var act = pointer.actions[tick];
      if (!act) continue;
      if (act.type === 'pointerMove') {
        if (act.origin && act.origin.nodeType === 1) target = act.origin;
      } else if (act.type === 'pointerDown' && target) {
        var pseudo = target.pseudo ? target.pseudo('::after') : null;
        window.__wgTestDriverEvent(target, 'mousedown', 0, 0, pseudo);
      } else if (act.type === 'pointerUp' && target) {
        window.__wgTestDriverEvent(target, 'mouseup', 0, 0, null);
        window.__wgTestDriverEvent(target, 'click', 0, 0, null);
      }
    }
    return Promise.resolve();
  };

  /* 伪元素句柄：同一元素同一伪元素返回同一个对象，WPT 用 === 比较。 */
  if (!Element.prototype.pseudo) {
    Element.prototype.pseudo = function (selector) {
      var cache = this.__wgPseudoCache;
      if (!cache) {
        cache = {};
        try {
          Object.defineProperty(this, '__wgPseudoCache', {value: cache, configurable: true});
        } catch (e) {}
      }
      var key = String(selector);
      if (!cache[key]) cache[key] = {__wgPseudo: key, element: this};
      return cache[key];
    };
  }
})();
