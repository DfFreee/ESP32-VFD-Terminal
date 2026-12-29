import { useCallback, useEffect, useState } from 'react';
import { Copy, Database, Loader2, Play, RefreshCw, Save } from 'lucide-react';
import { toast } from 'sonner';
import { isTauri, tauriInvoke } from '../transport/tauriEnv';

interface CardPluginConfig {
  slot: number;
  kind: string;
  title: string;
  value: string;
  sub: string;
  param1: string;
  param2: string;
  param3: string;
  intervalSec: number;
  lastSync: string;
  lastOk: boolean;
  lastMsg: string;
}

interface CardRenderResult {
  slot: number;
  title: string;
  value: string;
  sub: string;
  ok: boolean;
  message: string;
  syncedAt: string;
}

const TEMPLATE_OPTIONS = [
  { id: 'manual', label: '手动固定 / Open API 外部推送' },
  { id: 'bilibili', label: 'B 站粉丝实时监控' },
  { id: 'github', label: 'GitHub 仓库 Star 监控' },
  { id: 'countdown', label: '倒数日 / 纪念日（离线计算）' },
  { id: 'json_url', label: '通用 JSON 接口抓取（电费/汇率万能）' },
  { id: 'pc_metric', label: '电脑实时指标钉选' },
];

const DEFAULT_CFG = (slot: number): CardPluginConfig => ({
  slot,
  kind: 'manual',
  title: '',
  value: '',
  sub: '',
  param1: '',
  param2: '',
  param3: '',
  intervalSec: 300,
  lastSync: '',
  lastOk: false,
  lastMsg: '',
});

interface CardPluginPanelProps {
  onPostApi: (path: string, params: Record<string, string | number | boolean>, label: string) => Promise<void>;
}

