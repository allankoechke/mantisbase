import { escapeHtml, scanLines } from './markdown.mjs';

const OPEN = /^<!--\s*tabs(?:\s+sync=([\w-]+))?\s*-->$/;
const CLOSE = /^<!--\s*\/tabs\s*-->$/;
const LABEL = /^\*\*([^*]+)\*\*\s*$/;

/**
 * Turn tab groups written in plain Markdown into HTML tabs:
 *
 *   <!-- tabs -->
 *   **curl**
 *   ```bash ... ```
 *   **Python**
 *   ```python ... ```
 *   <!-- /tabs -->
 */
export function renderTabs(body, problem = (m) => { throw new Error(m); }) {
  if (!body.includes('<!--')) return body;
  const out = [];
  let group = null;
  let count = 0;

  for (const { line, code } of scanLines(body)) {
    const t = line.trim();
    if (!group) {
      const m = !code && OPEN.exec(t);
      if (m) group = { sync: m[1] ?? 'sdk', tabs: [] };
      else out.push(line);
      continue;
    }
    if (!code && CLOSE.test(t)) {
      out.push(render(group, count++));
      group = null;
      continue;
    }
    const label = !code && LABEL.exec(t);
    if (label) group.tabs.push({ label: label[1], lines: [] });
    else if (group.tabs.length) group.tabs.at(-1).lines.push(line);
    else if (t) problem(`text before the first tab label: "${t}"`);
  }
  if (group) {
    problem('tab group is missing <!-- /tabs -->');
    out.push(render(group, count++));
  }
  return out.join('\n');
}

function render({ sync, tabs }, n) {
  if (!tabs.length) return '';
  const buttons = tabs
    .map(
      (t, i) =>
        `<button type="button" role="tab" id="mb-tab-${n}-${i}" aria-controls="mb-panel-${n}-${i}" aria-selected="${i === 0}" tabindex="${i === 0 ? 0 : -1}" data-label="${escapeHtml(t.label)}">${escapeHtml(t.label)}</button>`,
    )
    .join('');
  const panels = tabs
    .map(
      (t, i) =>
        `<div role="tabpanel" id="mb-panel-${n}-${i}" aria-labelledby="mb-tab-${n}-${i}"${i ? ' hidden' : ''}>\n\n${t.lines.join('\n').trim()}\n\n</div>`,
    )
    .join('\n\n');
  return `<div class="mb-tabs" data-sync="${escapeHtml(sync)}"><div class="mb-tablist not-content" role="tablist" data-pagefind-ignore>${buttons}</div>\n\n${panels}\n\n</div>`;
}
