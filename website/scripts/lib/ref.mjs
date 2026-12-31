import { mapOutsideInlineCode, mapProse } from './markdown.mjs';

/** Helpers for writing generated reference pages. */

export function code(text) {
  const s = String(text).replace(/\s*\n\s*/g, ' ');
  const fence = s.includes('`') ? '``' : '`';
  return fence === '``' ? `\`\` ${s} \`\`` : `\`${s}\``;
}

export function block(text, lang = '') {
  const longest = Math.max(2, ...[...String(text).matchAll(/`{3,}/g)].map((m) => m[0].length));
  const fence = '`'.repeat(longest + 1);
  return `${fence}${lang}\n${String(text).trimEnd()}\n${fence}`;
}

/** Make free text safe for Markdown: escape stray angle brackets. */
export function prose(text) {
  if (!text) return '';
  return mapProse(String(text).trim(), (line) =>
    mapOutsideInlineCode(line, (s) =>
      s.replace(/<(?!\/?(br|b|i|em|strong|code|kbd|sub|sup)\b)(?=[A-Za-z/!])/g, '&lt;').replace(/^(\s*)#{1,6}\s/, '$1'),
    ),
  );
}

export function cell(text) {
  return String(text ?? '').replace(/\s*\n\s*/g, ' ').replace(/(?<!\\)\|/g, '\\|').trim();
}

export function table(head, rows) {
  if (!rows.length) return '';
  const line = (r) => `| ${r.map(cell).join(' | ')} |`;
  return [line(head), line(head.map(() => '---')), ...rows.map(line)].join('\n');
}

export function slugify(s) {
  return String(s)
    .replace(/([a-z0-9])([A-Z])/g, '$1-$2')
    .toLowerCase()
    .replace(/[^a-z0-9]+/g, '-')
    .replace(/^-|-$/g, '');
}

export function join(...parts) {
  return parts.flat(Infinity).filter(Boolean).map((p) => String(p).trim()).join('\n\n') + '\n';
}
