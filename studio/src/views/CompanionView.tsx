import { useCallback, useEffect, useState } from 'react';
import { toast } from 'sonner';
import {
  AlertTriangle,
  Bell,
  ChevronDown,
  ChevronUp,
  Cpu,
  Disc3,
  Loader2,
  Monitor,
  Music2,
  Pause,
  Play,
  Radio,
  ShieldAlert,
  Square,
  Terminal,
} from 'lucide-react';
import type { DeviceStatus } from '../transport/types';
import { isTauri, tauriInvoke } from '../transport/tauriEnv';

interface CompanionViewProps {
  status: DeviceStatus | null;
  defaultHost?: string;
  onPostApi: (path: string, params: Record<string, string | number | boolean>, label: string) => Promise<void>;
}

interface LocalServiceState {
  running: boolean;
  pid: number | null;
  uptimeSec: number;
  lastLine: string;
  exitCode: number | string | null;
}

interface LocalCompanionStatus {
  engine: string;
  companionDir: string;
  bundled: boolean;
  missing: boolean;
  host: string;
  legacyTrayRunning: boolean;
  sensors: {
    fresh: boolean;
    lhmReal?: boolean;
    source: string;
    ageSec: number | null;
    cpuTemp?: number | null;
    fanRpm?: number | null;
  };
  services: Record<'pcmon' | 'audio' | 'lyrics' | 'notify', LocalServiceState>;
}

function fmtSec(sec?: number): string {
  const s = Math.max(0, Math.floor(sec ?? 0));
  const m = Math.floor(s / 60);
  const r = s % 60;
  return `${String(m).padStart(2, '0')}:${String(r).padStart(2, '0')}`;
}

