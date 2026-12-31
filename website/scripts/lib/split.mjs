import { headings, mapProse } from './markdown.mjs';

/**
 * Sections of long guides that get their own page. Used to give docs from
 * earlier releases the same page addresses as the current docs.
 * `sections` lists heading titles in the order they appear on the new page.
 */
export const SPLITS = {
  api: [
    { slug: 'schemas', title: 'Schemas', description: 'Define entities, fields, views, and foreign keys.', sections: ['Schema Management API', 'Foreign Key Relationships'], keep: ['Foreign Key Relationships'] },
    { slug: 'query', title: 'Query and batch', description: 'Filter, sort, and page through records.', sections: ['Query Parameters'] },
    { slug: 'realtime', title: 'Realtime', description: 'Receive live record changes over Server-Sent Events.', sections: ['Realtime API', 'WebSocket Realtime API'] },
    { slug: 'sys', title: 'System API', description: 'Admin endpoints for running and managing a MantisBase server.', sections: ['System Endpoints'] },
    { slug: 'api/custom-endpoints', title: 'Custom endpoints', description: 'Add your own routes, read request bodies, and redirect paths.', sections: ['Custom Endpoints'] },
    { slug: 'api/middleware', title: 'Middleware', description: 'Run checks before a request reaches its handler.', sections: ['Middlewares'] },
    { slug: 'api/dashboard', title: 'Admin dashboard', description: 'Manage schemas, records, users, and settings in the browser.', sections: ['Admin Dashboard'] },
  ],
  sys: [
    { slug: 'sys/settings', title: 'Settings', description: 'Configure server settings, SMTP, and CORS.', sections: ['Settings'] },
    { slug: 'sys/backups', title: 'Backups and updates', description: 'Create backup archives and update the server.', sections: ['Backups', 'Updates'] },
    { slug: 'sys/monitoring', title: 'Metrics and logs', description: 'Scrape Prometheus metrics and search server logs.', sections: ['Metrics', 'Logs Endpoint'] },
  ],
  realtime: [
    { slug: 'realtime/websocket', title: 'WebSocket realtime', description: 'Receive live record changes over a WebSocket.', sections: ['WebSocket Realtime API'] },
    { slug: 'realtime/channels', title: 'User channels', description: 'Send messages between clients on named channels.', sections: ['User channels'] },
  ],
  files: [
    { slug: 'files/storage', title: 'File storage and limits', description: 'Where files are stored, upload limits, and file field types.', sections: ['File Storage', 'Field Types', 'Important Notes'] },
  ],
  auth: [
    { slug: 'auth/sign-in', title: 'Sign-in and tokens', description: 'Sign in with a password, then use, refresh, verify, and revoke tokens.', sections: ['Login', 'Using Tokens', 'Refresh Token', 'Verify Token', 'Token Expiration', 'Logout'] },
    { slug: 'auth/email-code', title: 'Email sign-in codes', description: 'Sign users in with a one-time code sent by email.', sections: ['Email sign-in code'] },
    { slug: 'auth/verification', title: 'Email verification and password reset', description: 'Verify email addresses and let users reset a forgotten password.', sections: ['Email verification', 'Password reset'] },
    { slug: 'auth/api-keys', title: 'API keys', description: 'Create long-lived keys for scripts and services.', sections: ['API Keys'] },
    { slug: 'auth/oauth', title: 'OAuth', description: 'Let users sign in with an external identity provider.', sections: ['OAuth'] },
  ],
  rules: [
    { slug: 'rules/expressions', title: 'Rule expressions', description: 'Write custom access rules with the expression language.', sections: ['Expression Evaluation', 'Expression Language', 'Expression Limitations'] },
    { slug: 'rules/examples', title: 'Rule examples', description: 'Ready-made access rules and how to apply them.', sections: ['Rule Examples', 'Setting Rules via API', 'Best Practices'] },
    { slug: 'rules/troubleshooting', title: 'Troubleshooting access rules', description: 'Find out why a request was denied or a rule failed.', sections: ['Troubleshooting'] },
  ],
  scripting: [
    { slug: 'scripting/routes', title: 'Routes and middleware', description: 'Add HTTP routes and middleware in JavaScript.', sections: ['MbRouter', 'Requests', 'Middlewares (C++ factories)'] },
    { slug: 'scripting/data', title: 'Data and services', description: 'Use entities, the database, and server services from JavaScript.', sections: ['Application', 'MbDatabase', 'Files', 'Realtime', 'Utils (utility functions)', 'Console'] },
    { slug: 'scripting/hooks', title: 'Lifecycle hooks', description: 'Run JavaScript when the server starts or records change.', sections: ['Lifecycle hooks'] },
    { slug: 'scripting/workers', title: 'Workers and HTTP client', description: 'Run background workers and call other services from JavaScript.', sections: ['Workers', 'HTTP client'] },
    { slug: 'scripting/migrations', title: 'Migrations', description: 'Keep schema changes in versioned JavaScript files.', sections: ['Migrations'] },
  ],
  python: [
    { slug: 'python/routes', title: 'Routes in Python', description: 'Handle HTTP requests and middleware in Python.', sections: ['Router', 'Request', 'Response'] },
    { slug: 'python/data', title: 'Data and auth in Python', description: 'Use the database, entities, and auth from Python.', sections: ['Database', 'Entity', 'Auth'] },
    { slug: 'python/services', title: 'Services in Python', description: 'Use files, settings, logs, realtime, and mail from Python.', sections: ['Files', 'Settings', 'Logs', 'Realtime', 'Mailer', 'Utils'] },
  ],
};

