#!/usr/bin/env node
import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { parseArgs } from 'node:util';
import config from '../site.config.mjs';
import { describe, homePage, indexPages, loadGuides, rewriteLinks, tidyBody, urlFor } from './lib/content.mjs';
import { stringifyFrontmatter } from './lib/markdown.mjs';
import { buildSidebar } from './lib/nav.mjs';
import { splitLegacyPages } from './lib/split.mjs';
import { openapiPages } from './lib/openapi.mjs';
import { dtsPages } from './lib/dts.mjs';
import { renderTabs } from './lib/tabs.mjs';
import { CONTENT, copy, MANIFEST, PUBLIC, REPO, reset, WEBSITE, write } from './lib/paths.mjs';

const { values: args, positionals } = parseArgs({
  allowPositionals: true,
  options: {
    out: { type: 'string', default: path.join(WEBSITE, 'dist') },
    port: { type: 'string' },
  },
});
const command = positionals[0] ?? 'build';

/** Turn one checkout of the repo into Starlight content. */
async function prepare({ root, base, version, lenient }) {
  const problems = [];
  const problem = (msg) => problems.push(msg);
  const pages = loadGuides(root);
  const moved = splitLegacyPages(pages);
  for (const p of pages) p.body = tidyBody(p.body);

  const assets = new Map();
  const extras = {};
  const addGroup = (group, label, generated) => {
    if (!generated.length) return;
    pages.push(...generated);
    (extras[group] ??= []).push({ label, collapsed: true, items: generated.map((p) => ({ slug: p.slug, label: p.label })) });
  };
  const read = (rel) => (fs.existsSync(path.join(root, rel)) ? fs.readFileSync(path.join(root, rel), 'utf8') : null);
  const spec = read('doc/openapi.yaml');
  if (spec) {
    assets.set('openapi.yaml', path.join(root, 'doc/openapi.yaml'));
    addGroup('rest', 'Endpoint reference', openapiPages(spec, { base, repair: lenient }));
  }
  const dts = read('mantisbase.d.ts');
  if (dts) {
    assets.set('mantisbase.d.ts', path.join(root, 'mantisbase.d.ts'));
    addGroup('scripting', 'API reference', dtsPages(dts, { base }));
  }

  const ctx = { root, base, lenient, problem, assets, moved, ...indexPages(pages) };
  for (const p of pages) {
    if (p.source === 'openapi.yaml') p.body = rewriteLinks(p, { ...ctx, lenient: true, problem: (m) => console.warn(`warning: ${m}`) });
    else if (!p.generated) p.body = renderTabs(rewriteLinks(p, ctx), (m) => problem(`${p.file}: ${m}`));
  }

  const sidebar = buildSidebar(pages, extras);
  pages.push(homePage(pages, { base, version }));

  reset(CONTENT);
  reset(PUBLIC);
  copy(path.join(WEBSITE, 'brand/logo.svg'), path.join(PUBLIC, 'favicon.svg'));
  for (const [dest, src] of ctx.assets) copy(src, path.join(PUBLIC, dest));

  for (const p of pages) {
    const fm = { title: p.title, description: describe(p), ...p.frontmatter };
    if (!fm.description) delete fm.description;
    write(path.join(CONTENT, `${p.slug || 'index'}.md`), stringifyFrontmatter(fm, p.body));
  }

  const has = (s) => ctx.bySlug.has(s);
  const nav = [{ label: 'Docs', href: urlFor(base, has('quickstart') ? 'quickstart' : '') }];
  if (has('sdk')) nav.push({ label: 'SDKs', href: urlFor(base, 'sdk') });
  nav.push({ label: 'Demo', href: config.links.demo });

  write(MANIFEST, JSON.stringify({ base, version, sidebar, nav, pages: pages.map((p) => p.slug) }, null, 2));
  return { problems };
}

function astro(cmd, extra = []) {
  const bin = path.join(WEBSITE, 'node_modules/astro/bin/astro.mjs');
  const res = spawnSync(process.execPath, [bin, cmd, ...extra], {
    cwd: WEBSITE,
    stdio: 'inherit',
    env: { ...process.env, ASTRO_TELEMETRY_DISABLED: '1' },
  });
  if (res.status !== 0) throw new Error(`astro ${cmd} failed`);
}

function report(problems, lenient) {
  for (const p of problems) console.warn(`${lenient ? 'warning' : 'error'}: ${p}`);
  if (problems.length && !lenient) {
    console.error(`${problems.length} broken link(s) found.`);
    process.exit(1);
  }
}

if (command === 'dev' || command === 'build') {
  const lenient = command === 'dev';
  const { problems } = await prepare({ root: REPO, base: '/', version: 'dev', lenient });
  report(problems, lenient);
  if (command === 'dev') astro('dev', args.port ? ['--port', args.port] : []);
  else astro('build', ['--outDir', path.resolve(args.out), '--force']);
} else {
  console.error(`Unknown command "${command}". Use dev or build.`);
  process.exit(2);
}
