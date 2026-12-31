#!/usr/bin/env node
// Minimal static server for previewing a built site.
import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';
import { parseArgs } from 'node:util';
import { WEBSITE } from './lib/paths.mjs';

const { values } = parseArgs({ options: { dir: { type: 'string', default: path.join(WEBSITE, 'dist') }, port: { type: 'string', default: '4321' } } });
const root = path.resolve(values.dir);
const types = {
  '.html': 'text/html; charset=utf-8', '.css': 'text/css', '.js': 'text/javascript', '.mjs': 'text/javascript',
  '.json': 'application/json', '.svg': 'image/svg+xml', '.png': 'image/png', '.jpg': 'image/jpeg', '.webp': 'image/webp',
  '.woff2': 'font/woff2', '.woff': 'font/woff', '.xml': 'application/xml', '.wasm': 'application/wasm', '.yaml': 'text/plain; charset=utf-8',
};

http
  .createServer((req, res) => {
    const url = new URL(req.url, 'http://localhost');
    let file = path.join(root, decodeURIComponent(url.pathname));
    if (!file.startsWith(root)) return res.writeHead(403).end();
    if (fs.existsSync(file) && fs.statSync(file).isDirectory()) {
      if (!url.pathname.endsWith('/')) return res.writeHead(301, { location: url.pathname + '/' }).end();
      file = path.join(file, 'index.html');
    }
    let status = 200;
    if (!fs.existsSync(file)) {
      status = 404;
      file = path.join(root, '404.html');
      if (!fs.existsSync(file)) return res.writeHead(404).end('Not found');
    }
    res.writeHead(status, { 'content-type': types[path.extname(file)] ?? 'application/octet-stream' });
    fs.createReadStream(file).pipe(res);
  })
  .listen(+values.port, '127.0.0.1', () => console.log(`Serving ${root} at http://127.0.0.1:${values.port}/`));
