import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { addSdkPages, loadGuide, matchSdk, nearestWithDocs, targetVersion } from '../scripts/lib/sdk.mjs';
import { selectVersions } from '../scripts/lib/versions.mjs';
import { generateReference } from '../scripts/sdk/generate.mjs';

const releases = selectVersions(['v0.4.8', 'v0.4.9', 'v0.4.10', 'v0.5.0-alpha.2']);
const by = (tag) => releases.find((r) => r.tag === tag);
const match = (tag, sdkTags) => matchSdk(by(tag), releases, sdkTags);
const sdk = { id: 'python', name: 'Python', repo: 'o/sdk', branch: 'master' };

function tree(files) {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'mb-sdk-'));
  for (const [f, text] of Object.entries(files)) {
    fs.mkdirSync(path.dirname(path.join(dir, f)), { recursive: true });
    fs.writeFileSync(path.join(dir, f), text);
  }
  return dir;
}

test('prefers the same SDK tag', () => {
  assert.deepEqual(match('v0.4.9', ['v0.4.8', 'v0.4.9']), { ref: 'v0.4.9', match: 'exact' });
});

test('falls back to the newest earlier tag in the same minor line', () => {
  assert.deepEqual(match('v0.4.10', ['v0.4.2', 'v0.4.7', 'v0.4.11']), { ref: 'v0.4.7', match: 'earlier' });
  assert.equal(match('v0.4.9', ['v0.3.9', 'v0.4.10']), null);
});

test('uses the main branch for the newest version', () => {
  assert.deepEqual(match('v0.5.0-alpha.2', ['v0.4.9']), { ref: 'master', match: 'branch' });
});

test('uses the main branch on latest only while no SDK tag is that old', () => {
  assert.deepEqual(match('v0.4.10', ['v0.5.0-alpha.2']), { ref: 'master', match: 'preview' });
  assert.deepEqual(match('v0.4.10', []), { ref: 'master', match: 'preview' });
  assert.equal(match('v0.4.10', ['v0.3.0']), null);
  assert.equal(match('v0.4.9', []), null);
});

test('points missing docs at the closest newer version', () => {
  assert.equal(nearestWithDocs(by('v0.4.8'), [by('v0.5.0-alpha.2'), by('v0.4.10')]).tag, 'v0.4.10');
  assert.equal(nearestWithDocs(by('v0.4.10'), [by('v0.4.8')]).tag, 'v0.4.8');
  assert.equal(nearestWithDocs(by('v0.4.10'), []), null);
});

test('reads the guide, or the README without one', () => {
  const dir = tree({
    'README.md': '# SDK\n\nIntro [x](LICENSE).\n\n## Usage\n\nUse it.\n\n## Tests\n\nRun tests.\n',
    LICENSE: 'MIT',
    '.github/workflows/ci.yml': 'env:\n  MB_TEST_VERSION: v0.5.0-alpha.2\n',
  });
  const readme = loadGuide(dir, sdk, 'master').body;
  assert.match(readme, /https:\/\/github.com\/o\/sdk\/blob\/master\/LICENSE/);
  assert.doesNotMatch(readme, /Tests/);
  assert.equal(targetVersion(dir), 'v0.5.0-alpha.2');
  fs.mkdirSync(path.join(dir, 'guide'));
  fs.writeFileSync(path.join(dir, 'guide/getting-started.md'), '# Start\n\nFrom the guide.\n');
  assert.match(loadGuide(dir, sdk, 'master').body, /From the guide/);
});

test('builds pages and notices for each SDK state', () => {
  const site = { base: '/latest/', pages: [], extras: {} };
  const release = by('v0.4.10');
  const docs = { ref: 'master', commit: 'abc', target: 'v0.5.0-alpha.2', guide: { body: 'Hello.\n' }, reference: [{ slug: '', body: '[A](sdkref:a#nope)' }, { slug: 'a', title: 'A', label: 'A', body: 'x' }] };
  addSdkPages(site, [
    { sdk, release, status: 'ok', match: 'preview', docs },
    { sdk: { ...sdk, id: 'go', name: 'Go' }, release, status: 'failed' },
    { sdk: { ...sdk, id: 'cpp', name: 'C++' }, release, status: 'missing', other: by('v0.5.0-alpha.2') },
  ]);
  const body = (s) => site.pages.find((p) => p.slug === s).body;
  assert.match(body('sdk'), /\/latest\/sdk\/python\//);
  assert.match(body('sdk/python'), /targets MantisBase \*\*v0.5.0-alpha.2\*\*/);
  assert.match(body('sdk/python/reference'), /\(\/latest\/sdk\/python\/reference\/a\/\)/);
  assert.match(body('sdk/go'), /https:\/\/github.com\/o\/sdk/);
  assert.match(body('sdk/cpp'), /\/v0.5.0-alpha.2\/sdk\/cpp\//);
});

test('generates Python reference pages', () => {
  const dir = tree({
    'src/pkg/__init__.py': 'from .c import Client\n__all__ = ["Client"]\n',
    'src/pkg/c.py': 'class Client:\n    """A client."""\n    def __init__(self, url: str = "x"):\n        self.svc = Svc(self)\n    def _hidden(self): pass\n\nclass Svc:\n    def get(self, id: str):\n        return self.c.send("GET", f"/things/{id}")\n',
  });
  const pages = generateReference('python', dir, path.join(dir, 'work'));
  assert.deepEqual(pages.map((p) => p.slug), ['', 'client', 'svc']);
  assert.doesNotMatch(pages[1].body, /_hidden/);
  assert.match(pages[2].body, /GET \/things\/\{id\}/);
});
