// Labels for spools: sizes, fields and how the text fits. All lengths in mm.
// Plain JavaScript (tests/labels.test.mjs).

// Rolls of a label printer: one label per page.
export const ROLLS = [[62, 29], [57, 32], [50, 30], [40, 30], [40, 20], [30, 20]];
// Sheets on A4: columns, rows, label, margin of the first one, distance between them.
export const SHEETS = {
  a24: { cols: 3, rows: 8, w: 70, h: 37, left: 0, top: 0.5, gx: 0, gy: 0 },
  a21: { cols: 3, rows: 7, w: 63.5, h: 38.1, left: 7.2, top: 15.1, gx: 2.5, gy: 0 },
  a40: { cols: 4, rows: 10, w: 48.5, h: 25.4, left: 8, top: 21.5, gx: 0, gy: 0 },
};
// Rolls of the printer that Home Assistant drives (Niimbot B1, at most 50 mm wide), limits as in core/label.cpp.
export const HA_ROLLS = [[50, 30], [40, 30], [40, 20], [30, 20]];
export const HA_LIMIT = { w: [20, 50], h: [15, 200], spools: 20, copies: 20 };
export const FIELDS = ['qr', 'number', 'material', 'brand', 'color', 'temps', 'weight', 'location', 'note'];
const LIMIT = { w: [15, 200], h: [10, 280] };

const size = (v, [min, max], or) => { const n = Math.round(Number(v) * 10) / 10; return n >= min && n <= max ? n : or; };

// Saved settings (or anything else) -> valid settings.
export function validLabel(d) {
  const kind = ['roll', 'sheet', 'ha'].includes(d?.kind) ? d.kind : 'roll';
  const fields = Array.isArray(d?.fields) ? FIELDS.filter((f) => d.fields.includes(f)) : [];
  return {
    kind, w: size(d?.w, LIMIT.w, 50), h: size(d?.h, LIMIT.h, 30),
    sheet: Object.hasOwn(SHEETS, d?.sheet ?? '') ? d.sheet : 'a24',
    fields: fields.length ? fields : ['qr', 'number', 'material', 'brand', 'color', 'temps'],
  };
}
export const labelSize = (o) => (o.kind === 'sheet' ? [SHEETS[o.sheet].w, SHEETS[o.sheet].h] : [o.w, o.h]);

// Address in the QR code: the same as on the NFC tag (core::ndef::spool_url).
export const spoolUrl = (host, id) => `http://${host.includes('.') ? host : `${host}.local`}/#spool=${id}`;

const TEXT = {
  number: (s) => `#${s.id}`,
  material: (s) => [s.material, s.subtype].filter(Boolean).join(' '),
  brand: (s) => s.brand,
  color: (s) => s.color_name,
  temps: (s) => { const t = [s.nozzle_min_c, s.nozzle_max_c].filter((x) => x > 0); return t.length ? `${[...new Set(t)].join('–')} °C` : ''; },
  weight: (s) => (s.label_g > 0 ? `${s.label_g} g` : ''),
  location: (s) => [s.location, s.place > 0 ? s.place : ''].filter(Boolean).join(' · '),
  note: (s) => s.note,
};
const WEIGHT = { number: 1.7, material: 1.25 };
const LINE = 1.15, CHAR = 0.58, SMALLEST = 1.7, LARGEST = 4;

// Where the code goes and how large each line may be. What does not fit is left out from the end;
// a line that is too long gets smaller, down to the smallest readable size.
export function layout(s, o) {
  const [w, h] = labelSize(o), pad = Math.min(3, Math.max(1, Math.min(w, h) * 0.06));
  const withCode = o.fields.includes('qr'), tall = w < h * 1.2;
  let lines = o.fields.filter((f) => f !== 'qr').map((f) => ({ field: f, text: String(TEXT[f](s) ?? '').trim(), k: WEIGHT[f] ?? 1 })).filter((l) => l.text);
  const inner = [w - 2 * pad, h - 2 * pad];
  let code = 0, tw = inner[0], th = inner[1];
  if (withCode && !lines.length) code = Math.min(...inner);
  else if (withCode && tall) { code = Math.min(inner[0], inner[1] * 0.62); th -= code + pad; }
  else if (withCode) { code = Math.min(inner[1], inner[0] * 0.5); tw -= code + pad; }
  const base = () => Math.min(LARGEST, th / (LINE * lines.reduce((a, l) => a + l.k, 0)));
  while (lines.length > 1 && base() < SMALLEST) lines = lines.slice(0, -1);
  const b = lines.length ? base() : 0;
  return {
    w, h, pad, code, tall,
    lines: lines.map((l) => ({ field: l.field, text: l.text, size: Math.round(Math.max(Math.min(SMALLEST, b * l.k), Math.min(b * l.k, tw / (CHAR * l.text.length))) * 100) / 100 })),
  };
}

// Labels on pages: { w, h, labels: [{ spool, x, y }] }. skip: labels already used on the first sheet.
export function pages(spools, o, skip = 0) {
  if (o.kind !== 'sheet') return spools.map((spool) => ({ w: o.w, h: o.h, labels: [{ spool, x: 0, y: 0 }] }));
  const g = SHEETS[o.sheet], per = g.cols * g.rows, first = Math.min(per - 1, Math.max(0, Math.floor(skip) || 0));
  const out = [];
  spools.forEach((spool, i) => {
    const at = i + first, p = Math.floor(at / per), k = at % per;
    out[p] ??= { w: 210, h: 297, labels: [] };
    out[p].labels.push({ spool, x: g.left + (k % g.cols) * (g.w + g.gx), y: g.top + Math.floor(k / g.cols) * (g.h + g.gy) });
  });
  return out;
}

// Labels through Home Assistant. An ID nobody can guess: whoever knows it can print.
export const newHookId = () => `spulwart-${[...crypto.getRandomValues(new Uint8Array(16))].map((b) => b.toString(16).padStart(2, '0')).join('')}`;
// What was typed -> address of the webhook. IP address and port are enough, also copied from the browser with a
// page behind it: the ID is added. Without one (null) the device keeps the ID it has stored, a new one would not
// match the automation any more. Without http or https the device finds out which one it is.
export function hookUrl(typed, id) {
  const m = typed.trim().match(/^(https?:\/\/)?([^/]+)(\/.*)?$/i);
  if (!m) return typed.trim();
  const [, scheme = '', host, path = ''] = m;
  if (path.startsWith('/api/webhook/')) return `${scheme.toLowerCase()}${host}${path}`;
  return `${scheme.toLowerCase()}${host}${scheme || host.includes(':') ? '' : ':8123'}${id ? `/api/webhook/${id}` : ''}`;
}
// The automation for Home Assistant. Spulwart sends the finished label, so it never has to be changed.
export const automation = (id, name, printer) => `alias: ${name}
mode: queued
max: 20
triggers:
  - trigger: webhook
    webhook_id: "${id}"
    allowed_methods: [POST]
    local_only: true
actions:
  - action: niimbot.print
    target:
      device_id: ${printer}
    data: "{{ trigger.json.data }}"
`;
