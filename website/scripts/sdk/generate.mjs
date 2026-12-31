import { execFileSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import GithubSlugger from 'github-slugger';
import { listFiles } from '../lib/content.mjs';
import { headings, mapLinks, mapProse, summarize } from '../lib/markdown.mjs';
import { reset, WEBSITE } from '../lib/paths.mjs';
import { block, code, join, prose, slugify, table } from '../lib/ref.mjs';
import { cppModel } from './cppxml.mjs';

/**
 * Each generator returns pages as [{ slug, title, label, description, body }].
 * The page with slug '' is the index. Links between pages look like
 * `sdkref:<slug>#<anchor>`, so the output works under any base address.
 */
const HERE = path.join(WEBSITE, 'scripts/sdk');
const ref = (slug, anchor) => `sdkref:${slug}${anchor ? '#' + anchor : ''}`;
const run = (cmd, args, opts = {}) => execFileSync(cmd, args, { encoding: 'utf8', maxBuffer: 64 << 20, timeout: 180000, stdio: ['ignore', 'pipe', 'pipe'], ...opts });

const SECTIONS = [
  ['constructor', 'Constructors'],
  ['property', 'Properties'],
  ['alias', 'Types'],
  ['enum', 'Enums'],
  ['constant', 'Constants'],
  ['variable', 'Variables'],
  ['function', 'Functions'],
  ['method', 'Methods'],
];

const docOf = (x) => (x.markdown ? (x.doc ?? '').trim() : prose(x.doc));
const brief = (x) => {
  const first = docOf(x).split('\n\n')[0] ?? '';
  return /^[-*`#]/.test(first) && !/^`[^`]/.test(first) ? '' : first.replace(/\n/g, ' ');
};
const headingSafe = (s) => (/^[\w$~]+$/.test(s) ? s : code(s));

/** Turn the shared API model from the Python, Go, and C++ readers into pages. */
export function modelPages(model, lang) {
  const slugs = new Map();
  const used = new Set(['']);
  for (const t of model.types) {
    let s = slugify(t.name) || 'type';
    while (used.has(s)) s += '-2';
    used.add(s);
    slugs.set(t.name, s);
  }
  const link = (name) => `[${name}](${ref(slugs.get(name))})`;
  const related = (sig, self) => {
    const names = [...new Set(sig.match(/\b[A-Za-z_]\w*\b/g) ?? [])].filter((n) => n !== self && slugs.has(n));
    return names.length ? `See ${names.map(link).join(', ')}.` : '';
  };
  const typeCell = (t) => (!t ? '' : slugs.has(t) ? link(t) : code(t));

  const section = (items, level, self) => {
    const out = [];
    for (const [kind, title] of SECTIONS) {
      const group = items.filter((m) => m.kind === kind);
      if (!group.length) continue;
      out.push(`${'#'.repeat(level)} ${title}`);
      if (kind === 'property') {
        const typed = group.some((m) => m.type);
        const documented = group.some((m) => m.doc);
        const head = ['Name', ...(typed ? ['Type'] : []), ...(documented ? ['Description'] : [])];
        out.push(table(head, group.map((m) => [code(m.name), ...(typed ? [typeCell(m.type)] : []), ...(documented ? [docOf(m)] : [])])));
        continue;
      }
      const byName = new Map();
      for (const m of group) byName.set(m.name, [...(byName.get(m.name) ?? []), m]);
      for (const [name, overloads] of byName) {
        out.push(`${'#'.repeat(level + 1)} ${headingSafe(name)}`);
        for (const m of overloads) {
          out.push(block(m.signature, lang), docOf(m), m.endpoint ? `Sends ${code(m.endpoint)}.` : '');
        }
        out.push(related(overloads.map((m) => m.signature.replace(/^func \([^)]*\)/, '')).join(' '), self));
      }
    }
    return out;
  };

  const index = [docOf(model)];
  if (model.package) index.push(`${lang === 'cpp' ? 'Namespace' : 'Package'}: ${code(model.package)}`);
  if (model.types.length) {
    const documented = model.types.filter((t) => t.doc).length * 2 >= model.types.length;
    index.push(lang === 'python' ? '## Classes' : '## Types');
    index.push(documented ? table(['Name', 'Description'], model.types.map((t) => [link(t.name), brief(t)])) : model.types.map((t) => `- ${link(t.name)}`).join('\n'));
  }
  index.push(...section(model.functions, 2));

  const pages = [{ slug: '', title: 'API reference', label: 'Overview', body: join(index) }];
  for (const t of model.types) {
    const bases = (t.bases ?? []).map((b) => (slugs.has(b) ? link(b) : code(b)));
    const body = [docOf(t), block(t.signature, lang)];
    if (bases.length && lang === 'python') body.push(`Inherits from ${bases.join(', ')}.`);
    body.push(...section(t.members, 2, t.name));
    pages.push({ slug: slugs.get(t.name), title: t.name, label: t.name, description: summarize(docOf(t)), body: join(body) });
  }
  return pages;
}

function python(src) {
  const dirs = ['src', '.'].map((d) => path.join(src, d)).filter((d) => fs.existsSync(d));
  for (const d of dirs) {
    const pkg = fs.readdirSync(d).find((f) => !['tests', 'test', 'docs'].includes(f) && fs.existsSync(path.join(d, f, '__init__.py')));
    if (pkg) return modelPages(JSON.parse(run('python3', ['-I', path.join(HERE, 'pydoc.py'), path.join(d, pkg)])), 'python');
  }
  throw new Error('no Python package found');
}

function go(src) {
  const env = { ...process.env, GO111MODULE: 'off', GOFLAGS: '', GOTOOLCHAIN: 'local', CGO_ENABLED: '0' };
  const model = JSON.parse(run('go', ['run', path.join(HERE, 'godoc.go'), src], { cwd: HERE, env }));
  model.types.sort((a, b) => b.members.length - a.members.length || a.name.localeCompare(b.name));
  return modelPages(model, 'go');
}

function cpp(src, work) {
  const include = path.join(src, 'include');
  if (!fs.existsSync(include)) throw new Error('no include/ folder found');
  return modelPages(cppModel(include, work), 'cpp');
}

function shiftHeadings(body, by) {
  return mapProse(body, (l) => l.replace(/^(#{1,6}) /, (_, h) => '#'.repeat(Math.min(6, h.length + by)) + ' '));
}

function javascript(src, work) {
  const find = (...names) => names.map((n) => path.join(src, n)).find((f) => fs.existsSync(f));
  const entry = find('src/index.ts', 'index.ts');
  if (!entry) throw new Error('no src/index.ts found');
  const tsconfig = find('tsconfig.json', 'tsconfig.esm.json');
  const opts = {
    entryPoints: [entry],
    ...(tsconfig ? { tsconfig } : {}),
    plugin: ['typedoc-plugin-markdown'],
    out: path.join(work, 'md'),
    name: 'API reference',
    readme: 'none',
    excludePrivate: true,
    excludeProtected: true,
    excludeExternals: true,
    skipErrorChecking: true,
    disableSources: true,
    hidePageHeader: true,
    hideBreadcrumbs: true,
    hidePageTitle: true,
    useCodeBlocks: true,
    expandObjects: true,
    parametersFormat: 'table',
    interfacePropertiesFormat: 'table',
    classPropertiesFormat: 'table',
    propertyMembersFormat: 'table',
    enumMembersFormat: 'table',
    typeDeclarationFormat: 'table',
    flattenOutputFiles: true,
    entryFileName: 'index',
    logLevel: 'Error',
  };
  const file = path.join(work, 'typedoc.json');
  fs.writeFileSync(file, JSON.stringify(opts));
  run(process.execPath, [path.join(WEBSITE, 'node_modules/typedoc/bin/typedoc'), '--options', file], { cwd: WEBSITE });

  const files = listFiles(opts.out).filter((f) => f.endsWith('.md'));
  const read = (f) =>
    fs
      .readFileSync(path.join(opts.out, f), 'utf8')
      .replace(/\n#{3,5} Get Signature\n/g, '\n')
      .replace(/\n#{3,5} Returns\n\n`void`\n/g, '\n')
      .replace(/\| \\\| /g, '| ');
  const entries = files.filter((f) => f !== 'index.md').map((f) => {
    const [kind, ...rest] = f.replace(/\.md$/, '').split('.');
    return { file: f, kind, name: rest.join('.') || kind, body: read(f) };
  });

  // Classes get their own page. Smaller declarations share a page per kind.
  const SHARED = { Interface: ['interfaces', 'Interfaces'], TypeAlias: ['types', 'Types'], Function: ['functions', 'Functions'], Variable: ['variables', 'Variables'], Enumeration: ['enums', 'Enums'] };
  const where = new Map([['index.md', { slug: '' }]]);
  const pages = [{ slug: '', title: 'API reference', label: 'Overview', body: read('index.md').replace(/\n## References\n[\s\S]*$/, '\n') }];
  const rank = (e) => (e.name === 'MantisBase' ? 0 : 1);
  const own = entries.filter((e) => !SHARED[e.kind]).sort((a, b) => rank(a) - rank(b) || a.name.localeCompare(b.name));
  for (const e of own) {
    const slug = slugify(e.name);
    where.set(e.file, { slug });
    pages.push({ slug, title: e.name, label: e.name, description: summarize(e.body), body: e.body });
  }
  for (const [kind, [slug, title]] of Object.entries(SHARED)) {
    const group = entries.filter((e) => e.kind === kind);
    if (!group.length) continue;
    const slugger = new GithubSlugger();
    const parts = group.map((e) => {
      const anchor = slugger.slug(e.name);
      const body = shiftHeadings(e.body, 1);
      for (const h of headings(body)) slugger.slug(h.title);
      where.set(e.file, { slug, anchor });
      return `## ${e.name}\n\n${body}`;
    });
    pages.push({ slug, title, label: title, body: parts.join('\n') });
  }

  for (const p of pages) {
    p.body = mapLinks(p.body, ({ href, label }) => {
      if (/^(https?:|mailto:|#)/.test(href)) return undefined;
      const [f, anchor] = href.replace(/^\.\//, '').split('#');
      const to = where.get(decodeURIComponent(f));
      if (!to) return { raw: label };
      return ref(to.slug, to.anchor ?? anchor);
    });
  }
  return pages;
}

const GENERATORS = { javascript, python, go, cpp };

export function generateReference(language, src, work) {
  reset(work);
  const pages = GENERATORS[language](src, work);
  if (pages.length < 2 && !/^## /m.test(pages[0]?.body ?? '')) throw new Error('no public API found');
  return pages;
}
