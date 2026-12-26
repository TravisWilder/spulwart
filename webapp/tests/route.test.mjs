import test from 'node:test';
import assert from 'node:assert/strict';
import { locationOf, parseHash, printerTab, settingsHash, settingsPart } from '../src/lib/route.js';

const tabs = ['inventory', 'storage', 'overview', 'status', 'settings'];

test('tabs and sub-tabs', () => {
  assert.deepEqual(parseHash('#status', tabs), { tab: 'status' });
  assert.deepEqual(parseHash('#settings', tabs), { tab: 'settings' });
  assert.deepEqual(parseHash('#settings/network', tabs), { tab: 'settings', sub: 'network' });
  assert.deepEqual(parseHash('#settings/gibtsnicht', tabs), { tab: 'settings' });
});

test('tabs of the printer settings', () => {
  assert.deepEqual(parseHash('#settings/printer', tabs), { tab: 'settings', sub: 'printer' });
  for (const part of ['all', 'new', '0', '2']) {
    assert.equal(settingsHash('printer', part), `#settings/printer/${part}`);
    assert.deepEqual(parseHash(settingsHash('printer', part), tabs), { tab: 'settings', sub: 'printer', part });
  }
  assert.equal(settingsHash('printer', 0), '#settings/printer/0');   // the first printer has the number 0
  assert.equal(settingsHash('printer', ''), '#settings/printer');
  assert.equal(settingsHash('scale', '0'), '#settings/scale');   // no tabs of its own
  assert.deepEqual(parseHash('#settings/printer/x', tabs), { tab: 'settings', sub: 'printer' });
  assert.deepEqual(parseHash('#settings/scale/0', tabs), { tab: 'settings', sub: 'scale' });
});

test('fixed tabs inside General and APIs', () => {
  assert.deepEqual(parseHash('#settings/general', tabs), { tab: 'settings', sub: 'general' });
  for (const [sub, part] of [['general', 'web'], ['general', 'display'], ['general', 'language'], ['general', 'spools'], ['apis', 'keys'], ['apis', 'ha'], ['apis', 'light']]) {
    assert.equal(settingsHash(sub, part), `#settings/${sub}/${part}`);
    assert.deepEqual(parseHash(settingsHash(sub, part), tabs), { tab: 'settings', sub, part });
    assert.equal(settingsPart(sub, part), part);
  }
  assert.equal(settingsHash('general', undefined), '#settings/general');
  assert.equal(settingsHash('general', 'keys'), '#settings/general');   // belongs to the other one
  assert.deepEqual(parseHash('#settings/general/keys', tabs), { tab: 'settings', sub: 'general' });
  assert.equal(settingsPart('general', undefined), 'web');
  assert.equal(settingsPart('apis', 'web'), 'keys');
  assert.equal(settingsPart('scale', ''), '');
  assert.equal(settingsPart('printer', '0'), '0');
});

test('addresses from before 0.41 lead to the tabs in APIs', () => {
  assert.deepEqual(parseHash('#settings/access', tabs), { tab: 'settings', sub: 'apis', part: 'keys' });
  assert.deepEqual(parseHash('#settings/ha', tabs), { tab: 'settings', sub: 'apis', part: 'ha' });
  assert.deepEqual(parseHash('#settings/light', tabs), { tab: 'settings', sub: 'apis', part: 'light' });
  assert.deepEqual(parseHash('#settings/constructor', tabs), { tab: 'settings' });
});

test('which printer tab is shown', () => {
  const list = [{ id: 0 }, { id: 2 }];
  assert.equal(printerTab('', list), 'all');
  assert.equal(printerTab('0', list), 0);
  assert.equal(printerTab('2', list), 2);
  assert.equal(printerTab('1', list), 'all');   // removed meanwhile
  assert.equal(printerTab('new', list), 'new');
  assert.equal(printerTab('', []), 'new');      // nothing set up yet: straight to the form
  assert.equal(printerTab('0', []), 'new');
  assert.equal(printerTab('all', []), 'all');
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
