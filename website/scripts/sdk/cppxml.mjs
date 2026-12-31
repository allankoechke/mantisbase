import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { XMLParser } from 'fast-xml-parser';
import { block, code, prose } from '../lib/ref.mjs';

const parser = new XMLParser({ preserveOrder: true, ignoreAttributes: false, attributeNamePrefix: '', trimValues: false, parseTagValue: false });

const nameOf = (n) => Object.keys(n).find((k) => k !== ':@');
const kids = (n) => (n && Array.isArray(n[nameOf(n)]) ? n[nameOf(n)] : []);
const attr = (n, a) => n?.[':@']?.[a] ?? '';
const all = (n, name) => kids(n).filter((k) => nameOf(k) === name);
const one = (n, name) => all(n, name)[0];
const text = (n) => (n === undefined ? '' : '#text' in n ? String(n['#text']) : kids(n).map(text).join(''));
const flat = (n) => text(n).replace(/\s+/g, ' ').trim();

const SECTIONS = { return: 'Returns', see: 'See also', note: 'Note', warning: 'Warning', pre: 'Precondition', post: 'Postcondition', remark: 'Remark', since: 'Since' };
const LISTS = { param: 'Parameters', templateparam: 'Template parameters', exception: 'Throws', retval: 'Return values' };

function listing(n) {
  return all(n, 'codeline')
    .map((l) => {
      const walk = (x) => (nameOf(x) === 'sp' ? ' ' : '#text' in x ? String(x['#text']) : kids(x).map(walk).join(''));
      return walk(l);
    })
    .join('\n');
}

/** Convert Doxygen description XML to Markdown. */
function md(n) {
  if (!n) return '';
  if ('#text' in n) {
    const s = String(n['#text']).replace(/\s+/g, ' ');
    if (!s.trim()) return s;
    return (s.startsWith(' ') ? ' ' : '') + prose(s) + (s.endsWith(' ') ? ' ' : '');
  }
  const inner = () => kids(n).map(md).join('');
  switch (nameOf(n)) {
    case 'para':
      return `${inner().trim()}\n\n`;
    case 'computeroutput':
      return code(text(n));
    case 'bold':
      return `**${inner().trim()}**`;
    case 'emphasis':
      return `*${inner().trim()}*`;
    case 'ulink':
      return `[${inner().trim()}](${attr(n, 'url')})`;
    case 'linebreak':
      return ' ';
    case 'itemizedlist':
    case 'orderedlist':
      return `\n\n${all(n, 'listitem').map((li, i) => `${nameOf(n) === 'orderedlist' ? `${i + 1}.` : '-'} ${md(li).trim().replace(/\n+/g, ' ')}`).join('\n')}\n\n`;
    case 'programlisting':
      return `\n\n${block(listing(n), attr(n, 'filename').replace(/^\.?/, '') || 'cpp')}\n\n`;
    case 'verbatim':
    case 'preformatted':
      return `\n\n${block(text(n).trim())}\n\n`;
    case 'parameterlist': {
      const rows = all(n, 'parameteritem').map((p) => {
        const names = all(one(p, 'parameternamelist'), 'parametername').map((x) => code(flat(x))).join(', ');
        return `- ${names}: ${md(one(p, 'parameterdescription')).trim().replace(/\n+/g, ' ')}`;
      });
      return `\n\n**${LISTS[attr(n, 'kind')] ?? 'Parameters'}**\n\n${rows.join('\n')}\n\n`;
    }
    case 'simplesect':
      return `\n\n**${SECTIONS[attr(n, 'kind')] ?? attr(n, 'kind')}:** ${inner().trim()}\n\n`;
    case 'xrefsect':
      return `**${flat(one(n, 'xreftitle'))}:** ${md(one(n, 'xrefdescription')).trim()}\n\n`;
    case 'heading':
      return `\n\n**${flat(n)}**\n\n`;
    case 'sp':
      return ' ';
    default:
      return inner();
  }
}

const describe = (n) => [md(one(n, 'briefdescription')), md(one(n, 'detaileddescription'))].map((s) => s.trim()).filter(Boolean).join('\n\n').replace(/\n{3,}/g, '\n\n');
const short = (name) => name.split('::').at(-1);

