import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { LEGACY_GUIDES, writeRedirects } from '../scripts/lib/redirects.mjs';

test('writes a redirect for every old guide address', () => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'mb-redirects-'));
  writeRedirects(dir, '/latest/');
  assert.match(fs.readFileSync(path.join(dir, 'docs_rest_api.html'), 'utf8'), /\/latest\/api\//);
  assert.match(fs.readFileSync(path.join(dir, 'auth_8md.html'), 'utf8'), /\/latest\/auth\//);
  const notFound = fs.readFileSync(path.join(dir, '404.html'), 'utf8');
  assert.match(notFound, /cpp-api/);
  assert.equal(Object.keys(LEGACY_GUIDES).includes('docs_setup'), true);
});