export function CompanionView({ status, defaultHost = '192.168.137.63', onPostApi }: CompanionViewProps) {
  const [localSt, setLocalSt] = useState<LocalCompanionStatus | null>(null);
  const [localOnline, setLocalOnline] = useState(false);
  const [host, setHost] = useState(defaultHost.split(':')[0] || '192.168.137.63');
  const [busyKey, setBusyKey] = useState<string | null>(null);
  const [logOpen, setLogOpen] = useState(false);
  const [logSvc, setLogSvc] = useState<'pcmon' | 'audio' | 'lyrics' | 'notify'>('pcmon');
  const [logLines, setLogLines] = useState<string[]>([]);

  useEffect(() => {
    if (status?.ip && status.ip !== '192.168.4.1') {
      setHost(status.ip);
    } else if (defaultHost) {
      setHost(defaultHost.split(':')[0]);
    }
  }, [status?.ip, defaultHost]);

  const fetchLocalStatus = useCallback(async () => {
    try {
      if (isTauri()) {
        const data = await tauriInvoke<LocalCompanionStatus>('companion_status');
        setLocalSt(data);
        setLocalOnline(true);
        return;
      }
      const res = await fetch('/studio-companion/status', { cache: 'no-store' });
      if (!res.ok) throw new Error('offline');
      const data = (await res.json()) as LocalCompanionStatus;
      setLocalSt(data);
      setLocalOnline(true);
    } catch {
      setLocalOnline(false);
    }
  }, []);

  const fetchLogs = useCallback(async (svc: string) => {
    try {
      if (isTauri()) {
        const lines = await tauriInvoke<string[]>('companion_logs', { service: svc });
        if (Array.isArray(lines)) setLogLines(lines);
        return;
      }
      const res = await fetch(`/studio-companion/logs?service=${svc}`, { cache: 'no-store' });
      if (!res.ok) return;
      const data = (await res.json()) as { lines?: string[] };
      if (Array.isArray(data.lines)) setLogLines(data.lines);
    } catch {
      // ignore
    }
  }, []);

  useEffect(() => {
    void fetchLocalStatus();
    const id = window.setInterval(() => {
      if (document.visibilityState === 'visible') {
        void fetchLocalStatus();
        if (logOpen) void fetchLogs(logSvc);
      }
    }, 2000);
    return () => window.clearInterval(id);
  }, [fetchLocalStatus, fetchLogs, logOpen, logSvc]);

  useEffect(() => {
    if (logOpen) void fetchLogs(logSvc);
  }, [logOpen, logSvc, fetchLogs]);

  const callCompanion = async (
    endpoint: 'start' | 'stop' | 'elevate-sensors',
    body: Record<string, unknown>,
    okMsg: string,
    busyId: string,
  ) => {
    setBusyKey(busyId);
    try {
      if (isTauri()) {
        if (endpoint === 'elevate-sensors') {
          await tauriInvoke('companion_elevate_sensors');
        } else if (endpoint === 'start') {
          await tauriInvoke('companion_start', {
            service: typeof body.service === 'string' ? body.service : 'all',
            host: typeof body.host === 'string' ? body.host : null,
          });
        } else {
          await tauriInvoke('companion_stop', {
            service: typeof body.service === 'string' ? body.service : 'all',
          });
        }
      } else {
        const res = await fetch(`/studio-companion/${endpoint}`, {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify(body),
        });
        if (!res.ok) throw new Error(`HTTP ${res.status}`);
      }
      toast.success(okMsg);
      window.setTimeout(() => void fetchLocalStatus(), 350);
    } catch (err) {
      toast.error(err instanceof Error ? err.message : '内置伴侣调用失败');
    } finally {
      window.setTimeout(() => setBusyKey((c) => (c === busyId ? null : c)), 450);
    }
  };

  const handleLegacyToggle = async (key: string, title: string, running: boolean) => {
    setBusyKey(key);
    try {
      await onPostApi(
        '/api/service',
        { svc: key, action: running ? 'stop' : 'start' },
        running ? `已下发 ${title} 停止指令` : `已下发 ${title} 启动指令`,
      );
    } finally {
      window.setTimeout(() => setBusyKey((c) => (c === key ? null : c)), 450);
    }
  };

  const serviceDefs: Array<{
    key: 'pcmon' | 'audio' | 'lyrics' | 'notify';
    title: string;
    desc: string;
    icon: React.ReactNode;
    legacyOnline: boolean;
    legacyRun: boolean;
  }> = [
    {
      key: 'pcmon',
      title: 'PC 性能监测',
      desc: 'UDP 4210 · CPU / GPU / RAM / 网速实时推送',
      icon: <Monitor className="h-4 w-4 text-[var(--accent)]" />,
      legacyOnline: Boolean(status?.svcPcOn),
      legacyRun: Boolean(status?.svcPcRun),
    },
    {
      key: 'audio',
      title: '音频频谱 (WASAPI)',
      desc: 'UDP 4214 · 30FPS 实时系统内录频谱',
      icon: <Disc3 className="h-4 w-4 text-[var(--teal)]" />,
      legacyOnline: Boolean(status?.svcAudOn),
      legacyRun: Boolean(status?.svcAudRun),
    },
    {
      key: 'lyrics',
      title: 'SMTC 实时歌词',
      desc: '系统媒体信息 + 网易云/本地歌词滚动同步',
      icon: <Music2 className="h-4 w-4 text-[var(--accent)]" />,
      legacyOnline: Boolean(status?.svcAudOn),
      legacyRun: Boolean(status?.svcAudRun),
    },
    {
      key: 'notify',
      title: '系统通知桥接',
      desc: 'UDP 4213 · Windows 通知推送与 SW2 通知中心',
      icon: <Bell className="h-4 w-4 text-[var(--warn)]" />,
      legacyOnline: Boolean(status?.svcNtfOn),
      legacyRun: Boolean(status?.svcNtfRun),
    },
  ];

  const media = status?.media;
  const pct =
    media?.dur && media.dur > 0
      ? Math.min(100, Math.max(0, ((media.pos ?? 0) * 100) / media.dur))
      : 0;

  return (
    <div className="space-y-4">
      {/* All-in-One Integrated Companion Header */}
      <section className="studio-card p-5 space-y-3">
        <div className="flex flex-wrap items-center justify-between gap-3">
          <div>
            <div className="flex items-center gap-2">
              <span className="inline-flex items-center gap-1.5 rounded-full bg-[var(--teal-soft)] px-2.5 py-0.5 text-[11px] font-semibold text-[var(--teal)]">
                <span className={`h-1.5 w-1.5 rounded-full ${localOnline ? 'bg-[var(--ok)]' : 'bg-[var(--warn)]'}`} />
                {localOnline ? '内置伴侣引擎已集成' : '未检测到本地 Studio 守护'}
              </span>
              {localSt?.bundled && (
                <span className="rounded bg-[var(--surface-alt)] px-2 py-0.5 font-mono text-[10px] text-[var(--text-muted)]">
                  Portable 内嵌版
                </span>
              )}
            </div>
            <p className="mt-1.5 text-xs text-[var(--text-muted)]">
              无需再单独运行外部托盘！由 Studio 本地服务直接托管 4 路后台进程（关闭 Studio 自动清理零僵尸残留）。
            </p>
          </div>

          <div className="flex flex-wrap items-center gap-2">
            <input
              type="text"
              value={host}
              onChange={(e) => setHost(e.target.value)}
              placeholder="推送目标 IP"
              className="studio-input w-36 font-mono text-xs"
            />
            <button
              type="button"
              disabled={!localOnline || busyKey === 'all-start'}
              className="studio-btn studio-btn-primary text-xs"
              onClick={() => void callCompanion('start', { service: 'all', host }, `已一键启动全部伴侣服务 -> ${host}`, 'all-start')}
            >
              {busyKey === 'all-start' ? <Loader2 className="h-3.5 w-3.5 animate-spin" /> : <Play className="h-3.5 w-3.5 fill-current" />}
              一键全部启动
            </button>
            <button
              type="button"
              disabled={!localOnline || busyKey === 'all-stop'}
              className="studio-btn text-xs"
              onClick={() => void callCompanion('stop', { service: 'all' }, '已停止全部内置伴侣服务', 'all-stop')}
            >
              <Square className="h-3.5 w-3.5" /> 全部停止
            </button>
          </div>
        </div>

        {/* Sensor probe status + explicit UAC elevation & autostart task buttons (#EXE-03 [修-11]) */}
        <div className="flex flex-wrap items-center justify-between gap-2 rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] px-3.5 py-2.5 text-xs">
          <div className="flex items-center gap-2">
            <Cpu className="h-4 w-4 text-[var(--accent)]" />
            <span className="font-medium">硬件传感器源：</span>
            <span className={localSt?.sensors.lhmReal ? 'font-semibold text-[var(--teal)]' : 'font-medium text-[var(--warn)]'}>
              {localSt?.sensors.source || '待检测'}
            </span>
            {typeof localSt?.sensors.ageSec === 'number' && (
              <span className="font-mono text-[10px] text-[var(--text-muted)]">
                (sensors.json {localSt.sensors.ageSec}s 前)
              </span>
            )}
          </div>
          {localOnline && !localSt?.sensors.lhmReal && (
            <div className="flex flex-wrap items-center gap-1.5">
              <button
                type="button"
                className="studio-btn cursor-pointer px-2.5 py-1 text-[11px] transition hover:border-[var(--accent)]"
                onClick={() =>
                  void callCompanion(
                    'elevate-sensors',
                    {},
                    '已先终止旧进程并弹出 UAC 提权启动 vfd_sensors.exe（解锁真实 CPU 温度/主板风扇）',
                    'elevate',
                  )
                }
              >
                <ShieldAlert className="h-3.5 w-3.5 text-[var(--warn)]" /> 管理员提权解锁 CPU 真温度 &amp; 主板风扇
              </button>
              {isTauri() && (
                <button
                  type="button"
                  className="studio-btn cursor-pointer px-2.5 py-1 text-[11px] transition hover:border-[var(--accent)]"
                  onClick={() => {
                    void tauriInvoke('companion_register_sensors_task')
                      .then(() => toast.success('已请求注册开机免 UAC 传感器任务 GP1247AI_VFD_Sensors'))
                      .catch((e) => toast.error(e instanceof Error ? e.message : String(e)));
                  }}
                >
                  注册开机免 UAC 传感器任务
                </button>
              )}
            </div>
          )}
        </div>

        {/* Legacy external tray conflict banner */}
        {localSt?.legacyTrayRunning && (
          <div className="flex items-center gap-2 rounded-lg border border-[var(--warn)]/50 bg-[var(--warn)]/10 px-3.5 py-2 text-xs text-[var(--warn)]">
            <AlertTriangle className="h-4 w-4 shrink-0" />
            <span>
              检测到旧版外部 <strong className="font-mono">VFD_Companion_Tray.exe</strong> 仍在运行。建议手动退出旧托盘后再使用内置引擎，避免重复推包抢占端口。
            </span>
          </div>
        )}
      </section>

      {/* 4 Service Cards */}
      <section className="grid gap-4 md:grid-cols-2">
        {serviceDefs.map((svc) => {
          const ls = localSt?.services?.[svc.key];
          const running = localOnline ? Boolean(ls?.running) : svc.legacyRun;
          const isBusy = busyKey === svc.key;
          return (
            <div key={svc.key} className="studio-card flex flex-col justify-between p-5">
              <div>
                <div className="flex items-center justify-between gap-2">
                  <div className="flex items-center gap-2">
                    {svc.icon}
                    <h3 className="text-sm font-semibold">{svc.title}</h3>
                  </div>
                  <span
                    className={`inline-flex items-center gap-1.5 rounded-full px-2 py-0.5 text-[11px] font-medium ${
                      running
                        ? 'bg-[var(--teal-soft)] text-[var(--teal)]'
                        : localOnline
                          ? 'bg-[var(--accent-soft)] text-[var(--accent)]'
                          : 'bg-[var(--surface-alt)] text-[var(--text-muted)]'
                    }`}
                  >
                    <span
                      className={`h-1.5 w-1.5 rounded-full ${
                        running ? 'bg-[var(--ok)]' : localOnline ? 'bg-[var(--warn)]' : 'bg-[var(--text-muted)]'
                      }`}
                    />
                    {running ? '运行中' : localOnline ? '待机就绪' : svc.legacyOnline ? '外部托盘在线' : '未运行'}
                  </span>
                </div>
                <p className="mt-2 text-xs text-[var(--text-muted)]">{svc.desc}</p>
                {localOnline && ls && (
                  <div className="mt-2.5 flex flex-wrap items-center gap-3 font-mono text-[11px] text-[var(--text-muted)]">
                    <span>PID: <strong className="text-[var(--text)]">{ls.pid ?? '--'}</strong></span>
                    <span>运行: <strong className="text-[var(--text)]">{running ? fmtSec(ls.uptimeSec) : '--'}</strong></span>
                  </div>
                )}
                {localOnline && ls?.lastLine && (
                  <div className="mt-2 truncate rounded border border-[var(--border)] bg-[var(--surface-alt)] px-2.5 py-1 font-mono text-[10px] text-[var(--text-muted)]">
                    {ls.lastLine}
                  </div>
                )}
              </div>

              <div className="mt-4 flex items-center gap-2">
                {running ? (
                  <button
                    type="button"
                    disabled={isBusy}
                    className="studio-btn flex-1 border-[var(--danger)]/50 bg-[var(--danger)]/10 text-xs font-semibold text-[var(--danger)] hover:border-[var(--danger)] hover:bg-[var(--danger)]/18"
                    onClick={() =>
                      localOnline
                        ? void callCompanion('stop', { service: svc.key }, `已停止 ${svc.title}`, svc.key)
                        : void handleLegacyToggle(svc.key === 'lyrics' ? 'audio' : svc.key, svc.title, true)
                    }
                  >
                    {isBusy ? <Loader2 className="h-3.5 w-3.5 animate-spin" /> : <Square className="h-3.5 w-3.5 fill-current" />}
                    停止服务
                  </button>
                ) : (
                  <button
                    type="button"
                    disabled={isBusy || (!localOnline && !svc.legacyOnline)}
                    className="studio-btn studio-btn-primary flex-1 text-xs"
                    onClick={() =>
                      localOnline
                        ? void callCompanion('start', { service: svc.key, host }, `已启动 ${svc.title} -> ${host}`, svc.key)
                        : void handleLegacyToggle(svc.key === 'lyrics' ? 'audio' : svc.key, svc.title, false)
                    }
                  >
                    {isBusy ? <Loader2 className="h-3.5 w-3.5 animate-spin" /> : <Play className="h-3.5 w-3.5 fill-current" />}
                    启动服务
                  </button>
                )}
                {localOnline && (
                  <button
                    type="button"
                    className="studio-btn px-2.5 text-xs"
                    onClick={() => {
                      setLogSvc(svc.key);
                      setLogOpen(true);
                    }}
                  >
                    <Terminal className="h-3.5 w-3.5" />
                  </button>
                )}
              </div>
            </div>
          );
        })}
      </section>

      {/* Collapsible Live Log Drawer */}
      {localOnline && (
        <section className="studio-card overflow-hidden">
          <button
            type="button"
            onClick={() => setLogOpen((o) => !o)}
            className="flex w-full items-center justify-between px-5 py-3 text-left text-xs font-semibold hover:bg-[var(--surface-alt)]"
          >
            <span className="flex items-center gap-2">
              <Terminal className="h-4 w-4 text-[var(--accent)]" />
              实时子服务日志（最近 60 行）
            </span>
            {logOpen ? <ChevronUp className="h-4 w-4" /> : <ChevronDown className="h-4 w-4" />}
          </button>
          {logOpen && (
            <div className="border-t border-[var(--border)] p-4">
              <div className="mb-2 flex flex-wrap gap-1.5">
                {serviceDefs.map((s) => (
                  <button
                    key={s.key}
                    type="button"
                    onClick={() => setLogSvc(s.key)}
                    className={`studio-btn px-2.5 py-1 text-[11px] ${logSvc === s.key ? 'studio-btn-primary' : ''}`}
                  >
                    {s.title}
                  </button>
                ))}
              </div>
              <pre className="max-h-56 overflow-y-auto rounded-lg border border-[#1d3b38] bg-[#051616] p-3 font-mono text-[11px] leading-relaxed text-[#62FFDE]">
                {logLines.length > 0 ? logLines.join('\n') : '暂无日志输出，启动对应服务后将自动刷新…'}
              </pre>
            </div>
          )}
        </section>
      )}

      {/* Media Now Playing Card */}
      <section className="studio-card p-5">
        <div className="mb-3 flex items-center justify-between">
          <div className="flex items-center gap-2">
            <Radio className="h-4 w-4 text-[var(--accent)]" />
            <h3 className="text-sm font-semibold">正在播放（SMTC 媒体快照）</h3>
          </div>
          <span className="inline-flex items-center gap-1 rounded bg-[var(--surface-alt)] px-2 py-0.5 text-[11px] text-[var(--text-muted)]">
            {media?.playing ? <Play className="h-3 w-3 text-[var(--ok)]" /> : <Pause className="h-3 w-3" />}
            {media?.valid ? (media.playing ? '播放中' : '已暂停') : '无活动媒体会话'}
          </span>
        </div>

        <div className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-4">
          <div className="flex flex-wrap items-baseline justify-between gap-2">
            <div>
              <div className="text-base font-semibold">
                {media?.valid && media.title ? media.title : '暂无正在播放的曲目'}
              </div>
              <div className="mt-0.5 text-xs text-[var(--text-muted)]">
                {media?.valid && media.artist ? media.artist : '在 PC 端打开播放器并启用 SMTC 实时歌词服务后自动同步'}
              </div>
            </div>
            <div className="font-mono text-xs text-[var(--text-muted)]">
              {fmtSec(media?.pos)} / {fmtSec(media?.dur)}
            </div>
          </div>
          <div className="mt-3 h-1.5 w-full overflow-hidden rounded-full bg-[var(--border)]">
            <div
              className="h-full rounded-full bg-[var(--accent)] transition-all duration-300"
              style={{ width: `${pct}%` }}
            />
          </div>
        </div>
      </section>
    </div>
  );
}
