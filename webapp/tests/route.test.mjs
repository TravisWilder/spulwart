import test from 'node:test';
import assert from 'node:assert/strict';
import { locationOf, parseHash } from '../src/lib/route.js';

const tabs = ['inventory', 'storage', 'overview', 'status', 'settings'];

test('tabs and sub-tabs', () => {
  assert.deepEqual(parseHash('#status', tabs), { tab: 'status' });
  assert.deepEqual(parseHash('#settings', tabs), { tab: 'settings' });
  assert.deepEqual(parseHash('#settings/network', tabs), { tab: 'settings', sub: 'network' });
  assert.deepEqual(parseHash('#settings/gibtsnicht', tabs), { tab: 'settings' });
});

test('old addresses of backup and update lead to the settings', () => {
  assert.deepEqual(parseHash('#backup', tabs), { tab: 'settings', sub: 'backup' });
  assert.deepEqual(parseHash('#update', tabs), { tab: 'settings', sub: 'update' });
});

test('spool link opens the inventory, unknown ones change nothing', () => {
  assert.deepEqual(parseHash('#spool=17', tabs), { tab: 'inventory' });
  assert.equal(parseHash('#spool=x', tabs), null);
  assert.equal(parseHash('', tabs), null);
  assert.equal(parseHash('#constructor', tabs), null);
});

test('address of a location tag', () => {
  assert.deepEqual(parseHash('#location=Regal%20A', ['storage']), { tab: 'storage' });
  assert.equal(locationOf('#location=Regal%20%C3%84%2F1'), 'Regal Ä/1');
  assert.equal(locationOf('#location=%E0%A4%A'), null);
  assert.equal(locationOf('#storage'), null);
});
