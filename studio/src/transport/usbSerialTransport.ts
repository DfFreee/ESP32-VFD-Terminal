import { VmStreamDecoder } from './codec.ts';
import type {
  DeviceStatus,
  DeviceTransport,
  FrameListener,
  SerialLogListener,
  StateListener,
  TransportStateInfo,
} from './types';

// Minimal Web Serial type shims (keeps tsconfig zero extra @types dependencies)
interface SerialPortLike {
  open(options: { baudRate: number }): Promise<void>;
  close(): Promise<void>;
  readable: ReadableStream<Uint8Array> | null;
  writable: WritableStream<Uint8Array> | null;
}

interface NavigatorSerialLike {
  requestPort(options?: { filters?: Array<{ usbVendorId?: number; usbProductId?: number }> }): Promise<SerialPortLike>;
}

const ESPRESSIF_USB_VID = 0x303a;
export const BRIDGE_SYNC_0 = 0xaa;
export const BRIDGE_SYNC_1 = 0x55;
export const BRIDGE_MAX_PAYLOAD = 5120;

export const BRIDGE_TYPE_PING = 0x01;
export const BRIDGE_TYPE_MIRROR_CTRL = 0x02;
export const BRIDGE_TYPE_CMD = 0x03;
export const BRIDGE_TYPE_GET_STATUS = 0x04;
export const BRIDGE_TYPE_SET_KV = 0x05;

export const BRIDGE_TYPE_VM_FRAME = 0x10;
export const BRIDGE_TYPE_PONG = 0x11;
export const BRIDGE_TYPE_STATUS_JSON = 0x12;
export const BRIDGE_TYPE_ACK = 0x13;

/**
 * CRC-8/MAXIM (polynomial 0x8C reflected, init 0x00) — exact match to firmware UsbBridge::crc8Maxim.
 */
export function crc8Maxim(data: Uint8Array, offset = 0, len = data.length - offset, init = 0x00): number {
  let crc = init & 0xff;
  for (let i = 0; i < len; i++) {
    crc ^= data[offset + i];
    for (let b = 0; b < 8; b++) {
      crc = (crc & 0x01) !== 0 ? ((crc >>> 1) ^ 0x8c) : (crc >>> 1);
    }
  }
  return crc & 0xff;
}

/**
 * Encodes one #STUDIO-02 UsbBridge binary packet:
 *   [0]=0xAA [1]=0x55 [2]=type [3]=lenLo [4]=lenHi [5..5+len-1]=payload [5+len]=crc8
 */
export function encodeBridgePacket(type: number, payload: Uint8Array = new Uint8Array(0)): Uint8Array {
  const len = payload.byteLength;
  const out = new Uint8Array(6 + len);
  out[0] = BRIDGE_SYNC_0;
  out[1] = BRIDGE_SYNC_1;
  out[2] = type & 0xff;
  out[3] = len & 0xff;
  out[4] = (len >>> 8) & 0xff;
  if (len > 0) out.set(payload, 5);
  out[5 + len] = crc8Maxim(out, 2, 3 + len, 0x00);
  return out;
}

/**
 * Pure byte-stream demuxer that extracts CRC8-verified UsbBridge binary packets
 * while forwarding interleaved ASCII/UTF-8 console log lines cleanly.
 * Handles arbitrary chunk splits, stray 0xAA bytes, and bad-CRC packets.
 */
export class UsbBridgeDemuxer {
  private stage: 'IDLE' | 'SYNC1' | 'TYPE' | 'LEN_L' | 'LEN_H' | 'PAYLOAD' | 'CRC' = 'IDLE';
  private rxType = 0;
  private rxLen = 0;
  private rxPos = 0;
  private rxPayload = new Uint8Array(BRIDGE_MAX_PAYLOAD);
  private textDecoder = new TextDecoder();
  private textBuf = '';
  private textPending: number[] = [];
  private onPacket: (type: number, payload: Uint8Array) => void;
  private onLog: (line: string) => void;

