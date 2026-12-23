// QR codes after ISO/IEC 18004: byte mode, error correction M, versions 1 to 6 (up to 106 bytes, enough
// for the address of a spool). Plain JavaScript (tests/qr.test.mjs).

// Per version: codewords in total, error correction codewords per block, blocks (all of the same length up to version 6).
const TOTAL = [0, 26, 44, 70, 100, 134, 172], EC = [0, 10, 16, 26, 18, 24, 16], BLOCKS = [0, 1, 1, 1, 2, 2, 4];
const capacity = (v) => TOTAL[v] - EC[v] * BLOCKS[v];

// Arithmetic in GF(256) with the polynomial x^8 + x^4 + x^3 + x^2 + 1.
const EXP = new Uint8Array(512), LOG = new Uint8Array(256);
for (let i = 0, x = 1; i < 255; i++) {
  EXP[i] = EXP[i + 255] = x;
  LOG[x] = i;
  x = (x << 1) ^ (x & 128 ? 0x11d : 0);
}
const mul = (a, b) => (a && b ? EXP[LOG[a] + LOG[b]] : 0);

// Reed-Solomon: remainder of data divided by the generator polynomial (x - 1)(x - a)…(x - a^(n-1)).
export function remainder(data, n) {
  let gen = [1];
  for (let i = 0; i < n; i++) {
    const next = [...gen, 0];
    gen.forEach((g, k) => (next[k + 1] ^= mul(g, EXP[i])));
    gen = next;
  }
  const rest = new Array(n).fill(0);
  for (const d of data) {
    const f = d ^ rest.shift();
    rest.push(0);
    if (f) for (let k = 0; k < n; k++) rest[k] ^= mul(gen[k + 1], f);
  }
  return rest;
}

const MASKS = [
  (r, c) => (r + c) % 2, (r) => r % 2, (r, c) => c % 3, (r, c) => (r + c) % 3,
  (r, c) => ((r >> 1) + Math.floor(c / 3)) % 2, (r, c) => ((r * c) % 2) + ((r * c) % 3),
  (r, c) => (((r * c) % 2) + ((r * c) % 3)) % 2, (r, c) => (((r + c) % 2) + ((r * c) % 3)) % 2,
];

// All codewords in the order in which they are placed: blocks interleaved, then their error correction.
function codewords(bytes, v) {
  const cap = capacity(v), bits = [];
  const put = (value, n) => { for (let i = n - 1; i >= 0; i--) bits.push((value >> i) & 1); };
  put(4, 4);
  put(bytes.length, 8);
  for (const b of bytes) put(b, 8);
  put(0, Math.min(4, cap * 8 - bits.length));
  while (bits.length % 8) bits.push(0);
  const data = [];
  for (let i = 0; i < bits.length; i += 8) data.push(bits.slice(i, i + 8).reduce((a, b) => a * 2 + b, 0));
  for (let pad = 0xec; data.length < cap; pad ^= 0xec ^ 0x11) data.push(pad);
  const len = cap / BLOCKS[v], blocks = Array.from({ length: BLOCKS[v] }, (_, i) => data.slice(i * len, (i + 1) * len));
  const weave = (rows) => rows[0].flatMap((_, k) => rows.map((r) => r[k]));
  return [...weave(blocks), ...weave(blocks.map((b) => remainder(b, EC[v])))];
}

// How hard a pattern is to read: long runs, 2x2 areas, look-alikes of the corner marks, uneven share of black.
function penalty(m) {
  const n = m.length;
  let p = 0, dark = 0;
  const LOOK = ['10111010000', '00001011101'];
  for (const line of [...m, ...m.map((_, c) => m.map((row) => row[c]))]) {
    const s = line.map((x) => (x ? '1' : '0')).join('');
    for (const run of s.match(/0{5,}|1{5,}/g) ?? []) p += run.length - 2;
    for (let i = 0; i + 11 <= n; i++) if (LOOK.includes(s.slice(i, i + 11))) p += 40;
  }
  for (let r = 0; r < n; r++) {
    for (let c = 0; c < n; c++) {
      dark += m[r][c] ? 1 : 0;
      if (r && c && m[r][c] === m[r - 1][c] && m[r][c] === m[r][c - 1] && m[r][c] === m[r - 1][c - 1]) p += 3;
    }
  }
  return p + Math.floor(Math.abs((dark * 100) / (n * n) - 50) / 5) * 10;
}

