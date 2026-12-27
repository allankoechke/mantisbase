// Usage: node --experimental-strip-types tooling/test-highlight.mjs
import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import { tokenizeMbs } from './mbs-highlight.ts'

const fixtures = JSON.parse(readFileSync(new URL('./fixtures.json', import.meta.url), 'utf8'))
for (const { source, tokens } of fixtures) {
  const actual = tokenizeMbs(source).map((t) => [t.kind, source.slice(t.start, t.end)])
  assert.deepEqual(actual, tokens, source)
}

// Incomplete input must still produce ordered, in-range tokens.
for (const src of ["'open", '`tpl ${', '/* c', '@', '#', "'\\"]) {
  let last = 0
  for (const t of tokenizeMbs(src)) {
    assert.ok(t.start >= last && t.end > t.start && t.end <= src.length, src)
    last = t.end
  }
}
console.log(`ok: ${fixtures.length} fixtures`)
