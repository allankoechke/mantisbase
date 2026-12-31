/**
 * Sidebar layout shared by every version. Pages that a version does not have
 * are skipped. A page can also choose its place with front matter:
 *   group: concepts
 *   order: 25
 *   label: Short name
 */
export const GROUPS = [
  { id: 'start', label: 'Getting started', description: 'Install MantisBase and make your first request.' },
  { id: 'concepts', label: 'Core concepts', description: 'Schemas, queries, and access rules.' },
  { id: 'rest', label: 'REST API', description: 'Endpoints, responses, and custom routes.' },
  { id: 'auth', label: 'Authentication', description: 'Sign-in, tokens, API keys, and OAuth.' },
  { id: 'realtime', label: 'Realtime', description: 'Live updates over SSE and WebSocket.' },
  { id: 'files', label: 'Files', description: 'Upload, serve, and protect files.' },
  { id: 'scripting', label: 'Extending with JavaScript', description: 'Custom routes, hooks, and migrations.' },
  { id: 'sdk', label: 'SDKs', description: 'HTTP clients for JavaScript, Python, Go, and C++.' },
  { id: 'ops', label: 'Deployment and operations', description: 'Docker, settings, backups, and monitoring.' },
  { id: 'embed', label: 'Embedding', description: 'Run MantisBase inside a C++ or Python app.' },
  { id: 'other', label: 'Other', description: 'More pages for this version.' },
];

// [slug, group, sidebar label]
const PAGES = [
  ['quickstart', 'start', 'Quick start'],
  ['installation', 'start', 'Installation'],
  ['api/dashboard', 'start', 'Admin dashboard'],

  ['schemas', 'concepts', 'Schemas'],
  ['query', 'concepts', 'Query and batch'],
  ['rules', 'concepts', 'Access rules'],
  ['rules/expressions', 'concepts', 'Rule expressions'],
  ['rules/examples', 'concepts', 'Rule examples'],
  ['rules/troubleshooting', 'concepts', 'Troubleshooting rules'],

  ['api', 'rest', 'Overview'],
  ['api/custom-endpoints', 'rest', 'Custom endpoints'],
  ['api/middleware', 'rest', 'Middleware'],

  ['auth', 'auth', 'Overview'],
  ['auth/sign-in', 'auth', 'Sign-in and tokens'],
  ['auth/email-code', 'auth', 'Email sign-in codes'],
  ['auth/verification', 'auth', 'Verification and password reset'],
  ['auth/api-keys', 'auth', 'API keys'],
  ['auth/oauth', 'auth', 'OAuth'],

  ['realtime', 'realtime', 'Overview and SSE'],
  ['realtime/websocket', 'realtime', 'WebSocket'],
  ['realtime/channels', 'realtime', 'User channels'],

  ['files', 'files', 'Upload and serve'],
  ['files/storage', 'files', 'Storage and limits'],

  ['scripting', 'scripting', 'Overview'],
  ['scripting/routes', 'scripting', 'Routes and middleware'],
  ['scripting/data', 'scripting', 'Data and services'],
  ['scripting/hooks', 'scripting', 'Hooks'],
  ['scripting/workers', 'scripting', 'Workers and HTTP client'],
  ['scripting/migrations', 'scripting', 'Migrations'],

  ['sdk', 'sdk', 'Overview'],

  ['cmd', 'ops', 'Command line'],
  ['docker', 'ops', 'Docker'],
  ['sys', 'ops', 'System API'],
  ['sys/settings', 'ops', 'Settings'],
  ['sys/backups', 'ops', 'Backups and updates'],
  ['sys/monitoring', 'ops', 'Metrics and logs'],
  ['healthcheck', 'ops', 'Health check'],

  ['embedding', 'embed', 'C++ embedding'],
  ['cpp-dev-package', 'embed', 'C++ dev package'],
  ['python', 'embed', 'Python embedding'],
  ['python/routes', 'embed', 'Python routes'],
  ['python/data', 'embed', 'Python data and auth'],
  ['python/services', 'embed', 'Python services'],
];

const KNOWN = new Map(PAGES.map(([slug, group, label], i) => [slug, { group, label, order: (i + 1) * 10 }]));
const GROUP_IDS = new Set(GROUPS.map((g) => g.id));

export function knownPage(slug) {
  return KNOWN.get(slug);
}

/** Work out where a page sits in the sidebar. */
export function placement(page) {
  const known = KNOWN.get(page.slug);
  const parent = KNOWN.get(page.slug.split('/')[0]);
  let group = page.group ?? known?.group ?? parent?.group ?? 'other';
  if (!GROUP_IDS.has(group)) group = 'other';
  return {
    group,
    label: page.label ?? known?.label ?? page.title,
    order: page.order ?? known?.order ?? (parent ? parent.order + 5 : 10000),
  };
}

/**
 * Build the Starlight sidebar. `extras` adds entries to the end of a group:
 * { rest: [{ label, collapsed, items }] }.
 */
export function buildSidebar(pages, extras = {}) {
  const byGroup = new Map(GROUPS.map((g) => [g.id, []]));
  for (const page of pages) {
    if (page.generated) continue;
    const p = placement(page);
    byGroup.get(p.group).push({ ...p, slug: page.slug });
  }
  const sidebar = [];
  for (const g of GROUPS) {
    const items = byGroup
      .get(g.id)
      .sort((a, b) => a.order - b.order || a.label.localeCompare(b.label))
      .map((p) => ({ slug: p.slug, label: p.label }));
    items.push(...(extras[g.id] ?? []));
    if (items.length) sidebar.push({ label: g.label, items, collapsed: g.id === 'other' });
  }
  return sidebar;
}
