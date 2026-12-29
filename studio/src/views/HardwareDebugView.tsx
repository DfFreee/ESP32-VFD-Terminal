import { useCallback, useEffect, useState } from 'react';
import { toast } from 'sonner';
import {
  BellRing,
  Code2,
  Copy,
  Download,
  KeyRound,
  Radar,
  RefreshCw,
  Send,
  SunMedium,
  Thermometer,
  Upload,
  Volume2,
  Wrench,
} from 'lucide-react';
import type { DeviceStatus, TransportMode } from '../transport/types';
import { isTauri, tauriInvoke } from '../transport/tauriEnv';
import {
  backupToSettingsParams,
  buildConfigBackup,
  formatBackupFilename,
  validateConfigBackup,
} from '../lib/configBackup';

interface HardwareDebugViewProps {
  status: DeviceStatus | null;
  mode: TransportMode;
  wifiHost: string;
  onPostApi: (path: string, params: Record<string, string | number | boolean>, label: string) => Promise<void>;
}

interface OpenApiLog {
  time: string;
  method: string;
  path: string;
  status: number;
  note: string;
}

interface OpenApiState {
  running: boolean;
  enabled: boolean;
  port: number;
  bindAddr: string;
  requireKey: boolean;
  apiKey: string;
  transportMode: string;
  wifiHost: string;
  logs: OpenApiLog[];
}

const MELODIES = [
  { id: '0', label: '开机和弦', desc: 'Boot Chord' },
  { id: '1', label: '番茄胜利', desc: 'Pomo Win' },
  { id: '2', label: '消息提示', desc: 'Message' },
  { id: '3', label: 'AI 完成', desc: 'AI Done' },
  { id: '4', label: '久坐提醒', desc: 'Sit Alert' },
  { id: '5', label: '音量试音', desc: 'Level Beep' },
];

