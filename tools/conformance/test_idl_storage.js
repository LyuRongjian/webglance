const assert = require('assert');
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const root = path.resolve(__dirname, '../..');
const header = fs.readFileSync(path.join(root, 'src/js/idl_layer_generated.h'), 'utf8');
const script = header.split('R"IDLJS(\n')[1].split(')IDLJS";')[0];
const html = fs.readFileSync(path.join(root, 'tests/storage_idl.html'), 'utf8');
const test = html.match(/<script>([\s\S]*)<\/script>/)[1];
const context = vm.createContext({});
vm.runInContext(`
  var window = { TypeError: TypeError };
  window.window = window;
  var result = { textContent: "running" };
  window.document = {
    createElement: function (name) { return {nodeType: 1, localName: name}; },
    getElementById: function () { return result; },
    querySelectorAll: function () { return []; }
  };
  function makeStorage() {
    var data = new Map();
    return {
      key: function (index) { return Array.from(data.keys())[index] || null; },
      getItem: function (key) { key = String(key); return data.has(key) ? data.get(key) : null; },
      setItem: function (key, value) { data.set(String(key), String(value)); },
      removeItem: function (key) { data.delete(String(key)); },
      clear: function () { data.clear(); },
      count: function () { return data.size; }
    };
  }
  window.localStorage = makeStorage();
  window.sessionStorage = makeStorage();
  window.__wgStorageLength = function () {
    if (this !== window.localStorage && this !== window.sessionStorage) throw new TypeError("Illegal invocation");
    return this.count();
  };
`, context);
vm.runInContext(script.replace('})(globalThis);', '})(window);'), context);
vm.runInContext(`
  var document = window.document, Storage = window.Storage;
  var localStorage = window.localStorage, sessionStorage = window.sessionStorage;
`, context);
vm.runInContext(test, context);
assert.strictEqual(context.result.textContent, 'STORAGE_IDL_OK');
console.log('Storage IDL bridge regression passed');
