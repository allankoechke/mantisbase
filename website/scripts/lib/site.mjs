import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import config from '../../site.config.mjs';
import { describe, homePage, indexPages, loadGuides, rewriteLinks, tidyBody, urlFor } from './content.mjs';
import { buildCpp, decorateCpp, lookupSymbol } from './cpp.mjs';
import { dtsPages } from './dts.mjs';
import { escapeHtml, stringifyFrontmatter } from './markdown.mjs';
import { buildSidebar } from './nav.mjs';
import { openapiPages } from './openapi.mjs';
import { CONTENT, copy, MANIFEST, PUBLIC, reset, WEBSITE, write } from './paths.mjs';
import { addSdkPages } from './sdk.mjs';
import { splitLegacyPages } from './split.mjs';
import { renderTabs } from './tabs.mjs';

const read = (file) => (fs.existsSync(file) ? fs.readFileSync(file, 'utf8') : null);

/** Collect and prepare every page for one version. */
export async function collect({ root, base, version, kind = 'dev', lenient, withCpp = true, sdks }) {
  const site = { root, base, version, kind, lenient, problems: [], assets: new Map(), extras: {}, cards: [], extraFiles: [] };
  site.problem = (msg) => site.problems.push(msg);
  const pages = loadGuides(root);
  const moved = splitLegacyPages(pages);
  for (const p of pages) p.body = tidyBody(p.body);
  site.pages = pages;

  site.addGroup = (group, label, generated) => {
    if (!generated.length) return;
    pages.push(...generated);
    (site.extras[group] ??= []).push({ label, collapsed: true, items: generated.map((p) => ({ slug: p.slug, label: p.label ?? p.title })) });
  };

  const specFile = path.join(root, 'doc/openapi.yaml');
  const spec = read(specFile);
  if (spec) {
    site.assets.set('openapi.yaml', specFile);
    site.addGroup('rest', 'Endpoint reference', openapiPages(spec, { base, repair: lenient }));
  }
  const dtsFile = path.join(root, 'mantisbase.d.ts');
  const dts = read(dtsFile);
  if (dts) {
    site.assets.set('mantisbase.d.ts', dtsFile);
    site.addGroup('scripting', 'API reference', dtsPages(dts, { base }));
  }

  if (sdks) addSdkPages(site, sdks);

  if (withCpp && fs.existsSync(path.join(root, 'include'))) {
    site.cpp = buildCpp(root, version);
    site.cards.push({ title: 'C++ API Docs', description: 'Reference for every public C++ class and function.', href: `${base}cpp-api/` });
  }
  site.resolveExtra = (href, label, page) => {
    if (!href.startsWith('cpp:')) return undefined;
    if (!site.cpp) return { raw: label };
    const symbol = href.slice(4);
    if (symbol === '' || symbol === 'index') return `${base}cpp-api/`;
    const hit = lookupSymbol(site.cpp.symbols, symbol);
    if (hit) return `${base}cpp-api/${hit}`;
    site.problem(`${page.file}: unknown C++ symbol "${symbol}"`);
    return { raw: label };
  };

  const ctx = { root, base, lenient, problem: site.problem, assets: site.assets, moved, resolveExtra: site.resolveExtra, ...indexPages(pages) };
  for (const p of pages) {
    if (p.source === 'openapi.yaml') p.body = rewriteLinks(p, { ...ctx, lenient: true, problem: (m) => console.warn(`warning: ${m}`) });
    else if (!p.generated) p.body = renderTabs(rewriteLinks(p, ctx), (m) => site.problem(`${p.file}: ${m}`));
  }
  site.slugs = ['', ...pages.map((p) => p.slug)];
  return site;
}

/** Write one version's content and build it with Astro. */
export function render(site, { out, versions = [], dev = false, port } = {}) {
  const { base, version, kind, pages } = site;
  const sidebar = buildSidebar(pages, site.extras);
  if (site.cpp) {
    sidebar.push({
      label: 'C++ API Docs',
      items: [
        { label: 'Overview', link: '/cpp-api/' },
        { label: 'All classes', link: '/cpp-api/annotated/' },
        { label: 'Header files', link: '/cpp-api/files/' },
      ],
    });
  }
  const all = [...pages, homePage(pages, { base, version, extraCards: site.cards })];

  reset(CONTENT);
  reset(PUBLIC);
  copy(path.join(WEBSITE, 'brand/logo.svg'), path.join(PUBLIC, 'favicon.svg'));
  copy(path.join(WEBSITE, 'brand/logo-nbg.svg'), path.join(PUBLIC, 'logo-nbg.svg'));
  for (const [dest, src] of site.assets) copy(src, path.join(PUBLIC, dest));
  for (const p of all) {
    const fm = { title: p.title, description: describe(p), ...p.frontmatter };
    if (!fm.description) delete fm.description;
    write(path.join(CONTENT, `${p.slug || 'index'}.md`), stringifyFrontmatter(fm, p.body));
  }

  const has = (s) => site.slugs.includes(s);
  const nav = [{ label: 'Docs', href: urlFor(base, has('quickstart') ? 'quickstart' : '') }];
  if (has('sdk')) nav.push({ label: 'SDKs', href: urlFor(base, 'sdk') });
  if (site.cpp) nav.push({ label: 'C++ API', href: `${base}cpp-api/` });
  nav.push({ label: 'Demo', href: config.links.demo });
  if (site.cpp) decorateCpp(site.cpp.html, { base, version, kind, nav, versions });

  write(MANIFEST, JSON.stringify({ base, version, kind, sidebar, nav, versions }));
  if (dev) {
    if (site.cpp) copy(site.cpp.html, path.join(PUBLIC, 'cpp-api'));
    return astro('dev', port ? ['--port', port] : []);
  }
  astro('build', ['--outDir', path.resolve(out), '--force']);
  if (site.cpp) {
    copy(site.cpp.html, path.join(out, 'cpp-api'));
    // Starlight adds a trailing slash to sidebar links.
    for (const name of ['annotated', 'files', 'classes', 'namespaces', 'hierarchy']) {
      if (fs.existsSync(path.join(out, 'cpp-api', `${name}.html`))) {
        write(path.join(out, 'cpp-api', name, 'index.html'), redirectPage(`${base}cpp-api/${name}.html`));
      }
    }
  }
}

function astro(cmd, extra) {
  const bin = path.join(WEBSITE, 'node_modules/astro/bin/astro.mjs');
  const quiet = cmd === 'build' && !process.env.MB_DOCS_VERBOSE;
  const res = spawnSync(process.execPath, [bin, cmd, ...extra], {
    cwd: WEBSITE,
    stdio: quiet ? ['ignore', 'pipe', 'pipe'] : 'inherit',
    encoding: 'utf8',
    maxBuffer: 64 << 20,
    env: { ...process.env, ASTRO_TELEMETRY_DISABLED: '1' },
  });
  if (res.status !== 0) {
    if (quiet) console.error(res.stdout, res.stderr);
    throw new Error(`astro ${cmd} failed`);
  }
}

export function redirectPage(to, { keepHash = true } = {}) {
  const t = escapeHtml(to);
  return `<!doctype html>
<html lang="en"><head><meta charset="utf-8"><title>Redirecting</title>
<meta name="robots" content="noindex"><link rel="canonical" href="${t}">
<script>location.replace(${JSON.stringify(to)}${keepHash ? ' + (location.hash && !' + JSON.stringify(to.includes('#')) + ' ? location.hash : "")' : ''});</script>
<meta http-equiv="refresh" content="0; url=${t}"></head>
<body><p>This page has moved to <a href="${t}">${t}</a>.</p></body></html>
`;
}
