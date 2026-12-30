import { useCallback, useState } from 'react';
import { HardDrive, Image as ImageIcon, Play, RefreshCw, Trash2 } from 'lucide-react';
import { toast } from 'sonner';
import type { ClipMetaItem, DeviceStatus, TransportMode } from '../transport/types';
import { vfdHttpRequest } from '../transport/vfdHttp';
import { fmtBytes } from '../lib/format';

interface DeviceClipLibraryProps {
  status: DeviceStatus | null;
  mode: TransportMode;
  wifiHost: string;
  refreshSignal?: number;
}

export function DeviceClipLibrary({ status, mode, wifiHost }: DeviceClipLibraryProps) {
  const wifiReady = mode === 'wifi' && Boolean(wifiHost.trim());
  const [localClips, setLocalClips] = useState<ClipMetaItem[] | null>(null);
  const [lfsFree, setLfsFree] = useState<number | null>(null);
  const [lfsTotal, setLfsTotal] = useState<number | null>(null);
  const [confirmDelPath, setConfirmDelPath] = useState<string | null>(null);
  const [libBusy, setLibBusy] = useState(false);

  const deviceClips: ClipMetaItem[] =
    localClips ??
    (status?.clipMeta
      ? status.clipMeta
      : (status?.clips ?? []).map((p) => ({ path: p, size: 0, v2: false })));
  const effFreeBytes = lfsFree ?? status?.lfsFreeBytes ?? null;
  const effTotalBytes = lfsTotal ?? status?.lfsTotalBytes ?? null;

  const vfdReq = useCallback(
    async (path: string, method: 'GET' | 'POST' = 'GET') => {
      const host = wifiHost.trim();
      if (!host || mode !== 'wifi') return null;
      return await vfdHttpRequest(host, path, { method });
    },
    [mode, wifiHost],
  );

  const refreshLibrary = useCallback(async () => {
    if (!wifiReady) return;
    setLibBusy(true);
    try {
      const r = await vfdReq('/api/status', 'GET');
      if (r && r.ok) {
        const j = JSON.parse(r.body) as DeviceStatus;
        if (j.clipMeta) setLocalClips(j.clipMeta);
        else if (j.clips) setLocalClips(j.clips.map((p) => ({ path: p, size: 0, v2: false })));
        if (typeof j.lfsFreeBytes === 'number') setLfsFree(j.lfsFreeBytes);
        if (typeof j.lfsTotalBytes === 'number') setLfsTotal(j.lfsTotalBytes);
      }
    } catch {
      // ignore transient network errors
    } finally {
      setLibBusy(false);
    }
  }, [wifiReady, vfdReq]);

  const playDeviceClip = async (clipPath: string, wallpaper = false) => {
    const q = new URLSearchParams({
      app: '4',
      clip: clipPath,
      wallpaper: wallpaper ? '1' : '0',
    }).toString();
    const r = await vfdReq(`/api/control?${q}`, 'POST');
    if (r?.ok) {
      toast.success(`${wallpaper ? '壁纸模式播放' : '正在播放'}：${clipPath.replace('/video/', '')}`);
    } else {
      toast.error('播放指令发送失败');
    }
  };

  const deleteDeviceClip = async (clipPath: string) => {
    if (confirmDelPath !== clipPath) {
      setConfirmDelPath(clipPath);
      return;
    }
    setConfirmDelPath(null);
    setLibBusy(true);
    try {
      const r = await vfdReq(`/api/video/delete?clip=${encodeURIComponent(clipPath)}`, 'POST');
      if (r?.ok) {
        const j = JSON.parse(r.body) as { lfsFreeBytes?: number; lfsTotalBytes?: number };
        if (typeof j.lfsFreeBytes === 'number') setLfsFree(j.lfsFreeBytes);
        if (typeof j.lfsTotalBytes === 'number') setLfsTotal(j.lfsTotalBytes);
        toast.success(`已删除：${clipPath.replace('/video/', '')}`);
        await refreshLibrary();
      } else {
        toast.error(`删除失败：${r?.body || '网络错误'}`);
      }
    } catch (err) {
      toast.error(`删除失败：${err instanceof Error ? err.message : String(err)}`);
    } finally {
      setLibBusy(false);
    }
  };

  return (
    <div className="space-y-2 rounded-xl border border-[var(--border)] bg-[var(--surface-alt)]/50 p-3">
      <div className="flex flex-wrap items-center justify-between gap-2">
        <div className="flex items-center gap-2">
          <HardDrive className="h-3.5 w-3.5 text-[var(--accent)]" />
          <span className="font-semibold">机内视频片库管理</span>
          {effFreeBytes !== null && (
            <span className="rounded-full bg-[var(--surface)] px-2 py-0.5 font-mono text-[10px] text-[var(--text-muted)]">
              剩余 {(effFreeBytes / (1024 * 1024)).toFixed(2)} MB
              {effTotalBytes ? ` / ${(effTotalBytes / (1024 * 1024)).toFixed(2)} MB` : ''}
            </span>
          )}
        </div>
        <button type="button" disabled={!wifiReady || libBusy} onClick={() => void refreshLibrary()} className="studio-btn px-2 py-1 text-[11px]">
          <RefreshCw className={`h-3 w-3 ${libBusy ? 'animate-spin' : ''}`} /> 刷新片库
        </button>
      </div>

      {!wifiReady ? (
        <div className="text-[11px] text-[var(--text-muted)]">切换到 Wi-Fi 模式连接设备后，可在此直接点播、切换壁纸或删除机内视频。</div>
      ) : deviceClips.length === 0 ? (
        <div className="text-[11px] text-[var(--text-muted)]">机内 LittleFS 暂无 `.vfdv` 视频，可在上方压缩并直传。</div>
      ) : (
        <div className="grid gap-1.5">
          {deviceClips.map((c) => {
            const name = c.path.replace('/video/', '');
            const confirming = confirmDelPath === c.path;
            return (
              <div
                key={c.path}
                className="flex flex-wrap items-center justify-between gap-2 rounded-lg border border-[var(--border)] bg-[var(--surface)] px-3 py-1.5"
              >
                <div className="flex min-w-0 items-center gap-2">
                  <span className={`rounded px-1.5 py-0.5 font-mono text-[10px] font-bold ${c.v2 ? 'bg-[var(--teal)]/20 text-[var(--teal)]' : 'bg-[var(--surface-alt)] text-[var(--text-muted)]'}`}>
                    {c.v2 ? '4G' : '1B'}
                  </span>
                  <span className="truncate font-mono text-xs">{name}</span>
                  {c.size > 0 && <span className="font-mono text-[10px] text-[var(--text-muted)]">{fmtBytes(c.size)}</span>}
                </div>
                <div className="flex items-center gap-1.5">
                  <button type="button" onClick={() => void playDeviceClip(c.path, false)} className="studio-btn px-2 py-0.5 text-[11px]">
                    <Play className="h-3 w-3" /> 播放
                  </button>
                  <button type="button" onClick={() => void playDeviceClip(c.path, true)} className="studio-btn px-2 py-0.5 text-[11px]">
                    <ImageIcon className="h-3 w-3" /> 壁纸
                  </button>
                  {confirming ? (
                    <>
                      <button type="button" onClick={() => void deleteDeviceClip(c.path)} className="rounded bg-[var(--danger)] px-2 py-0.5 text-[11px] font-semibold text-white">
                        确认删除
                      </button>
                      <button type="button" onClick={() => setConfirmDelPath(null)} className="studio-btn px-2 py-0.5 text-[11px]">
                        取消
                      </button>
                    </>
                  ) : (
                    <button
                      type="button"
                      onClick={() => setConfirmDelPath(c.path)}
                      className="studio-btn border-[var(--danger)]/40 px-2 py-0.5 text-[11px] text-[var(--danger)]"
                    >
                      <Trash2 className="h-3 w-3" /> 删除
                    </button>
                  )}
                </div>
              </div>
            );
          })}
        </div>
      )}
    </div>
  );
}
