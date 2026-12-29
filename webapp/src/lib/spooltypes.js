// Spool types: user-defined names with an empty weight and, if wanted, a picture (img: short name in the public
// list, photos.js), so that it only has to be picked in the spool dialog. Plain JavaScript, tested with node
// (tests/spooltypes.test.mjs).

import { photoId } from './photos.js';

export const MAX_TYPES = 60;
const NAME_LEN = 40;

const grams = (v) => {
  const g = Math.round(Number(String(v ?? '').trim().replace(',', '.') || NaN));
  return g >= 5 && g <= 5000 ? g : 0;
};

// Check stored or entered data: valid entries, one per name, sorted by name.
export function validTypes(d) {
  const out = new Map();
  for (const x of Array.isArray(d?.types) ? d.types : []) {
    const name = typeof x?.name === 'string' ? x.name.trim().slice(0, NAME_LEN) : '';
    const g = grams(x?.g);
    const img = photoId(x?.img);
    if (name && g) out.set(name.toLowerCase(), { name, g, ...(img && { img }) });
  }
  return [...out.values()].sort((a, b) => a.name.localeCompare(b.name)).slice(0, MAX_TYPES);
}

// Add or replace (same name, case-insensitive). Without `img` a replaced type keeps its picture, '' removes it.
export function withType(types, t) {
  const old = types.find((x) => x.name.toLowerCase() === String(t.name ?? '').trim().toLowerCase());
  return validTypes({ types: [...types, { ...t, img: t.img ?? old?.img }] });
}
export const withoutType = (types, name) => types.filter((x) => x.name !== name);

// What the user's own spools already provide: one row per brand, label weight and empty weight.
// measured = at least one of them was weighed empty; estimated = all of them are estimates.
export function typesFromSpools(spools, brand = '') {
  const b = brand.trim().toLowerCase();
  const rows = new Map();
  for (const s of spools) {
    if (!(s.empty_g > 0) || !(s.brand ?? '').trim()) continue;
    const key = `${s.brand.trim().toLowerCase()}|${s.label_g}|${s.empty_g}`;
    const r = rows.get(key) ?? { brand: s.brand.trim(), label: s.label_g, g: s.empty_g, n: 0, measured: false, estimated: true };
    r.n++;
    r.measured ||= s.gross_g === s.empty_g && !s.empty_est;
    r.estimated &&= !!s.empty_est;
    rows.set(key, r);
  }
  const own = (r) => (b && r.brand.toLowerCase() === b ? 0 : 1);
  return [...rows.values()].sort((x, y) => own(x) - own(y) || x.brand.localeCompare(y.brand) || x.label - y.label || x.g - y.g);
}