  constructor(
    onPacket: (type: number, payload: Uint8Array) => void,
    onLog: (line: string) => void,
  ) {
    this.onPacket = onPacket;
    this.onLog = onLog;
  }

  reset(): void {
    this.stage = 'IDLE';
    this.rxLen = 0;
    this.rxPos = 0;
    this.textBuf = '';
    this.textPending.length = 0;
  }

  private flushText(): void {
    if (this.textPending.length === 0) return;
    const str = this.textDecoder.decode(Uint8Array.from(this.textPending), { stream: true });
    this.textPending.length = 0;
    this.textBuf += str;
    const lines = this.textBuf.split(/\r?\n/);
    this.textBuf = lines.pop() ?? '';
    for (const l of lines) {
      if (l.trim().length > 0) this.onLog(l);
    }
  }

  push(chunk: Uint8Array): void {
    for (let i = 0; i < chunk.length; i++) {
      const b = chunk[i];
      switch (this.stage) {
        case 'IDLE':
          if (b === BRIDGE_SYNC_0) this.stage = 'SYNC1';
          else this.textPending.push(b);
          break;
        case 'SYNC1':
          if (b === BRIDGE_SYNC_1) {
            this.flushText();
            this.stage = 'TYPE';
          } else if (b === BRIDGE_SYNC_0) {
            this.textPending.push(BRIDGE_SYNC_0);
            this.stage = 'SYNC1';
          } else {
            this.textPending.push(BRIDGE_SYNC_0, b);
            this.stage = 'IDLE';
          }
          break;
        case 'TYPE':
          this.rxType = b;
          this.stage = 'LEN_L';
          break;
        case 'LEN_L':
          this.rxLen = b;
          this.stage = 'LEN_H';
          break;
        case 'LEN_H':
          this.rxLen |= b << 8;
          this.rxPos = 0;
          if (this.rxLen > BRIDGE_MAX_PAYLOAD) {
            this.stage = 'IDLE';
          } else if (this.rxLen === 0) {
            this.stage = 'CRC';
          } else {
            this.stage = 'PAYLOAD';
          }
          break;
        case 'PAYLOAD':
          this.rxPayload[this.rxPos++] = b;
          if (this.rxPos >= this.rxLen) this.stage = 'CRC';
          break;
        case 'CRC': {
          const hdr = new Uint8Array([this.rxType, this.rxLen & 0xff, (this.rxLen >>> 8) & 0xff]);
          let crc = crc8Maxim(hdr, 0, 3, 0x00);
          if (this.rxLen > 0) crc = crc8Maxim(this.rxPayload, 0, this.rxLen, crc);
          if (crc === b) {
            // Copy slice so listener receives a stable buffer
            this.onPacket(this.rxType, this.rxPayload.slice(0, this.rxLen));
          }
          this.stage = 'IDLE';
          break;
        }
      }
    }
    this.flushText();
  }
}

interface PendingWaiter<T> {
  resolve: (value: T) => void;
  reject: (reason: Error) => void;
  timer: number;
}

/**
 * Web Serial USB-CDC transport with full #STUDIO-02 UsbBridge 60FPS binary support
 * and graceful fallback to plain serial log mode on older firmware.
 */
export class UsbSerialTransport implements DeviceTransport {
  readonly mode = 'usb' as const;
  private port: SerialPortLike | null = null;
  private reader: ReadableStreamDefaultReader<Uint8Array> | null = null;
  private readLoopActive = false;
  private keepaliveTimer: number | null = null;
  private bridgeDetected = false;
  private fwVersion = '';
  private readonly encoder = new TextEncoder();
  private readonly decoder = new VmStreamDecoder();
  private readonly demuxer: UsbBridgeDemuxer;
  private readonly frameListeners = new Set<FrameListener>();
  private readonly stateListeners = new Set<StateListener>();
  private readonly logListeners = new Set<SerialLogListener>();
  private pongWaiters: PendingWaiter<string>[] = [];
  private statusWaiters: PendingWaiter<DeviceStatus>[] = [];
  private ackWaiters: PendingWaiter<string>[] = [];
  private state: TransportStateInfo = {
    mode: 'usb',
    state: 'disconnected',
    detail: '未选择 USB 串口',
    target: 'ESP32-S3 (VID:303A)',
    usbBridgeReady: false,
  };

