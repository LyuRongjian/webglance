function (g) {
  var make = g.__wgMakeFilteredHTMLCollection;
  if (!g.Document || !g.Document.prototype || typeof make !== 'function') return;
  var proto = g.Document.prototype, cache = new WeakMap();
  var names = ['images', 'embeds', 'plugins', 'links', 'forms', 'scripts', 'anchors', 'applets'];
  var htmlNS = 'http://www.w3.org/1999/xhtml';
  function matches(el, name) {
    if (el.namespaceURI !== htmlNS) return false;
    var tag = String(el.localName);
    if (name === 'images') return tag === 'img';
    if (name === 'embeds') return tag === 'embed';
    if (name === 'links') return (tag === 'a' || tag === 'area') && el.hasAttribute('href');
    if (name === 'forms') return tag === 'form';
    if (name === 'scripts') return tag === 'script';
    if (name === 'anchors') return tag === 'a' && el.hasAttribute('name');
    return false;
  }
  names.forEach(function (name) {
    var old = Object.getOwnPropertyDescriptor(proto, name);
    var getter = function () {
      'use strict';
      if (!this || this.nodeType !== 9 || !Object.prototype.isPrototypeOf.call(proto, this))
        throw new g.TypeError('Illegal invocation');
      if (this.__frameId && old && old.get) return old.get.call(this);
      var doc = this, key = name === 'plugins' ? 'embeds' : name;
      var entries = cache.get(doc);
      if (!entries) { entries = Object.create(null); cache.set(doc, entries); }
      if (!entries[key]) entries[key] = make(doc, function (el) { return matches(el, key); });
      return entries[key];
    };
    Object.defineProperty(getter, 'name', { value: 'get ' + name, configurable: true });
    Object.defineProperty(proto, name, { get: getter, enumerable: true, configurable: true });
  });
  delete g.__wgMakeFilteredHTMLCollection;
}
