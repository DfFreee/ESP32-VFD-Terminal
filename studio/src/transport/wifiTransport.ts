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

function base64ToBytes(b64: string): Uint8Array {
  const bin = atob(b64);
  const out = new Uint8Array(bin.length);
  for (let i = 0; i < bin.length; i++) {
    out[i] = bin.charCodeAt(i);
  }
  return out;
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
  private fallbackTimer: number | null = null;
  private fallbackInFlight = false;
  private lastFrameAt = 0;
  private lastHttpSeq: number | null = null;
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
    this.lastFrameAt = 0;
    this.lastHttpSeq = null;
    this.startFallbackWatchdog();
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
        this.lastFrameAt = performance.now();
        this.setState({ state: 'connected', detail: `WS :81 实时双向连接 (${hostnameOnly})` });
        this.emitLog(`[WIFI] WS connected -> ${url}`);
        done();
      };

      sock.onmessage = (ev) => {
        if (!(ev.data instanceof ArrayBuffer)) return;
        this.lastFrameAt = performance.now();
        const raw = new Uint8Array(ev.data);
        const decoded = this.decoder.applyPacket(raw);
        if (!decoded) return;
        this.lastHttpSeq = decoded.seq;
        const pkt = {
          framebuffer: this.decoder.framebuffer,
          seq: decoded.seq,
          dtMs: decoded.dtMs,
          wireBytes: decoded.wireBytes,
          flags: decoded.flags,
          isGray2: decoded.isGray2,
          receivedAt: this.lastFrameAt,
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

  private startFallbackWatchdog(): void {
    if (this.fallbackTimer !== null) return;
    this.fallbackTimer = window.setInterval(() => {
      if (this.manualClose) return;
      const now = performance.now();
      const staleMs = this.lastFrameAt === 0 ? Infinity : now - this.lastFrameAt;
      // If WS claims open but receives zero frames for >5s, force close to reconnect cleanly.
      if (this.wsOpen && staleMs > 5000) {
        this.emitLog('[WIFI] WS stalled >5s, reconnecting & engaging HTTP 4-GRAY fallback');
        this.closeSocket();
        this.setState({ state: 'connecting', detail: 'WS 帧超时，HTTP 4-GRAY 兜底重连中…' });
        this.scheduleRetry();
      }
      // Whenever WS is closed or stalled >3.5s, pull full 4-GRAY / 1-BIT frame via HTTP /api/screen
      if (!this.wsOpen || staleMs > 3500) {
        void this.pullHttpScreenFallback();
      }
    }, 350);
  }

  private stopFallbackWatchdog(): void {
    if (this.fallbackTimer !== null) {
      window.clearInterval(this.fallbackTimer);
      this.fallbackTimer = null;
    }
    this.fallbackInFlight = false;
  }

  private async pullHttpScreenFallback(): Promise<void> {
    if (this.manualClose || this.fallbackInFlight) return;
    this.fallbackInFlight = true;
    try {
      let status = 0;
      let seq: number | null = null;
      let gray2 = false;
      let bytes: Uint8Array | null = null;

      if (isTauri()) {
        const res = await tauriInvoke<{
          status: number;
          ok: boolean;
          seq: number | null;
          grayMode: boolean;
          bytesB64: string;
        }>('vfd_http_screen', {
          target: this.host,
          seq: this.lastHttpSeq,
        });
        status = res.status;
        if (status === 204 || !res.ok || !res.bytesB64) return;
        bytes = base64ToBytes(res.bytesB64);
        seq = res.seq;
        gray2 = res.grayMode || bytes.length >= 4048;
      } else {
        const q = this.lastHttpSeq !== null ? `?seq=${this.lastHttpSeq}` : '';
        const res = await fetch(`${this.apiBase()}/api/screen${q}`, {
          cache: 'no-store',
          headers: { 'X-VFD-Target': this.host },
        });
        status = res.status;
        if (status === 204 || !res.ok) return;
        const hdrSeq = res.headers.get('X-Frame-Seq');
        if (hdrSeq) {
          const parsed = Number.parseInt(hdrSeq, 10);
          if (Number.isFinite(parsed)) seq = parsed;
        }
        const hdrGray = res.headers.get('X-Gray-Mode');
        bytes = new Uint8Array(await res.arrayBuffer());
        gray2 = hdrGray === '1' || bytes.length >= 4048;
      }

      if (!bytes) return;
      const needLen = gray2 ? 4048 : 2024;
      if (bytes.length < needLen) return;
      const nextSeq = seq ?? ((this.lastHttpSeq ?? 0) + 1);
      const wrapped = new Uint8Array(8 + needLen);
      wrapped[0] = 0x56;
      wrapped[1] = 0x4d;
      wrapped[2] = gray2 ? 0x10 : 0x00;
      wrapped[3] = 0;
      wrapped[4] = nextSeq & 0xff;
      wrapped[5] = (nextSeq >>> 8) & 0xff;
      wrapped[6] = (nextSeq >>> 16) & 0xff;
      wrapped[7] = (nextSeq >>> 24) & 0xff;
      wrapped.set(bytes.subarray(0, needLen), 8);

      const decoded = this.decoder.applyPacket(wrapped);
      if (!decoded) return;
      this.lastHttpSeq = decoded.seq;
      const pkt = {
        framebuffer: this.decoder.framebuffer,
        seq: decoded.seq,
        dtMs: 350,
        wireBytes: needLen,
        flags: decoded.flags,
        isGray2: decoded.isGray2,
        receivedAt: performance.now(),
      };
      for (const cb of this.frameListeners) cb(pkt);
    } catch {
      // ignore transient HTTP polling errors while offline/reconnecting
    } finally {
      this.fallbackInFlight = false;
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
    this.stopFallbackWatchdog();
    this.closeSocket();
    this.decoder.reset();
    this.lastFrameAt = 0;
    this.lastHttpSeq = null;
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
    this.stopFallbackWatchdog();
    this.closeSocket();
    this.frameListeners.clear();
    this.stateListeners.clear();
    this.logListeners.clear();
  }
}
