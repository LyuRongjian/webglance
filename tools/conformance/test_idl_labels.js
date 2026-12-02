const assert = require('assert');
const fs = require('fs');
const path = require('path');
const vm = require('vm');
const root = path.resolve(__dirname, '../..');
const html = fs.readFileSync(path.join(root, 'tests/labels_live.html'), 'utf8');
const test = html.match(/<script>([\s\S]*)<\/script>/)[1];
const header = fs.readFileSync(path.join(root, 'src/js/idl_layer_generated.h'), 'utf8');
const source = header.split('R"IDLJS(\n')[1].split(')IDLJS";')[0];
const context = vm.createContext({});
vm.runInContext(`
  var window = globalThis;
  var localStorage = null, sessionStorage = null;
  function NodeList() {}
  function Element(name) {
    Object.defineProperties(this, {
      nodeType: {value: 1, writable: true}, localName: {value: name, writable: true},
      namespaceURI: {value: 'http://www.w3.org/1999/xhtml', writable: true},
      parentNode: {value: null, writable: true}
    });
    this._children = []; this._attributes = {};
  }
  Element.prototype.getAttribute = function (name) {
    return Object.prototype.hasOwnProperty.call(this._attributes, name) ? this._attributes[name] : null;
  };
  Element.prototype.setAttribute = function (name, value) { this._attributes[name] = String(value); };
  Element.prototype.getRootNode = function () {
    var node = this; while (node.parentNode) node = node.parentNode; return node;
  };
  Element.prototype.appendChild = function (child) {
    if (child.parentNode) child.parentNode.removeChild(child);
    this._children.push(child); child.parentNode = this; return child;
  };
  Element.prototype.insertBefore = function (child, ref) {
    if (child.parentNode) child.parentNode.removeChild(child);
    this._children.splice(this._children.indexOf(ref), 0, child); child.parentNode = this; return child;
  };
  Element.prototype.removeChild = function (child) {
    this._children.splice(this._children.indexOf(child), 1); child.parentNode = null; return child;
  };
  Element.prototype.querySelectorAll = function () {
    var out = [];
    function walk(node) { node._children.forEach(function (child) { out.push(child); walk(child); }); }
    walk(this); return out;
  };
  function HTMLElement(name) { Element.call(this, name); }
  HTMLElement.prototype = Object.create(Element.prototype);
  ['id', 'type'].forEach(function (name) {
    Object.defineProperty(Element.prototype, name, {
      get: function () { return this.getAttribute(name) || ''; },
      set: function (v) { this.setAttribute(name, v); }
    });
  });
  function makeCtor() { var c = function (name) { Element.call(this, name); }; c.prototype = Object.create(Element.prototype); return c; }
  var HTMLInputElement = makeCtor(), HTMLButtonElement = makeCtor(), HTMLSelectElement = makeCtor();
  var HTMLTextAreaElement = makeCtor(), HTMLOutputElement = makeCtor(), HTMLProgressElement = makeCtor(), HTMLMeterElement = makeCtor();
  var ctors = {input: HTMLInputElement, button: HTMLButtonElement, select: HTMLSelectElement,
    textarea: HTMLTextAreaElement, output: HTMLOutputElement, progress: HTMLProgressElement, meter: HTMLMeterElement};
  var result = {textContent: 'running'};
  var document = {
    nodeType: 9, parentNode: null, _children: [],
    createElement: function (name) { var c = ctors[name] || Element; return new c(name); },
    getElementById: function () { return result; },
    querySelectorAll: Element.prototype.querySelectorAll
  };
  document.body = new Element('body'); document.body.parentNode = document; document._children.push(document.body);
`, context);
vm.runInContext(source, context);
vm.runInContext(test, context);
assert.strictEqual(context.result.textContent, 'LABELS_LIVE_OK');
console.log('Live label association regression passed with mock DOM');
