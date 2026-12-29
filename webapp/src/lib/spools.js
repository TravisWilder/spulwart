// Helpers for the spool list: color with opacity, empty weight suggestion, CSV.
// Plain JavaScript, tested with node (tests/spools.test.mjs).

export const MAX_TAGS = 3;

// Stock: one row for several identical, unused spools (field count, 2 or more).
export const countOf = (s) => s.count ?? 1;
export const isStock = (s) => countOf(s) >= 2;

// Places at the location: a stock takes one per spool, next to each other, from `place` on. "9–12", "3" or "".
export const lastPlace = (s) => (s.place > 0 ? s.place + countOf(s) - 1 : 0);
export const placeText = (s) => (!(s.place > 0) ? '' : isStock(s) ? `${s.place}–${lastPlace(s)}` : String(s.place));

// Price: what the full spool cost. What is left of it is worth its share; 0 = no price or unknown weight.
export const worthOf = (s) => (s.price > 0 && s.label_g > 0 && s.remaining_g > 0 ? s.price * Math.min(1, s.remaining_g / s.label_g) * countOf(s) : 0);
export const validCurrency = (c) => (typeof c === 'string' && c.trim() ? c.trim().slice(0, 5) : '€');
// Input with a comma or a point; anything else: null.
export function parsePrice(text) {
  const m = String(text ?? '').trim().match(/^\d+(?:[.,]\d{1,2})?$/);
  return m ? Number(m[0].replace(',', '.')) : null;
}

// All tags of a spool, the first one first.
export const allTags = (s) => [s.tag, ...(s.tags ?? [])].filter(Boolean);

// CSS background for color i: a plain color if opaque, otherwise on top of a checkerboard.
export function swatch(s, i) {
  const c = s.colors?.[i] ?? '#808080';
  const a = s.alpha?.[i] ?? 255;
  if (a >= 255) return c;
  const rgba = c + a.toString(16).padStart(2, '0');
  return `linear-gradient(${rgba},${rgba}),repeating-conic-gradient(#9aa0a6 0 25%,#eceff1 0 50%) 0 0/8px 8px`;
}

// Empty weight (same rules as core/empty_weight.cpp). The most an empty spool weighs for
// this label weight:
export const maxEmpty = (label) => 200 + Math.floor((label > 0 ? label : 1000) / 4);
export const couldBeEmpty = (g, label) => g >= 30 && g <= maxEmpty(label);

// Full, unused spool: gross minus label weight. null = does not match a full spool.
// usual: what the user's own spools of this brand weigh (suggestEmpty), or null. An estimate proves nothing.
export function fullSpoolEmpty(gross, label, usual) {
  if (!(gross > 0) || !(label > 0)) return null;
  const g = gross - label;
  if (g < (label >= 700 ? 100 : 40) || g > maxEmpty(label)) return null;
  return usual && !usual.estimated && Math.abs(g - usual.grams) > 40 ? null : g;
}

// A spool that has already been opened can look like a new one. Only if both ways lead to the same
// empty weight is there nothing to ask.
export const surelyFull = (g, usual) => g !== null && !!usual && !usual.estimated && Math.abs(g - usual.grams) <= 10;

// Empty weight from the user's own spools of the same brand and label weight: the most common
// value, on a tie the middle one. Spools weighed empty come first, estimates last. id: a spool that has it.
// null = no matching spool.
export function suggestEmpty(spools, brand, label, exceptId = 0) {
  const b = (brand ?? '').trim().toLowerCase();
  const l = Number(label);
  if (!b || !(l > 0)) return null;
  const same = spools
    .filter((s) => s.id !== exceptId && s.empty_g > 0 && s.label_g === l && (s.brand ?? '').trim().toLowerCase() === b);
  if (!same.length) return null;
  const real = same.filter((s) => !s.empty_est);
  const weighed = real.filter((s) => s.gross_g === s.empty_g);
  const from = weighed.length ? weighed : real.length ? real : same;
  const list = from.map((s) => s.empty_g).sort((x, y) => x - y);
  const count = new Map();
  for (const g of list) count.set(g, (count.get(g) || 0) + 1);
  const most = Math.max(...count.values());
  const best = [...count].filter(([, n]) => n === most).map(([g]) => g);
  const grams = best[Math.floor(best.length / 2)];
  return { grams, count: list.length, measured: weighed.length > 0, estimated: !real.length, id: from.find((s) => s.empty_g === grams).id };
}

// Weighed spools whose rest is unknown although the user's other spools of the brand tell the empty
// weight (as in core::empty::lacking). An estimated one gives way to a real one. One row per brand and
// label weight: { brand, label, grams, estimated, from (id of a spool with it), ids }.
export function fillGroups(spools) {
  const groups = new Map();
  for (const s of spools) {
    if (s.archived || !(s.gross_g >= 0) || !(s.label_g > 0) || !(s.brand ?? '').trim() || (s.empty_g >= 0 && !s.empty_est)) continue;
    const key = `${s.brand.trim().toLowerCase()}|${s.label_g}`;
    if (!groups.has(key)) {
      const usual = suggestEmpty(spools, s.brand, s.label_g);
      groups.set(key, { key: `${key}|${usual?.grams}`, brand: s.brand.trim(), label: s.label_g, usual, ids: [] });
    }
    const { usual, ids } = groups.get(key);
    if (usual && s.gross_g >= usual.grams && (!(s.empty_g >= 0) || !usual.estimated)) ids.push(s.id);
  }
  return [...groups.values()].filter((g) => g.ids.length)
    .map(({ usual, ...g }) => ({ ...g, grams: usual.grams, estimated: usual.estimated, from: usual.id }));
}

