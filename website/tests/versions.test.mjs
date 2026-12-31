import assert from 'node:assert/strict';
import test from 'node:test';
import { splitLegacyPages, splitPage } from '../scripts/lib/split.mjs';
import { parseTag, selectVersions, switchTarget } from '../scripts/lib/versions.mjs';

const tags = ['v0.4.8', 'v0.4.10', 'v0.4.9', 'v0.4.7', 'v0.4.10-beta.5', 'v0.5.0-alpha.1', 'v0.5.0-alpha.2', '0.4.9-beta.11', 'nightly'];

test('selects latest, two older, and the newest pre-release', () => {
  const v = selectVersions(tags);
  assert.deepEqual(v.map((x) => [x.tag, x.kind, x.base]), [
    ['v0.5.0-alpha.2', 'prerelease', '/v0.5.0-alpha.2/'],
    ['v0.4.10', 'latest', '/latest/'],
    ['v0.4.9', 'older', '/v0.4.9/'],
    ['v0.4.8', 'older', '/v0.4.8/'],
  ]);
});

test('drops pre-releases once the stable release exists', () => {
  assert.deepEqual(selectVersions([...tags, 'v0.5.0'], { older: 1 }).map((x) => x.tag), ['v0.5.0', 'v0.4.10']);
  assert.equal(selectVersions(tags, { older: 0 }).length, 2);
});

test('orders pre-release channels', () => {
  assert.equal(selectVersions(['v1.0.0', 'v1.1.0-rc.1', 'v1.1.0-beta.9', 'v1.1.0-alpha.20'])[0].tag, 'v1.1.0-rc.1');
  assert.equal(parseTag('v1.0.0-dev'), null);
  assert.throws(() => selectVersions(['v1.0.0-rc.1']));
});

test('switching keeps the page when it exists', () => {
  const t = { base: '/v1.0.0/', pages: ['', 'auth'] };
  assert.equal(switchTarget('auth', t), '/v1.0.0/auth/');
  assert.equal(switchTarget('missing', t), '/v1.0.0/');
});

test('splits old guides and tracks moved anchors', () => {
  const pages = [{ slug: 'api', file: 'api.md', source: 'api.md', legacy: true, body: 'Intro\n\n## Base URL\n\nA\n\n## System Endpoints\n\nB\n\n### Settings\n\nC\n\n#### SMTP\n\nD\n\n## Query Parameters\n\nE\n' }];
  const moved = splitLegacyPages(pages);
  assert.deepEqual(pages.map((p) => p.slug).sort(), ['api', 'query', 'sys', 'sys/settings']);
  assert.deepEqual(moved.get('api#smtp'), { slug: 'sys/settings', anchor: 'smtp' });
  assert.deepEqual(moved.get('api#query-parameters'), { slug: 'query', anchor: '' });
  assert.match(pages[0].body, /## In this section/);
});

test('leaves guides without known sections alone', () => {
  assert.equal(splitPage('auth', '## Other\n').rest, '## Other\n');
});
