// Estimates the filament left on an opened spool from three diameters taken with a ruler, and from
// that and the weight on the scale what the spool weighs empty. Plain JavaScript, tested with node
// (tests/ruler.test.mjs).
//
// The filament fills a ring around the core. Its share of a full spool is the share of the area:
// (winding² - core²) / (full winding² - core²). A full winding ends a little below the rim.
import { couldBeEmpty } from './spools.js';

const GAP = 5;          // mm between the rim and a full winding, on each side
const OFF = { winding: 2, core: 2, full: 6 };   // how far a reading, or the assumption above, may be off (mm)

const share = (winding, core, full) => (winding ** 2 - core ** 2) / (full ** 2 - core ** 2);
const by5 = (g) => Math.round(g / 5) * 5;

// { rest, empty, off } in grams, off = how far both may be off; { error } if the input does not fit
// ('missing': something is not entered yet, 'order': core < winding < rim is violated, 'weight': the
// empty weight would be impossible).
export function estimate({ rim, winding, core, gross, label }) {
  const v = [rim, winding, core, gross, label].map((x) => Number(String(x ?? '').trim().replace(',', '.') || NaN));
  if (v.some((x) => !(x > 0))) return { error: 'missing' };
  const [r, w, c, g, l] = v;
  const full = r - 2 * GAP;
  if (!(c < w && w <= r && c < full)) return { error: 'order' };
  const part = Math.min(1, share(w, c, full));
  const diff = [
    share(w + OFF.winding, c, full) - share(w, c, full),
    share(w, c - Math.min(OFF.core, c / 2), full) - share(w, c, full),
    share(w, c, full - Math.min(OFF.full, (full - c) / 2)) - share(w, c, full),
  ];
  const empty = by5(g - part * l);
  if (!couldBeEmpty(empty, l)) return { error: 'weight' };
  return { rest: by5(part * l), empty, off: Math.max(10, Math.ceil(l * Math.hypot(...diff) / 5) * 5) };
}

// The emptier the spool, the better the estimate: another spool of the same brand and label weight that
// is lighter and lacks its empty weight as well. null = this one is the lightest.
export function lighterOne(spools, { id, brand, label, gross }) {
  const b = (brand ?? '').trim().toLowerCase();
  if (!b) return null;
  return spools
    .filter((s) => s.id !== id && !s.archived && (s.brand ?? '').trim().toLowerCase() === b && s.label_g === Number(label) && s.gross_g > 0
      && s.gross_g < Number(gross) - 50 && (!(s.empty_g >= 0) || s.empty_est))
    .sort((x, y) => x.gross_g - y.gross_g)[0] ?? null;
}
