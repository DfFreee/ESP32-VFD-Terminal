import type { DeviceStatus, SummaryCardItem } from '../transport/types';

export const CONFIG_BACKUP_SCHEMA = 'gp1247ai-config/v1';

export interface ConfigBackupPayload {
  schema: typeof CONFIG_BACKUP_SCHEMA;
  sanitized: true;
  exportedAt: string;
  settings: {
    uiTheme?: number;
    pageAnimMode?: number;
    rhineBootAnim?: boolean;
    bootSfxEn?: boolean;
    ballastAgingEn?: boolean;
    ballastAgingFreq?: number;
    wakeAnimMode?: number;
    clock24h?: boolean;
    lang?: number;
    wheelSwap?: number;
    pageOrder?: number[];
    summaryLayout?: number;
    summaryOrder?: number[];
    autoB?: boolean;
    minB?: number;
    maxB?: number;
    manualLevel?: number;
    buzVol?: number;
    buzClick?: boolean;
    dndMute?: boolean;
    sitMin?: number;
    radarSleep?: boolean;
    radarSec?: number;
    radarMaxCm?: number;
    wxCity?: string;
    wxSrc?: number;
    qwHost?: string;
    qwLocId?: string;
    biliEnabled?: boolean;
    biliUid?: string;
    ahtAutoComp?: number;
    ahtTempOff?: number;
    ahtRhOff?: number;
  };
  cards?: Array<{
    slot: number;
    title: string;
    value: string;
    sub: string;
  }>;
}

const FORBIDDEN_SECRET_KEYS = ['wifiPass', 'pass', 'qwKey', 'apiKey', 'password', 'token'];

/**
 * Builds a strictly sanitized JSON config backup from DeviceStatus.
 * NEVER exports Wi-Fi passwords or QWeather API keys!
 */
export function buildConfigBackup(status: DeviceStatus): ConfigBackupPayload {
  const s = status as DeviceStatus & Record<string, unknown>;
  const payload: ConfigBackupPayload = {
    schema: CONFIG_BACKUP_SCHEMA,
    sanitized: true,
    exportedAt: new Date().toISOString(),
    settings: {
      uiTheme: status.uiTheme,
      pageAnimMode: status.pageAnimMode,
      rhineBootAnim: status.rhineBootAnim,
      bootSfxEn: status.bootSfxEn,
      ballastAgingEn: status.ballastAgingEn,
      ballastAgingFreq: status.ballastAgingFreq,
      wakeAnimMode: status.wakeAnimMode,
      clock24h: status.clock24h,
      lang: status.lang,
      wheelSwap: status.wheelSwap,
      pageOrder: Array.isArray(status.pageOrder) ? [...status.pageOrder] : undefined,
      summaryLayout: status.summaryLayout,
      summaryOrder: Array.isArray(status.summaryOrder) ? [...status.summaryOrder] : undefined,
      autoB: status.autoB,
      minB: status.minB,
      maxB: status.maxB,
      manualLevel: status.manualLevel,
      buzVol: status.buzVol,
      buzClick: status.buzClick,
      dndMute: status.dndMute,
      sitMin: status.sitMin,
      radarSleep: status.radarSleep,
      radarSec: status.radarSec,
      radarMaxCm: status.radarMaxCm,
      wxCity: status.wxCity,
      wxSrc: status.wxSrc,
      qwHost: status.qwHost,
      qwLocId: status.qwLocId,
      biliEnabled: status.bili?.enabled,
      biliUid: status.bili?.uid,
      ahtAutoComp: typeof s.ahtAutoComp === 'number' ? s.ahtAutoComp : undefined,
      ahtTempOff: typeof s.ahtTempOff === 'number' ? s.ahtTempOff : undefined,
      ahtRhOff: typeof s.ahtRhOff === 'number' ? s.ahtRhOff : undefined,
    },
    cards: Array.isArray(status.cards)
      ? status.cards.slice(0, 4).map((c: SummaryCardItem) => ({
          slot: c.slot,
          title: c.title || '',
          value: c.value || '',
          sub: c.sub || '',
        }))
      : undefined,
  };
  return payload;
}

