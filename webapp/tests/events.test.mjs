// Tests for the event list. Made-up data only.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { eventText, eventTime } from '../src/lib/events.js';

const T = { ev_used: 'Spule {id}: {v} g', ev_boot: 'Start ({text})', ev_boot_crash: 'Absturz', ev_command: 'Befehl: {text}', ev_command_ok: 'ok', ev_assigned: '{id} in {slot}', ev_plug_off: 'Dose aus{text}', ev_plug_by_auto: '(nach dem Druck)', ev_plug_on_ht: 'Dose {u} an{text}', ev_dry_start: '{text} trocknet{v}{now}', ev_dry_end: '{text} fertig{now}', ev_dry_set: 'Soll {v} °C', ev_dry_now: ', im AMS {v}', ev_dry_rh: 'Feuchte {v} %' };
const t = (k, v) => Object.entries(v ?? {}).reduce((s, [a, b]) => s.replaceAll(`{${a}}`, b), T[k] ?? k);
const fmt = (v, d) => v.toFixed(d);

test('text', () => {
  assert.equal(eventText({ kind: 'used', spool: 7, value: 123 }, t, fmt), 'Spule 7: 12.3 g');
  assert.equal(eventText({ kind: 'boot', text: 'crash' }, t, fmt), 'Start (Absturz)');
  assert.equal(eventText({ kind: 'boot', text: 'neu' }, t, fmt), 'Start (neu)');
  assert.equal(eventText({ kind: 'command', text: 'success' }, t, fmt), 'Befehl: ok');
  assert.equal(eventText({ kind: 'assigned', spool: 3, slot: 'A2' }, t, fmt), '3 in A2');
  assert.equal(eventText({ kind: 'plug_off' }, t, fmt), 'Dose aus');
  assert.equal(eventText({ kind: 'plug_off', text: 'auto' }, t, fmt), 'Dose aus (nach dem Druck)');
  assert.equal(eventText({ kind: 'plug_on', text: 'auto', value: 129 }, t, fmt), 'Dose AMS HT-B an (nach dem Druck)');
  assert.equal(eventText({ kind: 'plug_on', value: 1 }, t, fmt), 'Dose AMS-A an');
  assert.equal(eventText({ kind: 'dry_start', text: 'AMS-A', value: 45 }, t, fmt), 'AMS-A trocknet (Soll 45 °C)');
  assert.equal(eventText({ kind: 'dry_start', text: 'AMS-A', value: 45, temp: 26, rh: 23 }, t, fmt), 'AMS-A trocknet (Soll 45 °C), im AMS 26 °C, Feuchte 23 %');
  assert.equal(eventText({ kind: 'dry_end', text: 'AMS-A', temp: 0, rh: 20 }, t, fmt), 'AMS-A fertig, im AMS 0 °C, Feuchte 20 %');
  assert.equal(eventText({ kind: 'dry_end', text: 'AMS-A', rh: 20 }, t, fmt), 'AMS-A fertig, im AMS Feuchte 20 %');
  assert.equal(eventText({ kind: 'dry_end', text: 'AMS-A' }, t, fmt), 'AMS-A fertig');
  assert.equal(eventText({ kind: 'dry_start', text: 'AMS-A' }, t, fmt), 'AMS-A trocknet');
  assert.equal(eventText({ kind: 'command', text: 'success', printer: 1 }, t, fmt), 'P2: Befehl: ok');
});

test('time from the uptime when the device clock is not set', () => {
  const now = new Date(2026, 0, 5, 12, 0, 0).getTime();
  assert.equal(eventTime({ up: 40 }, 100, now), '05.01. 11:59:00');
  assert.equal(eventTime({ up: 40, time: now / 1000 }, 100, now), '05.01. 12:00:00');
});
