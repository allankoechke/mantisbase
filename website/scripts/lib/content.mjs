import fs from 'node:fs';
import path from 'node:path';
import { convertLegacyBody, convertLegacyHeader, LEGACY_ANCHORS } from './legacy.mjs';
import { escapeHtml, headings, mapLinks, mapProse, parseFrontmatter, summarize } from './markdown.mjs';
import { GROUPS, placement } from './nav.mjs';

const IMAGE_RE = /\.(png|jpe?g|gif|svg|webp)$/i;

export function listFiles(dir, base = dir) {
  if (!fs.existsSync(dir)) return [];
  return fs
    .readdirSync(dir, { withFileTypes: true })
    .flatMap((e) => {
      const full = path.join(dir, e.name);
      if (e.isDirectory()) return listFiles(full, base);
      return [path.relative(base, full).split(path.sep).join('/')];
    })
    .sort();
}

/** `QuickStart.md` -> `quickstart`, `auth/oauth.md` -> `auth/oauth`. */
export function slugFor(file) {
  return file
    .replace(/\.mdx?$/i, '')
    .replace(/(^|\/)index$/i, '')
    .toLowerCase()
    .replace(/[^a-z0-9/-]+/g, '-');
}

export function urlFor(base, slug) {
  return `${base}${slug ? slug + '/' : ''}`;
}

/** Read every guide in `<root>/doc`. */
export function loadGuides(root) {
  const docDir = path.join(root, 'doc');
  const pages = [];
  const pageIds = {};
  for (const file of listFiles(docDir).filter((f) => f.endsWith('.md'))) {
    const parsed = parseFrontmatter(fs.readFileSync(path.join(docDir, file), 'utf8'));
    const legacy = parsed.hasFrontmatter ? { legacy: false, data: {}, body: parsed.body } : convertLegacyHeader(parsed.body);
    const data = { ...legacy.data, ...parsed.data };
    const slug = slugFor(file);
    let body = legacy.body;
    if (!data.title) {
      const h1 = headings(body).find((h) => h.level === 1);
      data.title = h1?.title ?? slug;
      if (h1) body = body.split('\n').filter((_, i) => i !== h1.line).join('\n');
    }
    if (legacy.legacyId) pageIds[legacy.legacyId] = slug;
    pages.push({ ...data, slug, file, source: file, body, legacy: !parsed.hasFrontmatter, legacyId: legacy.legacyId });
  }
  for (const page of pages) if (page.legacy) page.body = convertLegacyBody(page.body, pageIds);
  return pages;
}

