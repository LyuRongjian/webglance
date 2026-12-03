const fs = require('fs');
const path = require('path');
const webidl2 = require('webidl2');

const idlDir = path.resolve(__dirname, '..', '..', '..', 'build', '_suites', 'wptcache', 'interfaces');
const out = { interfaces: {}, tags: {} };
const order = [];

function typeName(t) {
  if (!t) return 'any';
  if (typeof t === 'string') return t;
  if (t.union) return t.idlType.map(typeName).join(' or ');
  if (t.generic) {
    let inner = '';
    if (t.idlType) {
      if (Array.isArray(t.idlType)) inner = t.idlType.map(typeName).join(', ');
      else inner = typeName(t.idlType);
    }
    return t.generic + (inner ? '<' + inner + '>' : '');
  }
  const base = (t.idlType && typeof t.idlType === 'string') ? t.idlType : (t.type || 'any');
  return t.nullable ? base + '?' : base;
}

function requiredArgs(args) {
  if (!args) return 0;
  let n = 0;
  for (const a of args) {
    if (a.optional || (a.default !== null && a.default !== undefined) || a.variadic) continue;
    n++;
  }
  return n;
}

function addMembers(ent, def) {
  for (const m of def.members || []) {
    if (m.type === 'attribute') {
      ent.members.push({ kind: 'attribute', name: m.name, type: typeName(m.idlType),
                         readonly: !!m.readonly, static: m.special === 'static' });
    } else if (m.type === 'operation') {
      ent.members.push({ kind: 'operation', name: m.name, special: m.special || '',
                         required: requiredArgs(m.arguments) });
    } else if (m.type === 'const') {
      ent.members.push({ kind: 'const', name: m.name, value: m.value });
    } else if (m.type === 'constructor') {
      ent.members.push({ kind: 'constructor', name: 'constructor' });
    } else if (m.type === 'iterable') {
      ent.members.push({ kind: 'operation', name: m.name || 'entries', special: '',
                         required: 0 });
    }
  }
}

function addDef(def, source) {
  const name = def.name;
  if (!name || name === 'WindowProxy') return;
  let ent = out.interfaces[name];
  if (!ent) {
    ent = out.interfaces[name] = { name, parent: null, members: [], partial: def.type === 'partial interface', source: null };
    order.push(name);
  }
  if (def.type === 'interface' && !ent.source) ent.source = source;
  if (def.inheritance) ent.parent = typeof def.inheritance === 'string' ? def.inheritance : typeName(def.inheritance);
  addMembers(ent, def);
}

const mixins = {};
const includes = [];
for (const file of ['html.idl', 'dom.idl', 'mathml-core.idl', 'SVG.idl']) {
  const text = fs.readFileSync(path.join(idlDir, file), 'utf8');
  for (const def of webidl2.parse(text)) {
    if (def.type === 'interface' || def.type === 'partial interface') addDef(def, file);
    else if (def.type === 'interface mixin') {
      const ent = mixins[def.name] || (mixins[def.name] = { name: def.name, members: [] });
      addMembers(ent, def);
    } else if (def.type === 'includes') {
      includes.push({ target: def.target, includes: def.includes });
    }
  }
}
for (const inc of includes) {
  const target = out.interfaces[inc.target];
  const mixin = mixins[inc.includes];
  if (!target || !mixin) continue;
  for (const m of mixin.members) {
    if (!target.members.some(x => x.kind === m.kind && x.name === m.name)) target.members.push(m);
  }
}

