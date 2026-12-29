// Filter for the spool list. A small language of its own, plain JavaScript (tests/filter.test.mjs).
//
//   blue petg              every word must occur somewhere
//   material:PETG,PLA      field contains one of the values
//   brand=Prusament        field is exactly this value
//   left<200g  td>=2.5     compare numbers (g or kg); created>2026-01-31 for dates,
//                          dried>90d: more than 90 days ago
//   color:red              color name or hue
//   is:weigh  has:tag  without:location
//   -brand:Bambu           leading minus: not; "two words" in quotation marks
import { dryState } from './care.js';
import { allTags, countOf, isStock, lastPlace } from './spools.js';

// Hues with their names in both languages.
const FAMILIES = {
  black: ['schwarz', 'black'], white: ['weiß', 'weiss', 'white'], grey: ['grau', 'silber', 'grey', 'gray', 'silver'],
  red: ['rot', 'red'], orange: ['orange'], brown: ['braun', 'brown'], yellow: ['gelb', 'yellow'], green: ['grün', 'gruen', 'green'],
  cyan: ['türkis', 'tuerkis', 'cyan', 'turquoise'], blue: ['blau', 'blue'], purple: ['lila', 'violett', 'purple', 'violet'], pink: ['rosa', 'pink'],
};
const FAMILY_OF = new Map(Object.entries(FAMILIES).flatMap(([k, names]) => names.map((n) => [n, k])));

// Hue of a color "#rrggbb" (limits judged by eye in HSL space).
export function colorFamily(hex) {
  const n = parseInt(String(hex).slice(1, 7), 16);
  if (Number.isNaN(n)) return null;
  const [r, g, b] = [n >> 16, (n >> 8) & 255, n & 255].map((v) => v / 255);
  const max = Math.max(r, g, b), min = Math.min(r, g, b), l = (max + min) / 2, d = max - min;
  if (l < 0.12) return 'black';
  if (l > 0.93) return 'white';
  const s = d === 0 ? 0 : d / (1 - Math.abs(2 * l - 1));
  if (s < 0.14 || d < 0.06) return l < 0.2 ? 'black' : l > 0.88 ? 'white' : 'grey';
  const h = 60 * (max === r ? ((g - b) / d + 6) % 6 : max === g ? (b - r) / d + 2 : (r - g) / d + 4);
  if (h < 12 || h >= 345) return l > 0.72 ? 'pink' : 'red';
  if (h < 42) return l < 0.38 || s < 0.45 ? 'brown' : 'orange';
  if (h < 68) return l < 0.25 ? 'brown' : 'yellow';
  if (h < 160) return 'green';
  if (h < 195) return 'cyan';
  if (h < 255) return 'blue';
  if (h < 295) return 'purple';
  return l > 0.35 ? 'pink' : 'purple';
}

const known = (g) => (g >= 0 ? g : null);
const TEXT = {
  material: (s) => [s.material], subtype: (s) => [s.subtype], brand: (s) => [s.brand], color: (s) => [s.color_name],
  where: (s, c) => [c.slots?.[s.id] || s.location], storage: (s) => [s.location], note: (s) => [s.note], profile: (s) => [s.slicer_profile, s.profile_id], tag: allTags,
  slot: (s, c) => [c.slots?.[s.id]],
};
const NUMBER = {
  id: (s) => s.id, left: (s) => known(s.remaining_g), label: (s) => known(s.label_g), empty: (s) => known(s.empty_g),
  gross: (s) => known(s.gross_g), used: (s) => s.used_g ?? 0, printed: (s) => s.printed_g ?? 0, td: (s) => (s.td > 0 ? s.td : null),
  place: (s) => s.place || null, price: (s) => (s.price > 0 ? s.price : null), count: countOf, nozzle: (s) => s.nozzle_max_c || null,
  dried: (s) => s.dried || null, used_at: (s) => s.used_at || null, created: (s) => s.created || null, updated: (s) => s.updated || null,
};
const DATES = ['created', 'updated', 'dried', 'used_at'];
const FLAG = {
  weigh: (s) => !!s.weigh_needed, stock: isStock, ams: (s, c) => !!c.slots?.[s.id], out: (s, c) => !!s.out && !!s.location && !c.slots?.[s.id],
  used_up: (s) => !!s.archived, bambu: (s) => !!s.bambu, low: (s, c) => s.remaining_g >= 0 && s.remaining_g < (c.low ?? 150),
  damp: (s, c) => ['soon', 'due'].includes(dryState(s, c.care, c.now)),
  clear: (s) => (s.alpha ?? []).some((a) => a < 255), multi: (s) => (s.colors ?? []).length > 1,
};

