import assert from 'node:assert/strict';
import test from 'node:test';
import { actionsFor, finishText, replyState } from '../src/lib/jobctl.js';

test('commands per state', () => {
  assert.deepEqual(actionsFor('RUNNING'), ['pause', 'stop']);
  assert.deepEqual(actionsFor('PAUSE'), ['resume', 'stop']);
  assert.deepEqual(actionsFor('PREPARE'), ['stop']);
  for (const s of ['IDLE', 'FINISH', 'FAILED', '', undefined]) assert.deepEqual(actionsFor(s), []);
});

test('answer of the printer', () => {
  const w = { base: 3, until: 1000 };
  assert.equal(replyState(w, { cmd_seq: 3 }, 500), 'waiting');
  assert.equal(replyState(w, { cmd_seq: 3 }, 1000), 'none');
  assert.equal(replyState(w, { cmd_seq: 4, last_cmd_result: 'success' }, 2000), 'ok');
  assert.equal(replyState(w, { cmd_seq: 4, last_cmd_result: 'not_sent' }, 500), 'failed');
  assert.equal(replyState({ base: 0, until: 1000 }, {}, 500), 'waiting');
});

test('end time', () => {
  assert.equal(finishText('2026-12-22 15:42', '2026-12-22 11:00:00', 'de'), '15:42');
  assert.match(finishText('2026-12-23 02:10', '2026-12-22 23:50:00', 'de'), /23\.12\..*02:10/);
  assert.equal(finishText(undefined, '2026-12-22 11:00:00', 'de'), '');
});