export function CardPluginPanel({ onPostApi }: CardPluginPanelProps) {
  const desktopMode = isTauri();
  const [plugins, setPlugins] = useState<CardPluginConfig[]>([0, 1, 2, 3].map(DEFAULT_CFG));
  const [busySlot, setBusySlot] = useState<number | null>(null);

  const loadAll = useCallback(async () => {
    if (!desktopMode) return;
    try {
      const list = await tauriInvoke<CardPluginConfig[]>('card_plugins_list');
      if (Array.isArray(list) && list.length === 4) setPlugins(list);
    } catch {
      // ignore
    }
  }, [desktopMode]);

  useEffect(() => {
    void loadAll();
  }, [loadAll]);

  // Background auto-refresh scheduler for non-manual card plugins
  useEffect(() => {
    if (!desktopMode) return;
    const id = window.setInterval(() => {
      for (const cfg of plugins) {
        if (cfg.kind === 'manual' || !cfg.param1.trim()) continue;
        // Light tick: run once per interval (min 60s)
        const sec = Math.max(60, cfg.intervalSec || 300);
        if (Math.floor(Date.now() / 1000) % sec < 30) {
          void tauriInvoke<CardRenderResult>('card_plugins_run', { config: cfg })
            .then(async (res) => {
              if (res.ok) {
                await onPostApi(
                  `/api/card/${res.slot}`,
                  { slot: res.slot, title: res.title, value: res.value, sub: res.sub },
                  `S${res.slot + 1} 插件已自动更新`,
                );
              }
            })
            .catch(() => {});
        }
      }
    }, 30000);
    return () => window.clearInterval(id);
  }, [desktopMode, plugins, onPostApi]);

  const patch = (slot: number, p: Partial<CardPluginConfig>) => {
    setPlugins((prev) => prev.map((it) => (it.slot === slot ? { ...it, ...p } : it)));
  };

  const saveOne = async (slot: number) => {
    const cfg = plugins[slot];
    if (!desktopMode) {
      toast.warning('数据源插件持久化仅在原生桌面端 GP1247AI_Studio.exe 中可用');
      return;
    }
    try {
      const next = await tauriInvoke<CardPluginConfig[]>('card_plugins_save', { config: cfg });
      setPlugins(next);
      toast.success(`S${slot + 1} 插件配置已保存`);
    } catch (err) {
      toast.error(err instanceof Error ? err.message : '保存失败');
    }
  };

  const runAndPush = async (slot: number) => {
    const cfg = plugins[slot];
    setBusySlot(slot);
    try {
      if (!desktopMode) {
        await onPostApi(
          `/api/card/${slot}`,
          { slot, title: cfg.title, value: cfg.value, sub: cfg.sub },
          `已推送 S${slot + 1}`,
        );
        return;
      }
      await tauriInvoke('card_plugins_save', { config: cfg });
      const res = await tauriInvoke<CardRenderResult>('card_plugins_run', { config: cfg });
      patch(slot, {
        title: res.title,
        value: res.value,
        sub: res.sub,
        lastSync: res.syncedAt,
        lastOk: res.ok,
        lastMsg: res.message,
      });
      if (!res.ok) {
        toast.error(`S${slot + 1} 拉取失败：${res.message}`);
        return;
      }
      await onPostApi(
        `/api/card/${slot}`,
        { slot, title: res.title, value: res.value, sub: res.sub },
        `S${slot + 1} 已拉取并推送到 VFD：${res.value}`,
      );
      if (cfg.kind === 'bilibili' && cfg.param1.trim()) {
        // Sync native firmware Bilibili UID too when possible
        await onPostApi('/api/bili', { enabled: 1, uid: cfg.param1.trim() }, '已同步板端原生 B站 UID').catch(() => {});
      }
    } catch (err) {
      toast.error(err instanceof Error ? err.message : '执行失败');
    } finally {
      setBusySlot(null);
    }
  };

  return (
    <section className="studio-card p-5 lg:col-span-2">
      <div className="mb-3 flex flex-wrap items-center justify-between gap-2">
        <div className="flex items-center gap-2">
          <Database className="h-4 w-4 text-[var(--accent)]" />
          <h2 className="text-sm font-semibold">摘要卡 6 大内置数据源模板（S1–S4 自动刷新）</h2>
        </div>
        {desktopMode && (
          <button type="button" onClick={() => void loadAll()} className="studio-btn cursor-pointer px-2 py-1 text-[11px]">
            <RefreshCw className="h-3 w-3" /> 重新加载
          </button>
        )}
      </div>

      <div className="grid grid-cols-1 gap-3 lg:grid-cols-2">
        {plugins.map((cfg) => (
          <div
            key={cfg.slot}
            className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-3.5 text-xs transition hover:border-[var(--accent)]/60"
          >
            <div className="mb-2 flex flex-wrap items-center gap-2">
              <span className="rounded bg-[var(--accent-soft)] px-1.5 py-0.5 font-mono text-[10px] font-semibold text-[var(--accent)]">
                S{cfg.slot + 1}
              </span>
              <select
                value={cfg.kind}
                onChange={(e) => patch(cfg.slot, { kind: e.target.value })}
                className="studio-input flex-1 text-xs"
              >
                {TEMPLATE_OPTIONS.map((o) => (
                  <option key={o.id} value={o.id}>
                    {o.label}
                  </option>
                ))}
              </select>
              <span className={`h-2 w-2 rounded-full ${cfg.lastOk ? 'bg-[var(--ok)]' : 'bg-[var(--text-muted)]/40'}`} title={cfg.lastMsg || '未同步'} />
            </div>

            {cfg.kind === 'manual' && (
              <div className="space-y-2">
                <div className="grid grid-cols-3 gap-1.5">
                  <input value={cfg.title} onChange={(e) => patch(cfg.slot, { title: e.target.value })} placeholder="标题" className="studio-input text-xs" />
                  <input value={cfg.value} onChange={(e) => patch(cfg.slot, { value: e.target.value })} placeholder="数值" className="studio-input font-mono text-xs" />
                  <input value={cfg.sub} onChange={(e) => patch(cfg.slot, { sub: e.target.value })} placeholder="副文案" className="studio-input text-xs" />
                </div>
                <div className="flex items-center justify-between rounded bg-[var(--surface)] px-2 py-1 font-mono text-[10px] text-[var(--text-muted)]">
                  <span>POST http://127.0.0.1:41740/v1/cards/{cfg.slot}</span>
                  <button
                    type="button"
                    onClick={() => {
                      void navigator.clipboard.writeText(
                        `curl -X POST http://127.0.0.1:41740/v1/cards/${cfg.slot} -H "Content-Type: application/json" -d '{"title":"示例","value":"42","sub":"OpenAPI"}'`,
                      );
                      toast.success(`已复制 S${cfg.slot + 1} Open API 推送命令`);
                    }}
                    className="cursor-pointer hover:text-[var(--accent)]"
                  >
                    <Copy className="h-3 w-3" />
                  </button>
                </div>
              </div>
            )}

            {cfg.kind === 'bilibili' && (
              <div className="grid grid-cols-2 gap-1.5">
                <input value={cfg.param1} onChange={(e) => patch(cfg.slot, { param1: e.target.value })} placeholder="B站 UID (如 12345678)" className="studio-input font-mono text-xs" />
                <input type="number" min={60} value={cfg.intervalSec} onChange={(e) => patch(cfg.slot, { intervalSec: Number(e.target.value) })} placeholder="间隔(秒)" className="studio-input font-mono text-xs" />
              </div>
            )}

            {cfg.kind === 'github' && (
              <div className="grid grid-cols-2 gap-1.5">
                <input value={cfg.param1} onChange={(e) => patch(cfg.slot, { param1: e.target.value })} placeholder="owner/repo (如 DfFreee/Snowflake)" className="studio-input font-mono text-xs" />
                <input type="number" min={60} value={cfg.intervalSec} onChange={(e) => patch(cfg.slot, { intervalSec: Number(e.target.value) })} placeholder="间隔(秒)" className="studio-input font-mono text-xs" />
              </div>
            )}

            {cfg.kind === 'countdown' && (
              <div className="grid grid-cols-2 gap-1.5">
                <input value={cfg.title} onChange={(e) => patch(cfg.slot, { title: e.target.value })} placeholder="事件名（如 考研/元旦）" className="studio-input text-xs" />
                <input type="date" value={cfg.param1} onChange={(e) => patch(cfg.slot, { param1: e.target.value })} className="studio-input font-mono text-xs" />
              </div>
            )}

            {cfg.kind === 'json_url' && (
              <div className="grid grid-cols-2 gap-1.5">
                <input value={cfg.title} onChange={(e) => patch(cfg.slot, { title: e.target.value })} placeholder="卡片标题（如 宿舍电费）" className="studio-input text-xs" />
                <input value={cfg.param2} onChange={(e) => patch(cfg.slot, { param2: e.target.value })} placeholder="JSON 路径（如 data.balance）" className="studio-input font-mono text-xs" />
                <input value={cfg.param1} onChange={(e) => patch(cfg.slot, { param1: e.target.value })} placeholder="https://... JSON 接口 URL" className="studio-input col-span-2 font-mono text-xs" />
                <input value={cfg.param3} onChange={(e) => patch(cfg.slot, { param3: e.target.value })} placeholder="副文案（如 元 / 自动同步）" className="studio-input text-xs" />
                <input type="number" min={60} value={cfg.intervalSec} onChange={(e) => patch(cfg.slot, { intervalSec: Number(e.target.value) })} placeholder="刷新秒数" className="studio-input font-mono text-xs" />
              </div>
            )}

            {cfg.kind === 'pc_metric' && (
              <div className="grid grid-cols-2 gap-1.5">
                <select value={cfg.param1 || 'gpu_temp'} onChange={(e) => patch(cfg.slot, { param1: e.target.value })} className="studio-input text-xs">
                  <option value="cpu_temp">CPU 温度 (需提权)</option>
                  <option value="gpu_temp">GPU 温度 (NVIDIA)</option>
                  <option value="disk_c">C 盘剩余空间</option>
                  <option value="disk_d">D 盘剩余空间</option>
                </select>
                <input type="number" min={30} value={cfg.intervalSec} onChange={(e) => patch(cfg.slot, { intervalSec: Number(e.target.value) })} placeholder="刷新秒数" className="studio-input font-mono text-xs" />
              </div>
            )}

            <div className="mt-2.5 flex flex-wrap items-center gap-1.5">
              <button
                type="button"
                disabled={busySlot === cfg.slot}
                onClick={() => void runAndPush(cfg.slot)}
                className="studio-btn studio-btn-primary cursor-pointer px-2.5 py-1 text-[11px]"
              >
                {busySlot === cfg.slot ? <Loader2 className="h-3 w-3 animate-spin" /> : <Play className="h-3 w-3" />}
                立即拉取并推送
              </button>
              <button type="button" onClick={() => void saveOne(cfg.slot)} className="studio-btn cursor-pointer px-2 py-1 text-[11px]">
                <Save className="h-3 w-3" /> 保存模板
              </button>
              <span className="ml-auto font-mono text-[10px] text-[var(--text-muted)]">
                {cfg.lastSync ? `${cfg.lastSync} · ${cfg.lastMsg}` : '尚未同步'}
              </span>
            </div>
          </div>
        ))}
      </div>
    </section>
  );
}
