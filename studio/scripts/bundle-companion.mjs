#!/usr/bin/env node
// ============================================================================
// #STUDIO-05: Portable All-in-One bundle script
//   Packages dist/ + server.mjs + companion-manager.mjs + companion/services/
//   into studio/release-portable/ without modifying original ../companion/.
// ============================================================================
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const studioRoot = path.resolve(__dirname, '..');
const srcComp = path.resolve(studioRoot, '..', 'companion');
const outDir = path.join(studioRoot, 'release-portable');

if (!fs.existsSync(path.join(studioRoot, 'dist', 'index.html'))) {
  console.error('dist/index.html missing — run `npm run build` first.');
  process.exit(1);
}

fs.rmSync(outDir, { recursive: true, force: true });
fs.mkdirSync(outDir, { recursive: true });

fs.cpSync(path.join(studioRoot, 'dist'), path.join(outDir, 'dist'), { recursive: true });
fs.copyFileSync(path.join(studioRoot, 'server.mjs'), path.join(outDir, 'server.mjs'));
fs.copyFileSync(path.join(studioRoot, 'companion-manager.mjs'), path.join(outDir, 'companion-manager.mjs'));

const dstComp = path.join(outDir, 'resources', 'companion');
fs.mkdirSync(path.join(dstComp, 'services'), { recursive: true });
fs.cpSync(path.join(srcComp, 'services'), path.join(dstComp, 'services'), {
  recursive: true,
  filter: (src) => !src.includes('__pycache__'),
});
for (const f of ['common.py', 'vfd_companion.py']) {
  const srcF = path.join(srcComp, f);
  if (fs.existsSync(srcF)) fs.copyFileSync(srcF, path.join(dstComp, f));
}
const watchers = path.join(srcComp, 'watchers');
if (fs.existsSync(watchers)) {
  fs.cpSync(watchers, path.join(dstComp, 'watchers'), {
    recursive: true,
    filter: (src) => !src.includes('__pycache__'),
  });
}
const fonts = path.join(srcComp, 'fonts');
if (fs.existsSync(fonts)) {
  fs.cpSync(fonts, path.join(dstComp, 'fonts'), { recursive: true });
}

console.log(`BUNDLE_OK=${outDir}`);
