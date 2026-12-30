import { isTauri, tauriInvoke } from './tauriEnv.ts';

export interface VfdHttpResponse {
  status: number;
  ok: boolean;
  body: string;
}

export interface VfdHttpOptions {
  method?: 'GET' | 'POST';
  body?: string;
  contentType?: string;
  cache?: RequestCache;
}

/**
 * Unified dual-channel HTTP client targeting the GP1247AI device:
 *   - Inside Tauri v2 desktop: delegates to Rust `vfd_http_request` (zero CORS/WebView quirks)
 *   - Inside browser dev/server: proxies via `/vfd-api` with `X-VFD-Target` header
 */
export async function vfdHttpRequest(
  target: string,
  path: string,
  opts: VfdHttpOptions = {},
): Promise<VfdHttpResponse> {
  const host = target.trim();
  const method = opts.method ?? 'GET';
  if (isTauri()) {
    return await tauriInvoke<VfdHttpResponse>('vfd_http_request', {
      target: host,
      path,
      method,
      body: opts.body,
      contentType: opts.contentType,
    });
  }
  const headers: Record<string, string> = { 'X-VFD-Target': host };
  if (opts.contentType) headers['Content-Type'] = opts.contentType;
  const res = await fetch(`/vfd-api${path}`, {
    method,
    headers,
    body: opts.body,
    cache: opts.cache ?? 'no-store',
  });
  return { status: res.status, ok: res.ok, body: await res.text() };
}
