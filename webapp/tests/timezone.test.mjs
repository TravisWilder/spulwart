import test from 'node:test';
import assert from 'node:assert/strict';
import { RULES, ALIASES } from '../src/lib/tzdata.js';
import { regions, regionOf, zonesIn, find, resolve, cityLabel, timeThere } from '../src/lib/timezone.js';

const BERLIN = 'CET-1CEST,M3.5.0,M10.5.0/3';

test('every city appears exactly once, in a known region, with a short rule', () => {
  const all = Object.values(RULES).flatMap((z) => z.split(' '));
  assert.equal(new Set(all).size, all.length);
  assert.equal(regions.flatMap((r) => zonesIn(r, 'de')).length, all.length);
  for (const n of all) assert.ok(regions.includes(regionOf(n)) && n.length <= 47, n);
  for (const p of Object.keys(RULES)) assert.ok(p.length <= 63, p);
  for (const a of Object.keys(ALIASES)) assert.ok(find(a), a);
});

test('city for the stored rule', () => {
  assert.equal(resolve(BERLIN, 'Europe/Vienna', null), 'Europe/Vienna');
  assert.equal(resolve(BERLIN, '', null), 'Europe/Berlin');
  assert.equal(resolve(BERLIN, '', find('Europe/Zurich')), 'Europe/Zurich');
  assert.equal(resolve(BERLIN, 'Asia/Tokyo', null), 'Europe/Berlin');   // name does not match the rule
  assert.equal(resolve('XYZ-3', '', find('Europe/Zurich')), null);
  assert.equal(resolve('constructor', '', null), null);
});

test('names and time of day', () => {
  assert.equal(cityLabel('Europe/Vienna', 'de'), 'Wien');
  assert.equal(cityLabel('Europe/Vienna', 'en'), 'Vienna');
  assert.equal(cityLabel('America/Argentina/Buenos_Aires', 'de'), 'Argentina / Buenos Aires');
  assert.equal(timeThere('Asia/Tokyo', 'de', new Date('2026-01-01T00:00:00Z')), '09:00 (UTC+9)');
  assert.equal(timeThere('Gibts/Nicht', 'de'), '');
});

// Rule against Node's time zone data: offset from UTC in January and July.
test('rules match the time zone data', () => {
  const offset = (name, d) => {
    const v = new Intl.DateTimeFormat('en', { timeZone: name, timeZoneName: 'longOffset' }).formatToParts(d).find((p) => p.type === 'timeZoneName').value;
    const m = /GMT(?:([+-])(\d+):(\d+))?/.exec(v);
    return m[1] ? (m[1] === '-' ? -1 : 1) * (+m[2] * 60 + +m[3]) : 0;
  };
  const name = '(?:<[^>]+>|[A-Za-z]+)', off = '([+-]?\\d+)(?::(\\d+))?';
  // POSIX counts west as positive; "0 -" avoids -0.
  const minutes = (h, m) => 0 - (Math.abs(+h) * 60 + +(m || 0)) * (h.startsWith('-') ? -1 : 1);
  for (const n of ['Europe/Berlin', 'America/New_York', 'Asia/Kolkata', 'Australia/Sydney', 'Asia/Tokyo', 'Europe/London']) {
    const rule = find(n).posix;
    const m = new RegExp(`^${name}${off}(?:${name})?`).exec(rule);
    const std = minutes(m[1], m[2]);
    const got = [offset(n, new Date('2026-01-15T12:00Z')), offset(n, new Date('2026-07-15T12:00Z'))];
    assert.equal(Math.min(...got), std, `${n} ${rule}`);
    assert.equal(got[0] !== got[1], rule.includes(','), `${n} ${rule}`);
  }
});
