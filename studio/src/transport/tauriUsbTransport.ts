import { VmStreamDecoder } from './codec.ts';
import { tauriInvoke } from './tauriEnv.ts';
import type {
  DeviceStatus,
  DeviceTransport,
  FrameListener,
  SerialLogListener,
  StateListener,
  TransportStateInfo,
} from './types';

export interface NativeUsbPortInfo {
  portName: string;
  vid: number | null;
  pid: number | null;
  isVfd: boolean;
  product: string;
  manufacturer: string;
}

interface NativeUsbStatePayload {
  connected: boolean;
  portName: string;
  bridgeReady: boolean;
  fwVersion: string;
  detail: string;
}

/**
 * Tauri v2 native Rust serialport transport (zero browser permission dialog!).
 * Auto-detects ESP32-S3 (VID:0x303A, PID:0x1001), opens with DTR=false/RTS=false,
 * and streams 60FPS binary VM frames via Tauri v2 raw IPC Channel.
 */
export class TauriUsbTransport implements DeviceTransport {
  readonly mode = 'usb' as const;
  private readonly decoder = new VmStreamDecoder();
  private readonly frameListeners = new Set<FrameListener>();
  private readonly stateListeners = new Set<StateListener>();
  private readonly logListeners = new Set<SerialLogListener>();
  private unlisteners: Array<() => void> = [];
  private listenersReady = false;
  private state: TransportStateInfo = {
    mode: 'usb',
    state: 'disconnected',
    detail: '免弹窗自动识别 ESP32-S3',
    target: 'ESP32-S3 (VID:303A)',
    usbBridgeReady: false,
  };

  getState(): TransportStateInfo {
    return this.state;
  }

  private setState(next: Partial<TransportStateInfo>): void {
    this.state = { ...this.state, ...next, mode: 'usb' };
    for (const cb of this.stateListeners) cb(this.state);
  }

  private emitLog(line: string): void {
    for (const cb of this.logListeners) cb(line);
  }

  private async ensureEventListeners(): Promise<void> {
    if (this.listenersReady) return;
    this.listenersReady = true;
    const { listen } = await import('@tauri-apps/api/event');

    const unLog = await listen<string>('vfd://log', (ev) => {
      if (typeof ev.payload === 'string') this.emitLog(ev.payload);
    });
    const unState = await listen<NativeUsbStatePayload>('vfd://usb-state', (ev) => {
      const p = ev.payload;
      if (!p) return;
      this.setState({
        state: p.connected ? 'connected' : 'disconnected',
        target: p.portName || 'ESP32-S3 (VID:303A)',
        detail: p.detail || (p.connected ? `USB 60FPS · ${p.portName}` : '已断开 USB 串口'),
        usbBridgeReady: Boolean(p.bridgeReady),
      });
    });
    this.unlisteners.push(unLog, unState);
  }

  async listPorts(): Promise<NativeUsbPortInfo[]> {
    return await tauriInvoke<NativeUsbPortInfo[]>('usb_list_ports');
  }

  private handleRawVmPayload(raw: ArrayBuffer | Uint8Array): void {
    const bytes = raw instanceof Uint8Array ? raw : new Uint8Array(raw);
    const decoded = this.decoder.applyPacket(bytes);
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
  }

  async connect(portName?: string): Promise<void> {
    await this.ensureEventListeners();
    this.decoder.reset();
    this.setState({ state: 'connecting', detail: '正在自动识别并连接 ESP32-S3…' });

    try {
      const { Channel } = await import('@tauri-apps/api/core');
      const onFrame = new Channel<ArrayBuffer>();
      onFrame.onmessage = (buf) => {
        if (buf instanceof ArrayBuffer) {
          this.handleRawVmPayload(buf);
        } else if (Array.isArray(buf)) {
          this.handleRawVmPayload(Uint8Array.from(buf));
        }
      };

      const res = await tauriInvoke<NativeUsbStatePayload>('usb_connect', {
        portName: portName ?? null,
        onFrame,
      });
      this.setState({
        state: res.connected ? 'connected' : 'error',
        target: res.portName || 'ESP32-S3 (VID:303A)',
        detail: res.detail,
        usbBridgeReady: Boolean(res.bridgeReady),
      });
      this.emitLog(`[NATIVE USB] ${res.detail}`);
    } catch (err) {
      const msg = err instanceof Error ? err.message : String(err);
      this.setState({ state: 'error', detail: msg, usbBridgeReady: false });
      throw new Error(msg);
    }
  }

