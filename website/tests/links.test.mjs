import assert from 'node:assert/strict';
import test from 'node:test';
import { rewriteLinks } from '../scripts/lib/content.mjs';

test('keeps site addresses that generators already resolved', () => {
  const problems = [];
  const page = { file: 'sdk.md', source: 'sdk.md', slug: 'sdk', body: '- [JavaScript](/latest/sdk/javascript/): getting started\n' };
  const body = rewriteLinks(page, {
    root: '/tmp',
    base: '/latest/',
    bySlug: new Map([['sdk', page]]),
    byFile: new Map([['sdk.md', 'sdk']]),
    anchors: new Map([['sdk', new Set()]]),
    assets: new Map(),
    problem: (msg) => problems.push(msg),
  });
  assert.equal(problems.length, 0);
  assert.match(body, /\[JavaScript\]\(\/latest\/sdk\/javascript\/\)/);
});

test('still rewrites older guide paths', () => {
  const problems = [];
  const cmd = { file: 'cmd.md', source: 'cmd.md', slug: 'cmd', body: '' };
  const page = { file: 'scripting.md', source: 'scripting.md', slug: 'scripting', body: '[Commands](/cmd.md)\n' };
  const body = rewriteLinks(page, {
    root: '/tmp',
    base: '/latest/',
    bySlug: new Map([['scripting', page], ['cmd', cmd]]),
    byFile: new Map([['scripting.md', 'scripting'], ['cmd.md', 'cmd']]),
    anchors: new Map([['scripting', new Set()], ['cmd', new Set()]]),
    assets: new Map(),
    problem: (msg) => problems.push(msg),
  });
  assert.equal(problems.length, 0);
  assert.match(body, /\[Commands\]\(\/latest\/cmd\/\)/);
});