// Names in both languages -> internal name
const NAMES = {
  material: 'material', untertyp: 'subtype', subtype: 'subtype', marke: 'brand', brand: 'brand', farbe: 'color', color: 'color', colour: 'color',
  ort: 'where', location: 'where', lagerort: 'storage', storage: 'storage', notiz: 'note', note: 'note', profil: 'profile', profile: 'profile', tag: 'tag', fach: 'slot', slot: 'slot',
  nr: 'id', nummer: 'id', id: 'id', rest: 'left', left: 'left', remaining: 'left', nenn: 'label', label: 'label', leergewicht: 'empty', empty: 'empty',
  brutto: 'gross', gross: 'gross', verbraucht: 'used', used: 'used', gedruckt: 'printed', printed: 'printed', td: 'td', platz: 'place', place: 'place',
  preis: 'price', price: 'price', anzahl: 'count', count: 'count', düse: 'nozzle', duese: 'nozzle', nozzle: 'nozzle', angelegt: 'created', created: 'created',
  getrocknet: 'dried', dried: 'dried', benutzt: 'used_at', lastused: 'used_at', last_used: 'used_at',
  geändert: 'updated', geaendert: 'updated', updated: 'updated',
};
const FLAGS = {
  wiegen: 'weigh', weigh: 'weigh', vorrat: 'stock', stock: 'stock', ams: 'ams', unterwegs: 'out', out: 'out', aufgebraucht: 'used_up', used: 'used_up',
  bambu: 'bambu', wenig: 'low', low: 'low', feucht: 'damp', damp: 'damp', transparent: 'clear', clear: 'clear', mehrfarbig: 'multi', multicolor: 'multi', multicolour: 'multi',
};
const IS = ['ist', 'is'], HAS = ['hat', 'has'], WITHOUT = ['ohne', 'no', 'without'];

// Split into parts; spaces around < > = and after : are dropped, quotation marks keep words together.
function tokens(q) {
  const out = [];
  let cur = '', quoted = false, inQuote = false;
  const push = () => { if (cur || quoted) out.push({ text: cur, quoted }); cur = ''; quoted = false; };
  for (let i = 0; i < q.length; i++) {
    const c = q[i];
    if (c === '"') { inQuote = !inQuote; if (inQuote && !cur) quoted = true; continue; }
    if (!inQuote && /\s/.test(c)) {
      const rest = q.slice(i).trimStart();
      if (/^[<>=]/.test(rest) || (/[<>=:,]$/.test(cur) && rest)) continue;
      push();
      continue;
    }
    cur += c;
  }
  push();
  return out;
}

function number(text, field) {
  if (DATES.includes(field)) {
    const m = text.match(/^(\d{4})-(\d{1,2})(?:-(\d{1,2}))?$/) ?? null;
    if (m) return new Date(Number(m[1]), Number(m[2]) - 1, Number(m[3] ?? 1)).getTime() / 1000;
    const d = text.match(/^(\d{1,2})\.(\d{1,2})\.(\d{4})$/);
    return d ? new Date(Number(d[3]), Number(d[2]) - 1, Number(d[1])).getTime() / 1000 : NaN;
  }
  const m = text.toLowerCase().match(/^(\d+(?:[.,]\d+)?)(kg|g|mm|°c|c|€|eur)?$/);
  return m ? Number(m[1].replace(',', '.')) * (m[2] === 'kg' ? 1000 : 1) : NaN;
}

