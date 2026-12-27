#!/usr/bin/env node
// ============================================================================
// GP1247AI Studio — All-in-One production server (#STUDIO-05)
//   - Serves compiled studio/dist/ (<0.3s startup)
//   - /vfd-api/*          -> CORS-free LAN proxy to ESP32-S3 (private LAN / *.local)
//   - /studio-api/city-search -> City search via QWeather GeoAPI / Open-Meteo / offline fallback
//   - /studio-companion/* -> Integrated companion service process manager (zero zombie cleanup)
// ============================================================================
import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { createCompanionManager, discoverVfdDevices, searchCitiesOnline } from './companion-manager.mjs';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const DIST_DIR = path.join(__dirname, 'dist');
const DEFAULT_VFD_HOST = process.env.VFD_HOST || '192.168.137.63';
const BASE_PORT = Number(process.env.PORT || 4173);

const SAFE_HOST_RE =
  /^(localhost|127\.\d{1,3}\.\d{1,3}\.\d{1,3}|10\.\d{1,3}\.\d{1,3}\.\d{1,3}|192\.168\.\d{1,3}\.\d{1,3}|172\.(1[6-9]|2\d|3[01])\.\d{1,3}\.\d{1,3}|[a-zA-Z0-9-]+\.local)(:\d{1,5})?$/;

const MIME = {
  '.html': 'text/html; charset=utf-8',
  '.js': 'application/javascript; charset=utf-8',
  '.mjs': 'application/javascript; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.json': 'application/json; charset=utf-8',
  '.svg': 'image/svg+xml',
  '.png': 'image/png',
  '.jpg': 'image/jpeg',
  '.ico': 'image/x-icon',
  '.woff2': 'font/woff2',
};

const companionMgr = createCompanionManager(__dirname);

function readJsonBody(req) {
  return new Promise((resolve) => {
    const chunks = [];
    req.on('data', (c) => chunks.push(c));
    req.on('end', () => {
      const raw = Buffer.concat(chunks).toString('utf8').trim();
      if (!raw) return resolve({});
      try {
        resolve(JSON.parse(raw));
      } catch {
        resolve({});
      }
    });
    req.on('error', () => resolve({}));
  });
}

function sendJson(res, status, obj) {
  res.statusCode = status;
  res.setHeader('Content-Type', 'application/json; charset=utf-8');
  res.setHeader('Cache-Control', 'no-store');
  res.setHeader('Access-Control-Allow-Origin', '*');
  res.end(JSON.stringify(obj));
}

function handleProxy(req, res) {
  const hdrTarget = req.headers['x-vfd-target'];
  const rawTarget = (typeof hdrTarget === 'string' && hdrTarget.trim()) ? hdrTarget.trim() : DEFAULT_VFD_HOST;
  if (!SAFE_HOST_RE.test(rawTarget)) {
    return sendJson(res, 400, { error: 'invalid_vfd_target', target: rawTarget });
  }
  const [hostname, portStr] = rawTarget.split(':');
  const port = portStr ? Number(portStr) : 80;
  const subUrl = (req.url || '').replace(/^\/vfd-api/, '') || '/';
  const headers = { ...req.headers };
  delete headers.host;
  delete headers.origin;
  delete headers.referer;
  delete headers['x-vfd-target'];
  headers.host = rawTarget;

  const proxyReq = http.request(
    { hostname, port, path: subUrl, method: req.method || 'GET', headers, timeout: 10000 },
    (proxyRes) => {
      res.statusCode = proxyRes.statusCode || 502;
      for (const [k, v] of Object.entries(proxyRes.headers)) {
        if (v !== undefined && k.toLowerCase() !== 'transfer-encoding') res.setHeader(k, v);
      }
      res.setHeader('Access-Control-Allow-Origin', '*');
      proxyRes.pipe(res);
    },
  );
  proxyReq.on('timeout', () => proxyReq.destroy(new Error('proxy_timeout')));
  proxyReq.on('error', (err) => {
    if (!res.headersSent) {
      sendJson(res, 502, { error: 'vfd_unreachable', target: rawTarget, message: err.message });
    } else {
      res.end();
    }
  });
  req.pipe(proxyReq);
}

