import { execFileSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { reset } from './paths.mjs';

export function git(cwd, ...args) {
  return execFileSync('git', args, { cwd, encoding: 'utf8', maxBuffer: 64 << 20, stdio: ['ignore', 'pipe', 'pipe'] }).trim();
}

export function listTags(cwd) {
  return git(cwd, 'tag', '--list').split('\n').filter(Boolean);
}

/** Copy the files of `ref` that the docs need into `dest`. */
export function exportTree(cwd, ref, dest, wanted) {
  const present = git(cwd, 'ls-tree', '--name-only', ref).split('\n');
  const paths = wanted ? wanted.filter((p) => present.includes(p)) : [];
  reset(dest);
  const tar = path.join(path.dirname(dest), `${path.basename(dest)}.tar`);
  git(cwd, 'archive', '--format=tar', '-o', tar, ref, '--', ...paths);
  execFileSync('tar', ['-xf', tar, '-C', dest]);
  fs.rmSync(tar);
  return dest;
}