function member(m, owner) {
  const kind = attr(m, 'kind');
  const name = flat(one(m, 'name'));
  const type = flat(one(m, 'type'));
  const args = flat(one(m, 'argsstring'));
  const doc = describe(m);
  const base = { name, doc, markdown: true };
  if (kind === 'variable') return { ...base, kind: owner ? 'property' : 'variable', type, signature: `${type} ${name}${args}${flat(one(m, 'initializer')) ? ' ' + flat(one(m, 'initializer')) : ''};` };
  if (kind === 'typedef') {
    const def = flat(one(m, 'definition')).replace(`${owner}::`, '');
    return { ...base, kind: 'alias', signature: `${def};` };
  }
  if (kind === 'enum') {
    const vals = all(m, 'enumvalue').map((v) => `    ${flat(one(v, 'name'))}${flat(one(v, 'initializer')) ? ' ' + flat(one(v, 'initializer')) : ''},`);
    return { ...base, kind: 'enum', signature: `enum ${attr(m, 'strong') === 'yes' ? 'class ' : ''}${name} {\n${vals.join('\n')}\n};` };
  }
  if (kind !== 'function') return null;
  if (/= ?delete/.test(args) || (owner && name === `~${short(owner)}`)) return null;
  const tpl = all(one(m, 'templateparamlist'), 'param').map((p) => [flat(one(p, 'type')), flat(one(p, 'declname'))].filter(Boolean).join(' '));
  const prefix = [tpl.length ? `template <${tpl.join(', ')}>\n` : '', attr(m, 'static') === 'yes' ? 'static ' : '', attr(m, 'virt') === 'virtual' ? 'virtual ' : ''].join('');
  let sig = `${prefix}${type ? type + ' ' : ''}${name}${args}`;
  if (sig.length > 100) {
    const params = all(m, 'param').map((p) => {
      const decl = [flat(one(p, 'type')), flat(one(p, 'declname')) + flat(one(p, 'array'))].filter(Boolean).join(' ');
      const def = flat(one(p, 'defval'));
      return `    ${decl}${def ? ' = ' + def : ''}`;
    });
    const tail = args.slice(args.lastIndexOf(')') + 1);
    if (params.length) sig = `${prefix}${type ? type + ' ' : ''}${name}(\n${params.join(',\n')})${tail}`;
  }
  const isCtor = owner && name === short(owner);
  return { ...base, kind: isCtor ? 'constructor' : owner ? 'method' : 'function', signature: `${sig};` };
}

function members(c, owner) {
  return all(c, 'sectiondef')
    .flatMap((s) => all(s, 'memberdef'))
    .filter((m) => attr(m, 'prot') === 'public')
    .map((m) => member(m, owner))
    .filter(Boolean);
}

/** Run Doxygen on the headers in `include` and read its XML output. */
export function cppModel(include, work) {
  fs.mkdirSync(work, { recursive: true });
  const cfg = [
    `INPUT = "${include}"`,
    `OUTPUT_DIRECTORY = "${work}"`,
    'FILE_PATTERNS = *.h *.hpp *.hh',
    'RECURSIVE = YES',
    'EXTRACT_ALL = YES',
    'EXTRACT_STATIC = YES',
    'GENERATE_HTML = NO',
    'GENERATE_LATEX = NO',
    'GENERATE_XML = YES',
    'XML_PROGRAMLISTING = NO',
    'QUIET = YES',
    'WARNINGS = NO',
  ].join('\n');
  const res = spawnSync('doxygen', ['-'], { input: cfg, encoding: 'utf8' });
  if (res.error || res.status !== 0) throw new Error(`doxygen failed: ${res.error?.message ?? res.stderr}`);

  const dir = path.join(work, 'xml');
  const read = (f) => parser.parse(fs.readFileSync(path.join(dir, f), 'utf8'));
  const model = { package: '', doc: '', markdown: true, types: [], functions: [] };
  const namespaces = [];
  for (const entry of all(one({ r: read('index.xml') }, 'doxygenindex'), 'compound')) {
    const kind = attr(entry, 'kind');
    if (!['class', 'struct', 'namespace', 'file'].includes(kind)) continue;
    const c = one(one({ r: read(`${attr(entry, 'refid')}.xml`) }, 'doxygen'), 'compounddef');
    if (attr(c, 'prot') && attr(c, 'prot') !== 'public') continue;
    const full = flat(one(c, 'compoundname'));
    if (kind === 'namespace' || kind === 'file') {
      if (kind === 'namespace') namespaces.push(full);
      model.doc ||= describe(c);
      model.functions.push(...members(c, null));
      continue;
    }
    const bases = all(c, 'basecompoundref').map(flat);
    model.types.push({
      name: short(full),
      kind,
      module: full,
      signature: `${kind} ${full}${bases.length ? ` : public ${bases.join(', public ')}` : ''}`,
      bases,
      doc: describe(c),
      markdown: true,
      members: members(c, full),
    });
  }
  model.package = namespaces.sort((a, b) => b.length - a.length)[0] ?? '';
  model.types.sort((a, b) => b.members.length - a.members.length || a.name.localeCompare(b.name));
  return model;
}
