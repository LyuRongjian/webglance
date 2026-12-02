const assert = require('assert');
const fs = require('fs');
const path = require('path');
const vm = require('vm');
const root = path.resolve(__dirname, '../..');
const fakeDom = fs.readFileSync(path.join(root, 'tools/conformance/test_idl_labels.js'), 'utf8');
const setup = fakeDom.split('vm.runInContext(`')[1].split('`, context);')[0];
const cpp = fs.readFileSync(path.join(root, 'src/js/js_dom.cpp'), 'utf8').replace(/\r\n/g, '\n');
const start = cpp.indexOf("  (function () {\n    if (typeof g.HTMLCollection !== 'function' || !g.document) return;");
const end = cpp.indexOf('  })();', start);
assert(start >= 0 && end > start);
const helper = cpp.slice(start, end + '  })();'.length);
const header = fs.readFileSync(path.join(root, 'src/js/idl_layer_generated.h'), 'utf8');
const layer = header.split('R"IDLJS(\n')[1].split(')IDLJS";')[0];
const html = fs.readFileSync(path.join(root, 'tests/document_collections.html'), 'utf8');
const test = html.match(/<script>([\s\S]*)<\/script>/)[1];
const context = vm.createContext({});
vm.runInContext(setup, context);
vm.runInContext(`
  Object.defineProperty(Element.prototype, 'childNodes', {get: function () { return this._children; }});
  Element.prototype.hasAttribute = function (name) { return this.getAttribute(name) !== null; };
  Element.prototype.removeAttribute = function (name) { delete this._attributes[name]; };
  function HTMLCollection() {}
  Object.defineProperty(HTMLCollection, Symbol.hasInstance, {
    value: function (o) { return !!(o && o.__wgHTMLCollection); }
  });
  function Document() { this.nodeType = 9; this._children = []; }
  var __wgMarkHTMLDDA = function (value) { return value; };
  Object.defineProperty(Document.prototype, 'childNodes', {get: function () { return this._children; }});
  Object.setPrototypeOf(document, Document.prototype);
  document.implementation = {
    createHTMLDocument: function () {
      var d = new Document();
      Object.defineProperty(d, 'body', {value: document.createElement('body'), writable: true});
      d.body.parentNode = d; d._children.push(d.body);
      d.createElement = function (name) { return document.createElement(name); };
      return d;
    }
  };
`, context);
vm.runInContext('(function(g){' + helper + '})(globalThis);', context);
vm.runInContext(layer, context);
vm.runInContext(test, context);
assert.strictEqual(context.result.textContent, 'DOCUMENT_COLLECTIONS_OK');
const allHtml = fs.readFileSync(path.join(root, 'tests/document_all.html'), 'utf8');
const allTest = allHtml.match(/<script>([\s\S]*?)<\/script>/)[1];
vm.runInContext(allTest, context);
assert.strictEqual(context.result.textContent, 'DOCUMENT_ALL_COLLECTION_OK');
vm.runInContext(`
  var meta = new Element('meta');
  meta.setAttribute('content', 'initial');
  __wgWireHTMLInterface(meta, 'meta');
  if (meta.content !== 'initial') throw new Error('parsed meta content');
  meta.content = 'changed';
  if (meta.getAttribute('content') !== 'changed') throw new Error('meta content setter');
  meta.removeAttribute('content');
  if (meta.content !== '') throw new Error('missing meta content');
  var getter = Object.getOwnPropertyDescriptor(HTMLMetaElement.prototype, 'content').get;
  try { getter.call({}); throw new Error('invalid receiver accepted'); }
  catch (e) { if (!(e instanceof TypeError)) throw e; }
`, context);
console.log('Document collection regression passed with mock DOM');
