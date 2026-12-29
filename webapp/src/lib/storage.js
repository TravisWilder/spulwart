// Storage locations in the web app: occupancy and display. Pure functions (node --test).
// Same rules as on the device (core::Inventory): names are case-insensitive (ASCII),
// archived spools occupy nothing, and a place belongs to its spool even while the
// spool is in the AMS.

import { lastPlace } from './spools.js';

const fold = (x) => x.replace(/[A-Z]/g, (c) => c.toLowerCase());   // like strcasecmp: ASCII only
export const sameName = (a, b) => !!a && !!b && fold(a) === fold(b);

// Spools of a location, sorted by place (those without a place last, then by number).
export function spoolsAt(spools, name) {
  return spools
    .filter((s) => !s.archived && sameName(s.location, name))
    .sort((a, b) => (a.place || 1e9) - (b.place || 1e9) || a.id - b.id);
}

// ---- Tree: a location names the one it is in (parent). Spools lie only where nothing is below.

export const MAX_LEVELS = 6;   // like core::kMaxLevels

// [{ l, kids: [..] }] in the order of the list
export function treeOf(locations) {
  const kids = (parent) => locations.filter((l) => sameName(l.parent, parent)).map((l) => ({ l, kids: kids(l.name) }));
  return locations.filter((l) => !locations.some((p) => sameName(p.name, l.parent))).map((l) => ({ l, kids: kids(l.name) }));
}
export const isGroup = (locations, name) => locations.some((l) => sameName(l.parent, name));
// Where spools can lie.
export const leavesOf = (locations) => locations.filter((l) => !isGroup(locations, l.name));
// Can other locations be put into this one?
export const takesOthers = (locations, l) => !l.count || isGroup(locations, l.name);

// Names are unique and usually repeat where the location is. Below that one the repetition is left out:
// "Keller Regal links" in "Keller Regal" is "links".
export function shortName(name, parent) {
  if (!parent || !sameName(name.slice(0, parent.length), parent)) return name;
  const rest = name.slice(parent.length).match(/^[\s\-–/·,.:]+(\S.*)$/);
  return rest ? rest[1] : name;
}

// The locations below are next to each other as on the shelf: in the columns set there, without a setting two to four
// in one row; 0 = as many as there is room for.
export function columnsOf({ l, kids }) {
  return l.columns || (kids.length >= 2 && kids.length <= 4 && kids.every((k) => !k.kids.length) ? kids.length : 0);
}

// To arrange them (OrderDialog.svelte) the tree is a list of rows { name, depth }; the rows after one that are deeper
// lie in it and move along.
export const rowsOf = (tree, depth = 0) => tree.flatMap(({ l, kids }) => [{ name: l.name, depth }, ...rowsOf(kids, depth + 1)]);
export function blockEnd(rows, i) {
  let end = i + 1;
  while (end < rows.length && rows[end].depth > rows[i].depth) end++;
  return end;
}
// Position of the row it is in, -1 = topmost
export function parentAt(rows, i) {
  let up = i - 1;
  while (up >= 0 && rows[up].depth >= rows[i].depth) up--;
  return up;
}
const without = (rows, i) => [...rows.slice(0, i), ...rows.slice(blockEnd(rows, i))];
const heightOf = (rows, i) => Math.max(...rows.slice(i, blockEnd(rows, i)).map((r) => r.depth)) - rows[i].depth;
// The row i with everything in it to position `at` among the others
function put(rows, i, at, depth) {
  const rest = without(rows, i);
  const block = rows.slice(i, blockEnd(rows, i)).map((r) => ({ ...r, depth: r.depth + depth - rows[i].depth }));
  return [...rest.slice(0, at), ...block, ...rest.slice(at)];
}

