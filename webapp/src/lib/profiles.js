// Filament profiles and K values: pure functions (tests: tests/profiles.test.mjs).
//
// The user's own filaments from Bambu Studio: single preset files (.json) or the filament
// presets export (.bbsflmt/.zip). Only name, filament_id and type are needed;
// the file stays in the browser.

const text = (v) => (Array.isArray(v) ? v[0] : v) ?? '';

// One profile from a Bambu Studio file; null if it has no filament identifier.
export function readPreset(json) {
  if (!json || typeof json !== 'object' || Array.isArray(json)) return null;
  const id = String(text(json.filament_id)).trim();
  // The part from " @" on only names the printer.
  const name = String(text(json.name) || text(json.filament_settings_id)).split(' @')[0].trim();
  if (!/^[A-Za-z0-9]{3,11}$/.test(id) || !name) return null;
  return { id, name: name.slice(0, 47), type: String(text(json.filament_type)).slice(0, 15) };
}

// Merge old and new profiles: one entry per identifier, the new one wins.
export function mergeProfiles(old, add) {
  const m = new Map(old.map((p) => [p.id, p]));
  for (const p of add) {
    const before = m.get(p.id);
    m.set(p.id, { ...p, type: p.type || before?.type || '' });
  }
  return [...m.values()].sort((a, b) => a.name.localeCompare(b.name));
}

// Entries of a ZIP archive according to its central directory: [{name, method, start, size}].
export function zipEntries(buf) {
  const v = new DataView(buf);
  let end = -1;
  for (let i = v.byteLength - 22; i >= 0 && i > v.byteLength - 22 - 65536; i--) {
    if (v.getUint32(i, true) === 0x06054b50) { end = i; break; }
  }
  if (end < 0) throw new Error('zip');
  const out = [];
  let p = v.getUint32(end + 16, true);
  for (let n = v.getUint16(end + 10, true); n > 0 && p + 46 <= v.byteLength && v.getUint32(p, true) === 0x02014b50; n--) {
    const nameLen = v.getUint16(p + 28, true);
    const local = v.getUint32(p + 42, true);
    const name = new TextDecoder().decode(new Uint8Array(buf, p + 46, nameLen));
    if (local + 30 <= v.byteLength) {
      const start = local + 30 + v.getUint16(local + 26, true) + v.getUint16(local + 28, true);
      out.push({ name, method: v.getUint16(p + 10, true), start, size: v.getUint32(p + 20, true) });
    }
    p += 46 + nameLen + v.getUint16(p + 30, true) + v.getUint16(p + 32, true);
  }
  return out;
}

async function unzip(buf, e) {
  const raw = new Uint8Array(buf, e.start, e.size);
  if (e.method === 0) return new TextDecoder().decode(raw);
  if (e.method !== 8) throw new Error('zip');
  const s = new Blob([raw]).stream().pipeThrough(new DecompressionStream('deflate-raw'));
  return new Response(s).text();
}

// Reads a file (name, ArrayBuffer). Returns { found: [profile], skipped: number of JSON files without identifier }.
export async function readProfileFile(name, buf) {
  const texts = [];
  const head = new Uint8Array(buf, 0, Math.min(2, buf.byteLength));
  if (head[0] === 0x50 && head[1] === 0x4b) {
    for (const e of zipEntries(buf)) {
      if (e.name.toLowerCase().endsWith('.json') && !e.name.endsWith('bundle_structure.json')) texts.push(await unzip(buf, e));
    }
  } else {
    texts.push(new TextDecoder().decode(buf));
  }
  const found = [];
  let skipped = 0;
  for (const t of texts) {
    let p = null;
    try { p = readPreset(JSON.parse(t)); } catch { /* not a JSON file */ }
    if (p) found.push(p); else skipped++;
  }
  return { found: mergeProfiles([], found), skipped };
}

// Name of a generic profile in Bambu Studio and at the printer, never translated (user, 2026-12-25): "Generic PLA".
export const genericName = (g) => `Generic ${g.type}`;

// Generic profile for the material, as on the device (core/filament.cpp): "PLA+" belongs to PLA, "PLA-GF" does not.
export function genericFor(generic, material, subtype = '') {
  const find = (m) => generic.find((g) => {
    if (m.slice(0, g.type.length).toLowerCase() !== g.type.toLowerCase()) return false;
    const next = m[g.type.length];
    return next === undefined || next === ' ' || next === '+';
  });
  const m = material.trim();
  return (/^cf( |$)/i.test(subtype.trim()) && find(`${m}-CF`)) || find(m) || null;
}

const nozzleKey = (o) => `${o.printer ? `p${o.printer}|` : ''}${o.extruder}|${o.flow}|${o.diameter}`;

// Select fields for the K values of a filament profile: the printer's profiles per nozzle.
// A saved choice that the printer does not know (any more) stays visible with missing: true.
export function kChoices(rows, filament, saved = []) {
  const groups = new Map();
  const group = (o) => {
    const key = nozzleKey(o);
    if (!groups.has(key)) groups.set(key, { key, printer: o.printer ?? 0, extruder: o.extruder, flow: o.flow, diameter: o.diameter, options: [], value: '' });
    return groups.get(key);
  };
  for (const r of rows) {
    if (r.filament === filament) group(r).options.push({ value: String(r.idx), k: r.k, name: r.name });
  }
  for (const s of saved) {
    const g = group(s);
    const same = g.options.filter((o) => Math.abs(o.k - s.k) <= 0.0005);
    const hit = same.find((o) => o.name === s.name || (s.name && o.name.startsWith(s.name))) || same[0];
    if (hit) g.value = hit.value;
    else {
      g.options.push({ value: 'saved', k: s.k, name: s.name, missing: true });
      g.value = 'saved';
    }
  }
  return [...groups.values()].sort((a, b) => a.printer - b.printer || a.extruder - b.extruder || a.diameter.localeCompare(b.diameter) || a.flow.localeCompare(b.flow));
}

// Selected values back into the format of the spool.
export function kToSpool(groups) {
  return groups.flatMap((g) => {
    const o = g.options.find((x) => x.value === g.value);
    return o ? [{ ...(g.printer ? { printer: g.printer } : {}), extruder: g.extruder, flow: g.flow, diameter: g.diameter, k: o.k, name: o.name }] : [];
  }).slice(0, 4);
}
