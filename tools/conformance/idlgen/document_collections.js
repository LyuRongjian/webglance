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
  var markHTMLDDA = g.__wgMarkHTMLDDA;
  delete g.__wgMarkHTMLDDA;
  if (typeof markHTMLDDA === 'function' && g.HTMLAllCollection) {
    var allProto = g.HTMLAllCollection.prototype, allCache = new WeakMap(), allStates = new WeakMap();
    var namedTags = ['a', 'button', 'form', 'iframe', 'img', 'input', 'map', 'meta',
                     'object', 'select', 'textarea'];
    function state(value) {
      var result = allStates.get(value);
      if (!result) throw new g.TypeError('Illegal invocation');
      return result;
    }
    function indexName(name) {
      return /^(0|[1-9][0-9]*)$/.test(name) && Number(name) < 4294967295;
    }
    function namedMatch(el, name) {
      if (el.id && String(el.id) === name) return true;
      return el.namespaceURI === htmlNS && namedTags.indexOf(el.localName) >= 0 &&
             el.getAttribute('name') === name;
    }
    function namedResult(doc, name) {
      if (!name) return null;
      var values = make(doc, function (el) { return namedMatch(el, name); });
      if (values.length === 0) return null;
      return values.length === 1 ? values[0] : values;
    }
    function toName(value) {
      if (typeof value === 'symbol') throw new g.TypeError('invalid name');
      return String(value);
    }
    function item(doc, value) {
      if (value === undefined) return null;
      var name = toName(value);
      if (indexName(name)) {
        var result = make(doc, function () { return true; })[Number(name)];
        return result === undefined ? null : result;
      }
      return namedResult(doc, name);
    }
    var allLength = function () { return state(this).elements.length; };
    var allItem = function () { return item(state(this).doc, arguments[0]); };
    var allNamedItem = function (name) {
      var doc = state(this).doc;
      if (!arguments.length) throw new g.TypeError('name required');
      return namedResult(doc, toName(name));
    };
    Object.defineProperty(allLength, 'name', { value: 'get length', configurable: true });
    Object.defineProperty(allItem, 'name', { value: 'item', configurable: true });
    Object.defineProperty(allNamedItem, 'name', { value: 'namedItem', configurable: true });
    Object.defineProperty(allProto, 'length', {
      get: allLength, enumerable: true, configurable: true
    });
    Object.defineProperty(allProto, 'item', {
      value: allItem, writable: true, enumerable: true, configurable: true
    });
    Object.defineProperty(allProto, 'namedItem', {
      value: allNamedItem, writable: true, enumerable: true, configurable: true
    });
    function createAll(doc) {
      var elements = make(doc, function () { return true; });
      var target = (...args) => item(doc, args[0]);
      delete target.length;
      delete target.name;
      Object.setPrototypeOf(target, allProto);
      var proxy = new Proxy(target, {
        get: function (t, key, receiver) {
          if (typeof key === 'string') {
            if (indexName(key)) return elements[Number(key)];
            if (!(key in t)) {
              var value = namedResult(doc, key);
              if (value !== null) return value;
            }
          }
          return Reflect.get(t, key, receiver);
        },
        has: function (t, key) {
          if (typeof key === 'string') {
            if (indexName(key)) return Number(key) < elements.length;
            if (!(key in t) && namedResult(doc, key) !== null) return true;
          }
          return key in t;
        },
        ownKeys: function (t) {
          var keys = [], seen = Object.create(null);
          for (var i = 0; i < elements.length; i++) keys.push(String(i));
          Reflect.ownKeys(t).forEach(function (key) { if (keys.indexOf(key) < 0) keys.push(key); });
          for (var j = 0; j < elements.length; j++) {
            var el = elements[j], names = [el.id];
            if (el.namespaceURI === htmlNS && namedTags.indexOf(el.localName) >= 0)
              names.push(el.getAttribute('name'));
            names.forEach(function (name) {
              if (name && !indexName(String(name)) && !seen[name]) {
                seen[name] = true;
                if (keys.indexOf(String(name)) < 0) keys.push(String(name));
              }
            });
          }
          return keys;
        },
        getOwnPropertyDescriptor: function (t, key) {
          if (typeof key === 'string') {
            if (indexName(key) && Number(key) < elements.length)
              return { value: elements[Number(key)], writable: true, enumerable: true, configurable: true };
            if (!indexName(key) && !(key in t)) {
              var value = namedResult(doc, key);
              if (value !== null)
                return { value: value, writable: true, enumerable: false, configurable: true };
            }
          }
          return Object.getOwnPropertyDescriptor(t, key);
        },
        set: function (t, key, value, receiver) {
          if (typeof key === 'string' && indexName(key)) return false;
          return Reflect.set(t, key, value, receiver);
        }
      });
      allStates.set(proxy, { doc: doc, elements: elements });
      return markHTMLDDA(proxy);
    }
    delete g.document.all;
    var allGetter = function () {
        'use strict';
        if (!this || this.nodeType !== 9 || !Object.prototype.isPrototypeOf.call(proto, this))
          throw new g.TypeError('Illegal invocation');
        if (!allCache.has(this)) allCache.set(this, createAll(this));
        return allCache.get(this);
    };
    Object.defineProperty(allGetter, 'name', { value: 'get all', configurable: true });
    Object.defineProperty(proto, 'all', { get: allGetter, enumerable: true, configurable: true });
  }
  delete g.__wgMakeFilteredHTMLCollection;
}
