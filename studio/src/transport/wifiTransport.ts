import { VmStreamDecoder } from './codec.ts';
import { isTauri, tauriInvoke } from './tauriEnv.ts';
import type {
  DeviceStatus,
  DeviceTransport,
  FrameListener,
  SerialLogListener,
  StateListener,
  TransportStateInfo,
} from './types';

function arrayBufferToBase64(buf: ArrayBuffer): string {
  const bytes = new Uint8Array(buf);
  const chunk = 0x8000;
  let binary = '';
  for (let i = 0; i < bytes.length; i += chunk) {
    binary += String.fromCharCode(...bytes.subarray(i, i + chunk));
  }
  return btoa(binary);
}

const CMD_TO_FALLBACK: Record<string, { path: string; body: Record<string, string | number> }> = {
  'K:left': { path: '/api/input', body: { key: 'L' } },
  'K:right': { path: '/api/input', body: { key: 'R' } },
  'K:ok': { path: '/api/input', body: { key: 'OK' } },
  'K:double': { path: '/api/input', body: { key: 'DOUBLE' } },
  'K:longok': { path: '/api/input', body: { key: 'LONG' } },
  'K:longleft': { path: '/api/input', body: { key: 'LLONG' } },
  'K:longright': { path: '/api/input', body: { key: 'RLONG' } },
  'S:single': { path: '/api/input/sw2', body: { event: 'single' } },
  'S:double': { path: '/api/input/sw2', body: { event: 'double' } },
  'S:long': { path: '/api/input/sw2', body: { event: 'long' } },
};

/**
 * Wi-Fi transport:
 *   - HTTP REST calls route through Vite's `/vfd-api` reverse proxy (with `X-VFD-Target`)
 *     to avoid browser CORS errors when Studio runs on `http://localhost:5173`.
 *   - 60FPS binary mirror & zero-latency commands connect straight to `ws://<host>:81/ws/screen`
 *     (WebSocket is exempt from CORS preflight).
 */
export class WifiTransport implements DeviceTransport {
  readonly mode = 'wifi' as const;
  private host: string;
  private ws: WebSocket | null = null;
  private wsOpen = false;
  private manualClose = false;
  private retryTimer: number | null = null;
  private retryMs = 1000;
  private readonly decoder = new VmStreamDecoder();
  private readonly frameListeners = new Set<FrameListener>();
  private readonly stateListeners = new Set<StateListener>();
  private readonly logListeners = new Set<SerialLogListener>();
  private state: TransportStateInfo;

  constructor(host = 'vfd.local') {
    this.host = host.trim() || 'vfd.local';
    this.state = {
      mode: 'wifi',
      state: 'disconnected',
      detail: '未连接',
      target: this.host,
    };
  }

