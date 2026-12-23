// Color list in the spool dialog: basic colors (our own values) and the colors of the user's own
// spools. Plain JavaScript, tested with node (tests/colors.test.mjs).

export const PALETTE = [
  ['#ffffff', 'Weiß', 'White'], ['#f3efe2', 'Natur', 'Natural'], ['#e3cfa4', 'Beige', 'Beige'], ['#c3c7cb', 'Hellgrau', 'Light grey'],
  ['#a7abb0', 'Silber', 'Silver'], ['#808080', 'Grau', 'Grey'], ['#45484c', 'Dunkelgrau', 'Dark grey'], ['#000000', 'Schwarz', 'Black'],
  ['#fdd835', 'Gelb', 'Yellow'], ['#c9a227', 'Gold', 'Gold'], ['#f57c00', 'Orange', 'Orange'], ['#d32f2f', 'Rot', 'Red'],
  ['#8b1a1a', 'Dunkelrot', 'Dark red'], ['#f48fb1', 'Rosa', 'Pink'], ['#d81b60', 'Magenta', 'Magenta'], ['#7b1fa2', 'Violett', 'Purple'],
  ['#4fc3f7', 'Hellblau', 'Light blue'], ['#1565c0', 'Blau', 'Blue'], ['#0d2a5c', 'Dunkelblau', 'Dark blue'], ['#26a69a', 'Türkis', 'Turquoise'],
  ['#8bc34a', 'Hellgrün', 'Light green'], ['#2e7d32', 'Grün', 'Green'], ['#6b7b2a', 'Oliv', 'Olive'], ['#6d4c41', 'Braun', 'Brown'],
  ['#b56a3a', 'Kupfer', 'Copper'], ['#8c6a3b', 'Bronze', 'Bronze'],
];

export const paletteColors = (lang) => PALETTE.map(([hex, de, en]) => ({ colors: [hex], name: lang === 'de' ? de : en }));
export const isPaletteName = (name) => PALETTE.some(([, de, en]) => name === de || name === en);

// "1565C0", "#1565c0" or short "#16c" -> "#1565c0"; null = not a color code.
export function parseHex(text) {
  const m = String(text ?? '').trim().match(/^#?([0-9a-f]{3}|[0-9a-f]{6})$/i);
  if (!m) return null;
  const h = m[1].toLowerCase();
  return '#' + (h.length === 3 ? [...h].map((c) => c + c).join('') : h);
}

// Colors of the user's own spools without duplicates: same brand and same material first,
// then same brand, same material, the rest.
export function ownColors(spools, { brand = '', material = '', exceptId = 0 } = {}) {
  const low = (s) => (s ?? '').trim().toLowerCase();
  const b = low(brand), m = low(material);
  const seen = new Map();
  for (const s of spools) {
    if (s.id === exceptId || !s.colors?.length) continue;
    const name = (s.color_name ?? '').trim();
    const key = `${s.colors.join(',')}|${name.toLowerCase()}`;
    const rank = (b && low(s.brand) === b ? 0 : 2) + (m && low(s.material) === m ? 0 : 1);
    const old = seen.get(key);
    if (!old || rank < old.rank) seen.set(key, { colors: [...s.colors], alpha: s.alpha?.length ? [...s.alpha] : [], name, brand: s.brand ?? '', rank });
  }
  return [...seen.values()].sort((x, y) => x.rank - y.rank || x.name.localeCompare(y.name));
}