// Tag -> interface map for HTML elements.
// 标记 - > HTML 元素的界面映射 。
const tagMap = {
  a: 'HTMLAnchorElement', abbr: 'HTMLElement', address: 'HTMLElement', area: 'HTMLAreaElement',
  article: 'HTMLElement', aside: 'HTMLElement', audio: 'HTMLAudioElement',
  b: 'HTMLElement', base: 'HTMLBaseElement', bdi: 'HTMLElement', bdo: 'HTMLElement',
  blockquote: 'HTMLQuoteElement', body: 'HTMLBodyElement', br: 'HTMLBRElement',
  button: 'HTMLButtonElement', canvas: 'HTMLCanvasElement', caption: 'HTMLTableCaptionElement',
  cite: 'HTMLElement', code: 'HTMLElement', col: 'HTMLTableColElement', colgroup: 'HTMLTableColElement',
  data: 'HTMLDataElement', datalist: 'HTMLDataListElement', dd: 'HTMLElement', del: 'HTMLModElement',
  details: 'HTMLDetailsElement', dfn: 'HTMLElement', dialog: 'HTMLDialogElement', div: 'HTMLDivElement',
  dl: 'HTMLDListElement', dt: 'HTMLElement', em: 'HTMLElement', embed: 'HTMLEmbedElement',
  fieldset: 'HTMLFieldSetElement', figcaption: 'HTMLElement', figure: 'HTMLElement',
  footer: 'HTMLElement', form: 'HTMLFormElement', h1: 'HTMLHeadingElement', h2: 'HTMLHeadingElement',
  h3: 'HTMLHeadingElement', h4: 'HTMLHeadingElement', h5: 'HTMLHeadingElement', h6: 'HTMLHeadingElement',
  head: 'HTMLHeadElement', header: 'HTMLElement', hgroup: 'HTMLElement', hr: 'HTMLHRElement',
  html: 'HTMLHtmlElement', i: 'HTMLElement', iframe: 'HTMLIFrameElement', img: 'HTMLImageElement',
  input: 'HTMLInputElement', ins: 'HTMLModElement', kbd: 'HTMLElement', label: 'HTMLLabelElement',
  legend: 'HTMLLegendElement', li: 'HTMLLIElement', link: 'HTMLLinkElement', main: 'HTMLElement',
  map: 'HTMLMapElement', mark: 'HTMLElement', menu: 'HTMLMenuElement', meta: 'HTMLMetaElement',
  meter: 'HTMLMeterElement', nav: 'HTMLElement', noscript: 'HTMLElement', object: 'HTMLObjectElement',
  ol: 'HTMLOListElement', optgroup: 'HTMLOptGroupElement', option: 'HTMLOptionElement',
  output: 'HTMLOutputElement', p: 'HTMLParagraphElement', picture: 'HTMLPictureElement',
  pre: 'HTMLPreElement', listing: 'HTMLPreElement', xmp: 'HTMLPreElement',
  progress: 'HTMLProgressElement', q: 'HTMLQuoteElement',
  rp: 'HTMLElement', rt: 'HTMLElement', ruby: 'HTMLElement', s: 'HTMLElement', samp: 'HTMLElement',
  script: 'HTMLScriptElement', search: 'HTMLElement', section: 'HTMLElement', select: 'HTMLSelectElement',
  slot: 'HTMLSlotElement', small: 'HTMLElement', source: 'HTMLSourceElement', span: 'HTMLElement',
  strong: 'HTMLElement', style: 'HTMLStyleElement', sub: 'HTMLElement', summary: 'HTMLElement',
  sup: 'HTMLElement', table: 'HTMLTableElement', tbody: 'HTMLTableSectionElement',
  td: 'HTMLTableCellElement', template: 'HTMLTemplateElement', textarea: 'HTMLTextAreaElement',
  tfoot: 'HTMLTableSectionElement', th: 'HTMLTableCellElement', thead: 'HTMLTableSectionElement',
  time: 'HTMLTimeElement', title: 'HTMLTitleElement', tr: 'HTMLTableRowElement',
  track: 'HTMLTrackElement', u: 'HTMLElement', ul: 'HTMLUListElement', var: 'HTMLElement',
  video: 'HTMLVideoElement', wbr: 'HTMLElement'
};
out.tags = tagMap;
out.order = order;

fs.writeFileSync(path.resolve(__dirname, 'idl.json'), JSON.stringify(out, null, 1));
console.log('interfaces', order.length, 'members', order.reduce((n, k) => n + out.interfaces[k].members.length, 0));
console.log('first', order.slice(0, 8).join(','));