  setHost(host: string): void {
    const clean = host.trim().replace(/^https?:\/\//i, '').replace(/\/.*$/, '');
    this.host = clean || 'vfd.local';
    this.state = { ...this.state, target: this.host };
    this.emitState();
  }

  getHost(): string {
    return this.host;
  }

  getState(): TransportStateInfo {
    return this.state;
  }

  private setState(next: Partial<TransportStateInfo>): void {
    this.state = { ...this.state, ...next, mode: 'wifi', target: this.host };
    this.emitState();
  }

  private emitState(): void {
    for (const cb of this.stateListeners) cb(this.state);
  }

  private emitLog(line: string): void {
    for (const cb of this.logListeners) cb(line);
  }

  private apiBase(): string {
    return '/vfd-api';
  }

  async connect(): Promise<void> {
    this.manualClose = false;
    this.clearRetry();
    this.closeSocket();
    this.decoder.reset();
    this.setState({ state: 'connecting', detail: `正在连接 ${this.host}:81 …` });

    // Probe HTTP status first (non-fatal if only WS is reachable)
    try {
      await this.fetchStatus();
    } catch {
      // Keep going so WS connect error reports cleanly if device is offline.
    }

    await new Promise<void>((resolve) => {
      const hostnameOnly = this.host.split(':')[0];
      const url = `ws://${hostnameOnly}:81/ws/screen`;
      let settled = false;
      const done = () => {
        if (!settled) {
          settled = true;
          resolve();
        }
      };

      const sock = new WebSocket(url);
      sock.binaryType = 'arraybuffer';
      this.ws = sock;

      const guard = window.setTimeout(() => {
        if (!this.wsOpen && this.ws === sock) {
          sock.close();
          done();
        }
      }, 4500);

      sock.onopen = () => {
        window.clearTimeout(guard);
        this.wsOpen = true;
        this.retryMs = 1000;
        this.setState({ state: 'connected', detail: `WS :81 实时双向连接 (${hostnameOnly})` });
        this.emitLog(`[WIFI] WS connected -> ${url}`);
        done();
      };

      sock.onmessage = (ev) => {
        if (!(ev.data instanceof ArrayBuffer)) return;
        const raw = new Uint8Array(ev.data);
        const decoded = this.decoder.applyPacket(raw);
        if (!decoded) return;
        const pkt = {
          framebuffer: this.decoder.framebuffer,
          seq: decoded.seq,
          dtMs: decoded.dtMs,
          wireBytes: decoded.wireBytes,
          flags: decoded.flags,
          isGray2: decoded.isGray2,
          receivedAt: performance.now(),
        };
        for (const cb of this.frameListeners) cb(pkt);
      };

      sock.onerror = () => {
        window.clearTimeout(guard);
        if (!this.wsOpen) {
          this.setState({ state: 'error', detail: `WS :81 连接失败 (${hostnameOnly})` });
          this.emitLog(`[WIFI] WS error on ${url}`);
        }
        done();
      };

      sock.onclose = () => {
        window.clearTimeout(guard);
        const wasOpen = this.wsOpen;
        if (this.ws === sock) {
          this.ws = null;
          this.wsOpen = false;
        }
        if (this.manualClose) {
          this.setState({ state: 'disconnected', detail: '已断开连接' });
        } else {
          this.setState({
            state: wasOpen ? 'connecting' : 'error',
            detail: wasOpen ? 'WS 已断开，正在自动重连…' : `无法连接 ${hostnameOnly}:81`,
          });
          this.scheduleRetry();
        }
        done();
      };
    });
  }

  private clearRetry(): void {
    if (this.retryTimer !== null) {
      window.clearTimeout(this.retryTimer);
      this.retryTimer = null;
    }
  }

  private scheduleRetry(): void {
    if (this.manualClose || this.retryTimer !== null) return;
    const delay = this.retryMs;
    this.retryMs = Math.min(8000, this.retryMs * 2);
    this.retryTimer = window.setTimeout(() => {
      this.retryTimer = null;
      if (!this.manualClose && !this.wsOpen) {
        void this.connect();
      }
    }, delay);
  }

  private closeSocket(): void {
    if (this.ws) {
      const sock = this.ws;
      this.ws = null;
      this.wsOpen = false;
      sock.onopen = sock.onmessage = sock.onerror = sock.onclose = null;
      try {
        sock.close();
      } catch {
        // ignore close errors
      }
    }
  }

  async disconnect(): Promise<void> {
    this.manualClose = true;
    this.clearRetry();
    this.closeSocket();
    this.decoder.reset();
    this.setState({ state: 'disconnected', detail: '已断开连接' });
    this.emitLog('[WIFI] Disconnected.');
  }

  async sendCmd(cmd: string): Promise<boolean> {
    if (this.wsOpen && this.ws && this.ws.readyState === WebSocket.OPEN) {
      try {
        this.ws.send(cmd);
        return true;
      } catch {
        // fall through to HTTP fallback
      }
    }
    const mapped = CMD_TO_FALLBACK[cmd];
    if (mapped) {
      await this.postApi(mapped.path, mapped.body);
      return true;
    }
    if (cmd.startsWith('A:')) {
      await this.postApi('/api/control', { app: cmd.slice(2) });
      return true;
    }
    if (cmd === 'B:1') {
      await this.postApi('/api/control', { bootIntro: 1 });
      return true;
    }
    if (cmd === 'W:1') {
      await this.postApi('/api/control', { wakeFx: 1 });
      return true;
    }
    if (cmd.startsWith('T:')) {
      await this.postApi('/api/control', { uiTheme: cmd.slice(2) });
      return true;
    }
    if (cmd.startsWith('L:')) {
      await this.postApi('/api/control', { lang: cmd.slice(2) });
      return true;
    }
    if (cmd.startsWith('G:')) {
      await this.postApi('/api/control', { grayMode: cmd.slice(2) });
      return true;
    }
    return false;
  }

  async fetchStatus(): Promise<DeviceStatus> {
    if (isTauri()) {
      const res = await tauriInvoke<{ status: number; ok: boolean; body: string }>('vfd_http_request', {
        target: this.host,
        path: '/api/status',
        method: 'GET',
      });
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      return JSON.parse(res.body) as DeviceStatus;
    }
    const res = await fetch(`${this.apiBase()}/api/status`, {
      cache: 'no-store',
      headers: { 'X-VFD-Target': this.host },
    });
    if (!res.ok) {
      throw new Error(`HTTP ${res.status}`);
    }
    return (await res.json()) as DeviceStatus;
  }

  async postApi(path: string, params: Record<string, string | number | boolean>): Promise<string> {
    const body = new URLSearchParams();
    for (const [k, v] of Object.entries(params)) {
      body.set(k, String(v));
    }
    if (isTauri()) {
      const res = await tauriInvoke<{ status: number; ok: boolean; body: string }>('vfd_http_request', {
        target: this.host,
        path,
        method: 'POST',
        body: body.toString(),
        contentType: 'application/x-www-form-urlencoded',
      });
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      return res.body;
    }
    const res = await fetch(`${this.apiBase()}${path}`, {
      method: 'POST',
      headers: {
        'Content-Type': 'application/x-www-form-urlencoded',
        'X-VFD-Target': this.host,
      },
      body: body.toString(),
    });
    if (!res.ok) {
      throw new Error(`HTTP ${res.status}`);
    }
    return await res.text();
  }

  async uploadFile(
    path: string,
    file: File,
    fieldName = 'file',
    onProgress?: (pct: number) => void,
  ): Promise<string> {
    if (isTauri()) {
      onProgress?.(20);
      const buf = await file.arrayBuffer();
      onProgress?.(55);
      const res = await tauriInvoke<{ status: number; ok: boolean; body: string }>('vfd_upload_file', {
        target: this.host,
        path,
        fieldName,
        fileName: file.name,
        bytesB64: arrayBufferToBase64(buf),
      });
      if (!res.ok) {
        throw new Error(`HTTP ${res.status}: ${res.body || 'Upload failed'}`);
      }
      onProgress?.(100);
      return res.body || 'OK';
    }
    return await new Promise<string>((resolve, reject) => {
      const xhr = new XMLHttpRequest();
      xhr.open('POST', `${this.apiBase()}${path}`, true);
      xhr.setRequestHeader('X-VFD-Target', this.host);
      xhr.upload.onprogress = (ev) => {
        if (ev.lengthComputable && onProgress) {
          onProgress(Math.round((ev.loaded * 100) / ev.total));
        }
      };
      xhr.onload = () => {
        if (xhr.status >= 200 && xhr.status < 300) {
          onProgress?.(100);
          resolve(xhr.responseText || 'OK');
        } else {
          reject(new Error(`HTTP ${xhr.status}: ${xhr.responseText || 'Upload failed'}`));
        }
      };
      xhr.onerror = () => reject(new Error('网络错误：上传中断'));
      const form = new FormData();
      form.append(fieldName, file, file.name);
      xhr.send(form);
    });
  }

  onFrame(cb: FrameListener): () => void {
    this.frameListeners.add(cb);
    return () => this.frameListeners.delete(cb);
  }

  onStateChange(cb: StateListener): () => void {
    this.stateListeners.add(cb);
    cb(this.state);
    return () => this.stateListeners.delete(cb);
  }

  onSerialLog(cb: SerialLogListener): () => void {
    this.logListeners.add(cb);
    return () => this.logListeners.delete(cb);
  }

  dispose(): void {
    this.manualClose = true;
    this.clearRetry();
    this.closeSocket();
    this.frameListeners.clear();
    this.stateListeners.clear();
    this.logListeners.clear();
  }
}