/** Remove repeated titles and the old banner from a page body. */
export function tidyBody(body) {
  let out = body.replace(/<p align="center">\s*<img[^>]*banner[^>]*>\s*<\/p>\s*/i, '');
  out = out.replace(/<p align="center">\s*<strong>([\s\S]*?)<\/strong>\s*<\/p>\s*(---\s*\n)?/i, '$1\n\n');
  out = mapProse(out, (line) => line.replace(/^# /, '## '));
  // Level 3 headings that come before any level 2 heading move up.
  const hs = headings(out).filter((h) => h.title !== 'In this section');
  const firstTop = hs.find((h) => h.level === 2)?.line ?? Infinity;
  if (hs.length && hs[0].level > 2) {
    const by = hs[0].level - 2;
    out = mapProse(out, (line, i) =>
      i < firstTop ? line.replace(/^( {0,3})(#{3,6})(\s)/, (_, a, h, b) => a + h.slice(by) + b) : line,
    );
  }
  return out.replace(/^\s*(---\s*\n)?/, '').replace(/\n---\s*$/, '\n').trim() + '\n';
}

/**
 * Rewrite links between guides to site URLs.
 * ctx: { root, base, pages, moved, assets, strict, warn, resolveExtra }
 * `moved` maps "slug#anchor" in the original file to { slug, anchor }.
 */
export function rewriteLinks(page, ctx) {
  const { base, bySlug, byFile } = ctx;
  const dir = path.posix.dirname(page.source ?? page.file ?? '');

  const broken = (href, label, why) => {
    ctx.problem(`${page.file}: ${why} "${href}"`);
    return { raw: label };
  };

  const findAnchor = (slug, anchor) => {
    const moved = ctx.moved?.get(`${slug}#${anchor}`);
    if (moved) return moved;
    if (ctx.anchors.get(slug)?.has(anchor)) return { slug, anchor };
    return null;
  };

  const resolveAsset = (rel) => {
    const name = path.posix.basename(rel);
    const candidates = [path.join(ctx.root, 'doc', rel), path.join(ctx.root, rel), path.join(ctx.root, 'assets', name)];
    const found = candidates.find((c) => fs.existsSync(c) && fs.statSync(c).isFile());
    if (!found) return null;
    const dest = IMAGE_RE.test(name) ? `assets/${name}` : rel.replace(/^(\.\.\/)+/, '');
    ctx.assets.set(dest, found);
    return base + dest;
  };

  let body = mapLinks(page.body, ({ href, label, image }) => {
    if (ctx.resolveExtra) {
      const extra = ctx.resolveExtra(href, label, page);
      if (extra !== undefined) return extra;
    }
    if (/^(https?:|mailto:|tel:|\/\/)/i.test(href)) return undefined;
    if (/^[a-z][a-z0-9+.-]*:/i.test(href)) return broken(href, label, 'unknown link type');
    // SDK pages and other generators already write site addresses such as /latest/sdk/python/.
    // Keep rewriting /cmd.md and other guide paths from older docs.
    const sitePath = href.split('#')[0];
    if (href.startsWith('/') && !/\.mdx?$/i.test(sitePath) && !IMAGE_RE.test(sitePath)) return undefined;

    const [rawPath, rawAnchor] = href.split('#');
    let anchor = rawAnchor;
    try {
      anchor = rawAnchor && decodeURIComponent(rawAnchor);
    } catch {}
    const rel = rawPath.startsWith('/') ? rawPath.slice(1) : path.posix.normalize(path.posix.join(dir, rawPath));

    let target;
    if (!rawPath) target = page.origin ?? page.slug;
    else if (/\.md$/i.test(rel)) {
      target = byFile.get(rel) ?? (bySlug.has(slugFor(rel)) ? slugFor(rel) : undefined);
      if (target === undefined) return broken(href, label, 'missing page');
    } else if (rawPath.startsWith('/') && bySlug.has(slugFor(rel.replace(/\/$/, '')))) {
      target = slugFor(rel.replace(/\/$/, ''));
    } else {
      const asset = resolveAsset(rel);
      return asset ?? broken(href, label, image ? 'missing image' : 'missing file');
    }

    if (!anchor) return urlFor(base, target);
    let hit = findAnchor(target, anchor);
    if (!hit && !rawPath && ctx.anchors.get(page.slug)?.has(anchor)) hit = { slug: page.slug, anchor };
    if (!hit && !rawPath && page.origin && page.origin !== page.slug) {
      const up = ctx.bySlug.get(page.origin)?.origin;
      if (up && up !== page.origin) hit = findAnchor(up, anchor);
    }
    if (!hit && ctx.lenient) {
      const alias = LEGACY_ANCHORS[`${target}#${anchor}`];
      if (alias) {
        const [s, a] = alias.split('#');
        hit = findAnchor(s, a);
      }
    }
    if (!hit) {
      ctx.problem(`${page.file}: missing anchor "${href}"`);
      return urlFor(base, target);
    }
    if (hit.slug === page.slug && hit.anchor) return `#${hit.anchor}`;
    return urlFor(base, hit.slug) + (hit.anchor ? `#${hit.anchor}` : '');
  });

  body = mapProse(body, (line) =>
    line.replace(/(<img[^>]*\ssrc=")([^"]+)(")/g, (whole, a, src, b) => {
      if (/^(https?:|\/|data:)/.test(src)) return whole;
      const asset = resolveAsset(path.posix.normalize(path.posix.join(dir, src)));
      return asset ? a + asset + b : whole;
    }),
  );
  return body;
}

export function indexPages(pages) {
  const bySlug = new Map();
  const byFile = new Map();
  const anchors = new Map();
  for (const p of pages) {
    bySlug.set(p.slug, p);
    if (p.file && !p.generated) byFile.set(p.file, p.slug);
    anchors.set(p.slug, new Set(headings(p.body).map((h) => h.anchor)));
  }
  return { bySlug, byFile, anchors };
}

/** Home page for one version, built from the pages that version has. */
export function homePage(pages, { base, version, extraCards = [] }) {
  const first = new Map();
  for (const p of pages) {
    if (p.generated) continue;
    const pl = placement(p);
    const cur = first.get(pl.group);
    if (!cur || pl.order < cur.order) first.set(pl.group, { ...pl, slug: p.slug });
  }
  const cards = GROUPS.filter((g) => g.id !== 'other' && first.has(g.id)).map((g) => ({
    title: g.label,
    description: g.description,
    href: urlFor(base, first.get(g.id).slug),
  }));
  cards.push(...extraCards);
  const has = (s) => pages.some((p) => p.slug === s);
  const actions = [];
  if (has('quickstart')) actions.push({ text: 'Quick start', link: urlFor(base, 'quickstart'), icon: 'right-arrow' });
  if (has('api')) actions.push({ text: 'REST API', link: urlFor(base, 'api'), variant: 'minimal' });

  const html = cards
    .map(
      (c) =>
        `<a class="mb-card" href="${escapeHtml(c.href)}"><span class="mb-card-title">${escapeHtml(c.title)}</span><span class="mb-card-text">${escapeHtml(c.description)}</span></a>`,
    )
    .join('');
  return {
    slug: '',
    generated: true,
    title: 'MantisBase documentation',
    description: 'Guides and API reference for MantisBase.',
    frontmatter: {
      tableOfContents: false,
      pagefind: false,
      hero: {
        title: 'MantisBase docs',
        tagline: `Run a backend from one binary. Define a schema and get a REST API, sign-in, realtime updates, file storage, and an admin dashboard.${version ? ` <span class="mb-version-pill">${escapeHtml(version)}</span>` : ''}`,
        actions,
      },
    },
    body: `<div class="mb-cards not-content">${html}</div>\n\n## Start a server\n\n\`\`\`bash\ndocker run -p 7070:8080 allankoech/mantisbase\n\`\`\`\n\nThen open \`http://localhost:7070/mb\` to create your admin account.\n`,
  };
}

export function describe(page) {
  return page.description || summarize(page.body) || undefined;
}