const COMPARE = { '<': (a, b) => a < b, '>': (a, b) => a > b, '<=': (a, b) => a <= b, '>=': (a, b) => a >= b, '=': (a, b) => a === b, ':': (a, b) => a === b };

function has(name) {
  if (name in TEXT) return (s, c) => TEXT[name](s, c).some(Boolean);
  if (name in NUMBER) return (s) => { const v = NUMBER[name](s); return v !== null && v !== 0; };
  return null;
}

// One condition: { test } or { error, word }.
function condition(token) {
  const { text, quoted } = token;
  const m = quoted ? null : text.match(/^([\p{L}_]+)(<=|>=|<|>|=|:)(.*)$/u);
  if (!m) {
    const w = text.toLowerCase();
    return { test: (s, c) => [s.material, s.subtype, s.brand, s.color_name, s.location, c.slots?.[s.id], s.note, String(s.id), ...allTags(s)].some((v) => v && v.toLowerCase().includes(w)) };
  }
  const [, rawName, op, value] = m, word = rawName.toLowerCase();
  if (!value) return { error: 'flt_no_value', word: text };
  if (IS.includes(word)) {
    const f = FLAG[FLAGS[value.toLowerCase()]];
    return f ? { test: f } : { error: 'flt_unknown', word: value };
  }
  const name = Object.hasOwn(NAMES, word) ? NAMES[word] : null;
  if (HAS.includes(word) || WITHOUT.includes(word)) {
    const of = value.toLowerCase(), f = Object.hasOwn(NAMES, of) ? has(NAMES[of]) : null;
    if (!f) return { error: 'flt_unknown', word: value };
    return { test: HAS.includes(word) ? f : (s, c) => !f(s, c) };
  }
  if (name === null) return { error: 'flt_unknown', word: rawName };
  // Age of a date: "90t", "90d"
  const age = DATES.includes(name) ? value.match(/^(\d+)[td]$/i) : null;
  if (age) return { test: (s, c) => { const x = NUMBER[name](s); return x !== null && COMPARE[op](Math.floor(((c.now ?? Date.now() / 1000) - x) / 86400), Number(age[1])); } };
  if (name in NUMBER) {
    const v = number(value, name);
    if (Number.isNaN(v)) return { error: 'flt_not_number', word: value };
    if (name === 'place' && (op === ':' || op === '=')) return { test: (s) => s.place > 0 && s.place <= v && v <= lastPlace(s) };   // a stock has several
    return { test: (s) => { const x = NUMBER[name](s); return x !== null && COMPARE[op](x, v); } };
  }
  if (op !== ':' && op !== '=') return { error: 'flt_text_field', word: rawName };
  const want = value.toLowerCase().split(',').map((x) => x.trim()).filter(Boolean);
  const eq = op === '=';
  return {
    test: (s, c) => want.some((w) => {
      if (name === 'color' && FAMILY_OF.has(w) && (s.colors ?? []).some((x) => colorFamily(x) === FAMILY_OF.get(w))) return true;
      return TEXT[name](s, c).some((v) => { const x = (v ?? '').toLowerCase(); return eq ? x === w : x.includes(w); });
    }),
  };
}

// Parse a filter: { test(spool, { slots, low, care }), errors: [{ key, word }] }. Parts with errors don't count.
export function parseFilter(q) {
  const parts = [], errors = [];
  for (const tk of tokens(q ?? '')) {
    let not = false;
    if (!tk.quoted && /^[-!]./.test(tk.text)) { not = true; tk.text = tk.text.slice(1); }
    const c = condition(tk);
    if (c.error) errors.push({ key: c.error, word: c.word });
    else parts.push(not ? (s, x) => !c.test(s, x) : c.test);
  }
  return { test: (s, ctx = {}) => parts.every((p) => p(s, ctx)), errors };
}

// Write a value so that parseFilter reads it as one part again.
export const quote = (v) => (/[\s,"]/.test(v) ? `"${v.replaceAll('"', '')}"` : v);