export function validateConfigBackup(raw: unknown): {
  ok: boolean;
  error?: string;
  payload?: ConfigBackupPayload;
  summary: string[];
} {
  if (!raw || typeof raw !== 'object') {
    return { ok: false, error: '备份文件内容不是合法 JSON 对象', summary: [] };
  }
  const obj = raw as Record<string, unknown>;
  if (obj.schema !== CONFIG_BACKUP_SCHEMA) {
    return {
      ok: false,
      error: `不支持的备份 schema（期望 ${CONFIG_BACKUP_SCHEMA}）`,
      summary: [],
    };
  }
  if (!obj.settings || typeof obj.settings !== 'object') {
    return { ok: false, error: '缺少 settings 字段', summary: [] };
  }

  // Strip any accidentally injected secret keys for safety
  const settings = { ...(obj.settings as Record<string, unknown>) };
  for (const k of FORBIDDEN_SECRET_KEYS) {
    delete settings[k];
  }

  const summary: string[] = [];
  if (typeof settings.uiTheme === 'number') {
    summary.push(`主题：${settings.uiTheme === 1 ? '莱茵《孤星》' : 'M3E'}`);
  }
  if (Array.isArray(settings.pageOrder)) {
    summary.push(`主环顺序：[${settings.pageOrder.join(', ')}]`);
  }
  if (typeof settings.summaryLayout === 'number') {
    summary.push(`摘要布局：${settings.summaryLayout}`);
  }
  if (typeof settings.wxCity === 'string' && settings.wxCity) {
    summary.push(`天气城市：${settings.wxCity}`);
  }
  if (typeof settings.biliUid === 'string' && settings.biliUid) {
    summary.push(`B站 UID：${settings.biliUid}`);
  }
  if (Array.isArray(obj.cards) && obj.cards.length > 0) {
    summary.push(`自定义摘要卡：${obj.cards.length} 张`);
  }
  if (typeof settings.ahtTempOff === 'number') {
    summary.push(`AHT20 温偏：${settings.ahtTempOff.toFixed(1)}°C`);
  }

  return {
    ok: true,
    payload: {
      schema: CONFIG_BACKUP_SCHEMA,
      sanitized: true,
      exportedAt: typeof obj.exportedAt === 'string' ? obj.exportedAt : '',
      settings: settings as ConfigBackupPayload['settings'],
      cards: Array.isArray(obj.cards) ? (obj.cards as ConfigBackupPayload['cards']) : undefined,
    },
    summary,
  };
}

export function backupToSettingsParams(payload: ConfigBackupPayload): Record<string, string | number | boolean> {
  const s = payload.settings;
  const out: Record<string, string | number | boolean> = {};
  if (typeof s.pageOrder !== 'undefined' && Array.isArray(s.pageOrder)) out.pageOrder = s.pageOrder.join(',');
  if (typeof s.summaryOrder !== 'undefined' && Array.isArray(s.summaryOrder)) out.summaryOrder = s.summaryOrder.join(',');
  if (typeof s.summaryLayout === 'number') out.summaryLayout = s.summaryLayout;
  if (typeof s.uiTheme === 'number') out.uiTheme = s.uiTheme;
  if (typeof s.pageAnimMode === 'number') out.pageAnimMode = s.pageAnimMode;
  if (typeof s.rhineBootAnim === 'boolean') out.rhineBootAnim = s.rhineBootAnim ? 1 : 0;
  if (typeof s.bootSfxEn === 'boolean') out.bootSfxEn = s.bootSfxEn ? 1 : 0;
  if (typeof s.ballastAgingEn === 'boolean') out.ballastAgingEn = s.ballastAgingEn ? 1 : 0;
  if (typeof s.ballastAgingFreq === 'number') out.ballastAgingFreq = Math.max(0, Math.min(3, Math.round(s.ballastAgingFreq)));
  if (typeof s.wakeAnimMode === 'number') out.wakeAnimMode = s.wakeAnimMode ? 1 : 0;
  if (typeof s.clock24h === 'boolean') out.clock24h = s.clock24h ? 1 : 0;
  if (typeof s.lang === 'number') out.lang = s.lang;
  if (typeof s.wheelSwap === 'number') out.wheelSwap = s.wheelSwap;
  if (typeof s.autoB === 'boolean') out.autoB = s.autoB ? 1 : 0;
  if (typeof s.minB === 'number') out.autoMin = s.minB;
  if (typeof s.maxB === 'number') out.autoMax = s.maxB;
  if (typeof s.manualLevel === 'number') out.manualLevel = s.manualLevel;
  if (typeof s.buzVol === 'number') out.buzVol = Math.max(0, Math.min(8, Math.round(s.buzVol)));
  if (typeof s.buzClick === 'boolean') out.buzClick = s.buzClick ? 1 : 0;
  if (typeof s.dndMute === 'boolean') out.dndMute = s.dndMute ? 1 : 0;
  if (typeof s.sitMin === 'number') out.sitMin = s.sitMin;
  if (typeof s.radarSleep === 'boolean') out.radar = s.radarSleep ? 1 : 0;
  if (typeof s.radarSec === 'number') out.radarSec = s.radarSec;
  if (typeof s.radarMaxCm === 'number') out.radarMaxCm = s.radarMaxCm;
  if (typeof s.wxCity === 'string' && s.wxCity) out.wxCity = s.wxCity;
  if (typeof s.wxSrc === 'number') out.wxSource = s.wxSrc;
  if (typeof s.qwHost === 'string') out.qwHost = s.qwHost;
  if (typeof s.qwLocId === 'string') out.qwLocId = s.qwLocId;
  if (typeof s.ahtAutoComp === 'number') out.ahtAutoComp = s.ahtAutoComp;
  if (typeof s.ahtTempOff === 'number') out.ahtTempOff = s.ahtTempOff;
  if (typeof s.ahtRhOff === 'number') out.ahtRhOff = s.ahtRhOff;
  return out;
}

export function formatBackupFilename(d = new Date()): string {
  const pad = (n: number) => String(n).padStart(2, '0');
  return `gp1247ai-backup-${d.getFullYear()}${pad(d.getMonth() + 1)}${pad(d.getDate())}-${pad(d.getHours())}${pad(d.getMinutes())}.json`;
}
