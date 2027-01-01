import { execFileSync, spawnSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import config from '../../site.config.mjs';
import { escapeHtml } from './markdown.mjs';
import { CACHE, copy, REPO, reset, WEBSITE } from './paths.mjs';

const THEME = '2.5.0'; // Keep in sync with cmake/add-doxygen.cmake.

export function hasDoxygen() {
  return spawnSync('doxygen', ['--version'], { stdio: 'ignore' }).status === 0;
}

function themeDir() {
  const dir = path.join(CACHE, `doxygen-awesome-${THEME}`);
  if (!fs.existsSync(path.join(dir, 'doxygen-awesome.css'))) {
    reset(dir);
    const tar = `${dir}.tar.gz`;
    execFileSync('curl', ['-fsSL', '--retry', '3', '-o', tar, `https://github.com/jothepro/doxygen-awesome-css/archive/refs/tags/v${THEME}.tar.gz`]);
    execFileSync('tar', ['-xzf', tar, '--strip-components=1', '-C', dir]);
    fs.rmSync(tar);
  }
  return dir;
}

const unescapeXml = (s) => s.replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&quot;/g, '"').replace(/&apos;/g, "'").replace(/&amp;/g, '&');
const tag = (xml, name) => unescapeXml(new RegExp(`<${name}>([\\s\\S]*?)</${name}>`).exec(xml)?.[1] ?? '');

/** Map fully qualified C++ names to pages, using a Doxygen tag file. */
export function parseTagFile(xml) {
  const map = new Map();
  const add = (name, href) => {
    if (name && !map.has(name)) map.set(name, href);
  };
  const compounds = [...xml.matchAll(/<compound kind="(\w+)">([\s\S]*?)<\/compound>/g)];
  // Classes and namespaces win over file entries for the same symbol.
  compounds.sort((a, b) => (a[1] === 'file') - (b[1] === 'file'));
  for (const [, kind, body] of compounds) {
    const head = body.split('<member')[0];
    const name = tag(head, 'name');
    const file = tag(head, 'filename');
    if (!file) continue;
    const href = file.includes('.html') ? file : `${file}.html`;
    if (kind !== 'dir') add(name, href);
    for (const [, m] of body.matchAll(/<member kind="\w+"[^>]*>([\s\S]*?)<\/member>/g)) {
      const member = tag(m, 'name');
      const target = `${tag(m, 'anchorfile')}#${tag(m, 'anchor')}`;
      add(kind === 'file' ? member : `${name}::${member}`, target);
    }
  }
  return map;
}

export function lookupSymbol(map, symbol) {
  const name = symbol.replace(/\(\)$/, '').replace(/^::/, '');
  return map.get(name) ?? map.get(`mb::${name}`) ?? null;
}

/** Run Doxygen on `<root>/include`. */
export function buildCpp(root, version) {
  const out = path.join(CACHE, 'cpp', version);
  reset(out);
  const vars = {
    DOXY_VERSION: version,
    DOXY_OUTPUT: out,
    PROJECT_SOURCE_DIR: root,
    DOXY_MAINPAGE: path.join(WEBSITE, 'doxygen/mainpage.md'),
    DOXY_TAGFILE: path.join(out, 'api.tag'),
    AWESOME_CSS_DIR: themeDir(),
    DOXY_THEME_DIR: path.join(WEBSITE, 'doxygen'),
  };
  const doxyfile = fs.readFileSync(path.join(REPO, 'doc/Doxyfile.in'), 'utf8').replace(/@(\w+)@/g, (m, k) => vars[k] ?? m);
  fs.writeFileSync(path.join(out, 'Doxyfile'), doxyfile);
  const res = spawnSync('doxygen', [path.join(out, 'Doxyfile')], { encoding: 'utf8', maxBuffer: 64 << 20 });
  if (res.status !== 0) throw new Error(`doxygen failed: ${res.stderr}`);
  const html = path.join(out, 'html');
  copy(path.join(WEBSITE, 'doxygen/cpp.js'), path.join(html, 'cpp.js'));
  copy(path.join(WEBSITE, 'brand/logo.svg'), path.join(html, 'mb-logo.svg'));
  copy(path.join(WEBSITE, 'brand/logo-nbg.svg'), path.join(html, 'mb-mark.svg'));
  return { html, symbols: parseTagFile(fs.readFileSync(vars.DOXY_TAGFILE, 'utf8')) };
}

/** Add the shared top bar to every Doxygen page. */
export function decorateCpp(dir, { base, version, kind, nav, versions }) {
  const label = (v) => (v.kind === 'latest' ? `${v.tag} (latest)` : v.kind === 'prerelease' ? `${v.tag} (preview)` : v.tag);
  const target = (v) => (v.cpp ? `${v.base}cpp-api/` : v.base);
  const switcher = versions.length
    ? `<select data-mb-switcher aria-label="Docs version">${versions.map((v) => `<option value="${target(v)}"${v.tag === version ? ' selected' : ''}>${escapeHtml(label(v))}</option>`).join('')}</select>`
    : '';
  const links = nav
    .filter((n) => n.label !== 'Docs' && n.label !== 'C++ API')
    .concat([{ label: 'GitHub', href: config.links.github }, { label: 'Discord', href: config.links.discord }])
    .map((n) => `<a href="${escapeHtml(n.href)}">${escapeHtml(n.label)}</a>`)
    .join('');
  const bar =
    `<div class="mb-bar"><a class="mb-brand" href="${config.links.home}"><span class="mb-mark" aria-hidden="true"></span>MantisBase</a>` +
    `<a class="mb-section" href="index.html">C++ API</a>${switcher}` +
    `<nav aria-label="Main">${links}<button type="button" data-mb-theme aria-label="Switch between light and dark theme">Theme</button><a class="mb-back" href="${base}">&larr; Back to docs</a></nav></div>`;
  const latest = versions.find((v) => v.kind === 'latest');
  const note =
    latest && (kind === 'older' || kind === 'prerelease')
      ? `<div class="mb-bar-note" role="note">You are reading the docs for ${escapeHtml(version)}, ${kind === 'older' ? 'an older release' : 'a pre-release that may still change'}. <a href="${target(latest)}">Go to the latest stable docs (${escapeHtml(latest.tag)})</a></div>`
      : '';
  const head =
    '<link rel="icon" href="mb-logo.svg" type="image/svg+xml"><script src="doxygen-awesome-fragment-copy-button.js"></script>' +
    '<script src="doxygen-awesome-paragraph-link.js"></script><script src="cpp.js"></script></head>';
  for (const f of fs.readdirSync(dir)) {
    if (!f.endsWith('.html')) continue;
    const file = path.join(dir, f);
    let html = fs.readFileSync(file, 'utf8');
    if (!html.includes('<div id="top">')) continue;
    html = html
      .replace('</head>', () => head)
      .replace(/<body([^>]*)>/, (m) => (m.includes('class="') ? m.replace('class="', 'class="mb-themed ') : m.replace('<body', '<body class="mb-themed"')))
      .replace('<div id="top">', () => `<div id="top">${bar}${note}`);
    fs.writeFileSync(file, html);
  }
}
