// Import of a SpoolEase inventory (files in the STORE folder of the SD card).
//
// Source of the format: the user's own files and the public
// field order of the spool database (version 1.1.0). No third-party code.
//
//   SPOOLS.DB    one CSV line per spool, without a header line. Empty lines and
//                lines of only "-" are free space. If a number occurs
//                more than once, the last line counts.
//   SPOOLS.DBM   {"version":"1.1.0"}
//   STORCFG.JSN  racks: {"rack_config":{"<nr>":{"name":..,"num_bays":..,...}}}
//
// Columns (0-based): 0 number, 1 tags (";"-separated), 2 material,
// 3 subtype, 4 color name, 5 colors (RRGGBBAA, ";"-separated), 6 note
// (\n \r \\ escaped), 7 brand, 8 nominal weight, 9 empty weight, 10 weight when new
// (gross), 11 last weighed (gross), 12 slicer filament, 13 created
// (Unix time), 14 tag written, 15 created full (y/n), 16 used since
// creation, 17 used since weighing (both float32 LE, Base64 without padding,
// empty = 0), 18 K values present, 19 data origin, 20 tag type, 21 planned
// location, 22 actual location, 23 number of spools, 24 TD value.

// Field lengths of Spulwart (bytes in UTF-8, without the terminating null), see core/spool.hpp.
const LIMITS = { material: 15, subtype: 23, brand: 31, color_name: 31, slicer_profile: 47, location: 31, note: 159 };
const MAX_WEIGHT = 20000;

const enc = new TextEncoder();

// Truncates to at most `max` bytes of UTF-8 without splitting a character.
export function clipUtf8(s, max) {
  if (enc.encode(s).length <= max) return s;
  let out = '';
  let n = 0;
  for (const ch of s) {
    const len = enc.encode(ch).length;
    if (n + len > max) break;
    out += ch;
    n += len;
  }
  return out;
}

// One CSV line (RFC 4180: quotation marks, "" as escape).
export function parseCsvLine(line) {
  const out = [];
  let i = 0;
  for (;;) {
    let field = '';
    if (line[i] === '"') {
      i++;
      for (;;) {
        if (i >= line.length) break;
        if (line[i] === '"') {
          if (line[i + 1] === '"') { field += '"'; i += 2; continue; }
          i++;
          break;
        }
        field += line[i++];
      }
      while (i < line.length && line[i] !== ',') i++;
    } else {
      const j = line.indexOf(',', i);
      const end = j < 0 ? line.length : j;
      field = line.slice(i, end);
      i = end;
    }
    out.push(field);
    if (i >= line.length) return out;
    i++;  // comma
  }
}

function unescapeNote(s) {
  return s.replace(/\\(.)?/g, (m, c) => (c === 'n' ? '\n' : c === 'r' ? '\r' : c === '\\' ? '\\' : m));
}

// float32 little endian, Base64 without padding; empty = 0.
export function decodeF32(b64) {
  if (!b64) return 0;
  let bin;
  try { bin = atob(b64.padEnd(Math.ceil(b64.length / 4) * 4, '=')); } catch { return NaN; }
  if (bin.length !== 4) return NaN;
  const v = new DataView(new ArrayBuffer(4));
  for (let k = 0; k < 4; k++) v.setUint8(k, bin.charCodeAt(k));
  return v.getFloat32(0, true);
}

function intOrNull(s) {
  if (s === undefined || s.trim() === '') return null;
  const n = Number(s.trim());
  return Number.isFinite(n) ? Math.round(n) : null;
}

function weight(n) {
  return n !== null && n >= 0 && n <= MAX_WEIGHT ? n : -1;
}

// Racks from STORCFG.JSN: number -> {name, num_bays, num_shelves, num_positions, num_containers}.
export function parseRacks(text) {
  if (!text) return {};
  try {
    const cfg = JSON.parse(text);
    return cfg && typeof cfg.rack_config === 'object' && cfg.rack_config ? cfg.rack_config : {};
  } catch {
    return {};
  }
}

// "#R:3/B:1/S:2" -> "Rack name / Bay 1 / Shelf 2". Levels that the rack has only
// once are dropped. Free text stays as it is.
export function locationText(code, racks, labels) {
  if (!code) return '';
  if (!code.startsWith('#R:')) return code;
  const parts = code.slice(3).split('/');
  const rackNo = parts.shift();
  const rack = racks[rackNo];
  const out = [rack?.name || `${labels.rack} ${rackNo}`];
  const dims = { B: ['bay', 'num_bays'], S: ['shelf', 'num_shelves'], P: ['position', 'num_positions'], C: ['container', 'num_containers'] };
  for (const p of parts) {
    const [k, v] = p.split(':');
    const d = dims[k];
    if (!d || v === undefined) continue;
    if (rack && (rack[d[1]] ?? 0) <= 1) continue;
    out.push(`${labels[d[0]]} ${v}`);
  }
  return out.join(' / ');
}

