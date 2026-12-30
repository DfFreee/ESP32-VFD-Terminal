export type TransportMode = 'wifi' | 'usb';

export type ConnectionState =
  | 'disconnected'
  | 'connecting'
  | 'connected'
  | 'error';

export interface SummaryCardItem {
  slot: number;
  title: string;
  value: string;
  sub: string;
  badge?: string;
  used?: boolean;
}

export interface TodoItem {
  id: number;
  text: string;
  time?: string;
  done: boolean;
  rep?: boolean;
}

export interface ClipMetaItem {
  path: string;
  size: number;
  v2: boolean;
}

export interface DeviceStatus {
  app: number;
  lang: number;
  wallpaper?: boolean;
  ip?: string;
  ap?: boolean;
  fps?: number;
  vfdIntHz?: number;
  avgBytes?: number;
  brightness?: number;
  sleeping?: boolean;
  autoB?: boolean;
  minB?: number;
  maxB?: number;
  manualB?: number;
  manualLevel?: number;
  ldrLux?: number;
  ldrMv?: number;
  autoTarget?: number;
  buzVol?: number;
  buzClick?: boolean;
  buzzerMask?: number;
  dndMute?: boolean;
  sitMin?: number;
  radarSleep?: boolean;
  radarSec?: number;
  clock24h?: boolean;
  tzSec?: number;
  liveCloudsOk?: boolean;
  liveCloudsAgeSec?: number;
  uiTheme?: number;
  grayMode?: number;
  bamHz?: number;
  bootSfxEn?: boolean;
  ballastAgingEn?: boolean;
  ballastAgingFreq?: number;
  wakeAnimMode?: number;
  pageAnimMode?: number;
  rhineBootAnim?: boolean;
  wheelSwap?: number;
  summaryLayout?: number;
  summaryOrder?: number[];
  cards?: SummaryCardItem[];
  pageOrder?: number[];
  ahtOk?: boolean;
  ahtAutoComp?: number;
  ahtTempOff?: number;
  ahtRhOff?: number;
  temp?: number;
  rh?: number;
  rtcOk?: boolean;
  ntpOk?: boolean;
  time?: string;
  present?: boolean;
  awaySec?: number;
  sitSec?: number;
  detectCm?: number;
  radarMaxCm?: number;
  radarUart?: boolean;
  radarPin?: boolean;
  radarState?: number;
  radarProto?: number;
  radarBaud?: number;
  radarMoveEnergy?: number;
  radarStatEnergy?: number;
  radarMoveDb?: number[];
  radarStatDb?: number[];
  radarCfg?: { busy?: boolean; ok?: boolean; autoPct?: number; lastAck?: number };
  sdOk?: boolean;
  sdUsedKB?: number;
  sdTotalKB?: number;
  sdFont?: boolean;
  sdFontGlyphs?: number;
  lfsFreeBytes?: number;
  lfsTotalBytes?: number;
  todos?: TodoItem[];
  clips?: string[];
  clipMeta?: ClipMetaItem[];
  ssid?: string;
  rssi?: number;
  otaArmed?: boolean;
  runningPart?: string;
  notifyUnread?: number;
  bili?: {
    enabled?: boolean;
    uid?: string;
    ok?: boolean;
    follower?: number;
    delta?: number;
    lastSync?: string;
    err?: string;
    fetching?: boolean;
  };
  media?: {
    valid?: boolean;
    playing?: boolean;
    pos?: number;
    dur?: number;
    title?: string;
    artist?: string;
  };
  svcPcOn?: boolean;
  svcPcRun?: boolean;
  svcPcIp?: string;
  svcAudOn?: boolean;
  svcAudRun?: boolean;
  svcAudIp?: string;
  svcNtfOn?: boolean;
  svcNtfRun?: boolean;
  svcNtfIp?: string;
  wxOk?: boolean;
  wxTemp?: number;
  wxHum?: number;
  wxCity?: string;
  wxCode?: number;
  wxDemo?: number;
  wxDemoKey?: string;
  wxSrc?: number;
  wxActiveSrc?: number;
  wxErr?: string;
  qwHost?: string;
  qwLocId?: string;
  qwKeySet?: boolean;
  qwKeyMask?: string;
  heap?: number;
  uptime?: number;
  socTemp?: number;
  wifiSleep?: boolean;
  lastFrameUs?: number;
  buildUs?: number;
  intNoise?: boolean;
  intRejected?: number;
  wsClients?: number;
  wsFrames?: number;
  wsDiffFrames?: number;
  wsBytes?: number;
  loopMaxMs?: number;
  loopSensUs?: number;
  loopPortalUs?: number;
  loopVfdUs?: number;
  loopRenderUs?: number;
}

export interface VfdFramePacket {
  /** Decoded framebuffer: 2024B (1-bit) or 4048B ([MSB][LSB] 2-bit true grayscale). */
  framebuffer: Uint8Array;
  seq: number;
  /** Device-side delta ms since previous frame (header byte 3). */
  dtMs: number;
  /** Raw wire packet size in bytes (including 8-byte VM header). */
  wireBytes: number;
  /** 0x00=1-bit full, 0x01=1-bit diff, 0x10=2-bit gray full, 0x11=2-bit gray diff. */
  flags: number;
  /** True when framebuffer contains [MSB 2024B][LSB 2024B] 4-level grayscale planes. */
  isGray2?: boolean;
  receivedAt: number;
}

export interface TransportStateInfo {
  mode: TransportMode;
  state: ConnectionState;
  detail: string;
  target: string;
  usbBridgeReady?: boolean;
}

export type FrameListener = (packet: VfdFramePacket) => void;
export type StateListener = (info: TransportStateInfo) => void;
export type SerialLogListener = (line: string) => void;

export interface DeviceTransport {
  readonly mode: TransportMode;
  connect(): Promise<void>;
  disconnect(): Promise<void>;
  getState(): TransportStateInfo;
  /** Sends a zero-latency short command string (e.g. "K:ok", "A:10", "T:1"). */
  sendCmd(cmd: string): Promise<boolean>;
  fetchStatus(): Promise<DeviceStatus>;
  postApi(path: string, params: Record<string, string | number | boolean>): Promise<string>;
  uploadFile(
    path: string,
    file: File,
    fieldName?: string,
    onProgress?: (pct: number) => void,
  ): Promise<string>;
  onFrame(cb: FrameListener): () => void;
  onStateChange(cb: StateListener): () => void;
  onSerialLog(cb: SerialLogListener): () => void;
  dispose(): void;
}
