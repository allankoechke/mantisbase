const CHANNELS = { alpha: 0, beta: 1, rc: 2 };

/** Parse `v1.2.3` or `v1.2.3-beta.4`. Returns null for anything else. */
export function parseTag(tag) {
  const m = /^v(\d+)\.(\d+)\.(\d+)(?:-(alpha|beta|rc)(?:\.(\d+))?)?$/.exec(tag);
  if (!m) return null;
  return {
    tag,
    major: +m[1],
    minor: +m[2],
    patch: +m[3],
    channel: m[4] ?? null,
    pre: m[4] ? +(m[5] ?? 0) : null,
  };
}

export function compare(a, b) {
  for (const k of ['major', 'minor', 'patch']) if (a[k] !== b[k]) return a[k] - b[k];
  const rank = (v) => (v.channel ? CHANNELS[v.channel] : 3);
  return rank(a) - rank(b) || (a.pre ?? 0) - (b.pre ?? 0);
}

export const sameLine = (a, b) => a.major === b.major && a.minor === b.minor;

/**
 * Pick the versions to publish, newest first.
 * kind is 'prerelease', 'latest', or 'older'.
 */
export function selectVersions(tags, { older = 2, prerelease = true, alias = 'latest' } = {}) {
  const all = tags.map(parseTag).filter(Boolean).sort((a, b) => compare(b, a));
  const stable = all.filter((v) => !v.channel).slice(0, 1 + Math.max(0, older));
  if (!stable.length) throw new Error('No stable release tags found. Fetch tags with "git fetch --tags".');
  const out = stable.map((v, i) => ({
    ...v,
    kind: i === 0 ? 'latest' : 'older',
    path: i === 0 ? alias : v.tag,
  }));
  const newest = all[0];
  if (prerelease && newest.channel && compare(newest, stable[0]) > 0) {
    out.unshift({ ...newest, kind: 'prerelease', path: newest.tag });
  }
  return out.map((v) => ({ ...v, base: `/${v.path}/` }));
}

/** Where the switcher sends a reader who moves from `slug` to another version. */
export function switchTarget(slug, target) {
  if (target.pages.includes(slug)) return `${target.base}${slug ? slug + '/' : ''}`;
  return target.base;
}
