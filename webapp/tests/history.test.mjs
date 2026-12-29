// Tests for the history of a spool. Made-up data only.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { duration, historyLine, historyRows, inGroup, newestFirst } from '../src/lib/history.js';

// The German texts as they are in the app
const src = readFileSync(new URL('../src/lib/i18n.svelte.js', import.meta.url), 'utf8');
const T = Object.fromEntries([...src.slice(src.indexOf('\n  de: {'), src.indexOf('\n  en: {')).matchAll(/\b(hist_\w+|loc_place_n): (["'])(.*?)\2,/g)].map((m) => [m[1], m[3]]));
const t = (k, v) => { assert.ok(k in T, k); return Object.entries(v ?? {}).reduce((s, [a, b]) => s.replaceAll(`{${a}}`, b), T[k]); };
const fmt = (v, d = 0) => v.toFixed(d).replace('.', ',');
const line = (e) => { const l = historyLine(e, t, fmt, () => '24.12.2026'); return [l.title, l.what, l.detail, l.change, l.left].join('|') + (l.warn ? '|!' : ''); };
const A1 = { slot: 0, where: 'A1', ams: 'AMS-A' };

test('as in the draft', () => {
  assert.equal(line({ kind: 'printed', ...A1, name: 'Halterung', delta_g: -31.4, left_g: 742 }), 'Gedruckt|Halterung|fertig · Fach A1|−31 g|742 g');
  assert.equal(line({ kind: 'dried', ...A1, minutes: 480, temp: 45, rh_before: 34, rh_after: 22 }), 'Getrocknet|8 h bei 45°|AMS-A · Feuchte 34 → 22 %||');
  assert.equal(line({ kind: 'dried', ...A1, minutes: 70, temp: 45, too_short: true }), 'Trocknen abgebrochen|nach 1 h 10 min|AMS-A, 45° · zu kurz, zählt nicht als getrocknet|||!');
  assert.equal(line({ kind: 'loaded', ...A1, from: 'Regal', from_place: 3 }), 'Ins AMS|Fach A1|aus Regal · Platz 3||');
  assert.equal(line({ kind: 'weighed', gross_g: 968, delta_g: -4, left_g: 773 }), 'Gewogen|968 g mit Spule|4 g weniger als berechnet|−4 g|773 g');
  assert.equal(line({ kind: 'unloaded', ...A1, minutes: 6 * 1440 + 100, rh_min: 19, rh_max: 34, rh_avg: 26 }), 'Aus dem AMS|nach 6 Tagen in A1|Feuchte 19 bis 34 %, im Mittel 26 %||');
  assert.equal(line({ kind: 'printed', ...A1, name: 'Gehäuse', failed: true, layer: 84, layers: 210, delta_g: -12, left_g: 777 }), 'Gedruckt|Gehäuse|abgebrochen bei Schicht 84 von 210 · Fach A1|−12 g|777 g');
  assert.equal(line({ kind: 'moved', from: 'Trockenbox', to: 'Regal', place: 3 }), 'Lagerort geändert|Trockenbox → Regal · Platz 3|||');
  assert.equal(line({ kind: 'created', to: 'Trockenbox', left_g: 1000 }), 'Angelegt|neue Spule|Trockenbox||1000 g');
});

test('everything else there is', () => {
  assert.equal(line({ kind: 'printed', ...A1, unknown: true, failed: true, left_g: 5 }), 'Gedruckt||abgebrochen · Fach A1 · Menge unbekannt, bitte wiegen||5 g');
  assert.equal(line({ kind: 'printed', ...A1, end_unknown: true, unknown: true }), 'Gedruckt||Fach A1 · Menge unbekannt, bitte wiegen||');
  assert.equal(line({ kind: 'printed', ...A1, name: 'x', refill: true, estimated: true, delta_g: -3.4 }), 'Gedruckt|x|fertig · Fach A1 · als Nachschub · geschätzt, bitte wiegen|−3,4 g|');
  assert.equal(line({ kind: 'printed', ...A1, ran_out: true, delta_g: -81, left_g: 0 }), 'Gedruckt||fertig · Fach A1 · Spule leer gedruckt|−81 g|0 g');
  assert.equal(line({ kind: 'dried', ...A1, minutes: 360, temp: 30, too_cold: true }), 'Zu kalt getrocknet|6 h bei 30°|AMS-A · zählt nicht als getrocknet|||!');
  assert.equal(line({ kind: 'dried', ...A1, minutes: 360, at_least: true, rh_before: 40 }), 'Getrocknet|mindestens 6 h|AMS-A · Feuchte vorher 40 %||');
  assert.equal(line({ kind: 'dried', by_hand: true, dried: 1 }), 'Trocknung eingetragen|am 24.12.2026|||');
  assert.equal(line({ kind: 'loaded', slot: 65280, where: 'Ext 1' }), 'An den Drucker|Ext 1|||');
  assert.equal(line({ kind: 'unloaded', slot: 65280, where: 'Ext 1', minutes: 90 }), 'Vom Drucker genommen|nach 1 h 30 min in Ext 1|||');
  assert.equal(line({ kind: 'stay', ...A1 }), 'Im AMS|Fach A1|schon vor Beginn der Aufzeichnung||');
  assert.equal(line({ kind: 'stay', ...A1, minutes: 7 * 1440, at_least: true, rh_min: 20, rh_avg: 20, rh_max: 20 }), 'Im AMS|seit mindestens 7 Tagen in A1|Feuchte 20 %||');
  assert.equal(line({ kind: 'moved', from: 'Regal', from_place: 2 }), 'Lagerort geändert|Regal · Platz 2 → ohne Ort|||');
  assert.equal(line({ kind: 'moved', to: 'Regal' }), 'Lagerort geändert|Regal|||');
  assert.equal(line({ kind: 'stored', to: 'Regal', place: 1 }), 'Eingelagert|Regal · Platz 1|||');
  assert.equal(line({ kind: 'weighed', gross_g: 900, delta_g: 0, left_g: 700 }), 'Gewogen|900 g mit Spule|genau wie berechnet|±0 g|700 g');
  assert.equal(line({ kind: 'weighed', gross_g: 900 }), 'Gewogen|900 g mit Spule|||');
  assert.equal(line({ kind: 'weigh_undone', delta_g: 12, left_g: 712 }), 'Wiegen zurückgenommen|||+12 g|712 g');
  assert.equal(line({ kind: 'emptied', left_g: 35 }), 'Aufgebraucht||nach der Rechnung waren noch 35 g übrig||');
  assert.equal(line({ kind: 'emptied', left_g: 0 }), 'Aufgebraucht||||');
  assert.equal(line({ kind: 'split', spool: 98, count: 1 }), 'Eine Spule abgeteilt|#98|noch 1 Spule hier||');
  assert.equal(line({ kind: 'taken_off', spool: 40, to: 'Regal' }), 'Abgeteilt|vom Vorrat #40|Regal||');
  assert.equal(line({ kind: 'created', count: 3 }), 'Angelegt|Vorrat mit 3 Spulen|||');
  assert.equal(line({ kind: 'counted', count_before: 3, count: 5 }), 'Anzahl geändert|3 → 5 Spulen|||');
  for (const kind of ['adjusted', 'reused']) assert.ok(line({ kind }).length > 5);
});

test('duration', () => {
  assert.deepEqual([5, 60, 119, 600, 635, 2879, 2880, 10000].map((m) => duration(m, t)), ['5 min', '1 h', '1 h 59 min', '10 h', '10 h', '47 h', '2 Tagen', '7 Tagen']);
});

test('rows: the newest first, one day once, groups', () => {
  const at = (d, h, m = 0) => new Date(2026, 11, d, h, m).getTime() / 1000;
  const list = [{ kind: 'created', time: new Date(2025, 11, 31, 9).getTime() / 1000 }, { kind: 'loaded', ...A1, time: at(20, 8) }, { kind: 'dried', ...A1, minutes: 60, time: at(20, 12) },
    { kind: 'stored', to: 'Regal', time: at(22, 10) }, { kind: 'unloaded', ...A1, time: at(22, 10) }, { kind: 'printed' }];
  const rows = (g) => historyRows(list, g, { t, fmt, lang: 'de', now: at(24, 0) * 1000 });
  assert.deepEqual(rows('').map((r) => [r.day, r.time, r.title].join(' ')), ['–  Gedruckt', '22.12. 10:00 Eingelagert', ' 10:00 Aus dem AMS', '20.12. 12:00 Getrocknet', ' 08:00 Ins AMS', '31.12.25 09:00 Angelegt']);
  assert.deepEqual(rows('dry').map((r) => r.title), ['Getrocknet']);
  assert.deepEqual(rows('place').map((r) => r.title), ['Eingelagert', 'Aus dem AMS', 'Ins AMS', 'Angelegt']);
  assert.deepEqual(rows('use').map((r) => r.title), ['Gedruckt', 'Angelegt']);
  assert.ok(inGroup({ kind: 'unloaded', rh_avg: 20 }, 'dry'));
  assert.equal(newestFirst(list).length, 6);
  assert.equal(list[3].kind, 'stored');   // the list itself stays as it is
});