function colorsOf(field) {
  const out = [];
  for (const c of field.split(';')) {
    const h = c.trim();
    if (/^[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$/.test(h) && out.length < 4) out.push('#' + h.slice(0, 6).toUpperCase());
  }
  return out;
}

// Opacity for the colors (RRGGBBAA); null = all opaque.
function alphaOf(field) {
  const out = [];
  for (const c of field.split(';')) {
    const h = c.trim();
    if (/^[0-9a-fA-F]{6}([0-9a-fA-F]{2})?$/.test(h) && out.length < 4) out.push(h.length === 8 ? parseInt(h.slice(6), 16) : 255);
  }
  return out.some((a) => a < 255) ? out : null;
}

// Up to three tags, each only once.
function tagsOf(field) {
  const out = [];
  for (const t of field.split(';')) {
    const h = t.trim().toLowerCase();
    if (/^([0-9a-f]{2}){2,10}$/.test(h) && !out.includes(h) && out.length < 3) out.push(h);
  }
  return out;
}

// TD value: stored as a number or, like the consumption, as float32; 0 = unknown.
function tdOf(field) {
  const v = /^\d+([.,]\d+)?$/.test(field) ? Number(field.replace(',', '.')) : decodeF32(field);
  return v > 0 && v <= 100 ? Math.round(v * 100) / 100 : 0;
}

// Key to recognize an already imported spool without a tag.
export const sameKey = (s) => [s.created, s.material, s.brand, s.color_name, s.subtype].join('\u0001');

// Converts SPOOLS.DB (text) into Spulwart spools.
// existing: current Spulwart spools (for duplicates), labels: names of the location levels.
// Result: {spools, skipped:[{id, reason}], clipped:[{id, field}], version_ok}
export function convert({ db, dbm, storcfg, existing = [], labels }) {
  let version_ok = true;
  if (dbm) {
    try { version_ok = /^1\./.test(JSON.parse(dbm).version || ''); } catch { version_ok = false; }
  }
  const racks = parseRacks(storcfg);

  // The last line per number wins, ordered by number.
  const rows = new Map();
  for (const raw of db.split('\n')) {
    const line = raw.replace(/[\r\s]+$/, '');
    if (line === '' || /^-+$/.test(line)) continue;
    const f = parseCsvLine(line);
    if (!f[0]) continue;
    rows.set(f[0], f);
  }
  const ids = [...rows.keys()].sort((a, b) => (Number(a) - Number(b)) || a.localeCompare(b));

  const tagsInUse = new Set(existing.flatMap((s) => [s.tag, ...(s.tags ?? [])]).filter(Boolean));
  const keysInUse = new Map();
  for (const s of existing) keysInUse.set(sameKey(s), (keysInUse.get(sameKey(s)) || 0) + (s.count ?? 1));

  const spools = [];
  const skipped = [];
  const clipped = [];
  for (const id of ids) {
    const f = rows.get(id);
    const g = (i) => (f[i] ?? '').trim();
    const material = g(2);
    if (!material) { skipped.push({ id, reason: 'no_material' }); continue; }

    const label = intOrNull(f[8]);
    const core = intOrNull(f[9]);
    const full = intOrNull(f[10]);
    const current = intOrNull(f[11]);
    const sinceWeigh = decodeF32(g(17));
    let empty = core;
    if (empty === null && full !== null && label !== null && full > label) empty = full - label;
    let gross = null;
    if (current !== null) gross = Math.round(current - (Number.isFinite(sinceWeigh) ? sinceWeigh : 0));
    if (gross !== null && gross < 0) gross = 0;

    const note = unescapeNote(f[6] ?? '').replace(/[\x00-\x1f]+/g, ' / ').trim();
    const where = g(22) || g(21);
    const created = intOrNull(f[13]);

    const [tag = '', ...more] = tagsOf(g(1));
    const alpha = alphaOf(g(5)), td = tdOf(g(24)), printed = decodeF32(g(16));
    const s = {
      tag,
      material,
      subtype: g(3),
      brand: g(7),
      color_name: g(4),
      colors: colorsOf(g(5)),
      nozzle_min_c: 0,
      nozzle_max_c: 0,
      label_g: weight(label),
      empty_g: weight(empty),
      gross_g: weight(gross),
      slicer_profile: g(12),
      location: locationText(where, racks, labels),
      note,
      archived: false,
      created: created !== null && created > 0 ? created : 0,
    };
    if (more.length) s.tags = more;
    if (alpha) s.alpha = alpha;
    if (td > 0) s.td = td;
    if (printed > 0 && printed <= MAX_WEIGHT) s.printed_g = Math.round(printed * 10) / 10;
    for (const [k, max] of Object.entries(LIMITS)) {
      const c = clipUtf8(s[k], max);
      if (c !== s[k]) { clipped.push({ id, field: k }); s[k] = c; }
    }

    if ([tag, ...more].some((x) => x && tagsInUse.has(x))) { skipped.push({ id, reason: 'already_there' }); continue; }

    // Several identical spools under one number: tag and weighing belong to one of them,
    // the others (without either: all of them) become a stock.
    const count = Math.max(1, Math.min(999, intOrNull(f[23]) ?? 1));
    const opened = count === 1 || !!s.tag || s.gross_g >= 0;
    const parts = opened ? [s] : [];
    const rest = count - parts.length;
    if (rest > 0) parts.push({ ...s, tag: '', tags: undefined, gross_g: -1, printed_g: undefined, count: rest });
    for (const one of parts) {
      if (!one.tag) {
        const key = sameKey(one);
        const left = keysInUse.get(key) || 0;
        const want = one.count ?? 1;
        keysInUse.set(key, Math.max(0, left - want));
        if (left >= want) { skipped.push({ id, reason: 'already_there' }); continue; }
        if (one.count) one.count = want - left;
      }
      for (const x of [one.tag, ...(one.tags ?? [])]) if (x) tagsInUse.add(x);
      spools.push({ ...one, source_id: id });
    }
  }
  return { spools, skipped, clipped, version_ok };
}

// Spulwart import file (JSON Lines) without the helper fields.
export function toJsonl(spools) {
  const lines = ['{"format":"spulwart-inventory","v":1,"next_id":1}'];
  for (const { source_id, ...s } of spools) lines.push(JSON.stringify(s)); // eslint-disable-line no-unused-vars
  return lines.join('\n') + '\n';
}