// One step with the buttons; null = not possible. up, down: past its neighbour; out: behind the location it is in;
// in: into the neighbour before it. takes(name): can others be put into it?
export function step(rows, i, way, takes) {
  const { depth } = rows[i], end = blockEnd(rows, i), up = parentAt(rows, i);
  let before = i - 1;   // the neighbour before it
  while (before > up && rows[before].depth > depth) before--;
  if (way === 'up') return before > up ? put(rows, i, before, depth) : null;
  if (way === 'down') return rows[end]?.depth === depth ? put(rows, i, i + blockEnd(rows, end) - end, depth) : null;
  if (way === 'out') return up >= 0 ? put(rows, i, blockEnd(rows, up) - (end - i), depth - 1) : null;
  if (before <= up || depth + heightOf(rows, i) + 1 >= MAX_LEVELS) return null;
  return before < i - 1 || takes(rows[before].name) ? put(rows, i, i, depth + 1) : null;
}

// Dragged over the row `over`, wanted at this depth. It gets the nearest one that is possible there.
export function dragTo(rows, i, over, depth, takes) {
  const end = blockEnd(rows, i), rest = without(rows, i);
  const at = over < i ? over : over >= end ? over - (end - i) + 1 : i;
  const before = rest[at - 1], after = rest[at];
  const least = after?.depth ?? 0;
  const most = Math.min(!before ? 0 : before.depth + (least > before.depth || takes(before.name) ? 1 : 0), MAX_LEVELS - 1 - heightOf(rows, i));
  return least > most ? rows : put(rows, i, at, Math.max(least, Math.min(most, depth)));
}

// By name within each location, "Regal 2" before "Regal 10".
export function alphabetical(rows) {
  const blocks = [];
  for (let i = 0; i < rows.length; i = blockEnd(rows, i)) blocks.push(rows.slice(i, blockEnd(rows, i)));
  return blocks.sort((a, b) => a[0].name.localeCompare(b[0].name, undefined, { sensitivity: 'base', numeric: true }))
    .flatMap(([first, ...rest]) => [first, ...alphabetical(rest)]);
}

// Free place numbers of a location (ignoring the spool exceptId). [] for locations without numbers.
export function freePlaces(loc, spools, exceptId = 0) {
  if (!loc || !loc.places) return [];
  const used = new Set(spools
    .filter((s) => !s.archived && s.id !== exceptId && s.place > 0 && sameName(s.location, loc.name))
    .flatMap((s) => Array.from({ length: Math.max(0, Math.min(lastPlace(s), loc.places) - s.place + 1) }, (_, i) => s.place + i)));
  const out = [];
  for (let p = 1; p <= loc.places; p++) if (!used.has(p)) out.push(p);
  return out;
}

// Room for n spools next to each other, from `first` on? free: list of freePlaces.
export const fits = (free, first, n = 1) => Array.from({ length: n }, (_, i) => first + i).every((p) => free.includes(p));
// The first place from which on n spools fit, 0 = nowhere.
export const firstFit = (free, n = 1) => free.find((p) => fits(free, p, n)) ?? 0;

// "1, 2, 5–9, 12" for a sorted list of place numbers.
export function ranges(list) {
  const parts = [];
  for (let i = 0; i < list.length; i++) {
    let j = i;
    while (j + 1 < list.length && list[j + 1] === list[j] + 1) j++;
    parts.push(j > i + 1 ? `${list[i]}–${list[j]}` : j === i + 1 ? `${list[i]}, ${list[j]}` : `${list[i]}`);
    i = j;
  }
  return parts.join(', ');
}

// Where is the spool? kind: 'ams' (slot = name of the slot), 'out' (has a location but is not there),
// 'stored' (at its location), 'none' (no location).
export function whereIs(s, slotName) {
  if (slotName) return { kind: 'ams', slot: slotName };
  if (s.out && s.location) return { kind: 'out' };
  if (s.location) return { kind: 'stored' };
  return { kind: 'none' };
}

// Spool -> name of the AMS slot, from the reply of /api/ams (assignments of all printers).
export const slotMap = (ams) => Object.fromEntries((ams?.assigned ?? []).map((a) => [a.spool_id, a.name]));
