import assert from 'node:assert/strict';
import test from 'node:test';
import { renderTabs } from '../scripts/lib/tabs.mjs';

test('renders tab groups', () => {
  const html = renderTabs('<!-- tabs -->\n\n**curl**\n\n```bash\n**not a tab**\n```\n\n**C++**\n\n```cpp\nx\n```\n\n<!-- /tabs -->');
  assert.equal(html.match(/role="tab"/g).length, 2);
  assert.match(html, /data-label="C\+\+"/);
  assert.match(html, /aria-labelledby="mb-tab-0-1" hidden/);
});

test('reports an unclosed group', () => {
  assert.throws(() => renderTabs('<!-- tabs -->\n**a**\n'), /missing/);
});
