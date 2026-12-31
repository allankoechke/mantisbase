import ts from 'typescript';
import { block, code, join, prose, slugify, table } from './ref.mjs';

const ROOT = 'reference/js';

function docOf(node, text) {
  const ranges = ts.getLeadingCommentRanges(text, node.pos) ?? [];
  const last = ranges.filter((r) => text.startsWith('/**', r.pos)).at(-1);
  if (!last) return '';
  const raw = text
    .slice(last.pos + 3, last.end - 2)
    .split('\n')
    .map((l) => l.replace(/^\s*\* ?/, ''))
    .join('\n')
    .trim();
  const [desc, ...tags] = raw.split(/\n(?=@\w)|^(?=@\w)/);
  const items = [];
  for (const tag of tags) {
    const m = /^@(\w+)\s*(?:\{[^}]*\}\s*)?([\s\S]*)$/.exec(tag.trim());
    if (!m) continue;
    const [, kind, rest] = m;
    const body = rest.replace(/\s*\n\s*/g, ' ');
    if (kind === 'param') {
      const [, name, d = ''] = /^(\S+)\s*-?\s*([\s\S]*)$/.exec(body) ?? [, body];
      items.push(`- ${code(name)}: ${prose(d)}`);
    } else if (/^returns?$/.test(kind)) items.push(`- Returns: ${prose(body)}`);
    else if (kind === 'see') items.push(`- See also: ${prose(body)}`);
    else if (kind === 'deprecated') items.push(`- **Deprecated.** ${prose(body)}`);
    else if (kind === 'throws') items.push(`- Throws: ${prose(body)}`);
  }
  return [prose(desc), items.join('\n')].filter(Boolean).join('\n\n');
}

function sig(node, text) {
  return text
    .slice(node.getStart(), node.end)
    .replace(/\/\*[\s\S]*?\*\//g, '')
    .replace(/^declare\s+/, '')
    .replace(/[;,]$/, '')
    .replace(/\s*\n\s*/g, ' ')
    .replace(/\( /g, '(')
    .replace(/ \)/g, ')');
}

/** Reference pages for the global API declared in mantisbase.d.ts. */
export function dtsPages(text, { base = '/' } = {}) {
  const sf = ts.createSourceFile('mantisbase.d.ts', text, ts.ScriptTarget.Latest, true);
  const url = (slug) => `${base}${slug}/`;
  const interfaces = [];
  const aliases = [];
  const globals = [];
  for (const st of sf.statements) {
    if (ts.isInterfaceDeclaration(st)) interfaces.push(st);
    else if (ts.isTypeAliasDeclaration(st)) aliases.push(st);
    else if (ts.isFunctionDeclaration(st) && st.name) globals.push({ name: st.name.text, node: st, doc: docOf(st, text) });
    else if (ts.isVariableStatement(st))
      for (const d of st.declarationList.declarations) globals.push({ name: d.name.getText(), node: d, type: d.type?.getText(), doc: docOf(st, text) });
  }
  if (!interfaces.length && !globals.length) return [];

  const slugOf = new Map(interfaces.map((i) => [i.name.text, `${ROOT}/${slugify(i.name.text)}`]));
  const linkTypes = (s) => {
    const names = [...new Set(s.match(/\b[A-Z]\w+\b/g) ?? [])].filter((n) => slugOf.has(n));
    return names.length ? `See ${names.map((n) => `[${n}](${url(slugOf.get(n))})`).join(', ')}.` : '';
  };
  const firstLine = (d) => d.split('\n\n')[0];

  // A comment above several adjacent globals describes all of them.
  const shared = [];
  globals.forEach((g, i) => {
    const next = globals[i + 1];
    if (!g.doc || !next || next.doc) return;
    const gap = text.slice(g.node.end, next.node.getStart());
    if (/^;?[ \t]*\r?\n[ \t]*(declare\s+)?(var|const|let)?\s*$/.test(gap)) {
      shared.push(g.doc);
      g.doc = '';
    }
  });

  const pages = [];
  const index = [
    'These pages are generated from `mantisbase.d.ts`. Copy that file next to your scripts to get the same hints in your editor.',
    `[Download mantisbase.d.ts](${base}mantisbase.d.ts)`,
    '## Globals',
    table(
      ['Name', 'Type', 'Description'],
      globals.map((g) => {
        const target = g.type && slugOf.get(g.type);
        const type = target ? `[${g.type}](${url(target)})` : code(g.type ?? sig(g.node, text));
        const desc = firstLine(g.doc) || (target ? firstLine(docOf(interfaces.find((i) => i.name.text === g.type), text)) : '');
        return [code(g.name), type, desc];
      }),
    ),
    shared,
    '## Objects',
    table(['Object', 'Description'], interfaces.map((i) => [`[${i.name.text}](${url(slugOf.get(i.name.text))})`, firstLine(docOf(i, text))])),
  ];
  if (aliases.length) {
    index.push('## Types');
    for (const a of aliases) index.push(`### ${a.name.text}`, block(sig(a, text), 'ts'), docOf(a, text));
  }
  pages.push({ slug: ROOT, title: 'JavaScript API reference', label: 'Globals and types', description: 'Objects and functions available to server-side JavaScript.', body: join(index) });

  for (const i of interfaces) {
    const name = i.name.text;
    const out = [docOf(i, text)];
    const ext = i.heritageClauses?.flatMap((h) => h.types.map((t) => t.getText())) ?? [];
    if (ext.length) out.push(`Extends ${ext.map((e) => (slugOf.has(e) ? `[${e}](${url(slugOf.get(e))})` : code(e))).join(', ')}.`);
    const seen = new Map();
    for (const m of i.members) {
      const key = m.name ? m.name.getText().replace(/^["']|["']$/g, '') : '[index]';
      if (!seen.has(key)) seen.set(key, []);
      seen.get(key).push(m);
    }
    for (const [key, members] of seen) {
      const s = members.map((m) => sig(m, text)).join('\n');
      out.push(`## ${key}`, block(s, 'ts'), ...new Set(members.map((m) => docOf(m, text))), linkTypes(s.replace(new RegExp(`\\b${name}\\b`, 'g'), '')));
    }
    pages.push({ slug: slugOf.get(name), title: name, label: name, description: firstLine(docOf(i, text)).replace(/[`*]/g, '') || `${name} reference.`, body: join(out) });
  }
  return pages.map((p) => ({ ...p, file: `${p.slug}.md`, generated: true }));
}
