function (g) {
  if (!g.NodeList || !g.Element || typeof Proxy !== 'function') return;
  var readers = new WeakMap(), lists = new WeakMap(), proto = g.NodeList.prototype;
  function read(list) {
    var fn = readers.get(list);
    if (!fn) throw new g.TypeError('Illegal invocation');
    return fn();
  }
  function indexKey(key) {
    if (typeof key !== 'string' || !/^(0|[1-9][0-9]*)$/.test(key)) return -1;
    var n = Number(key);
    return n < 4294967295 ? n : -1;
  }
  function iterator(list, kind) {
    var i = 0;
    return {
      next: function () {
        var values = read(list);
        if (i >= values.length) return { value: undefined, done: true };
        var n = i++;
        return { value: kind === 'keys' ? n : kind === 'entries' ? [n, values[n]] : values[n], done: false };
      },
      [Symbol.iterator]: function () { return this; }
    };
  }
  function define(name, value) {
    if (!Object.prototype.hasOwnProperty.call(proto, name))
      Object.defineProperty(proto, name, { value: value, writable: true, enumerable: true, configurable: true });
  }
  if (!Object.prototype.hasOwnProperty.call(proto, 'length')) {
    var lengthGetter = function () { return read(this).length; };
    Object.defineProperty(lengthGetter, 'name', { value: 'get length', configurable: true });
    Object.defineProperty(proto, 'length', {
      get: lengthGetter, enumerable: true, configurable: true
    });
  }
  define('item', function item(index) {
    var values = read(this);
    if (!arguments.length) throw new g.TypeError('not enough arguments');
    var n = Number(index) >>> 0;
    return n < values.length ? values[n] : null;
  });
  define('keys', function keys() { read(this); return iterator(this, 'keys'); });
  define('values', function values() { read(this); return iterator(this, 'values'); });
  define('entries', function entries() { read(this); return iterator(this, 'entries'); });
  var forEach = function forEach(callback, thisArg) {
    var values = read(this);
    if (typeof callback !== 'function') throw new g.TypeError('callback is not callable');
    for (var i = 0, len = values.length; i < len; i++) {
      values = read(this);
      if (i < values.length) callback.call(thisArg, values[i], i, this);
    }
  };
  Object.defineProperty(forEach, 'length', { value: 1, configurable: true });
  define('forEach', forEach);
  if (!Object.prototype.hasOwnProperty.call(proto, Symbol.iterator))
    Object.defineProperty(proto, Symbol.iterator, { value: proto.values, writable: true, configurable: true });

  function elements(root) {
    if (!root) return [];
    var out = [], all = root.querySelectorAll ? root.querySelectorAll('*') : [];
    if (root.nodeType === 1) out.push(root);
    for (var i = 0; i < all.length; i++) out.push(all[i]);
    return out;
  }
  function labelable(el) {
    if (!el || el.nodeType !== 1 || el.namespaceURI !== 'http://www.w3.org/1999/xhtml') return false;
    var tag = String(el.localName).toLowerCase();
    return tag === 'button' || tag === 'meter' || tag === 'output' || tag === 'progress' ||
      tag === 'select' || tag === 'textarea' ||
      (tag === 'input' && String(el.getAttribute('type') || '').toLowerCase() !== 'hidden');
  }
  function control(label, byId) {
    var id = label.getAttribute('for'), i, el;
    if (id !== null) {
      if (!id) return null;
      el = byId[id];
      return labelable(el) ? el : null;
    }
    var children = label.querySelectorAll('*');
    for (i = 0; i < children.length; i++) if (labelable(children[i])) return children[i];
    return null;
  }
  function labelsFor(el) {
    var all = elements(el.getRootNode()), out = [], byId = Object.create(null);
    for (var j = 0; j < all.length; j++) {
      var id = all[j].getAttribute('id');
      if (id && !Object.prototype.hasOwnProperty.call(byId, id)) byId[id] = all[j];
    }
    for (var i = 0; i < all.length; i++) {
      var label = all[i];
      if (label.namespaceURI === 'http://www.w3.org/1999/xhtml' &&
          String(label.localName).toLowerCase() === 'label' && control(label, byId) === el)
        out.push(label);
    }
    return out;
  }
  function listFor(el) {
    var old = lists.get(el);
    if (old) return old;
    var target = Object.create(proto), reader = function () { return labelsFor(el); };
    var list = new Proxy(target, {
      get: function (target, key, receiver) {
        var i = indexKey(key);
        if (i >= 0) return reader()[i];
        return Reflect.get(target, key, receiver);
      },
      has: function (target, key) {
        var i = indexKey(key);
        return i >= 0 ? i < reader().length : Reflect.has(target, key);
      },
      set: function (target, key, value, receiver) {
        return indexKey(key) >= 0 ? false : Reflect.set(target, key, value, receiver);
      },
      defineProperty: function (target, key, desc) {
        return indexKey(key) >= 0 ? false : Reflect.defineProperty(target, key, desc);
      },
      deleteProperty: function (target, key) {
        var i = indexKey(key);
        return i >= 0 ? i >= reader().length : Reflect.deleteProperty(target, key);
      },
      preventExtensions: function () { return false; },
      ownKeys: function (target) {
        var values = reader(), keys = [];
        for (var i = 0; i < values.length; i++) keys.push(String(i));
        return keys.concat(Reflect.ownKeys(target));
      },
      getOwnPropertyDescriptor: function (target, key) {
        var i = indexKey(key), values;
        if (i < 0) return Reflect.getOwnPropertyDescriptor(target, key);
        values = reader();
        return i < values.length ? { value: values[i], writable: false, enumerable: true, configurable: true } : undefined;
      }
    });
    readers.set(list, reader);
    lists.set(el, list);
    return list;
  }
  ['HTMLInputElement', 'HTMLButtonElement', 'HTMLSelectElement', 'HTMLTextAreaElement',
   'HTMLOutputElement', 'HTMLProgressElement', 'HTMLMeterElement'].forEach(function (name) {
    var ctor = g[name];
    if (!ctor || !ctor.prototype) return;
    var getter = function () {
      if (!(this instanceof ctor)) throw new g.TypeError('Illegal invocation');
      if (name === 'HTMLInputElement' && !labelable(this)) return null;
      return listFor(this);
    };
    Object.defineProperty(getter, 'name', { value: 'get labels', configurable: true });
    Object.defineProperty(ctor.prototype, 'labels', {
      get: getter, enumerable: true, configurable: true
    });
  });
}