  async disconnect(): Promise<void> {
    try {
      await tauriInvoke('usb_disconnect');
    } catch {
      // ignore disconnect errors
    }
    this.decoder.reset();
    this.setState({
      state: 'disconnected',
      detail: '已断开 USB 串口',
      usbBridgeReady: false,
    });
    this.emitLog('[NATIVE USB] Serial port released cleanly.');
  }

  async sendCmd(cmd: string): Promise<boolean> {
    return await tauriInvoke<boolean>('usb_send_cmd', { cmd });
  }

  async writeRawLine(line: string): Promise<boolean> {
    return await tauriInvoke<boolean>('usb_write_raw', { line });
  }

  async fetchStatus(): Promise<DeviceStatus> {
    const jsonStr = await tauriInvoke<string>('usb_get_status');
    return JSON.parse(jsonStr) as DeviceStatus;
  }

  async postApi(path: string, params: Record<string, string | number | boolean>): Promise<string> {
    if (path === '/api/control') {
      if ('app' in params) await this.sendCmd(`A:${params.app}`);
      if ('bootIntro' in params) await this.sendCmd('B:1');
      if ('wakeFx' in params) await this.sendCmd('W:1');
      if ('uiTheme' in params) await this.sendCmd(`T:${params.uiTheme}`);
      if ('lang' in params) await this.sendCmd(`L:${params.lang}`);
      if ('grayMode' in params) await this.sendCmd(`G:${params.grayMode}`);
      return 'OK';
    }
    if (path.startsWith('/api/card')) {
      const m = path.match(/^\/api\/card\/([0-3])$/);
      const slot = m ? Number(m[1]) : Number(params.slot ?? 0);
      if (!Number.isInteger(slot) || slot < 0 || slot > 3) {
        throw new Error('无效的摘要卡槽号 (0..3)');
      }
      const title = String(params.title ?? '').replace(/\|/g, ' ');
      const value = String(params.value ?? '').replace(/\|/g, ' ');
      const sub = String(params.sub ?? '').replace(/\|/g, ' ');
      const qs = new URLSearchParams();
      qs.set(`card${slot}`, `${title}|${value}|${sub}`);
      const ack = await tauriInvoke<string>('usb_set_kv', { kv: qs.toString() });
      if (ack.startsWith('ERR_')) throw new Error(`设备拒绝保存卡片: ${ack}`);
      return ack;
    }
    if (path === '/api/settings' || path === '/api/wifi') {
      const qs = new URLSearchParams();
      for (const [k, v] of Object.entries(params)) {
        if (path === '/api/wifi' && k === 'ssid') qs.set('wifiSsid', String(v));
        else if (path === '/api/wifi' && k === 'pass') qs.set('wifiPass', String(v));
        else qs.set(k, String(v));
      }
      const ack = await tauriInvoke<string>('usb_set_kv', { kv: qs.toString() });
      if (ack.startsWith('ERR_')) throw new Error(`设备拒绝设置: ${ack}`);
      this.emitLog(`[USB SET_KV] ${qs.toString().replace(/wifiPass=[^&]*/g, 'wifiPass=***')} -> ${ack}`);
      return ack;
    }
    throw new Error(`USB 直连暂不支持端点 ${path}，请切至 Wi-Fi 模式`);
  }

  async uploadFile(path: string, file: File): Promise<string> {
    this.emitLog(`[NATIVE USB] 文件上传 (${path}: ${file.name}) 请使用 Wi-Fi OTA 或 VFD_Flasher.exe`);
    throw new Error('大文件直传请切回 Wi-Fi 模式或使用 VFD_Flasher.exe');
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
    for (const un of this.unlisteners) un();
    this.unlisteners = [];
    this.listenersReady = false;
    void this.disconnect();
    this.frameListeners.clear();
    this.stateListeners.clear();
    this.logListeners.clear();
  }
}
