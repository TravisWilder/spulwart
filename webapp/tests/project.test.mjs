// Tests for the links to the repository. Made-up addresses only.
import { test } from 'node:test';
import assert from 'node:assert/strict';
import { emptySpoolsUrl, projectLinks, projectUrl } from '../src/lib/project.js';

const source = 'https://example.test/someone/spulwart/releases/latest/download/update.json';

test('repository from the update source', () => {
  assert.equal(projectUrl(source), 'https://example.test/someone/spulwart');
  for (const s of ['https://example.test/update.json', 'http://example.test/a/releases/x', '', undefined, null]) assert.equal(projectUrl(s), '');
});

test('links in the language of the page', () => {
  const links = Object.fromEntries(projectLinks(source, 'de'));
  assert.equal(links.info_repo, 'https://example.test/someone/spulwart');
  assert.equal(links.info_guide, 'https://example.test/someone/spulwart/blob/HEAD/docs/de/guide.md');
  assert.equal(links.info_releases, 'https://example.test/someone/spulwart/releases');
  assert.match(Object.fromEntries(projectLinks(source, 'en')).info_features, /\/docs\/en\/features\.md$/);
  assert.deepEqual(projectLinks('', 'de'), []);
});

test('list of empty spools', () => {
  assert.equal(emptySpoolsUrl(source, 'de'), 'https://example.test/someone/spulwart/blob/HEAD/docs/de/empty-spools.md');
  assert.match(emptySpoolsUrl(source, 'en'), /\/docs\/en\/empty-spools\.md$/);
  assert.equal(emptySpoolsUrl('', 'de'), '');
  assert.equal(emptySpoolsUrl('https://example.test/update.json', 'de'), '');
});
