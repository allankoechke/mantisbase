#!/usr/bin/env node
// Exit 0 when an SDK branch or tag differs from the last published state.
import fs from 'node:fs';
import { sdkState } from './lib/sdk.mjs';

const file = process.argv[2];
const now = sdkState();
let before = {};
try {
  before = JSON.parse(fs.readFileSync(file, 'utf8'));
} catch {}
const changed = JSON.stringify(now) !== JSON.stringify(before);
console.log(changed ? 'An SDK repository has changed.' : 'No SDK repository has changed.');
process.exit(changed ? 0 : 1);
