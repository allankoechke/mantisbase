import assert from 'node:assert/strict';
import test from 'node:test';
import { lookupSymbol, parseTagFile } from '../scripts/lib/cpp.mjs';

test('resolves C++ symbols from a Doxygen tag file', () => {
  const map = parseTagFile(`<tagfile>
  <compound kind="class"><name>mb::MbRouter</name><filename>classmb_1_1MbRouter.html</filename>
    <member kind="function"><type>void</type><name>redirect</name><anchorfile>classmb_1_1MbRouter.html</anchorfile><anchor>a1</anchor></member>
  </compound></tagfile>`);
  assert.equal(lookupSymbol(map, 'mb::MbRouter'), 'classmb_1_1MbRouter.html');
  assert.equal(lookupSymbol(map, 'MbRouter::redirect()'), 'classmb_1_1MbRouter.html#a1');
  assert.equal(lookupSymbol(map, 'mb::Nope'), null);
});
