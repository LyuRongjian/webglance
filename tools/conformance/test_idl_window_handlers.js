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
  window.DocumentFragment = function DocumentFragment() {};
  Object.defineProperty(window.DocumentFragment, Symbol.hasInstance, { value: function () { return false; } });
  window.ShadowRoot = function ShadowRoot() {};
  var shadowRoot = new window.ShadowRoot();
`, context);
vm.runInContext(script.replace('})(globalThis);', '})(window);'), context);
vm.runInContext(`
  if (Object.getPrototypeOf(window.HTMLVideoElement) !== window.HTMLMediaElement ||
      window.HTMLVideoElement.NETWORK_EMPTY !== window.HTMLMediaElement.NETWORK_EMPTY ||
      Object.getPrototypeOf(window.HTMLElement) !== window.Element ||
      Object.getPrototypeOf(window.Document) !== window.Node)
    throw new Error("interface constructor inheritance");
  if (!(shadowRoot instanceof window.ShadowRoot))
    throw new Error("inherited custom hasInstance changed subclass branding");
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

const source = fs.readFileSync(path.join(root, 'src/js/js_dom.cpp'), 'utf8').replace(/\r\n/g, '\n');
const eventContext = vm.createContext({});
vm.runInContext(`
  var g = {TypeError: TypeError, Event: function (type, options) { this.type = type; this.options = options; }};
  g.window = g;
  g.document = {createElement: function (name) { return {nodeType: 1, localName: name}; },
                querySelectorAll: function () { return []; }};
  function wgWebUsv(value) { return String(value); }
`, eventContext);
const errorStart = source.indexOf("    if (typeof g.ErrorEvent !== 'function') {");
const errorEnd = source.indexOf('\n  }\n\n    if (typeof g.CustomEvent', errorStart);
assert(errorStart >= 0 && errorEnd > errorStart);
vm.runInContext(source.slice(errorStart, errorEnd) + '\nvar ErrorEvent = g.ErrorEvent;', eventContext);
const storageStart = source.indexOf('function StorageEvent(type)');
const storageEnd = source.indexOf('StorageEvent.prototype =', storageStart);
assert(storageStart >= 0 && storageEnd > storageStart);
vm.runInContext(source.slice(storageStart, storageEnd), eventContext);
vm.runInContext('g.StorageEvent = StorageEvent;', eventContext);
vm.runInContext(script.replace('})(globalThis);', '})(g);'), eventContext);
vm.runInContext(`
  var options = {message: 'detail', key: 'key'};
  var error = new ErrorEvent('error', options), storage = new StorageEvent('storage', options);
  if (ErrorEvent.length !== 1 || StorageEvent.length !== 1 ||
      error.message !== 'detail' || error.options !== options ||
      storage.key !== 'key' || storage.options !== options)
    throw new Error('event constructor options were not forwarded');
`, eventContext);
console.log('Window IDL handler regression passed');
