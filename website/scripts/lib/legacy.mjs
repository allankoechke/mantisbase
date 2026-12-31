import { mapLinks, mapOutsideInlineCode, mapProse } from './markdown.mjs';

/** Doxygen page ids used by released docs, mapped to their source file. */
export const LEGACY_PAGES = {
  docs_rest_api: 'api',
  docs_auth_api: 'auth',
  docs_cli: 'cmd',
  docs_cmd: 'cmd',
  docs_cpp_dev: 'cpp-dev-package',
  docs_docker: 'docker',
  docs_embedding: 'embedding',
  docs_file: 'files',
  docs_healthcheck: 'healthcheck',
  docs_setup: 'installation',
  docs_python: 'python',
  docs_query: 'query',
  docs_realtime: 'realtime',
  docs_rest_api_rules: 'rules',
  docs_schemas: 'schemas',
  docs_scripting: 'scripting',
  docs_sdk: 'sdk',
  docs_sys: 'sys',
};

/** Anchors that released docs link to but that never existed. */
export const LEGACY_ANCHORS = {
  'docker#environment-variables': 'docker#configuration',
  'scripting#router': 'scripting#mbrouter',
};

/** Turn the leading `@page` or `@mainpage` line into front matter data. */
export function convertLegacyHeader(body) {
  const m = /^\s*[@\\](page|mainpage)[ \t]+(.*)$/m.exec(body);
  if (!m || body.slice(0, m.index).trim()) return { legacy: false, data: {}, body };
  const rest = body.slice(m.index + m[0].length);
  if (m[1] === 'mainpage') return { legacy: true, legacyId: 'index', data: { title: m[2].trim() }, body: rest };
  const [, id, title = id] = /^(\S+)\s*(.*)$/.exec(m[2].trim());
  return { legacy: true, legacyId: id, data: { title }, body: rest };
}

/** Replace Doxygen commands in the body with Markdown. */
export function convertLegacyBody(body, pageIds = {}) {
  const target = (id) => pageIds[id] ?? LEGACY_PAGES[id];
  const toLink = (id) => {
    const [page, anchor] = id.split('#');
    const file = target(page);
    return file ? `/${file}.md${anchor ? '#' + anchor : ''}` : null;
  };

  let out = mapLinks(body, ({ href, label }) => {
    const m = /^[@\\]ref\s+(\S+)$/.exec(href);
    if (!m) return undefined;
    return toLink(m[1]) ?? { raw: label };
  });

  out = mapProse(out, (line) => {
    if (!/[@\\]/.test(line)) return line;
    const block = /^\s*[@\\](note|warning|attention|remark)\s*(.*)$/.exec(line);
    if (block) return `> **${block[1][0].toUpperCase() + block[1].slice(1)}:** ${block[2]}`;
    return mapOutsideInlineCode(line, (s) =>
      s
        .replace(/[@\\](?:ref|subpage)\s+([\w#-]+)(?:\s+"([^"]+)")?/g, (whole, id, label) => {
          const link = toLink(id);
          if (link) return `[${label ?? target(id.split('#')[0])}](${link})`;
          return label ?? id;
        })
        .replace(/[@\\](?:brief|short)\s+/g, '')
        .replace(/[@\\]c\s+(\S+)/g, '`$1`'),
    );
  });
  return out;
}
