const assert = require('assert');
const fs = require('fs');
const path = require('path');
const vm = require('vm');
const root = path.resolve(__dirname, '../..');
const fakeDom = fs.readFileSync(path.join(root, 'tools/conformance/test_idl_labels.js'), 'utf8');
const setup = fakeDom.split('vm.runInContext(`')[1].split('`, context);')[0];
const cpp = fs.readFileSync(path.join(root, 'src/js/js_dom.cpp'), 'utf8');
const start = cpp.indexOf('    function refShadowHost(e) {');
const last = "    ariaRef('ariaOwnsElements', 'aria-owns', false);";
const end = cpp.indexOf(last, start);
assert(start >= 0 && end > start);
const helper = cpp.slice(start, end + last.length);
const header = fs.readFileSync(path.join(root, 'src/js/idl_layer_generated.h'), 'utf8');
const layer = header.split('R"IDLJS(\n')[1].split(')IDLJS";')[0];
const html = fs.readFileSync(path.join(root, 'tests/element_reference_reflection.html'), 'utf8');
const test = html.match(/<script>([\s\S]*)<\/script>/)[1];
const context = vm.createContext({});
vm.runInContext(setup, context);
vm.runInContext(`
  Element.prototype.hasAttribute = function (name) { return this.getAttribute(name) !== null; };
  Element.prototype.setAttribute = function (name, value) {
    name = String(name).toLowerCase(); this._attributes[name] = String(value);
    if (window.__wgInvalidateAriaRef) window.__wgInvalidateAriaRef(this, name, true);
  };
  Element.prototype.removeAttribute = function (name) {
    name = String(name).toLowerCase(); delete this._attributes[name];
    if (window.__wgInvalidateAriaRef) window.__wgInvalidateAriaRef(this, name, true);
  };
  Element.prototype.setAttributeNS = function (ns, name, value) {
    if (ns == null || ns === '') this.setAttribute(name, value);
    else this._attributes[ns + ':' + name] = String(value);
  };
  Element.prototype.removeAttributeNS = function (ns, name) {
    if (ns == null || ns === '') this.removeAttribute(name);
    else delete this._attributes[ns + ':' + name];
  };
  Element.prototype.getAttributeNode = function (name) {
    var el = this; if (!el.hasAttribute(name)) return null;
    return {get value() { return el.getAttribute(name); }, set value(v) { el.setAttribute(name, v); }};
  };
  Element.prototype.remove = function () { if (this.parentNode) this.parentNode.removeChild(this); };
  Object.defineProperty(Element.prototype, 'parentElement', {
    get: function () { return this.parentNode && this.parentNode.nodeType === 1 ? this.parentNode : null; }
  });
  Element.prototype.attachShadow = function () {
    var box = document.createElement('div'); box.setAttribute('data-shadow-host', this.localName);
    this.appendChild(box); return box;
  };
`, context);
vm.runInContext('(function(g){' + helper + '})(globalThis);', context);
vm.runInContext(layer, context);
vm.runInContext(test, context);
assert.strictEqual(context.result.textContent, 'ELEMENT_REFERENCE_OK');
vm.runInContext(`
  var owner = document.createElement('div'), target = document.createElement('span');
  document.body.appendChild(owner); document.body.appendChild(target); target.id = 'aria-target';
  owner.setAttribute('aria-activedescendant', 'aria-target');
  if (owner.ariaActiveDescendantElement !== target) throw new Error('ARIA content reference');
  owner.ariaControlsElements = [target];
  if (owner.ariaControlsElements[0] !== target ||
      owner.ariaControlsElements !== owner.ariaControlsElements) throw new Error('ARIA explicit list');
  owner.setAttribute('aria-controls', '');
  if (owner.ariaControlsElements.length !== 0) throw new Error('ARIA invalidation');
`, context);
console.log('Element reference reflection regression passed with mock DOM');
