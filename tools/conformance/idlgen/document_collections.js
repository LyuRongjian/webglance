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
  function isTag(el, name) {
    return el && el.nodeType === 1 && el.namespaceURI === htmlNS && el.localName === name;
  }
  function tableRows(table) {
    var heads = [], bodies = [], feet = [], children = table.childNodes;
    for (var i = 0; i < children.length; i++) {
      var child = children[i], group;
      if (isTag(child, 'thead')) group = heads;
      else if (isTag(child, 'tfoot')) group = feet;
      else if (isTag(child, 'tbody')) group = bodies;
      else if (isTag(child, 'tr')) { bodies.push(child); continue; }
      else continue;
      var rows = child.childNodes;
      for (var j = 0; j < rows.length; j++)
        if (isTag(rows[j], 'tr')) group.push(rows[j]);
    }
    return heads.concat(bodies, feet);
  }
  function install(ctorName, name, predicate, collect) {
    var ctor = g[ctorName];
    if (!ctor || !ctor.prototype) return;
    var collections = new WeakMap();
    var getter = function () {
      'use strict';
      if (!(this instanceof ctor)) throw new g.TypeError('Illegal invocation');
      var value = collections.get(this), root = this;
      if (!value) {
        value = make(root, function (el) { return predicate(el, root); }, collect);
        collections.set(root, value);
      }
      return value;
    };
    Object.defineProperty(getter, 'name', { value: 'get ' + name, configurable: true });
    Object.defineProperty(ctor.prototype, name, { get: getter, enumerable: true, configurable: true });
  }
  install('HTMLMapElement', 'areas', function (el) { return isTag(el, 'area'); });
  install('HTMLDataListElement', 'options', function (el) { return isTag(el, 'option'); });
  install('HTMLTableElement', 'tBodies', function (el, root) {
    return el.parentNode === root && isTag(el, 'tbody');
  });
  install('HTMLTableElement', 'rows', function () { return true; }, tableRows);
  install('HTMLTableSectionElement', 'rows', function (el, root) {
    return el.parentNode === root && isTag(el, 'tr');
  });
  install('HTMLTableRowElement', 'cells', function (el, root) {
    return el.parentNode === root && (isTag(el, 'td') || isTag(el, 'th'));
  });
  delete g.__wgMakeFilteredHTMLCollection;
}
