#!/usr/bin/env node
import path from 'node:path';
import { parseArgs } from 'node:util';
import config from '../site.config.mjs';
import { hasDoxygen } from './lib/cpp.mjs';
import { exportTree, listTags } from './lib/git.mjs';
import { CACHE, REPO, reset, WEBSITE, write } from './lib/paths.mjs';
import { writeRedirects } from './lib/redirects.mjs';
import { collectSdks, saveSdkOutput, sdkState } from './lib/sdk.mjs';
import { collect, redirectPage, render } from './lib/site.mjs';
import { selectVersions } from './lib/versions.mjs';

const { values: args, positionals } = parseArgs({
  allowPositionals: true,
  options: {
    out: { type: 'string', default: path.join(WEBSITE, 'dist') },
    port: { type: 'string' },
    'no-cpp': { type: 'boolean', default: false },
    'no-sdk': { type: 'boolean', default: false },
  },
});
const command = positionals[0] ?? 'build';
const out = path.resolve(args.out);
let withCpp = !args['no-cpp'];
if (withCpp && !hasDoxygen()) {
  if (command !== 'dev') {
    console.error('Doxygen is not installed. Install it, or pass --no-cpp to skip the C++ API docs.');
    process.exit(1);
  }
  console.warn('warning: Doxygen is not installed, so the C++ API docs are skipped.');
  withCpp = false;
}

function report(problems, lenient, label = '') {
  for (const p of problems) console.warn(`${lenient ? 'warning' : 'error'}: ${label}${p}`);
  if (problems.length && !lenient) {
    console.error(`${problems.length} problem(s) found in the docs.`);
    process.exit(1);
  }
}

async function buildAll() {
  const versions = selectVersions(listTags(REPO), config.versions);
  console.log(`Building ${versions.map((v) => v.tag).join(', ')}`);
  const sdks = args['no-sdk'] ? null : collectSdks(versions);
  const sites = [];
  for (const v of versions) {
    const root = exportTree(REPO, v.tag, path.join(CACHE, 'src', v.tag), ['doc', 'assets', 'include', 'mantisbase.d.ts']);
    const site = await collect({ root, base: v.base, version: v.tag, kind: v.kind, lenient: true, withCpp, sdks: sdks?.get(v.tag) });
    report(site.problems, true, `[${v.tag}] `);
    sites.push({ v, site });
  }
  const menu = sites.map(({ v, site }) => ({ tag: v.tag, kind: v.kind, base: v.base, pages: site.slugs, cpp: Boolean(site.cpp) }));

  reset(out);
  for (const { v, site } of sites) {
    console.log(`  ${v.tag} -> ${v.base} (${site.slugs.length} pages)`);
    render(site, { out: path.join(out, v.path), versions: menu });
  }

  const latest = sites.find(({ v }) => v.kind === 'latest');
  writeRedirects(out, latest.v.base);
  for (const slug of latest.site.slugs) {
    const rel = slug ? `${slug}/` : '';
    write(path.join(out, latest.v.tag, rel, 'index.html'), redirectPage(latest.v.base + rel));
  }
  if (latest.site.cpp) write(path.join(out, latest.v.tag, 'cpp-api/index.html'), redirectPage(`${latest.v.base}cpp-api/`));
  write(path.join(out, 'versions.json'), JSON.stringify(menu.map(({ pages, ...v }) => v), null, 2) + '\n');
  if (sdks) saveSdkOutput(sdks, path.join(out, '_sdk'));
  write(path.join(out, '_sdk-state.json'), JSON.stringify(sdkState(), null, 2) + '\n');
  write(path.join(out, '.nojekyll'), '');
  console.log(`Done: ${out}`);
}

if (command === 'dev' || command === 'build') {
  const dev = command === 'dev';
  const sdks = args['no-sdk'] ? undefined : collectSdks().get('dev');
  const site = await collect({ root: REPO, base: '/', version: 'dev', lenient: dev, withCpp, sdks });
  report(site.problems, dev);
  render(site, { out, dev, port: args.port });
  if (!dev) {
    writeRedirects(out, '/');
    console.log(`Built ${site.slugs.length} pages in ${out}`);
  }
} else if (command === 'all') {
  await buildAll();
} else {
  console.error(`Unknown command "${command}". Use dev, build, or all.`);
  process.exit(2);
}
