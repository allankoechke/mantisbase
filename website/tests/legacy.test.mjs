import assert from 'node:assert/strict';
import test from 'node:test';
import { convertLegacyBody, convertLegacyHeader } from '../scripts/lib/legacy.mjs';
import { headings, mapLinks, parseFrontmatter } from '../scripts/lib/markdown.mjs';

test('converts @page and @mainpage headers', () => {
  const { body } = parseFrontmatter('\uFEFF@page docs_cli Command Line Usage\n\nText');
  const page = convertLegacyHeader(body);
  assert.equal(page.legacyId, 'docs_cli');
  assert.equal(page.data.title, 'Command Line Usage');
  assert.equal(page.body.trim(), 'Text');
  assert.equal(convertLegacyHeader('@mainpage Quick Start Guide\n').data.title, 'Quick Start Guide');
});

test('converts @ref links and leaves code and rule variables alone', () => {
  assert.equal(convertLegacyBody('[Options](@ref docs_cmd)'), '[Options](/cmd.md)');
  assert.equal(convertLegacyBody('See @ref docs_file "files".'), 'See [files](/files.md).');
  assert.equal(convertLegacyBody('[Gone](@ref docs_missing)'), 'Gone');
  const kept = 'Use @auth.id == @req.body.id and `@ref docs_cmd`\n```\n@ref docs_cmd\n```';
  assert.equal(convertLegacyBody(kept), kept);
});

test('reads front matter', () => {
  const { data, body } = parseFrontmatter('---\ntitle: Hello\n---\n\nBody');
  assert.equal(data.title, 'Hello');
  assert.equal(body.trim(), 'Body');
});

test('finds headings outside code only', () => {
  const hs = headings('## Cross-Origin Resource Sharing (CORS)\n```\n# comment\n```\n### Context (`@auth`)');
  assert.deepEqual(hs.map((h) => h.anchor), ['cross-origin-resource-sharing-cors', 'context-auth']);
});

test('rewrites links but not code', () => {
  const out = mapLinks('[`a`](a.md) `[b](b.md)`', () => '/x/');
  assert.equal(out, '[`a`](/x/) `[b](b.md)`');
});