// One field for the table: text that a spreadsheet would read as a formula gets a leading
// apostrophe; quotes, separators and line breaks are quoted.
export function csvField(v, comma) {
  if (v === null || v === undefined) return '';
  if (typeof v === 'number') {
    if (!Number.isFinite(v)) return '';
    const s = String(v);
    return comma ? s.replace('.', ',') : s;
  }
  let s = String(v);
  if (/^[=+\-@\t\r]/.test(s)) s = `'${s}`;
  return /[";\r\n]/.test(s) ? `"${s.replaceAll('"', '""')}"` : s;
}

const grams = (g) => (g >= 0 ? g : null);
const day = (unix) => (unix > 0 ? new Date(unix * 1000).toISOString().slice(0, 10) : '');

// Columns of the CSV file: i18n key of the title, and the value.
export const CSV_COLUMNS = [
  ['csv_id', (s) => s.id],
  ['csv_count', (s) => countOf(s)],
  ['col_material', (s) => s.material],
  ['csv_subtype', (s) => s.subtype],
  ['col_brand', (s) => s.brand],
  ['col_name', (s) => s.color_name],
  ['colors', (s) => (s.colors ?? []).map((c, i) => c + ((s.alpha?.[i] ?? 255) < 255 ? s.alpha[i].toString(16).padStart(2, '0') : '')).join(' ')],
  ['td', (s) => (s.td > 0 ? s.td : null)],
  ['label_g', (s) => grams(s.label_g)],
  ['empty_g', (s) => grams(s.empty_g)],
  ['gross_g', (s) => grams(s.gross_g)],
  ['price', (s) => (s.price > 0 ? s.price : null)],
  ['csv_remaining', (s) => grams(s.remaining_g)],
  ['csv_used', (s) => s.used_g ?? 0],
  ['csv_printed', (s) => s.printed_g ?? 0],
  ['profile_name', (s) => s.slicer_profile],
  ['csv_profile_id', (s) => s.profile_id],
  ['nozzle_min', (s) => s.nozzle_min_c || null],
  ['nozzle_max', (s) => s.nozzle_max_c || null],
  ['location', (s) => s.location],
  ['loc_place', (s) => (isStock(s) ? placeText(s) || null : s.place || null)],
  ['csv_slot', (s, slots) => slots[s.id] ?? ''],
  ['csv_tags', (s) => allTags(s).join(' ')],
  ['note', (s) => s.note],
  ['col_dried', (s) => day(s.dried)],
  ['col_used_at', (s) => day(s.used_at)],
  ['csv_created', (s) => day(s.created)],
  ['archived', (s) => (s.archived ? 1 : 0)],
];

// Table with semicolons and a BOM: Excel then opens it directly with umlauts intact.
export function toCsv(spools, { title, slots = {}, comma = false }) {
  const rows = [CSV_COLUMNS.map(([k]) => csvField(title(k), comma)).join(';')];
  for (const s of spools) rows.push(CSV_COLUMNS.map(([, f]) => csvField(f(s, slots), comma)).join(';'));
  return '\ufeff' + rows.join('\r\n') + '\r\n';
}

// New spool with the data from the tag (`ndef` from /api/nfc): OpenSpool, Spulwart,
// OpenPrintTag or a Bambu tag. Only fields the tag really states.
export function spoolFromTag(uid, ndef) {
  const s = { tag: uid };
  for (const k of ['material', 'subtype', 'brand', 'colors', 'td', 'nozzle_min_c', 'nozzle_max_c', 'label_g', 'empty_g', 'used_g', 'bambu', 'profile_id']) {
    if (ndef[k] !== undefined) s[k] = ndef[k];
  }
  return s;
}

// Does the spool's material match what the printer reports? The shorter name counts:
// "PLA" matches "PLA+" (like core::bambu::material_matches).
export function materialFits(printer, spool) {
  const a = (printer ?? '').toLowerCase(), b = (spool ?? '').toLowerCase();
  const n = Math.min(a.length, b.length);
  return n === 0 || a.slice(0, n) === b.slice(0, n);
}

function colorDistance(a, b) {
  const p = parseInt(a.slice(1), 16), q = parseInt(b.slice(1), 16);
  const r = (p >> 16) - (q >> 16), g = ((p >> 8) & 255) - ((q >> 8) & 255), l = (p & 255) - (q & 255);
  return 2 * r * r + 4 * g * g + 3 * l * l;
}

// Choices for a slot, in the same order as on the display (core/pick.cpp): suggestions
// recognized from the tag, matching material, free before assigned, added in the last day, nearest color,
// the newest. tray: { material, color, spool } from /api/ams; slots: spool -> slot name; now: Unix time.
const FRESH_S = 24 * 3600;
export function choicesForSlot(spools, tray, slots, now = Date.now() / 1000) {
  const offered = tray.bambu?.offer ? tray.bambu.candidates : [];
  return spools
    .filter((s) => !s.archived && !isStock(s) && s.id !== tray.spool?.id)
    .map((spool) => ({
      spool,
      offered: offered.includes(spool.id),
      fits: !tray.loaded || materialFits(tray.material, spool.material),
      where: slots[spool.id] ?? '',
      fresh: !slots[spool.id] && spool.created > 0 && now - spool.created < FRESH_S,
      dist: tray.loaded && tray.color && spool.colors?.length ? colorDistance(tray.color, spool.colors[0]) : Infinity,
    }))
    .sort((a, b) => b.offered - a.offered || b.fits - a.fits || !!a.where - !!b.where || b.fresh - a.fresh
      || (a.dist === b.dist ? 0 : a.dist - b.dist) || b.spool.id - a.spool.id);
}
