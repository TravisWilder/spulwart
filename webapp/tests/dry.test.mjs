// Tests for drying in the AMS. Made-up data only.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { clampChoice, leftText } from '../src/lib/dry.js';

test('remaining time', () => {
  assert.equal(leftText(719), '11:59');
  assert.equal(leftText(5), '0:05');
});

test('choice stays within the allowed range', () => {
  const dry = { temp: 45, hours: 12, min_temp: 45, max_temp: 50 };
  assert.deepEqual(clampChoice(dry, 0, 0), { temp: 45, hours: 12 });
  assert.deepEqual(clampChoice(dry, 65, 30), { temp: 50, hours: 24 });
  assert.deepEqual(clampChoice(dry, 50, 8), { temp: 50, hours: 8 });
  assert.deepEqual(clampChoice(dry, 50, null), { temp: 50, hours: 12 });
});
