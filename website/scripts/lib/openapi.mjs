import YAML from 'yaml';
import { escapeHtml, headings } from './markdown.mjs';
import { block, code, join, prose, slugify, table } from './ref.mjs';

const METHODS = ['get', 'post', 'put', 'patch', 'delete', 'head', 'options'];
const ROOT = 'reference/rest';

/** Parse YAML, quoting plain values that contain ": " when `repair` is set. */
export function parseSpec(source, repair = false) {
  let doc = YAML.parseDocument(source);
  for (let i = 0; repair && doc.errors.length && i < 20; i++) {
    const err = doc.errors[0];
    const n = (err.linePos?.[0]?.line ?? 0) - 1;
    const lines = source.split('\n');
    const m = /^(\s*(?:- )?[\w"'-]+:\s+)([^"'|>{\[\s].*: .*)$/.exec(lines[n] ?? '');
    if (!m) break;
    lines[n] = m[1] + JSON.stringify(m[2]);
    source = lines.join('\n');
    doc = YAML.parseDocument(source);
  }
  if (doc.errors.length) throw new Error(`doc/openapi.yaml: ${doc.errors[0].message}`);
  return doc.toJS({ maxAliasCount: 1000 });
}

export function openapiPages(source, { base = '/', repair = false } = {}) {
  const spec = parseSpec(source, repair);
  if (!spec?.paths) return [];
  const url = (slug) => `${base}${slug}/`;

  const resolve = (node) => {
    let n = node;
    for (let i = 0; n?.$ref && i < 10; i++) {
      n = n.$ref.replace(/^#\//, '').split('/').reduce((o, k) => o?.[k], spec);
    }
    return n ?? {};
  };
  const refName = (node) => (node?.$ref?.startsWith('#/components/schemas/') ? node.$ref.split('/').pop() : null);
  const schemaLink = (name) => `[${name}](${url(`${ROOT}/models`)}#${name.toLowerCase()})`;

  const merge = (node) => {
    const s = resolve(node);
    if (!s.allOf) return s;
    const out = { ...s, type: 'object', properties: { ...s.properties }, required: [...(s.required ?? [])] };
    delete out.allOf;
    for (const part of s.allOf) {
      const p = merge(part);
      for (const [k, v] of Object.entries(p.properties ?? {})) {
        const prev = out.properties[k];
        out.properties[k] = prev && !refName(v) ? { ...resolve(prev), ...resolve(v) } : v;
      }
      out.required.push(...(p.required ?? []));
    }
    return out;
  };

  const typeOf = (node) => {
    const name = refName(node);
    if (name) return schemaLink(name);
    const s = resolve(node);
    if (s.allOf) return s.allOf.length === 1 ? typeOf(s.allOf[0]) : code('object');
    const alts = s.oneOf ?? s.anyOf;
    if (alts) return alts.map(typeOf).join(' or ');
    if (s.enum) return s.enum.map((v) => code(JSON.stringify(v))).join(', ');
    if (s.const !== undefined) return code(JSON.stringify(s.const));
    const types = [].concat(s.type ?? (s.properties ? 'object' : 'any'));
    if (s.nullable && !types.includes('null')) types.push('null');
    return types
      .map((t) => (t === 'array' ? `array of ${typeOf(s.items ?? {})}` : code(s.format ? `${t} (${s.format})` : t)))
      .join(' or ');
  };

  const notes = (node, extra) => {
    const s = resolve(node);
    const bits = [prose(extra ?? node?.description ?? s.description)];
    if (s.default !== undefined) bits.push(`Default: ${code(JSON.stringify(s.default))}.`);
    if (s.minimum !== undefined) bits.push(`Min: ${s.minimum}.`);
    if (s.maximum !== undefined) bits.push(`Max: ${s.maximum}.`);
    return bits.filter(Boolean).join(' ');
  };

  const fields = (node, prefix = '', depth = 0, rows = []) => {
    const s = merge(node);
    if (s.type === 'array' && s.items && depth === 0) return fields(s.items, '[].', 1, rows);
    for (const [k, v] of Object.entries(s.properties ?? {})) {
      const req = (s.required ?? []).includes(k) ? ' **required**' : '';
      rows.push([code(prefix + k) + req, typeOf(v), notes(v)]);
      if (refName(v) || depth >= 3) continue;
      const inner = merge(v);
      if (inner.properties) fields(v, `${prefix}${k}.`, depth + 1, rows);
      else if (inner.type === 'array' && inner.items && !refName(inner.items) && merge(inner.items).properties)
        fields(inner.items, `${prefix}${k}[].`, depth + 1, rows);
    }
    return rows;
  };

  const shape = (node) => {
    const rows = fields(node);
    return rows.length ? table(['Field', 'Type', 'Description'], rows) : `Type: ${typeOf(node)}`;
  };

  const example = (node, depth = 0) => {
    const s = merge(node);
    if (s.example !== undefined) return s.example;
    if (Array.isArray(s.examples) && s.examples.length) return s.examples[0];
    if (s.default !== undefined) return s.default;
    if (s.enum) return s.enum[0];
    if (depth > 4) return null;
    const alts = s.oneOf ?? s.anyOf;
    if (alts) return example(alts[0], depth + 1);
    const t = [].concat(s.type ?? (s.properties ? 'object' : 'object'))[0];
    if (t === 'object') {
      const entries = Object.entries(s.properties ?? {}).filter(([k, v]) => (s.required ?? []).includes(k) || !s.required?.length || resolve(v).example !== undefined);
      return Object.fromEntries(entries.slice(0, 12).map(([k, v]) => [k, example(v, depth + 1)]));
    }
    if (t === 'array') return s.items ? [example(s.items, depth + 1)] : [];
    if (t === 'integer' || t === 'number') return s.minimum ?? 0;
    if (t === 'boolean') return true;
    if (t === 'null') return null;
    return s.format === 'email' ? 'user@example.com' : 'string';
  };

  let prefix = '';
  try {
    prefix = new URL(spec.servers?.[0]?.url ?? '').pathname.replace(/\/$/, '');
  } catch {}

  const groups = new Map((spec.tags ?? []).map((t) => [t.name, { ...t, ops: [] }]));
  for (const [path, item] of Object.entries(spec.paths)) {
    for (const method of METHODS) {
      const op = item?.[method];
      if (!op) continue;
      const tag = op.tags?.[0] ?? 'Other';
      if (!groups.has(tag)) groups.set(tag, { name: tag, ops: [] });
      groups.get(tag).ops.push({ path, method, op, shared: item.parameters ?? [] });
    }
  }

  const badge = (method, path) =>
    `<p class="mb-endpoint"><span class="mb-method mb-method-${method}">${method.toUpperCase()}</span> <code>${escapeHtml(prefix + path)}</code></p>`;

  const renderOp = ({ path, method, op, shared }) => {
    const out = [`## ${op.summary ?? `${method.toUpperCase()} ${path}`}`, badge(method, path), prose(op.description)];
    const security = op.security ?? spec.security ?? [];
    if (security.length && security.every((s) => Object.keys(s).length)) out.push('Send a token in the `Authorization: Bearer <token>` header.');
    else if (op.security && !security.length) out.push('No token is required by default.');

    const params = [...shared, ...(op.parameters ?? [])].map(resolve);
    if (params.length) {
      out.push('**Parameters**');
      out.push(table(['Name', 'In', 'Type', 'Description'], params.map((p) => [code(p.name) + (p.required ? ' **required**' : ''), p.in, typeOf(p.schema ?? {}), notes(p.schema ?? {}, p.description)])));
    }

    const body = op.requestBody && resolve(op.requestBody);
    let sample;
    for (const [type, media] of Object.entries(body?.content ?? {})) {
      out.push(`**Request body** (${code(type)}${body.required ? ', required' : ''})`);
      if (body.description) out.push(prose(body.description));
      out.push(shape(media.schema ?? {}));
      if (type === 'application/json' && media.schema) sample = media.example ?? example(media.schema);
    }

    let cmd = `curl${method === 'get' ? '' : ` -X ${method.toUpperCase()}`} "http://localhost:7070${prefix}${path}"`;
    if (security.length) cmd += ` \\\n  -H "Authorization: Bearer $TOKEN"`;
    if (sample !== undefined) cmd += ` \\\n  -H "Content-Type: application/json" \\\n  -d '${JSON.stringify(sample).replace(/'/g, "'\\''")}'`;
    out.push(block(cmd, 'bash'));

    const responses = Object.entries(op.responses ?? {});
    if (responses.length) {
      out.push('**Responses**');
      out.push(table(['Status', 'Description'], responses.map(([status, r]) => [code(status), prose(resolve(r).description)])));
      const ok = responses.find(([s]) => s.startsWith('2'));
      const media = ok && resolve(ok[1]).content?.['application/json'];
      if (media?.schema) out.push(`**${ok[0]} response body**`, shape(media.schema));
    }
    return join(out);
  };

  const pages = [];
  const index = [prose(spec.info?.description), `[Download openapi.yaml](${base}openapi.yaml)`, '## Endpoint groups'];
  for (const g of groups.values()) {
    if (!g.ops.length) continue;
    const slug = `${ROOT}/${slugify(g.name)}`;
    const body = join(prose(g.description), ...g.ops.map(renderOp));
    pages.push({ slug, title: `${g.name} endpoints`, label: g.name, description: g.description ?? `${g.name} endpoints of the REST API.`, body });
    const anchors = headings(body).filter((h) => h.level === 2);
    index.push(`### [${g.name}](${url(slug)})`);
    index.push(table(['Endpoint', 'Description'], g.ops.map((o, i) => [code(`${o.method.toUpperCase()} ${prefix}${o.path}`), `[${o.op.summary ?? o.path}](${url(slug)}#${anchors[i].anchor})`])));
  }

  const models = Object.entries(spec.components?.schemas ?? {});
  if (models.length) {
    pages.push({
      slug: `${ROOT}/models`,
      title: 'Data models',
      label: 'Data models',
      description: 'Objects used in REST requests and responses.',
      body: join(models.map(([name, s]) => join(`## ${name}`, prose(s.description), shape(s)))),
    });
  }
  pages.unshift({ slug: ROOT, title: 'REST endpoint reference', label: 'All endpoints', description: 'Every endpoint in the MantisBase REST API.', body: join(index) });
  return pages.map((p) => ({ ...p, file: `${p.slug}.md`, source: 'openapi.yaml', generated: true }));
}