// Matrix of booleans (true = dark) without the light border of 4 modules. mask: only for the tests.
export function qr(text, mask = -1) {
  const bytes = [...new TextEncoder().encode(text)];
  const v = [1, 2, 3, 4, 5, 6].find((x) => bytes.length + 2 <= capacity(x));
  if (!v) throw new RangeError('text too long for a QR code');
  const n = 17 + 4 * v;
  const m = Array.from({ length: n }, () => new Array(n).fill(false)), fixed = m.map((r) => [...r]);
  const set = (r, c, on) => { if (r >= 0 && c >= 0 && r < n && c < n) { m[r][c] = !!on; fixed[r][c] = true; } };
  const square = (r0, c0, size) => {   // rings around the centre: corner marks (4) and the small one (2)
    for (let r = -size; r <= size; r++) for (let c = -size; c <= size; c++) {
      const d = Math.max(Math.abs(r), Math.abs(c));
      set(r0 + r, c0 + c, size === 4 ? d !== 2 && d !== 4 : d !== 1);
    }
  };
  for (let i = 0; i < n; i++) { set(6, i, i % 2 === 0); set(i, 6, i % 2 === 0); }
  square(3, 3, 4); square(3, n - 4, 4); square(n - 4, 3, 4);
  if (v > 1) square(n - 7, n - 7, 2);
  const format = (k) => {   // error correction M = 00, mask, 10 check bits
    let rest = k << 10;
    for (let i = 4; i >= 0; i--) if ((rest >> (i + 10)) & 1) rest ^= 0x537 << i;
    const bits = ((k << 10) | rest) ^ 0x5412, bit = (i) => (bits >> i) & 1;
    for (let i = 0; i < 15; i++) {
      if (i < 8) { set(i < 6 ? i : i + 1, 8, bit(i)); set(8, n - 1 - i, bit(i)); }
      else { set(8, i === 8 ? 7 : 14 - i, bit(i)); set(n - 15 + i, 8, bit(i)); }
    }
    set(n - 8, 8, true);
  };
  format(0);
  // Two columns at a time from the right, up and down in turn; column 6 is the timing line.
  const words = codewords(bytes, v);
  let k = 0;
  for (let right = n - 1, up = true; right > 0; right -= 2, up = !up) {
    if (right === 6) right--;
    for (let i = 0; i < n; i++) for (const c of [right, right - 1]) {
      const r = up ? n - 1 - i : i;
      if (fixed[r][c]) continue;
      m[r][c] = !!((words[k >> 3] ?? 0) & (128 >> (k & 7)));
      k++;
    }
  }
  const plain = m.map((r) => [...r]);
  const masked = (i) => {
    format(i);
    for (let r = 0; r < n; r++) for (let c = 0; c < n; c++) if (!fixed[r][c]) m[r][c] = plain[r][c] !== (MASKS[i](r, c) === 0);
    return m.map((r) => [...r]);
  };
  if (mask >= 0) return masked(mask);
  const all = MASKS.map((_, i) => masked(i)), points = all.map(penalty);
  return all[points.indexOf(Math.min(...points))];
}

// One path for an SVG of n x n units: a rectangle per run of dark modules.
export function qrPath(m) {
  let d = '';
  m.forEach((row, r) => {
    for (let c = 0; c < row.length; c++) {
      if (!row[c]) continue;
      const from = c;
      while (row[c + 1]) c++;
      d += `M${from} ${r}h${c + 1 - from}v1H${from}z`;
    }
  });
  return d;
}