const norm = (s) => s.toLowerCase().replace(/[`*]/g, '').trim();

function trimSection(lines) {
  let text = lines.join('\n').trim();
  text = text.replace(/(?:\n[ \t]*---[ \t]*)+$/, '').replace(/^(---\s*\n)+/, '');
  return text.trim();
}

function shift(text, by) {
  if (!by) return text;
  return mapProse(text, (line) =>
    line.replace(/^( {0,3})(#{1,6})(\s)/, (_, a, h, b) => a + '#'.repeat(Math.min(6, Math.max(2, h.length + by))) + b),
  );
}

/**
 * Split one page. Returns { rest, parts, moved } where each part is
 * { slug, title, description, body } and moved maps old anchors to
 * { slug, anchor }.
 */
export function splitPage(slug, body, { skip = () => false, linkTo = (s) => `/${s}.md` } = {}) {
  const rules = (SPLITS[slug] ?? []).filter((r) => !skip(r.slug));
  const lines = body.split('\n');
  const hs = headings(body);
  const taken = new Array(lines.length).fill(false);
  const moved = new Map();
  const parts = [];

  const find = (title) => hs.find((h) => norm(h.title) === norm(title) && !taken[h.line]);
  const endOf = (h) => hs.find((n) => n.line > h.line && n.level <= h.level)?.line ?? lines.length;

  // Claim nested sections first so that their parent does not swallow them.
  const claims = [];
  for (const rule of rules) for (const title of rule.sections) {
    const h = find(title);
    if (h) claims.push({ rule, title, h, end: endOf(h) });
    if (h) taken[h.line] = true;
  }
  claims.sort((a, b) => b.h.level - a.h.level);
  const owner = new Array(lines.length).fill(null);
  for (const c of claims) for (let i = c.h.line; i < c.end; i++) if (!owner[i]) owner[i] = c;

  for (const rule of rules) {
    const mine = claims.filter((c) => c.rule === rule).sort((a, b) => rule.sections.indexOf(a.title) - rule.sections.indexOf(b.title));
    if (!mine.length) continue;
    const chunks = [];
    const mapping = [];
    mine.forEach((c, idx) => {
      const inner = hs.filter((h) => owner[h.line] === c && h !== c.h);
      const drop = (mine.length === 1 || (idx === 0 && rule.keep)) && !(rule.keep ?? []).includes(c.title);
      const by = drop ? 1 - c.h.level : 2 - c.h.level;
      const bodyLines = [];
      for (let i = c.h.line + 1; i < c.end; i++) if (owner[i] === c) bodyLines.push(lines[i]);
      const text = shift(trimSection(bodyLines), by);
      chunks.push(drop ? text : `## ${c.h.title}\n\n${text}`);
      mapping.push({ old: c.h.anchor, drop });
      for (const h of inner) mapping.push({ old: h.anchor, drop: false });
    });
    const partBody = chunks.join('\n\n') + '\n';
    const fresh = headings(partBody);
    let n = 0;
    for (const m of mapping) moved.set(m.old, { slug: rule.slug, anchor: m.drop ? '' : fresh[n++].anchor });
    parts.push({ slug: rule.slug, title: rule.title, description: rule.description, body: partBody });
  }

  if (!parts.length) return { rest: body, parts, moved };
  let rest = trimSection(lines.filter((_, i) => !owner[i])) + '\n';
  rest = rest.replace(/(\n---\s*\n)(\s*---\s*\n)+/g, '$1');
  const kept = hs.filter((h) => !owner[h.line]);
  const fresh = headings(rest);
  kept.forEach((h, i) => {
    if (fresh[i] && fresh[i].anchor !== h.anchor) moved.set(h.anchor, { slug, anchor: fresh[i].anchor });
  });
  const list = parts.map((p) => `- [${p.title}](${linkTo(p.slug)}): ${p.description}`).join('\n');
  const block = `## In this section\n\n${list}\n`;
  if (fresh.length) {
    const rl = rest.split('\n');
    const intro = trimSection(rl.slice(0, fresh[0].line));
    const after = rl.slice(fresh[0].line).join('\n');
    rest = `${intro ? intro + '\n\n' : ''}${block}\n${after}`;
  } else rest = `${rest}\n${block}`;
  return { rest, parts, moved };
}

/** Split every legacy page in place. Returns a map of moved anchors. */
export function splitLegacyPages(pages) {
  const moved = new Map();
  const exists = (s) => pages.some((p) => p.slug === s);
  for (let i = 0; i < pages.length; i++) {
    const page = pages[i];
    if (!page.legacy || !SPLITS[page.slug]) continue;
    const result = splitPage(page.slug, page.body, { skip: exists });
    if (!result.parts.length) continue;
    page.body = result.rest;
    for (const [anchor, to] of result.moved) moved.set(`${page.slug}#${anchor}`, to);
    for (const part of result.parts) {
      pages.push({ ...part, file: `${part.slug}.md`, source: page.source, origin: page.slug, legacy: true });
    }
  }
  // Follow sections that moved twice, such as api -> sys -> sys/settings.
  for (const [key, to] of moved) {
    const next = to.anchor && moved.get(`${to.slug}#${to.anchor}`);
    if (next) moved.set(key, next);
  }
  return moved;
}
