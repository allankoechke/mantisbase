import manifest from '../generated/manifest.json';
import { switchTarget } from '../../scripts/lib/versions.mjs';

export type Version = { tag: string; kind: string; base: string; pages: string[] };

export const current = manifest as unknown as { base: string; version: string; kind: string; versions: Version[] };

export function versionLabel(v: Version) {
  if (v.kind === 'latest') return `${v.tag} (latest)`;
  if (v.kind === 'prerelease') return `${v.tag} (preview)`;
  return v.tag;
}

export function linkTo(slug: string, v: Version): string {
  return switchTarget(slug, v);
}