export function HardwareDebugView({ status, mode, wifiHost, onPostApi }: HardwareDebugViewProps) {
  const desktopMode = isTauri();
  const s = (status ?? {}) as DeviceStatus & Record<string, unknown>;

  // Radar config
  const [maxDistM, setMaxDistM] = useState(4.0);
  const [disappearSec, setDisappearSec] = useState(60);
  const [radarBusy, setRadarBusy] = useState(false);

  // LDR / Brightness
  const [autoB, setAutoB] = useState(true);
  const [minB, setMinB] = useState(20);
  const [maxB, setMaxB] = useState(420);
  const [manualLvl, setManualLvl] = useState(6);

  // AHT20 compensation
  const [ahtAutoComp, setAhtAutoComp] = useState(1);
  const [ahtTempOff, setAhtTempOff] = useState(0.0);
  const [ahtRhOff, setAhtRhOff] = useState(0);

  // Notify test form
  const [ntfTitle, setNtfTitle] = useState('Studio 测试弹窗');
  const [ntfBody, setNtfBody] = useState('GP1247AI 硬件调试台连通正常！');
  const [ntfPrio, setNtfPrio] = useState(1);
  const [ntfMelody, setNtfMelody] = useState(1);

  // Backup import preview
  const [importPreview, setImportPreview] = useState<{
    fileName: string;
    summary: string[];
    raw: unknown;
  } | null>(null);

  // Open API status
  const [apiSt, setApiSt] = useState<OpenApiState | null>(null);
  const [apiPortInput, setApiPortInput] = useState(41740);
  const [apiKeyInput, setApiKeyInput] = useState('');

  useEffect(() => {
    if (status) {
      if (typeof status.radarMaxCm === 'number' && status.radarMaxCm > 0) {
        setMaxDistM(Number((status.radarMaxCm / 100).toFixed(1)));
      }
      if (typeof status.radarSec === 'number') setDisappearSec(status.radarSec);
      if (typeof status.autoB === 'boolean') setAutoB(status.autoB);
      if (typeof status.minB === 'number') setMinB(status.minB);
      if (typeof status.maxB === 'number') setMaxB(status.maxB);
      if (typeof status.manualLevel === 'number') setManualLvl(status.manualLevel);
      if (typeof s.ahtAutoComp === 'number') setAhtAutoComp(s.ahtAutoComp);
      if (typeof s.ahtTempOff === 'number') setAhtTempOff(s.ahtTempOff);
      if (typeof s.ahtRhOff === 'number') setAhtRhOff(s.ahtRhOff);
    }
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [status?.radarMaxCm, status?.radarSec, status?.autoB, status?.minB, status?.maxB, status?.manualLevel]);

  const fetchOpenApi = useCallback(async () => {
    if (!desktopMode) return;
    try {
      const st = await tauriInvoke<OpenApiState>('open_api_status');
      setApiSt(st);
      setApiPortInput(st.port);
      setApiKeyInput(st.apiKey);
    } catch {
      // ignore
    }
  }, [desktopMode]);

  useEffect(() => {
    if (!desktopMode) return;
    void fetchOpenApi();
    const id = window.setInterval(() => {
      if (document.visibilityState === 'visible') void fetchOpenApi();
    }, 2500);
    return () => window.clearInterval(id);
  }, [desktopMode, fetchOpenApi]);

  const applyRadarConfig = async () => {
    if (mode !== 'wifi') {
      toast.warning('雷达高级调参接口 (/api/radar/config) 请切至 Wi-Fi 模式使用');
      return;
    }
    setRadarBusy(true);
    try {
      await onPostApi(
        '/api/radar/config',
        { maxDistM: maxDistM.toFixed(1), disappearSec, save: 1 },
        '已下发雷达距离/延时参数并请求持久化',
      );
    } finally {
      setRadarBusy(false);
    }
  };

  const applyBrightness = async () => {
    await onPostApi(
      '/api/settings',
      autoB
        ? { autoB: 1, autoMin: minB, autoMax: maxB }
        : { autoB: 0, manualLevel: manualLvl },
      autoB ? '已更新 GL5528 自动亮度曲线' : `已设为手动亮度档位 ${manualLvl}/10`,
    );
  };

  const applyAhtTrim = async () => {
    await onPostApi(
      '/api/settings',
      { ahtAutoComp, ahtTempOff: ahtTempOff.toFixed(1), ahtRhOff },
      'AHT20 温湿补偿已写入 NVS',
    );
  };

  const playMelody = async (id: string, label: string) => {
    if (mode !== 'wifi') {
      toast.warning('蜂鸣器试听 (/api/buzzer/test) 需通过 Wi-Fi 连接下发');
      return;
    }
    await onPostApi('/api/buzzer/test', { kind: id }, `正在试播：${label}`);
  };

  const sendTestNotify = async () => {
    if (mode !== 'wifi') {
      toast.warning('自定义弹窗测试 (/api/notify) 需通过 Wi-Fi 连接下发');
      return;
    }
    await onPostApi(
      '/api/notify',
      {
        source: 'STUDIO',
        title: ntfTitle.trim() || '测试通知',
        body: ntfBody.trim(),
        priority: ntfPrio,
        melody: ntfMelody,
      },
      '已推送自定义弹窗到 VFD 实机',
    );
  };

  const handleExportBackup = () => {
    if (!status) {
      toast.warning('请先连接设备获取当前配置再导出');
      return;
    }
    const payload = buildConfigBackup(status);
    const blob = new Blob([JSON.stringify(payload, null, 2)], { type: 'application/json' });
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = formatBackupFilename();
    a.click();
    URL.revokeObjectURL(url);
    toast.success('已导出脱敏配置备份（不含 Wi-Fi 密码与和风 API Key）');
  };

  const handlePickBackup = async (file: File | null) => {
    if (!file) return;
    try {
      const txt = await file.text();
      const parsed = JSON.parse(txt) as unknown;
      const res = validateConfigBackup(parsed);
      if (!res.ok) {
        toast.error(res.error || '备份文件校验失败');
        return;
      }
      setImportPreview({ fileName: file.name, summary: res.summary, raw: parsed });
    } catch {
      toast.error('无法解析 JSON 文件');
    }
  };

  const confirmRestoreBackup = async () => {
    if (!importPreview) return;
    const v = validateConfigBackup(importPreview.raw);
    if (!v.ok || !v.payload) return;
    try {
      const params = backupToSettingsParams(v.payload);
      await onPostApi('/api/settings', params, '已恢复设备主要设置');
      if (Array.isArray(v.payload.cards)) {
        for (const c of v.payload.cards) {
          await onPostApi(
            `/api/card/${c.slot}`,
            { slot: c.slot, title: c.title, value: c.value, sub: c.sub },
            `已还原摘要槽 S${c.slot + 1}`,
          );
        }
      }
      setImportPreview(null);
      toast.success('配置备份已完整恢复到设备 NVS');
    } catch (err) {
      toast.error(`恢复失败: ${err instanceof Error ? err.message : String(err)}`);
    }
  };

  const saveOpenApi = async (next: { enabled?: boolean; requireKey?: boolean; apiKey?: string; port?: number }) => {
    if (!desktopMode || !apiSt) return;
    try {
      const updated = await tauriInvoke<OpenApiState>('open_api_configure', {
        config: {
          enabled: next.enabled ?? apiSt.enabled,
          port: next.port ?? apiPortInput,
          requireKey: next.requireKey ?? apiSt.requireKey,
          apiKey: next.apiKey ?? apiKeyInput,
        },
      });
      setApiSt(updated);
      toast.success(updated.running ? `Open API 已监听 ${updated.bindAddr}` : 'Open API 已停止');
    } catch (err) {
      toast.error(err instanceof Error ? err.message : '更新 Open API 失败');
    }
  };

  const genToken = () => {
    const arr = new Uint8Array(12);
    crypto.getRandomValues(arr);
    const tok = Array.from(arr, (b) => b.toString(16).padStart(2, '0')).join('');
    setApiKeyInput(tok);
    void saveOpenApi({ apiKey: tok, requireKey: true });
  };

  const copySnippet = (kind: 'curl' | 'python') => {
    const port = apiSt?.port ?? 41740;
    const keyHdr = apiSt?.requireKey && apiSt?.apiKey ? ` -H "X-API-Key: ${apiSt.apiKey}"` : '';
    const txt =
      kind === 'curl'
        ? `curl -X POST http://127.0.0.1:${port}/v1/notify -H "Content-Type: application/json"${keyHdr} -d '{"title":"任务完成","body":"来自 curl 的推送","priority":1,"melody":1}'`
        : `import urllib.request, json\nreq = urllib.request.Request("http://127.0.0.1:${port}/v1/cards/0", data=json.dumps({"title":"宿舍电费","value":"12.8 元","sub":"约 4.2 天"}).encode(), headers={"Content-Type":"application/json"${apiSt?.requireKey && apiSt?.apiKey ? `,"X-API-Key":"${apiSt.apiKey}"` : ''}}, method="POST")\nprint(urllib.request.urlopen(req).read().decode())`;
    void navigator.clipboard.writeText(txt);
    toast.success(`已复制 ${kind.toUpperCase()} 示例脚本`);
  };

  return (
    <div className="space-y-4">
      {/* Row 1: Radar + Brightness */}
      <div className="grid gap-4 lg:grid-cols-2">
        <section className="studio-card p-5">
          <div className="mb-3 flex items-center justify-between">
            <div className="flex items-center gap-2">
              <Radar className="h-4 w-4 text-[var(--accent)]" />
              <h2 className="text-sm font-semibold">LD2410D 毫米波雷达调参台</h2>
            </div>
            <span className="font-mono text-[11px] text-[var(--text-muted)]">
              {status?.radarUart ? 'UART 在线' : '离线'} · {status?.detectCm ?? '--'} cm
            </span>
          </div>
          <div className="grid grid-cols-3 gap-2 rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-3 text-center font-mono text-xs">
            <div>
              <div className="text-[10px] text-[var(--text-muted)]">存在状态</div>
              <div className="mt-0.5 font-semibold text-[var(--accent)]">
                {status?.radarState === 2 ? '静止' : status?.radarState === 1 ? '运动' : '无人'}
              </div>
            </div>
            <div>
              <div className="text-[10px] text-[var(--text-muted)]">运动能量</div>
              <div className="mt-0.5 font-semibold">{status?.radarMoveEnergy ?? 0}</div>
            </div>
            <div>
              <div className="text-[10px] text-[var(--text-muted)]">静止能量</div>
              <div className="mt-0.5 font-semibold">{status?.radarStatEnergy ?? 0}</div>
            </div>
          </div>

          <div className="mt-4 grid gap-3 sm:grid-cols-2">
            <label className="text-xs">
              <span className="text-[var(--text-muted)]">最大检测距离 (0.7–10.0m)</span>
              <input
                type="number"
                step="0.1"
                min={0.7}
                max={10.0}
                value={maxDistM}
                onChange={(e) => setMaxDistM(Number(e.target.value))}
                className="studio-input mt-1 w-full font-mono text-xs"
              />
            </label>
            <label className="text-xs">
              <span className="text-[var(--text-muted)]">无人息屏延时 (秒)</span>
              <input
                type="number"
                min={15}
                max={3600}
                value={disappearSec}
                onChange={(e) => setDisappearSec(Number(e.target.value))}
                className="studio-input mt-1 w-full font-mono text-xs"
              />
            </label>
          </div>
          <div className="mt-3 flex flex-wrap gap-2">
            <button
              type="button"
              onClick={() => void applyRadarConfig()}
              disabled={radarBusy}
              className="studio-btn studio-btn-primary text-xs"
            >
              <RefreshCw className={`h-3.5 w-3.5 ${radarBusy ? 'animate-spin' : ''}`} />
              下发雷达参数并保存
            </button>
            <button
              type="button"
              onClick={() => void onPostApi('/api/radar/config', { autoGain: 1 }, '已触发雷达自动增益')}
              disabled={mode !== 'wifi'}
              className="studio-btn text-xs"
            >
              自动增益
            </button>
          </div>
          {mode !== 'wifi' && (
            <p className="mt-2 text-[11px] text-[var(--warn)]">
              提示：雷达底层调参通过 Wi-Fi /api/radar/config 下发，当前 USB 模式仅展示实时数据。
            </p>
          )}
        </section>

        <section className="studio-card p-5">
          <div className="mb-3 flex items-center justify-between">
            <div className="flex items-center gap-2">
              <SunMedium className="h-4 w-4 text-[var(--accent)]" />
              <h2 className="text-sm font-semibold">GL5528 光敏与自动亮度校准</h2>
            </div>
            <span className="font-mono text-[11px] text-[var(--text-muted)]">
              {status?.ldrLux ?? '--'} lux · {status?.ldrMv ?? '--'} mV · 当前 {status?.brightness ?? '--'}
            </span>
          </div>

          <label className="flex cursor-pointer items-center justify-between rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] px-3 py-2 text-xs">
            <span>启用自动亮度曲线</span>
            <input
              type="checkbox"
              checked={autoB}
              onChange={(e) => setAutoB(e.target.checked)}
              className="h-4 w-4 accent-[var(--accent)]"
            />
          </label>

          {autoB ? (
            <div className="mt-3 grid grid-cols-2 gap-3 text-xs">
              <label>
                <span className="text-[var(--text-muted)]">最低亮度 (0–500)</span>
                <input
                  type="number"
                  min={0}
                  max={500}
                  value={minB}
                  onChange={(e) => setMinB(Number(e.target.value))}
                  className="studio-input mt-1 w-full font-mono text-xs"
                />
              </label>
              <label>
                <span className="text-[var(--text-muted)]">最高亮度 (0–500)</span>
                <input
                  type="number"
                  min={0}
                  max={500}
                  value={maxB}
                  onChange={(e) => setMaxB(Number(e.target.value))}
                  className="studio-input mt-1 w-full font-mono text-xs"
                />
              </label>
            </div>
          ) : (
            <label className="mt-3 block text-xs">
              <span className="text-[var(--text-muted)]">手动亮度档位：{manualLvl} / 10</span>
              <input
                type="range"
                min={1}
                max={10}
                value={manualLvl}
                onChange={(e) => setManualLvl(Number(e.target.value))}
                className="mt-2 w-full accent-[var(--accent)]"
              />
            </label>
          )}
          <button
            type="button"
            onClick={() => void applyBrightness()}
            className="studio-btn studio-btn-primary mt-3 text-xs"
          >
            写入亮度设置
          </button>
        </section>
      </div>

      {/* Row 2: AHT20 + Buzzer */}
      <div className="grid gap-4 lg:grid-cols-2">
        <section className="studio-card p-5">
          <div className="mb-3 flex items-center justify-between">
            <div className="flex items-center gap-2">
              <Thermometer className="h-4 w-4 text-[var(--teal)]" />
              <h2 className="text-sm font-semibold">AHT20 温湿度与温偏补偿</h2>
            </div>
            <span className="font-mono text-[11px] text-[var(--text-muted)]">
              室内 {status?.temp?.toFixed(1) ?? '--'}°C / {status?.rh ?? '--'}% · SoC {status?.socTemp?.toFixed(1) ?? '--'}°C
            </span>
          </div>
          <label className="flex cursor-pointer items-center justify-between rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] px-3 py-2 text-xs">
            <span>自动 SoC 温漂补偿 (ahtAutoComp)</span>
            <input
              type="checkbox"
              checked={ahtAutoComp !== 0}
              onChange={(e) => setAhtAutoComp(e.target.checked ? 1 : 0)}
              className="h-4 w-4 accent-[var(--accent)]"
            />
          </label>
          <div className="mt-3 grid grid-cols-2 gap-3 text-xs">
            <label>
              <span className="text-[var(--text-muted)]">手动温度偏移 (-10..+10°C)</span>
              <input
                type="number"
                step="0.1"
                min={-10}
                max={10}
                value={ahtTempOff}
                onChange={(e) => setAhtTempOff(Number(e.target.value))}
                className="studio-input mt-1 w-full font-mono text-xs"
              />
            </label>
            <label>
              <span className="text-[var(--text-muted)]">手动湿度偏移 (-20..+20%)</span>
              <input
                type="number"
                min={-20}
                max={20}
                value={ahtRhOff}
                onChange={(e) => setAhtRhOff(Number(e.target.value))}
                className="studio-input mt-1 w-full font-mono text-xs"
              />
            </label>
          </div>
          <button
            type="button"
            onClick={() => void applyAhtTrim()}
            className="studio-btn studio-btn-primary mt-3 text-xs"
          >
            保存温湿补偿
          </button>
        </section>

        <section className="studio-card p-5">
          <div className="mb-3 flex items-center justify-between">
            <div className="flex items-center gap-2">
              <Volume2 className="h-4 w-4 text-[var(--accent)]" />
              <h2 className="text-sm font-semibold">蜂鸣器旋律试听台</h2>
            </div>
            <label className="flex cursor-pointer items-center gap-1.5 text-xs text-[var(--text-muted)]">
              <input
                type="checkbox"
                checked={Boolean(status?.dndMute)}
                onChange={(e) =>
                  void onPostApi('/api/settings', { dndMute: e.target.checked ? 1 : 0 }, e.target.checked ? '已开启静音勿扰' : '已关闭静音')
                }
                className="h-3.5 w-3.5 accent-[var(--accent)]"
              />
              全局静音
            </label>
          </div>
          <div className="grid grid-cols-2 gap-2 sm:grid-cols-3">
            {MELODIES.map((m) => (
              <button
                key={m.id}
                type="button"
                onClick={() => void playMelody(m.id, m.label)}
                className="studio-btn flex-col items-start gap-0.5 py-2 text-left"
              >
                <span className="text-xs font-semibold">{m.label}</span>
                <span className="font-mono text-[10px] text-[var(--text-muted)]">{m.desc}</span>
              </button>
            ))}
          </div>
        </section>
      </div>

      {/* Row 3: Custom High-Priority Popup + JSON Backup/Restore */}
      <div className="grid gap-4 lg:grid-cols-2">
        <section className="studio-card p-5">
          <div className="mb-3 flex items-center gap-2">
            <BellRing className="h-4 w-4 text-[var(--accent)]" />
            <h2 className="text-sm font-semibold">自定义高优弹窗测试台 (/api/notify)</h2>
          </div>
          <div className="space-y-2.5 text-xs">
            <input
              type="text"
              value={ntfTitle}
              onChange={(e) => setNtfTitle(e.target.value)}
              placeholder="弹窗标题"
              className="studio-input w-full text-xs"
            />
            <textarea
              rows={2}
              value={ntfBody}
              onChange={(e) => setNtfBody(e.target.value)}
              placeholder="弹窗正文"
              className="studio-input w-full text-xs"
            />
            <div className="grid grid-cols-2 gap-2">
              <select
                value={ntfPrio}
                onChange={(e) => setNtfPrio(Number(e.target.value))}
                className="studio-input text-xs"
              >
                <option value={0}>普通横幅 (priority=0)</option>
                <option value={1}>高优反白唤醒 (priority=1)</option>
              </select>
              <select
                value={ntfMelody}
                onChange={(e) => setNtfMelody(Number(e.target.value))}
                className="studio-input text-xs"
              >
                <option value={0}>旋律 0：消息提示</option>
                <option value={1}>旋律 1：AI 完成</option>
                <option value={2}>旋律 2：番茄胜利</option>
                <option value={3}>旋律 3：久坐提醒</option>
              </select>
            </div>
            <button type="button" onClick={() => void sendTestNotify()} className="studio-btn studio-btn-primary text-xs">
              <Send className="h-3.5 w-3.5" />
              发送弹窗到实机
            </button>
          </div>
        </section>

        <section className="studio-card p-5">
          <div className="mb-3 flex items-center gap-2">
            <Wrench className="h-4 w-4 text-[var(--teal)]" />
            <h2 className="text-sm font-semibold">一键配置 JSON 备份与恢复（已脱敏）</h2>
          </div>
          <p className="text-xs leading-relaxed text-[var(--text-muted)]">
            导出主题、主环顺序、摘要卡、城市、光敏/温补/雷达参数为 JSON；绝不包含 Wi-Fi 密码与和风 API Key。
          </p>
          <div className="mt-3 flex flex-wrap gap-2">
            <button type="button" onClick={handleExportBackup} className="studio-btn studio-btn-primary text-xs">
              <Download className="h-3.5 w-3.5" />
              导出配置备份 (.json)
            </button>
            <label className="studio-btn cursor-pointer text-xs">
              <Upload className="h-3.5 w-3.5" />
              导入恢复备份
              <input
                type="file"
                accept=".json,application/json"
                className="hidden"
                onChange={(e) => {
                  const f = e.target.files?.[0] ?? null;
                  void handlePickBackup(f);
                  e.target.value = '';
                }}
              />
            </label>
          </div>
          {importPreview && (
            <div className="mt-3 rounded-lg border border-[var(--accent)] bg-[var(--accent-soft)] p-3 text-xs">
              <div className="font-semibold">预览：{importPreview.fileName}</div>
              <ul className="mt-1.5 list-disc space-y-0.5 pl-4 text-[11px] text-[var(--text-muted)]">
                {importPreview.summary.map((line) => (
                  <li key={line}>{line}</li>
                ))}
              </ul>
              <div className="mt-2.5 flex gap-2">
                <button type="button" onClick={() => void confirmRestoreBackup()} className="studio-btn studio-btn-primary text-xs">
                  确认写入设备 NVS
                </button>
                <button type="button" onClick={() => setImportPreview(null)} className="studio-btn text-xs">
                  取消
                </button>
              </div>
            </div>
          )}
        </section>
      </div>

      {/* Row 4: Open API (/v1) Local Server */}
      <section className="studio-card p-5">
        <div className="mb-3 flex flex-wrap items-center justify-between gap-2">
          <div className="flex items-center gap-2">
            <Code2 className="h-4 w-4 text-[var(--accent)]" />
            <h2 className="text-sm font-semibold">开放接口（Open API `/v1`）二次开发引擎</h2>
          </div>
          {desktopMode ? (
            <span
              className={`rounded-full px-2.5 py-0.5 font-mono text-[11px] ${
                apiSt?.running
                  ? 'bg-[var(--accent-soft)] text-[var(--accent)]'
                  : 'bg-[var(--surface-alt)] text-[var(--text-muted)]'
              }`}
            >
              {apiSt?.running ? `● 监听 http://${apiSt.bindAddr}` : '○ 已停止'}
            </span>
          ) : (
            <span className="text-[11px] text-[var(--text-muted)]">仅原生桌面端 GP1247AI_Studio.exe 内置</span>
          )}
        </div>

        {desktopMode && apiSt && (
          <div className="space-y-3 text-xs">
            <div className="flex flex-wrap items-center gap-3">
              <label className="flex cursor-pointer items-center gap-2">
                <input
                  type="checkbox"
                  checked={apiSt.running}
                  onChange={(e) => void saveOpenApi({ enabled: e.target.checked })}
                  className="h-4 w-4 accent-[var(--accent)]"
                />
                <span>启用本地 HTTP 服务</span>
              </label>
              <label className="flex items-center gap-1.5">
                <span className="text-[var(--text-muted)]">端口</span>
                <input
                  type="number"
                  min={1024}
                  max={65535}
                  value={apiPortInput}
                  onChange={(e) => setApiPortInput(Number(e.target.value))}
                  className="studio-input w-24 font-mono text-xs"
                />
                <button type="button" onClick={() => void saveOpenApi({ port: apiPortInput })} className="studio-btn px-2 py-1 text-[11px]">
                  应用
                </button>
              </label>
              <label className="flex cursor-pointer items-center gap-1.5">
                <input
                  type="checkbox"
                  checked={apiSt.requireKey}
                  onChange={(e) => void saveOpenApi({ requireKey: e.target.checked })}
                  className="h-3.5 w-3.5 accent-[var(--accent)]"
                />
                <span>X-API-Key 鉴权</span>
              </label>
              <button type="button" onClick={genToken} className="studio-btn px-2.5 py-1 text-[11px]">
                <KeyRound className="h-3 w-3" />
                生成 Token
              </button>
              <span className="font-mono text-[10px] text-[var(--text-muted)]">
                当前路由：{apiSt.transportMode} ({wifiHost})
              </span>
            </div>

            {apiSt.requireKey && (
              <div className="flex items-center gap-2">
                <input
                  type="text"
                  value={apiKeyInput}
                  onChange={(e) => setApiKeyInput(e.target.value)}
                  className="studio-input flex-1 font-mono text-xs"
                  placeholder="API Key Token"
                />
                <button type="button" onClick={() => void saveOpenApi({ apiKey: apiKeyInput })} className="studio-btn text-xs">
                  保存 Token
                </button>
              </div>
            )}

            <div className="flex flex-wrap gap-2">
              <button type="button" onClick={() => copySnippet('curl')} className="studio-btn text-[11px]">
                <Copy className="h-3 w-3" /> 复制 curl 示例
              </button>
              <button type="button" onClick={() => copySnippet('python')} className="studio-btn text-[11px]">
                <Copy className="h-3 w-3" /> 复制 Python 示例
              </button>
              <button
                type="button"
                className="studio-btn text-[11px]"
                onClick={() => {
                  const W = 253;
                  const H = 63;
                  const px = new Uint8Array(W * H);
                  for (let y = 0; y < H; y++) {
                    for (let x = 0; x < W; x++) {
                      const band = Math.min(3, Math.floor((x * 4) / W));
                      const border = x === 0 || x === W - 1 || y === 0 || y === H - 1;
                      px[y * W + x] = border ? 3 : band;
                    }
                  }
                  let bin = '';
                  for (let i = 0; i < px.length; i++) bin += String.fromCharCode(px[i]);
                  const hdrs: Record<string, string> = { 'Content-Type': 'application/json' };
                  if (apiSt.requireKey && apiSt.apiKey) hdrs['X-API-Key'] = apiSt.apiKey;
                  void fetch(`http://127.0.0.1:${apiSt.port}/v1/canvas/frame`, {
                    method: 'POST',
                    headers: hdrs,
                    body: JSON.stringify({ pixels: btoa(bin) }),
                  })
                    .then((r) => (r.ok ? toast.success('已推送 4 阶灰度测试图（5秒无新帧自动归还）') : toast.error(`推送失败 HTTP ${r.status}`)))
                    .catch(() => toast.error('推送失败，请确认设备已连接'));
                }}
              >
                测试推 4 阶灰度图
              </button>
              <button
                type="button"
                className="studio-btn text-[11px]"
                onClick={() => {
                  const hdrs: Record<string, string> = { 'Content-Type': 'application/json' };
                  if (apiSt.requireKey && apiSt.apiKey) hdrs['X-API-Key'] = apiSt.apiKey;
                  void fetch(`http://127.0.0.1:${apiSt.port}/v1/canvas/release`, {
                    method: 'POST',
                    headers: hdrs,
                    body: '{}',
                  })
                    .then((r) => (r.ok ? toast.success('已释放外部画布，恢复时钟显示') : toast.error(`释放失败 HTTP ${r.status}`)))
                    .catch(() => toast.error('释放失败'));
                }}
              >
                释放画布
              </button>
              <span className="self-center font-mono text-[10px] text-[var(--text-muted)]">
                文档：studio/OPEN_API.md · 规范：/v1/openapi.json
              </span>
            </div>
            <div className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] px-2.5 py-2 font-mono text-[10px] text-[var(--text-muted)]">
              外部 4 阶画布：<code>POST /v1/canvas/frame</code>（4048B 原始 2-bit 或 JSON <code>{`{"pixels":"<15939B b64>"}`}</code>）·{' '}
              <code>POST /v1/canvas/release</code>（释放归还）· <code>GET /v1/input/events?since=0</code>（实机拨轮按键回传）
            </div>

            <div className="max-h-36 overflow-y-auto rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-2 font-mono text-[10px]">
              {apiSt.logs.length === 0 ? (
                <div className="py-2 text-center text-[var(--text-muted)]">暂无外部调用记录</div>
              ) : (
                apiSt.logs.map((l, i) => (
                  <div key={`${l.time}-${i}`} className="flex items-center justify-between gap-2 border-b border-[var(--border)]/40 py-0.5 last:border-0">
                    <span>
                      <span className="text-[var(--text-muted)]">[{l.time}]</span>{' '}
                      <span className="font-semibold text-[var(--accent)]">{l.method}</span> {l.path}
                    </span>
                    <span className={l.status < 400 ? 'text-[var(--ok)]' : 'text-[var(--danger)]'}>
                      {l.status} · {l.note}
                    </span>
                  </div>
                ))
              )}
            </div>
          </div>
        )}
      </section>
    </div>
  );
}