  constructor() {
    this.demuxer = new UsbBridgeDemuxer(
      (type, payload) => this.handleBridgePacket(type, payload),
      (line) => this.emitLog(line),
    );
  }

  static isSupported(): boolean {
    return typeof navigator !== 'undefined' && 'serial' in navigator;
  }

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

  private rejectAllWaiters(msg: string): void {
    const err = new Error(msg);
    for (const w of this.pongWaiters) {
      window.clearTimeout(w.timer);
      w.reject(err);
    }
    for (const w of this.statusWaiters) {
      window.clearTimeout(w.timer);
      w.reject(err);
    }
    for (const w of this.ackWaiters) {
      window.clearTimeout(w.timer);
      w.reject(err);
    }
    this.pongWaiters = [];
    this.statusWaiters = [];
    this.ackWaiters = [];
  }

  private async writeBytes(data: Uint8Array): Promise<boolean> {
    if (!this.port?.writable) return false;
    const writer = this.port.writable.getWriter();
    try {
      await writer.write(data);
      return true;
    } finally {
      writer.releaseLock();
    }
  }

  private async sendBridgeFrame(type: number, payload: Uint8Array = new Uint8Array(0)): Promise<boolean> {
    return await this.writeBytes(encodeBridgePacket(type, payload));
  }

  async connect(): Promise<void> {
    if (!UsbSerialTransport.isSupported()) {
      const msg = '当前浏览器不支持 Web Serial（请使用 Chrome / Edge 桌面版，或下期使用 Tauri v2 桌面壳）';
      this.setState({ state: 'error', detail: msg });
      this.emitLog(`[USB] ${msg}`);
      throw new Error(msg);
    }
    this.setState({ state: 'connecting', detail: '等待选择 ESP32-S3 串口 (VID:303A)…' });
    try {
      const serial = (navigator as Navigator & { serial: NavigatorSerialLike }).serial;
      const port = await serial.requestPort({
        filters: [{ usbVendorId: ESPRESSIF_USB_VID }],
      });
      await port.open({ baudRate: 115200 });
      this.port = port;
      this.bridgeDetected = false;
      this.fwVersion = '';
      this.decoder.reset();
      this.demuxer.reset();
      this.emitLog('[USB] Serial port opened @ 115200 bps (ESP32-S3 USB-Serial/JTAG).');
      void this.startReadLoop();

      // Probe #STUDIO-02 UsbBridge via 0x01 PING
      const pongPromise = new Promise<string>((resolve, reject) => {
        const timer = window.setTimeout(() => {
          this.pongWaiters = this.pongWaiters.filter((w) => w.timer !== timer);
          reject(new Error('pong_timeout'));
        }, 1200);
        this.pongWaiters.push({ resolve, reject, timer });
      });

      await this.sendBridgeFrame(BRIDGE_TYPE_PING);
      try {
        const ver = await pongPromise;
        this.bridgeDetected = true;
        this.fwVersion = ver;
        await this.sendBridgeFrame(BRIDGE_TYPE_MIRROR_CTRL, new Uint8Array([1]));
        this.setState({
          state: 'connected',
          detail: `USB 60FPS · COM 直连 (${ver || 'UsbBridge'})`,
          target: 'USB-CDC UsbBridge',
          usbBridgeReady: true,
        });
        this.emitLog(`[USB] #STUDIO-02 UsbBridge ready (${ver}) — 60FPS mirror ON.`);
        this.startKeepalive();
      } catch {
        this.setState({
          state: 'connected',
          detail: '已建立 USB 串口日志连接；固件升级至 #STUDIO-02 后自动解锁 60FPS 直连',
          target: 'USB-CDC 日志模式',
          usbBridgeReady: false,
        });
        this.emitLog('[USB] 未收到 UsbBridge PONG，已降级为纯串口日志模式。');
      }
    } catch (err) {
      const msg = err instanceof Error ? err.message : 'USB 串口打开失败';
      this.setState({ state: 'error', detail: msg });
      this.emitLog(`[USB] Error: ${msg}`);
      throw err;
    }
  }

