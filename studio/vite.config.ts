import fs from 'node:fs';
import http from 'node:http';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { defineConfig, type Plugin } from 'vite';
import react from '@vitejs/plugin-react';
import tailwindcss from '@tailwindcss/vite';
import { createCompanionManager, discoverVfdDevices, searchCitiesOnline } from './companion-manager.mjs';

const __studioDir = path.dirname(fileURLToPath(import.meta.url));
const STUDIO_PKG_VERSION = JSON.parse(fs.readFileSync(path.join(__studioDir, 'package.json'), 'utf8')).version as string;
const DEFAULT_VFD_HOST = process.env.VFD_HOST || 'vfd.local';

// Only allow private LAN IPv4, localhost, or mDNS .local hostnames to prevent open-proxy abuse.
const SAFE_HOST_RE =
  /^(localhost|127\.\d{1,3}\.\d{1,3}\.\d{1,3}|10\.\d{1,3}\.\d{1,3}\.\d{1,3}|192\.168\.\d{1,3}\.\d{1,3}|172\.(1[6-9]|2\d|3[01])\.\d{1,3}\.\d{1,3}|[a-zA-Z0-9-]+\.local)(:\d{1,5})?$/;

function vfdApiProxyPlugin(): Plugin {
  const attachProxy = (middlewares: {
    use: (path: string, handler: (req: http.IncomingMessage, res: http.ServerResponse) => void) => void;
  }) => {
    middlewares.use('/vfd-api', (req, res) => {
      const hdrTarget = req.headers['x-vfd-target'];
      const rawTarget = (typeof hdrTarget === 'string' && hdrTarget.trim()) ? hdrTarget.trim() : DEFAULT_VFD_HOST;
      if (!SAFE_HOST_RE.test(rawTarget)) {
        res.statusCode = 400;
        res.setHeader('Content-Type', 'application/json');
        res.end(JSON.stringify({ error: 'invalid_vfd_target', target: rawTarget }));
        return;
      }

      const [hostname, portStr] = rawTarget.split(':');
      const port = portStr ? Number(portStr) : 80;
      const forwardPath = req.url && req.url.startsWith('/') ? req.url : `/${req.url || ''}`;

      const headers: http.OutgoingHttpHeaders = { ...req.headers };
      delete headers.host;
      delete headers.origin;
      delete headers.referer;
      delete headers['x-vfd-target'];
      headers.host = rawTarget;

      const proxyReq = http.request(
        {
          hostname,
          port,
          path: forwardPath,
          method: req.method || 'GET',
          headers,
          timeout: 10000,
        },
        (proxyRes) => {
          res.statusCode = proxyRes.statusCode || 502;
          for (const [k, v] of Object.entries(proxyRes.headers)) {
            if (v !== undefined && k.toLowerCase() !== 'transfer-encoding') {
              res.setHeader(k, v);
            }
          }
          res.setHeader('Access-Control-Allow-Origin', '*');
          proxyRes.pipe(res);
        },
      );

      proxyReq.on('timeout', () => {
        proxyReq.destroy(new Error('VFD proxy timeout'));
      });
      proxyReq.on('error', (err) => {
        if (!res.headersSent) {
          res.statusCode = 502;
          res.setHeader('Content-Type', 'application/json');
          res.end(JSON.stringify({ error: 'vfd_unreachable', target: rawTarget, message: err.message }));
        } else {
          res.end();
        }
      });

      req.pipe(proxyReq);
    });

    const mgr = createCompanionManager(__studioDir);
    const readBody = (req: http.IncomingMessage) =>
      new Promise<Record<string, unknown>>((resolve) => {
        const chunks: Buffer[] = [];
        req.on('data', (c: Buffer) => chunks.push(c));
        req.on('end', () => {
          try {
            resolve(JSON.parse(Buffer.concat(chunks).toString('utf8') || '{}') as Record<string, unknown>);
          } catch {
            resolve({});
          }
        });
      });
    const sendJson = (res: http.ServerResponse, code: number, obj: unknown) => {
      res.statusCode = code;
      res.setHeader('Content-Type', 'application/json; charset=utf-8');
      res.setHeader('Cache-Control', 'no-store');
      res.end(JSON.stringify(obj));
    };

    middlewares.use('/studio-api', (req, res) => {
      const u = new URL(req.url || '/', 'http://127.0.0.1');
      if (u.pathname === '/city-search') {
        void searchCitiesOnline({
          q: u.searchParams.get('q') || '',
          source: Number(u.searchParams.get('source') || 0),
          qwHost: u.searchParams.get('qwHost') || '',
          qwKey: u.searchParams.get('qwKey') || '',
        }).then((data) => sendJson(res, 200, data));
        return;
      }
      if (u.pathname === '/discover') {
        void discoverVfdDevices({ lastIp: u.searchParams.get('lastIp') || '' })
          .then((devices) => sendJson(res, 200, { ok: true, devices }));
        return;
      }
      sendJson(res, 404, { error: 'not_found' });
    });

    middlewares.use('/studio-companion', (req, res) => {
      const u = new URL(req.url || '/', 'http://127.0.0.1');
      if (u.pathname === '/status' && req.method === 'GET') {
        void mgr.getStatus().then((st) => sendJson(res, 200, st));
        return;
      }
      if (u.pathname === '/start' && req.method === 'POST') {
        void readBody(req).then((body) =>
          sendJson(res, 200, mgr.start(typeof body.service === 'string' ? body.service : 'all', body.host)),
        );
        return;
      }
      if (u.pathname === '/stop' && req.method === 'POST') {
        void readBody(req).then((body) =>
          sendJson(res, 200, mgr.stop(typeof body.service === 'string' ? body.service : 'all')),
        );
        return;
      }
      if (u.pathname === '/elevate-sensors' && req.method === 'POST') {
        const out = mgr.elevateSensors();
        sendJson(res, out.ok ? 200 : 400, out);
        return;
      }
      if (u.pathname === '/logs' && req.method === 'GET') {
        sendJson(res, 200, mgr.getLogs(u.searchParams.get('service') || ''));
        return;
      }
      sendJson(res, 404, { error: 'not_found' });
    });
  };

  return {
    name: 'vfd-api-proxy',
    configureServer(server) {
      attachProxy(server.middlewares);
    },
    configurePreviewServer(server) {
      attachProxy(server.middlewares);
    },
  };
}

export default defineConfig({
  define: {
    __APP_VERSION__: JSON.stringify(STUDIO_PKG_VERSION),
  },
  plugins: [react(), tailwindcss(), vfdApiProxyPlugin()],
  server: {
    host: '127.0.0.1',
    port: 5173,
    strictPort: false,
  },
  build: {
    target: 'es2022',
    sourcemap: false,
    rollupOptions: {
      output: {
        manualChunks(id) {
          if (id.includes('node_modules/react/') || id.includes('node_modules/react-dom/')) {
            return 'vendor-react';
          }
          if (
            id.includes('node_modules/@dnd-kit/') ||
            id.includes('node_modules/@floating-ui/') ||
            id.includes('node_modules/@number-flow/') ||
            id.includes('node_modules/cmdk/') ||
            id.includes('node_modules/sonner/') ||
            id.includes('node_modules/react-dropzone/') ||
            id.includes('node_modules/lucide-react/')
          ) {
            return 'vendor-ui';
          }
          return undefined;
        },
      },
    },
  },
});
