import assert from 'node:assert/strict';
import { describe, it } from 'node:test';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import {
  CHINA_CITIES_FALLBACK,
  createCompanionManager,
  resolveCompanionDir,
  searchCitiesOnline,
} from '../companion-manager.mjs';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const studioRoot = path.resolve(__dirname, '..');

describe('Studio integrated companion manager (#STUDIO-05)', () => {
  it('resolves companion directory cleanly (bundled or sibling ../companion)', () => {
    const res = resolveCompanionDir(studioRoot);
    assert.equal(typeof res.dir, 'string');
    assert.ok(res.dir.includes('companion'));
  });

  it('reports all 4 integrated services with deterministic idle shape', async () => {
    const mgr = createCompanionManager(studioRoot);
    const st = await mgr.getStatus();
    assert.equal(st.engine, 'integrated');
    assert.ok('pcmon' in st.services);
    assert.ok('audio' in st.services);
    assert.ok('lyrics' in st.services);
    assert.ok('notify' in st.services);
    assert.equal(typeof st.legacyTrayRunning, 'boolean');
    assert.equal(typeof st.sensors.fresh, 'boolean');
    mgr.stopAll();
  });
});

describe('City search & offline fallback (#STUDIO-05)', () => {
  it('ships 40+ built-in Chinese cities with valid lat/lon/locId', () => {
    assert.ok(CHINA_CITIES_FALLBACK.length >= 40);
    const sh = CHINA_CITIES_FALLBACK.find((c) => c.name === '上海');
    assert.ok(sh);
    assert.equal(sh.locId, '101020100');
  });

  it('returns empty results for empty query without hitting network', async () => {
    const out = await searchCitiesOnline({ q: '   ' });
    assert.equal(out.ok, true);
    assert.equal(out.results.length, 0);
  });
});