  private startKeepalive(): void {
    this.stopKeepalive();
    this.keepaliveTimer = window.setInterval(() => {
      if (this.port && this.bridgeDetected) {
        void this.sendBridgeFrame(BRIDGE_TYPE_PING).catch(() => {});
      }
    }, 2000);
  }

  private stopKeepalive(): void {
    if (this.keepaliveTimer !== null) {
      window.clearInterval(this.keepaliveTimer);
      this.keepaliveTimer = null;
    }
  }

  private async startReadLoop(): Promise<void> {
    if (!this.port?.readable || this.readLoopActive) return;
    this.readLoopActive = true;
    const reader = this.port.readable.getReader();
    this.reader = reader;

    try {
      while (this.readLoopActive) {
        const { value, done } = await reader.read();
        if (done) break;
        if (!value || value.length === 0) continue;
        this.demuxer.push(value);
      }
    } catch (err) {
      if (this.readLoopActive) {
        const msg = err instanceof Error ? err.message : '串口读取中断';
        this.emitLog(`[USB] Read error: ${msg}`);
      }
    } finally {
      this.readLoopActive = false;
      try {
        reader.releaseLock();
      } catch {
        // ignore
      }
      this.reader = null;
    }
  }

  private handleBridgePacket(type: number, payload: Uint8Array): void {
    if (type === BRIDGE_TYPE_PONG) {
      const ver = new TextDecoder().decode(payload);
      if (!this.bridgeDetected) {
        this.bridgeDetected = true;
        this.fwVersion = ver;
        this.setState({
          detail: `USB 60FPS · COM 直连 (${ver || 'UsbBridge'})`,
          target: 'USB-CDC UsbBridge',
          usbBridgeReady: true,
        });
      }
      const w = this.pongWaiters.shift();
      if (w) {
        window.clearTimeout(w.timer);
        w.resolve(ver);
      }
      return;
    }

    if (type === BRIDGE_TYPE_VM_FRAME) {
      if (!this.bridgeDetected) {
        this.bridgeDetected = true;
        this.setState({
          detail: `USB 60FPS · COM 直连 (${this.fwVersion || 'UsbBridge'})`,
          target: 'USB-CDC UsbBridge',
          usbBridgeReady: true,
        });
      }
      const decoded = this.decoder.applyPacket(payload);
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
      return;
    }

    if (type === BRIDGE_TYPE_STATUS_JSON) {
      const w = this.statusWaiters.shift();
      if (!w) return;
      window.clearTimeout(w.timer);
      try {
        const text = new TextDecoder().decode(payload);
        w.resolve(JSON.parse(text) as DeviceStatus);
      } catch (err) {
        w.reject(err instanceof Error ? err : new Error('invalid_status_json'));
      }
      return;
    }

    if (type === BRIDGE_TYPE_ACK) {
      const text = new TextDecoder().decode(payload);
      const w = this.ackWaiters.shift();
      if (w) {
        window.clearTimeout(w.timer);
        w.resolve(text);
      }
    }
  }

  async writeRawLine(line: string): Promise<boolean> {
    if (!this.port?.writable) return false;
    return await this.writeBytes(this.encoder.encode(`${line}\n`));
  }