async function handleStudioApi(req, res) {
  const u = new URL(req.url || '/', 'http://127.0.0.1');
  if (u.pathname === '/studio-api/city-search') {
    const q = u.searchParams.get('q') || '';
    const source = Number(u.searchParams.get('source') || 0);
    const qwHost = u.searchParams.get('qwHost') || '';
    const qwKey = u.searchParams.get('qwKey') || '';
    const data = await searchCitiesOnline({ q, source, qwHost, qwKey });
    return sendJson(res, 200, data);
  }
  if (u.pathname === '/studio-api/discover') {
    const lastIp = u.searchParams.get('lastIp') || '';
    const devices = await discoverVfdDevices({ lastIp });
    return sendJson(res, 200, { ok: true, devices });
  }
  return sendJson(res, 404, { error: 'not_found' });
}

async function handleCompanionApi(req, res) {
  const u = new URL(req.url || '/', 'http://127.0.0.1');
  if (req.method === 'OPTIONS') {
    res.statusCode = 204;
    res.setHeader('Access-Control-Allow-Origin', '*');
    res.setHeader('Access-Control-Allow-Methods', 'GET,POST,OPTIONS');
    res.setHeader('Access-Control-Allow-Headers', 'Content-Type');
    res.end();
    return;
  }
  if (u.pathname === '/studio-companion/status' && req.method === 'GET') {
    const st = await companionMgr.getStatus();
    return sendJson(res, 200, st);
  }
  if (u.pathname === '/studio-companion/start' && req.method === 'POST') {
    const body = await readJsonBody(req);
    const service = typeof body.service === 'string' ? body.service : 'all';
    const out = companionMgr.start(service, body.host);
    return sendJson(res, 200, out);
  }
  if (u.pathname === '/studio-companion/stop' && req.method === 'POST') {
    const body = await readJsonBody(req);
    const service = typeof body.service === 'string' ? body.service : 'all';
    const out = companionMgr.stop(service);
    return sendJson(res, 200, out);
  }
  if (u.pathname === '/studio-companion/elevate-sensors' && req.method === 'POST') {
    const out = companionMgr.elevateSensors();
    return sendJson(res, out.ok ? 200 : 400, out);
  }
  if (u.pathname === '/studio-companion/logs' && req.method === 'GET') {
    const svc = u.searchParams.get('service') || '';
    return sendJson(res, 200, companionMgr.getLogs(svc));
  }
  return sendJson(res, 404, { error: 'not_found' });
}

function handleStatic(req, res) {
  const urlPath = (req.url || '/').split('?')[0];
  if (urlPath === '/favicon.ico') {
    res.statusCode = 204;
    res.end();
    return;
  }
  const safeRel = path.normalize(decodeURIComponent(urlPath)).replace(/^(\.\.(\/|\\|$))+/, '');
  let filePath = path.join(DIST_DIR, safeRel === '/' || safeRel === '\\' ? 'index.html' : safeRel);
  if (!filePath.startsWith(DIST_DIR)) {
    res.statusCode = 403;
    res.end('Forbidden');
    return;
  }
  if (!fs.existsSync(filePath) || fs.statSync(filePath).isDirectory()) {
    filePath = path.join(DIST_DIR, 'index.html');
  }
  const ext = path.extname(filePath).toLowerCase();
  res.statusCode = 200;
  res.setHeader('Content-Type', MIME[ext] || 'application/octet-stream');
  if (ext === '.html') res.setHeader('Cache-Control', 'no-store');
  else res.setHeader('Cache-Control', 'public, max-age=31536000, immutable');
  fs.createReadStream(filePath).pipe(res);
}

const cleanupAndExit = () => {
  companionMgr.stopAll();
  setTimeout(() => process.exit(0), 150);
};
process.on('SIGINT', cleanupAndExit);
process.on('SIGTERM', cleanupAndExit);
process.on('exit', () => companionMgr.stopAll());

function startOn(port) {
  const server = http.createServer((req, res) => {
    const url = req.url || '/';
    if (url.startsWith('/vfd-api')) {
      handleProxy(req, res);
    } else if (url.startsWith('/studio-api/')) {
      void handleStudioApi(req, res);
    } else if (url.startsWith('/studio-companion/')) {
      void handleCompanionApi(req, res);
    } else {
      handleStatic(req, res);
    }
  });
  server.on('error', (err) => {
    if (err.code === 'EADDRINUSE' && port < BASE_PORT + 20) {
      startOn(port + 1);
    } else {
      console.error('[STUDIO] Server error:', err.message);
      process.exit(1);
    }
  });
  server.listen(port, '127.0.0.1', () => {
    console.log(`GP1247AI_STUDIO_READY=http://127.0.0.1:${port}`);
  });
}

if (!fs.existsSync(path.join(DIST_DIR, 'index.html'))) {
  console.error('[STUDIO] dist/index.html missing. Run `npm run build` inside studio/ first.');
  process.exit(1);
}
startOn(BASE_PORT);
