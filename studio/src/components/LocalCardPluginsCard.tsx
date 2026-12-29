import { useCallback, useEffect, useRef, useState } from 'react';
import { FolderOpen, Play, Plug, RefreshCw } from 'lucide-react';
import { toast } from 'sonner';
import { isTauri, tauriInvoke } from '../transport/tauriEnv';

interface PluginTemplateFields {
  title: string;
  badge: string;
  value: string;
  sub: string;
}

interface LocalCardPluginManifest {
  id: string;
  name: string;
  description: string;
  type: 'http_json' | 'script' | string;
  enabled: boolean;
  slot: number;
  intervalSec: number;
}

interface LocalCardPluginView {
  manifest: LocalCardPluginManifest;
  fileName: string;
  lastRunAt: string;
  lastOk: boolean;
  lastMsg: string;
  preview?: PluginTemplateFields | null;
}

interface LocalCardPluginsCardProps {
  onPostApi: (path: string, params: Record<string, string | number | boolean>, label: string) => Promise<void>;
}

export function LocalCardPluginsCard({ onPostApi }: LocalCardPluginsCardProps) {
  const [plugins, setPlugins] = useState<LocalCardPluginView[]>([]);
  const [busyId, setBusyId] = useState<string | null>(null);
  const pluginsRef = useRef<LocalCardPluginView[]>([]);
  const onPostApiRef = useRef(onPostApi);
  const lastRunMapRef = useRef<Map<string, number>>(new Map());
  const desktop = isTauri();

  useEffect(() => {
    pluginsRef.current = plugins;
  }, [plugins]);

  useEffect(() => {
    onPostApiRef.current = onPostApi;
  }, [onPostApi]);

  const reload = useCallback(async () => {
    if (!desktop) return;
    try {
      const list = await tauriInvoke<LocalCardPluginView[]>('list_card_plugins');
      setPlugins(list);
    } catch {
      /* silent */
    }
  }, [desktop]);

  useEffect(() => {
    void reload();
  }, [reload]);

  const pushCard = useCallback(
    async (slot: number, f: PluginTemplateFields, name: string) => {
      await onPostApi(
        `/api/card/${slot}`,
        { slot, title: f.title, value: f.value, sub: f.sub },
        `已推送插件「${name}」到 S${slot + 1}`,
      );
    },
    [onPostApi],
  );

  // Silent periodic runner for enabled local plugins (refs prevent resetting cooldown on every poll)
  useEffect(() => {
    if (!desktop) return;
    const iv = window.setInterval(() => {
      const now = Date.now();
      for (const p of pluginsRef.current) {
        if (!p.manifest.enabled) continue;
        const intervalMs = Math.max(10, p.manifest.intervalSec || 300) * 1000;
        const prev = lastRunMapRef.current.get(p.manifest.id) ?? 0;
        if (now - prev < intervalMs) continue;
        lastRunMapRef.current.set(p.manifest.id, now);
        void tauriInvoke<LocalCardPluginView>('run_card_plugin_now', { id: p.manifest.id })
          .then((res) => {
            setPlugins((cur) => cur.map((x) => (x.manifest.id === res.manifest.id ? res : x)));
            if (res.lastOk && res.preview) {
              void onPostApiRef.current(
                `/api/card/${res.manifest.slot}`,
                {
                  slot: res.manifest.slot,
                  title: res.preview.title,
                  value: res.preview.value,
                  sub: res.preview.sub,
                },
                `插件「${res.manifest.name}」已自动更新`,
              );
            }
          })
          .catch(() => undefined);
      }
    }, 5000);
    return () => window.clearInterval(iv);
  }, [desktop]);

  const handleToggle = async (id: string, next: boolean) => {
    try {
      const list = await tauriInvoke<LocalCardPluginView[]>('set_card_plugin_enabled', { id, enabled: next });
      setPlugins(list);
      toast.success(next ? '已启用本地插件（按间隔自动同步）' : '已停用本地插件');
    } catch (e) {
      toast.error(e instanceof Error ? e.message : '切换失败');
    }
  };

  const handleSlot = async (id: string, slot: number) => {
    try {
      const list = await tauriInvoke<LocalCardPluginView[]>('set_card_plugin_slot', { id, slot });
      setPlugins(list);
    } catch (e) {
      toast.error(e instanceof Error ? e.message : '修改槽位失败');
    }
  };

  const handleRunNow = async (p: LocalCardPluginView) => {
    setBusyId(p.manifest.id);
    try {
      const res = await tauriInvoke<LocalCardPluginView>('run_card_plugin_now', { id: p.manifest.id });
      setPlugins((cur) => cur.map((x) => (x.manifest.id === res.manifest.id ? res : x)));
      if (res.lastOk && res.preview) {
        await pushCard(res.manifest.slot, res.preview, res.manifest.name);
      } else {
        toast.error(res.lastMsg || '插件执行失败');
      }
    } catch (e) {
      toast.error(e instanceof Error ? e.message : '插件执行失败');
    } finally {
      setBusyId(null);
    }
  };

  const handleOpenDir = async () => {
    try {
      await tauriInvoke<string>('open_card_plugins_dir');
    } catch (e) {
      toast.error(e instanceof Error ? e.message : '打开目录失败');
    }
  };

  return (
    <section className="studio-card space-y-3 p-4">
      <div className="flex flex-wrap items-center justify-between gap-2">
        <div className="flex items-center gap-2">
          <Plug className="h-4 w-4 text-[var(--accent)]" />
          <h3 className="text-sm font-semibold">
            本地卡片插件（<code className="font-mono text-xs">plugins/cards/</code>）
          </h3>
        </div>
        {desktop && (
          <div className="flex items-center gap-1.5">
            <button type="button" onClick={() => void reload()} className="studio-btn px-2 py-1 text-[11px]">
              <RefreshCw className="h-3 w-3" /> 重新扫描
            </button>
            <button type="button" onClick={() => void handleOpenDir()} className="studio-btn px-2 py-1 text-[11px]">
              <FolderOpen className="h-3 w-3" /> 打开插件目录
            </button>
          </div>
        )}
      </div>

      {!desktop ? (
        <div className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] px-3 py-2 text-xs text-[var(--text-muted)]">
          本地卡片插件热扫描与脚本沙盒仅支持桌面版 GP1247AI Studio。
        </div>
      ) : plugins.length === 0 ? (
        <div className="rounded-lg border border-dashed border-[var(--border)] px-3 py-4 text-center text-xs text-[var(--text-muted)]">
          未在 <code className="font-mono">plugins/cards/</code> 找到插件清单（*.json）。
        </div>
      ) : (
        <div className="space-y-2">
          {plugins.map((p) => {
            const m = p.manifest;
            const isHttp = m.type === 'http_json';
            return (
              <div
                key={m.id}
                className="flex flex-col gap-2 rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-2.5 text-xs"
              >
                <div className="flex flex-wrap items-center justify-between gap-2">
                  <div className="flex min-w-0 items-center gap-2">
                    <span className="rounded bg-[var(--accent)]/15 px-1.5 py-0.5 font-mono text-[10px] font-semibold text-[var(--accent)]">
                      {isHttp ? 'HTTP' : 'SCRIPT'}
                    </span>
                    <span className="truncate font-medium">{m.name}</span>
                  </div>
                  <div className="flex items-center gap-2">
                    <select
                      className="studio-input py-0.5 pl-1.5 pr-5 font-mono text-[11px]"
                      value={m.slot}
                      onChange={(e) => void handleSlot(m.id, Number(e.target.value))}
                    >
                      <option value={0}>S1</option>
                      <option value={1}>S2</option>
                      <option value={2}>S3</option>
                      <option value={3}>S4</option>
                    </select>
                    <label className="flex cursor-pointer items-center gap-1 text-[11px]">
                      <input
                        type="checkbox"
                        checked={m.enabled}
                        onChange={(e) => void handleToggle(m.id, e.target.checked)}
                        className="h-3.5 w-3.5 accent-[var(--accent)]"
                      />
                      <span>{m.enabled ? '已启用' : '停用'}</span>
                    </label>
                    <button
                      type="button"
                      disabled={busyId === m.id}
                      onClick={() => void handleRunNow(p)}
                      className="studio-btn px-2 py-0.5 text-[11px]"
                    >
                      <Play className="h-3 w-3" />
                      {busyId === m.id ? '执行中…' : '立即试推'}
                    </button>
                  </div>
                </div>
                <div className="flex flex-wrap items-center justify-between gap-2 text-[10px] text-[var(--text-muted)]">
                  <span className="truncate">{m.description || p.fileName}</span>
                  <span className={p.lastRunAt ? (p.lastOk ? 'text-[var(--ok)]' : 'text-[var(--danger)]') : ''}>
                    {p.lastRunAt
                      ? `${p.lastRunAt} · ${p.lastOk ? (p.preview ? `${p.preview.title}: ${p.preview.value}` : 'OK') : p.lastMsg}`
                      : `周期 ${m.intervalSec}s · ${p.fileName}`}
                  </span>
                </div>
              </div>
            );
          })}
        </div>
      )}
    </section>
  );
}