  async disconnect(): Promise<void> {
    this.stopKeepalive();
    if (this.port && this.bridgeDetected) {
      try {
        await this.sendBridgeFrame(BRIDGE_TYPE_MIRROR_CTRL, new Uint8Array([0]));
      } catch {
        // ignore if already unplugged
      }
    }
    this.readLoopActive = false;
    this.rejectAllWaiters('USB 串口已断开');
    if (this.reader) {
      try {
        await this.reader.cancel();
      } catch {
        // ignore
      }
      this.reader = null;
    }
    if (this.port) {
      try {
        await this.port.close();
      } catch {
        // ignore
      }
      this.port = null;
    }
    this.bridgeDetected = false;
    this.demuxer.reset();
    this.setState({ state: 'disconnected', detail: '已断开 USB 串口', usbBridgeReady: false });
    this.emitLog('[USB] Serial port closed.');
  }

  async sendCmd(cmd: string): Promise<boolean> {
    if (!this.port?.writable) return false;
    if (this.bridgeDetected) {
      const ok = await this.sendBridgeFrame(BRIDGE_TYPE_CMD, this.encoder.encode(cmd));
      return ok;
    }
    const ok = await this.writeRawLine(cmd);
    this.emitLog(`[USB TX] ${cmd}`);
    return ok;
  }

  async fetchStatus(): Promise<DeviceStatus> {
    if (!this.port || !this.bridgeDetected) {
      throw new Error('USB UsbBridge 尚未激活（升级至 #STUDIO-02 后自动解锁）');
    }
    const p = new Promise<DeviceStatus>((resolve, reject) => {
      const timer = window.setTimeout(() => {
        this.statusWaiters = this.statusWaiters.filter((w) => w.timer !== timer);
        reject(new Error('USB 状态查询超时 (2s)'));
      }, 2000);
      this.statusWaiters.push({ resolve, reject, timer });
    });
    await this.sendBridgeFrame(BRIDGE_TYPE_GET_STATUS);
    return await p;
  }

  async postApi(path: string, params: Record<string, string | number | boolean>): Promise<string> {
    if (!this.port || !this.bridgeDetected) {
      throw new Error('当前未激活 #STUDIO-02 UsbBridge，REST 配置请先切回 Wi-Fi 模式');
    }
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
      const p = new Promise<string>((resolve, reject) => {
        const timer = window.setTimeout(() => {
          this.ackWaiters = this.ackWaiters.filter((w) => w.timer !== timer);
          reject(new Error('USB 卡片保存应答超时 (2s)'));
        }, 2000);
        this.ackWaiters.push({ resolve, reject, timer });
      });
      await this.sendBridgeFrame(BRIDGE_TYPE_SET_KV, this.encoder.encode(qs.toString()));
      const ack = await p;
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
      const p = new Promise<string>((resolve, reject) => {
        const timer = window.setTimeout(() => {
          this.ackWaiters = this.ackWaiters.filter((w) => w.timer !== timer);
          reject(new Error('USB SET_KV 应答超时 (2s)'));
        }, 2000);
        this.ackWaiters.push({ resolve, reject, timer });
      });
      await this.sendBridgeFrame(BRIDGE_TYPE_SET_KV, this.encoder.encode(qs.toString()));
      const ack = await p;
      if (ack.startsWith('ERR_')) throw new Error(`设备拒绝设置: ${ack}`);
      this.emitLog(`[USB SET_KV] ${qs.toString().replace(/wifiPass=[^&]*/g, 'wifiPass=***')} -> ${ack}`);
      return ack;
    }
    throw new Error(`USB 直连暂不支持端点 ${path}，请使用 Wi-Fi 模式`);
  }

  async uploadFile(path: string, file: File): Promise<string> {
    this.emitLog(`[USB] 文件上传 (${path}: ${file.name}) 请使用 Wi-Fi OTA 或 VFD_Flasher.exe 一键烧录器`);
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
    void this.disconnect();
    this.frameListeners.clear();
    this.stateListeners.clear();
    this.logListeners.clear();
  }
}
