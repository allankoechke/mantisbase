import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

export const WEBSITE = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../..');
export const REPO = path.resolve(WEBSITE, '..');
export const CACHE = path.join(WEBSITE, '.cache');
export const CONTENT = path.join(WEBSITE, 'src/content/docs');
export const PUBLIC = path.join(WEBSITE, 'public');
export const MANIFEST = path.join(WEBSITE, 'src/generated/manifest.json');

export function write(file, data) {
  fs.mkdirSync(path.dirname(file), { recursive: true });
  fs.writeFileSync(file, data);
}

export function copy(from, to) {
  fs.mkdirSync(path.dirname(to), { recursive: true });
  fs.cpSync(from, to, { recursive: true });
}

export function reset(dir) {
  fs.rmSync(dir, { recursive: true, force: true });
  fs.mkdirSync(dir, { recursive: true });
}
