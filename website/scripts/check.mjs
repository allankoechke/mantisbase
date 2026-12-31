#!/usr/bin/env node
import fs from 'node:fs';
import path from 'node:path';
import { parseArgs } from 'node:util';
import { WEBSITE } from './lib/paths.mjs';

const { values } = parseArgs({
  options: {
    dir: { type: 'string', default: path.join(WEBSITE, 'dist') },
    warn: { type: 'boolean', default: false },
  },
});
const root = path.resolve(values.dir);
if (!fs.existsSync(root)) {
  console.error(`No site at ${root}`);
  process.exit(1);
}

const SKIP = /^(https?:|mailto:|tel:|data:|javascript:)/i;
const problems = [];

function walk(dir) {
  return fs.readdirSync(dir, { withFileTypes: true }).flatMap((e) => {
    const full = path.join(dir, e.name);
    return e.isDirectory() ? walk(full) : [full];
  });
}

function ids(html) {
  const found = new Set();
  for (const m of html.matchAll(/\s(?:id|name)=["']([^"']+)["']/g)) found.add(m[1]);
  return found;
}

function resolve(from, href) {
  const url = new URL(href, 'http://docs.local' + from);
  let file = decodeURIComponent(url.pathname);
  if (file.endsWith('/')) file += 'index.html';
  const disk = path.join(root, file);
  return { disk, hash: decodeURIComponent(url.hash.slice(1)), file };
}

const pages = walk(root).filter((f) => f.endsWith('.html'));
const cache = new Map();
const pageIds = (file) => {
  if (!cache.has(file)) cache.set(file, ids(fs.readFileSync(file, 'utf8')));
  return cache.get(file);
};

for (const file of pages) {
  const rel = '/' + path.relative(root, file).split(path.sep).join('/');
  const from = rel.endsWith('/index.html') ? rel.slice(0, -'index.html'.length) : rel;
  const html = fs.readFileSync(file, 'utf8');
  for (const m of html.matchAll(/\s(?:href|src)=["']([^"']+)["']/g)) {
    const href = m[1].trim();
    if (!href || href.startsWith('#') || SKIP.test(href) || href.startsWith('//')) {
      if (!file.includes(`${path.sep}cpp-api${path.sep}`) && href.startsWith('#') && href.length > 1 && !pageIds(file).has(decodeURIComponent(href.slice(1)))) {
        problems.push(`${rel}: missing anchor ${href}`);
      }
      continue;
    }
    const target = resolve(from, href);
    if (!target.disk.startsWith(root)) {
      problems.push(`${rel}: link leaves the site: ${href}`);
      continue;
    }
    let disk = target.disk;
    if (fs.existsSync(disk) && fs.statSync(disk).isDirectory()) disk = path.join(disk, 'index.html');
    if (!fs.existsSync(disk)) {
      // A folder without a trailing slash still serves index.html on GitHub Pages after a redirect.
      if (fs.existsSync(disk + '/index.html')) disk += '/index.html';
      else {
        problems.push(`${rel}: missing ${href}`);
        continue;
      }
    }
    // Doxygen index pages link to letter anchors that exist only when that letter has entries.
    const cpp = disk.includes(`${path.sep}cpp-api${path.sep}`);
    if (!cpp && target.hash && disk.endsWith('.html') && !pageIds(disk).has(target.hash)) {
      problems.push(`${rel}: missing anchor ${href}`);
    }
  }
}

for (const p of problems) console.warn(`${values.warn ? 'warning' : 'error'}: ${p}`);
if (problems.length && !values.warn) {
  console.error(`${problems.length} broken link(s).`);
  process.exit(1);
}
console.log(problems.length ? `${problems.length} broken link(s), treated as warnings.` : `Checked ${pages.length} pages.`);
