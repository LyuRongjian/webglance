const assert = require('assert');
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const root = path.resolve(__dirname, '../..');
const header = fs.readFileSync(path.join(root, 'src/js/idl_layer_generated.h'), 'utf8');
const script = header.split('R"IDLJS(\n')[1].split(')IDLJS";')[0];
const context = vm.createContext({});
vm.runInContext(`
  var window = { TypeError: TypeError, onload: function existing() {} };
  window.window = window;
  window.document = {
    createElement: function (name) { return {nodeType: 1, localName: name}; },
    querySelectorAll: function () { return []; }
  };
`, context);
vm.runInContext(script.replace('})(globalThis);', '})(window);'), context);
vm.runInContext(`
  var desc = Object.getOwnPropertyDescriptor(window, "onload");
  if (!desc || typeof desc.get !== "function" || typeof desc.set !== "function" ||
      !desc.enumerable || !desc.configurable || window.onload.name !== "existing")
    throw new Error("onload descriptor or existing handler");
  var fn = function () {};
  window.onload = fn;
  var get = desc.get;
  if (window.onload !== fn || get() !== fn) throw new Error("handler assignment");
  window.onload = {};
  if (window.onload !== null) throw new Error("non-callable handler");
  try { desc.set.call({}, fn); throw new Error("invalid receiver accepted"); }
  catch (e) { if (!(e instanceof TypeError)) throw e; }
  ["onresize", "onerror", "onbeforeunload"].forEach(function (name) {
    var d = Object.getOwnPropertyDescriptor(window, name);
    if (!d || typeof d.get !== "function" || typeof d.set !== "function")
      throw new Error(name + " is not an accessor");
    window[name] = fn;
    if (window[name] !== fn) throw new Error(name + " assignment");
    window[name] = null;
    if (window[name] !== null) throw new Error(name + " clearing");
  });
`, context);
assert.strictEqual(context.window.onload, null);
console.log('Window IDL handler regression passed');
