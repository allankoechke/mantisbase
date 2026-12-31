import { execFileSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import config from '../../site.config.mjs';
import { generateReference } from '../sdk/generate.mjs';
import { listFiles, tidyBody, urlFor } from './content.mjs';
import { exportTree, git, listTags } from './git.mjs';
import { headings, mapLinks, parseFrontmatter, scanLines, summarize } from './markdown.mjs';
import { CACHE, REPO, write } from './paths.mjs';
import { join } from './ref.mjs';
import { compare, parseTag, sameLine } from './versions.mjs';

/**
 * Choose which SDK revision documents one MantisBase release.
 * Returns { ref, match } or null. `releases` is newest first.
 */
export function matchSdk(release, releases, sdkTags, branch = 'master') {
  const tags = sdkTags.map(parseTag).filter(Boolean).sort((a, b) => compare(b, a));
  const exact = tags.find((t) => compare(t, release) === 0);
  if (exact) return { ref: exact.tag, match: 'exact' };
  const earlier = tags.find((t) => sameLine(t, release) && compare(t, release) < 0);
  if (earlier) return { ref: earlier.tag, match: 'earlier' };
  if (releases[0]?.tag === release.tag) return { ref: branch, match: 'branch' };
  if (release.kind === 'latest' && !tags.some((t) => compare(t, release) <= 0)) return { ref: branch, match: 'preview' };
  return null;
}

/** The release to point at when `release` has no SDK docs: the closest newer one, else the newest older one. */
export function nearestWithDocs(release, available) {
  const sorted = [...available].sort(compare);
  return sorted.find((r) => compare(r, release) > 0) ?? sorted.at(-1) ?? null;
}

/** The MantisBase version an SDK checkout is tested against. */
export function targetVersion(src) {
  for (const f of listFiles(path.join(src, '.github/workflows'))) {
    const m = /MB_TEST_VERSION:\s*["']?(v\d+\.\d+\.\d+[\w.-]*)/.exec(fs.readFileSync(path.join(src, '.github/workflows', f), 'utf8'));
    if (m) return m[1];
  }
  return null;
}

const repoUrl = (sdk) => `https://github.com/${sdk.repo}`;

/** Drop contributor sections from a README used as a guide. */
function dropSections(body, pattern) {
  const hs = headings(body).filter((h) => h.level === 2);
  const drop = new Set();
  const lines = body.split('\n');
  hs.forEach((h, i) => {
    if (!pattern.test(h.title.trim())) return;
    for (let n = h.line; n < (hs[i + 1]?.line ?? lines.length); n++) drop.add(n);
  });
  return lines.filter((_, i) => !drop.has(i)).join('\n');
}

/** Read guide/getting-started.md, or README.md when there is no guide. */
export function loadGuide(src, sdk, ref) {
  const file = ['guide/getting-started.md', 'README.md'].find((f) => fs.existsSync(path.join(src, f)));
  if (!file) throw new Error('no guide/getting-started.md or README.md found');
  const parsed = parseFrontmatter(fs.readFileSync(path.join(src, file), 'utf8'));
  let body = parsed.body;
  const h1 = headings(body).find((h) => h.level === 1);
  if (h1) body = body.split('\n').filter((_, i) => i !== h1.line).join('\n');
  if (file === 'README.md') body = dropSections(body, /^(docs|documentation|tests?|build and tests|development|contributing|licen[sc]e)$/i);

  const dir = path.posix.dirname(file);
  const anchors = new Set(headings(body).map((h) => h.anchor));
  body = mapLinks(body, ({ href, label, image }) => {
    if (/^(https?:|mailto:)/i.test(href)) return undefined;
    if (/^[a-z][a-z0-9+.-]*:/i.test(href)) return { raw: label };
    const [p, anchor] = href.split('#');
    if (!p) return anchors.has(anchor) ? undefined : { raw: label };
    const rel = p.startsWith('/') ? p.slice(1) : path.posix.normalize(path.posix.join(dir, p));
    if (rel.startsWith('..') || !fs.existsSync(path.join(src, rel))) return { raw: image ? '' : label };
    return image ? `https://raw.githubusercontent.com/${sdk.repo}/${ref}/${rel}` : `${repoUrl(sdk)}/blob/${ref}/${rel}${anchor ? '#' + anchor : ''}`;
  });
  return { title: parsed.data.title, description: parsed.data.description, body: tidyBody(body) };
}

function gitNet(cwd, ...args) {
  return execFileSync('git', args, { cwd, encoding: 'utf8', timeout: 120000, stdio: ['ignore', 'pipe', 'pipe'], env: { ...process.env, GIT_TERMINAL_PROMPT: '0' } }).trim();
}

/** Fetch an SDK into the cache. MB_DOCS_SDK_DIR points at local checkouts instead. */
function fetchSdk(sdk) {
  const name = sdk.repo.split('/')[1];
  if (process.env.MB_DOCS_SDK_DIR) {
    const base = path.resolve(REPO, process.env.MB_DOCS_SDK_DIR);
    const dir = [`${name}-docs-site`, name].map((d) => path.join(base, d)).find((d) => fs.existsSync(d));
    if (!dir) throw new Error(`${name} not found in ${base}`);
    return { dir, tags: listTags(dir), head: 'HEAD', local: true };
  }
  const dir = path.join(CACHE, 'sdk-repos', `${name}.git`);
  if (!fs.existsSync(path.join(dir, 'HEAD'))) {
    fs.mkdirSync(dir, { recursive: true });
    gitNet(dir, 'init', '--bare', '-q');
  }
  gitNet(dir, 'fetch', '-q', '--force', '--prune', '--prune-tags', '--tags', `${repoUrl(sdk)}.git`, `+refs/heads/${sdk.branch}:refs/heads/${sdk.branch}`);
  return { dir, tags: listTags(dir), head: `refs/heads/${sdk.branch}`, local: false };
}

/** Current commit of every SDK branch and tag, used to spot changes. */
export function sdkState() {
  const state = {};
  for (const sdk of config.sdks) {
    try {
      state[sdk.repo] = gitNet(REPO, 'ls-remote', `${repoUrl(sdk)}.git`, `refs/heads/${sdk.branch}`, 'refs/tags/*');
    } catch {
      state[sdk.repo] = 'unavailable';
    }
  }
  return state;
}

function buildOne(sdk, repo, ref) {
  const isBranch = ref === sdk.branch;
  const gitRef = isBranch ? repo.head : `refs/tags/${ref}`;
  const commit = git(repo.dir, 'rev-parse', '--short', `${gitRef}^{commit}`);
  const src = exportTree(repo.dir, gitRef, path.join(CACHE, 'sdk-src', sdk.id, ref));
  return {
    ref,
    commit,
    target: isBranch ? targetVersion(src) : ref,
    guide: loadGuide(src, sdk, isBranch ? sdk.branch : ref),
    reference: generateReference(sdk.id, src, path.join(CACHE, 'sdk-work', sdk.id)),
  };
}

const goodFile = (sdk, key) => path.join(CACHE, 'sdk-good', sdk.id, `${key}.json`);

function loadGood(sdk, key) {
  const dirs = [path.join(CACHE, 'sdk-good'), process.env.MB_DOCS_SDK_FALLBACK].filter(Boolean);
  for (const d of dirs) {
    try {
      return JSON.parse(fs.readFileSync(path.join(d, sdk.id, `${key}.json`), 'utf8'));
    } catch {}
  }
  return null;
}

/**
 * Build the SDK docs for every release. Pass no releases for a local preview.
 * Returns Map(releaseTag -> [{ sdk, status, match, docs, other }]).
 */
export function collectSdks(releases = []) {
  const list = releases.length ? releases : [{ tag: 'dev', kind: 'dev', base: '/' }];
  const result = new Map(list.map((r) => [r.tag, []]));
  for (const sdk of config.sdks) {
    let repo = null;
    try {
      repo = fetchSdk(sdk);
    } catch (e) {
      console.warn(`warning: could not fetch ${sdk.repo}: ${String(e.message).split('\n')[0]}`);
    }
    const built = new Map();
    const entries = list.map((release) => {
      const key = release.tag;
      const fallback = () => {
        const good = loadGood(sdk, key);
        if (!good) return { sdk, release, status: 'failed' };
        return good.status === 'missing' ? { sdk, release, status: 'missing' } : { sdk, release, status: 'ok', stale: true, ...good };
      };
      if (!repo) return fallback();
      const m = release.kind === 'dev' ? { ref: sdk.branch, match: 'branch' } : matchSdk(release, releases, repo.tags, sdk.branch);
      if (!m) {
        write(goodFile(sdk, key), JSON.stringify({ status: 'missing' }));
        return { sdk, release, status: 'missing' };
      }
      if (!built.has(m.ref)) {
        try {
          built.set(m.ref, buildOne(sdk, repo, m.ref));
        } catch (e) {
          console.warn(`warning: could not build ${sdk.repo}@${m.ref}: ${String(e.stderr || e.message).trim().split('\n').slice(0, 3).join(' ')}`);
          built.set(m.ref, null);
        }
      }
      const docs = built.get(m.ref);
      if (!docs) return fallback();
      if (!repo.local) write(goodFile(sdk, key), JSON.stringify({ match: m.match, docs }));
      return { sdk, release, status: 'ok', match: m.match, docs };
    });
    const available = entries.filter((e) => e.status === 'ok').map((e) => e.release);
    for (const e of entries) {
      if (e.status === 'missing') e.other = nearestWithDocs(e.release, available);
      result.get(e.release.tag).push(e);
    }
  }
  return result;
}

/** Keep the last good SDK output with the site, so the next build can reuse it. */
export function saveSdkOutput(collected, dir) {
  for (const [tag, entries] of collected) {
    for (const e of entries) {
      const file = path.join(dir, e.sdk.id, `${tag}.json`);
      if (e.status === 'ok') write(file, JSON.stringify({ match: e.match, docs: e.docs }));
      else if (e.status === 'missing') write(file, JSON.stringify({ status: 'missing' }));
    }
  }
}

function notice(e) {
  const { docs, match, release, sdk } = e;
  const notes = [];
  if (e.stale) notes.push('This is an earlier copy of these docs. The latest update could not be built.');
  if (match === 'preview') {
    const target = docs.target ? `It targets MantisBase **${docs.target}**, so some calls may not work with ${release.tag}.` : `Some calls may not work with ${release.tag}.`;
    notes.push(`The ${sdk.name} SDK has no release for MantisBase ${release.tag} yet. These docs come from its \`${sdk.branch}\` branch. ${target}`);
  } else if (match === 'branch' && release.kind !== 'dev') {
    notes.push(`These docs come from the \`${sdk.branch}\` branch of the SDK, which has no release for ${release.tag}.`);
  } else if (match === 'earlier') {
    notes.push(`These docs cover SDK release ${docs.ref}, the newest one for MantisBase ${release.tag}.`);
  }
  return notes.map((n) => `:::note\n${n}\n:::`).join('\n\n');
}

/** Drop links to anchors that a generated page does not have. */
function checkAnchors(pages) {
  const known = new Map(pages.map((p) => {
    const ids = new Set(headings(p.body).map((h) => h.anchor));
    for (const { line, code } of scanLines(p.body)) if (!code) for (const m of line.matchAll(/<a id="([^"]+)"/g)) ids.add(m[1]);
    return [p.slug, ids];
  }));
  return (slug, anchor) => (anchor && known.get(slug)?.has(anchor) ? `#${anchor}` : '');
}

/** Add the SDK sections to one version of the site. */
export function addSdkPages(site, entries) {
  const { base, pages } = site;
  const root = (e) => `sdk/${e.sdk.id}`;
  const page = (slug, title, body, extra = {}) => ({ slug, file: `${slug}.md`, title, body, generated: true, ...extra });

  const summary = entries.map((e) => {
    const link = `[${e.sdk.name}](${urlFor(base, root(e))})`;
    if (e.status === 'ok') return `- ${link}: getting started and [API reference](${urlFor(base, `${root(e)}/reference`)})`;
    if (e.status === 'missing') return `- ${link}: not available for ${e.release.tag}`;
    return `- ${link}`;
  });
  const listing = `## SDK guides and reference\n\n${summary.join('\n')}\n`;
  const overview = pages.find((p) => p.slug === 'sdk');
  if (overview) {
    const at = headings(overview.body).find((h) => h.level === 2)?.line;
    const lines = overview.body.split('\n');
    lines.splice(at ?? lines.length, 0, '', listing);
    overview.body = lines.join('\n');
  } else {
    pages.push({
      slug: 'sdk',
      file: 'sdk.md',
      source: 'sdk.md',
      title: 'HTTP client SDKs',
      description: 'Call a MantisBase server from JavaScript, Python, Go, and C++.',
      body: `HTTP clients for apps that talk to a running MantisBase server over \`/api/v1/\`.\n\n${listing}`,
    });
  }

  for (const e of entries) {
    const { sdk } = e;
    const slug = root(e);
    const title = `${sdk.name} SDK`;
    const source = `[${sdk.repo}](${repoUrl(sdk)})`;
    const group = [];
    if (e.status === 'missing') {
      const other = e.other ? `Read the [${sdk.name} SDK docs for ${e.other.tag}](${urlFor(e.other.base, slug)}).` : `See ${source} on GitHub.`;
      group.push(page(slug, title, join(`The ${sdk.name} SDK has no docs for MantisBase ${e.release.tag}.`, other)));
    } else if (e.status === 'failed') {
      group.push(page(slug, title, join(`The ${sdk.name} SDK docs could not be built right now.`, `You can find the guide and source code in ${source} on GitHub.`)));
    } else {
      const { docs } = e;
      const refSlug = (s) => `${slug}/reference${s ? '/' + s : ''}`;
      const anchorFor = checkAnchors(docs.reference);
      const note = notice(e);
      const origin = docs.ref === sdk.branch ? `commit \`${docs.commit}\` of ${source}` : `release ${docs.ref} of ${source}`;
      group.push(
        page(
          slug,
          docs.guide.title ?? title,
          join(note, docs.guide.body, '## API reference', `Every public class and function is listed in the [${sdk.name} API reference](${urlFor(base, refSlug(''))}).`, `Source: ${origin}.`),
          { description: docs.guide.description ?? (summarize(docs.guide.body) || `Get started with the ${sdk.name} SDK for MantisBase.`) },
        ),
      );
      for (const r of docs.reference) {
        const body = mapLinks(r.body, ({ href }) => {
          if (!href.startsWith('sdkref:')) return undefined;
          const [s, a] = href.slice(7).split('#');
          return urlFor(base, refSlug(s)) + anchorFor(s, a);
        });
        group.push(
          page(refSlug(r.slug), r.slug ? r.title : `${sdk.name} API reference`, join(r.slug ? '' : note, body), {
            label: r.label,
            description: r.description || (r.slug ? `${r.title} in the MantisBase ${sdk.name} SDK.` : `API reference for the MantisBase ${sdk.name} SDK.`),
            frontmatter: { tableOfContents: { minHeadingLevel: 2, maxHeadingLevel: 3 } },
          }),
        );
      }
    }
    pages.push(...group);
    const items = group.length === 1
      ? null
      : [
          { slug, label: 'Getting started' },
          { label: 'API reference', collapsed: true, items: group.slice(1).map((p) => ({ slug: p.slug, label: p.label })) },
        ];
    (site.extras.sdk ??= []).push(items ? { label: sdk.name, collapsed: true, items } : { slug, label: sdk.name });
  }
}
