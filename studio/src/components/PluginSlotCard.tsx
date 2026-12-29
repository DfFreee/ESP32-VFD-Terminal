import { useCallback, useEffect, useState } from 'react';
import { Gamepad2, LifeBuoy, Play, RefreshCw, Trash2, UploadCloud, Usb } from 'lucide-react';
import { toast } from 'sonner';
import { isTauri, tauriInvoke } from '../transport/tauriEnv';

interface LocalPluginBinInfo {
  name: string;
  path: string;
  sizeBytes: number;
  sha16: string;
  projectName: string;
  version: string;
  valid: boolean;
}

interface SlotInfo {
  found: boolean;
  installed: boolean;
  offset: string;
  maxBytes: number;
  name: string;
  version: string;
  compileDate: string;
}

interface PluginSlotCardProps {
  selPort: string;
  wifiHost?: string;
  onUploadFile: (
    path: string,
    file: File,
    fieldName: string,
    onProgress: (pct: number) => void,
  ) => Promise<string>;
}

function fmtKb(bytes: number): string {
  if (bytes >= 1024 * 1024) return `${(bytes / (1024 * 1024)).toFixed(2)} MB`;
  return `${(bytes / 1024).toFixed(1)} KB`;
}

export function PluginSlotCard({ selPort, wifiHost, onUploadFile }: PluginSlotCardProps) {
  const desktop = isTauri();
  const [localBins, setLocalBins] = useState<LocalPluginBinInfo[]>([]);
  const [selectedPath, setSelectedPath] = useState('');
  const [customFile, setCustomFile] = useState<File | null>(null);
  const [slotInfo, setSlotInfo] = useState<SlotInfo | null>(null);
  const [busy, setBusy] = useState(false);

  const loadLocal = useCallback(async () => {
    if (!desktop) return;
    try {
      const list = await tauriInvoke<LocalPluginBinInfo[]>('plugin_list_local_bins');
      setLocalBins(list);
      setSelectedPath((prev) => prev || (list.length > 0 ? list[0].path : ''));
    } catch {
      /* silent */
    }
  }, [desktop]);

  const vfdReq = useCallback(
    async (path: string, method: 'GET' | 'POST' = 'GET'): Promise<{ ok: boolean; status: number; body: string } | null> => {
      const host = (wifiHost || '').trim();
      if (!host) return null;
      if (desktop) {
        return await tauriInvoke<{ ok: boolean; status: number; body: string }>('vfd_http_request', {
          target: host,
          path,
          method,
        });
      }
      const resp = await fetch(`/vfd-api${path}`, {
        method,
        headers: { 'X-Vfd-Target': host },
        cache: 'no-store',
      });
      return { ok: resp.ok, status: resp.status, body: await resp.text() };
    },
    [desktop, wifiHost],
  );

  const refreshSlot = useCallback(async () => {
    try {
      const res = await vfdReq('/api/plugin-slot', 'GET');
      if (res && res.ok) {
        const j = JSON.parse(res.body) as SlotInfo;
        setSlotInfo(j);
      }
    } catch {
      /* silent if USB-only or offline */
    }
  }, [vfdReq]);

  useEffect(() => {
    void loadLocal();
    void refreshSlot();
  }, [loadLocal, refreshSlot]);

  const handleInstallUsb = async () => {
    if (!desktop) {
      toast.error('USB 插件刷写仅支持桌面版 Studio');
      return;
    }
    if (!selPort) {
      toast.error('请先在上方选择 ESP32-S3 串口（如 COM10）');
      return;
    }
    if (!selectedPath) {
      toast.error('请先选择一个本地插件 .bin');
      return;
    }
    setBusy(true);
    try {
      await tauriInvoke('plugin_flash_ota1_usb', { port: selPort, path: selectedPath });
      toast.success('已启动 USB 写入 ota_1 (0x410000)，请关注上方进度条');
    } catch (e) {
      toast.error(e instanceof Error ? e.message : 'USB 写入失败');
    } finally {
      setBusy(false);
    }
  };

  const handleInstallWifi = async () => {
    if (!customFile) {
      toast.info('无线上传请先点击「选择自定义 .bin」，或直接用 USB 一键写入本地示范插件');
      return;
    }
    setBusy(true);
    try {
      await onUploadFile('/api/plugin-slot/upload', customFile, 'file', () => {});
      toast.success('插件已无线写入 ota_1（未改引导区，断电零变砖）');
      await refreshSlot();
    } catch (e) {
      toast.error(e instanceof Error ? e.message : '无线上传失败');
    } finally {
      setBusy(false);
    }
  };

  const handleLaunch = async () => {
    const host = (wifiHost || '').trim();
    if (!host) {
      toast.error('请先连接设备 Wi-Fi（或拔线在设备菜单「扩展模块 → 启动插件槽」离线启动）');
      return;
    }
    setBusy(true);
    try {
      const r = await vfdReq('/api/plugin-slot/launch', 'POST');
      if (!r || !r.ok) throw new Error(`HTTP ${r?.status ?? 'ERR'}`);
      toast.success('正在启动 ota_1 独立插件（长按侧键或重启自动回主固件）');
    } catch (e) {
      toast.error(e instanceof Error ? e.message : '启动插件失败');
    } finally {
      setBusy(false);
    }
  };

  const handleErase = async () => {
    const host = (wifiHost || '').trim();
    if (!host) {
      toast.error('请先连接设备 Wi-Fi');
      return;
    }
    setBusy(true);
    try {
      const r = await vfdReq('/api/plugin-slot/erase', 'POST');
      if (!r || !r.ok) throw new Error(`HTTP ${r?.status ?? 'ERR'}`);
      toast.success('已安全清空卸载 ota_1 插件槽');
      await refreshSlot();
    } catch (e) {
      toast.error(e instanceof Error ? e.message : '卸载失败');
    } finally {
      setBusy(false);
    }
  };

  const handleRecover = async () => {
    if (!desktop || !selPort) {
      toast.error('请先选择 ESP32-S3 串口（如 COM10）');
      return;
    }
    setBusy(true);
    try {
      await tauriInvoke('plugin_recover_boot_app0', { port: selPort });
      toast.success('已启动 1 秒救砖（仅写 8KB 0xE000 boot_app0.bin）');
    } catch (e) {
      toast.error(e instanceof Error ? e.message : '救砖失败');
    } finally {
      setBusy(false);
    }
  };

  return (
    <section className="studio-card space-y-3 p-5">
      <div className="flex flex-wrap items-center justify-between gap-3">
        <div className="flex items-center gap-3">
          <div className="flex h-10 w-10 items-center justify-center rounded-lg border border-[var(--border-strong)] bg-[var(--surface-alt)] text-[var(--accent)]">
            <Gamepad2 className="h-5 w-5" />
          </div>
          <div>
            <div className="flex items-center gap-2">
              <h3 className="text-sm font-semibold">离线独立插件槽（ota_1 · 4MB）</h3>
              <span className="rounded-full border border-[var(--border)] bg-[var(--surface-alt)] px-2 py-0.5 font-mono text-[10px] text-[var(--accent)]">
                0x410000
              </span>
            </div>
            <p className="mt-0.5 text-xs text-[var(--text-muted)]">
              {slotInfo?.installed
                ? `已安装：${slotInfo.name} ${slotInfo.version}（${slotInfo.compileDate || '已校验'}）`
                : '三道防砖保险：验签跳转 + 插件首行回锁 app0 + 8KB 引导救砖。'}
            </p>
          </div>
        </div>
        <button
          type="button"
          onClick={() => {
            void loadLocal();
            void refreshSlot();
          }}
          className="studio-btn px-2.5 py-1 text-[11px]"
        >
          <RefreshCw className="h-3 w-3" /> 刷新状态
        </button>
      </div>

      {desktop && (
        <div className="flex flex-wrap items-center gap-2 rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-2.5 text-xs">
          <span className="text-[var(--text-muted)]">本地插件包</span>
          <select
            className="studio-input min-w-[240px] flex-1 font-mono text-[11px]"
            value={selectedPath}
            onChange={(e) => setSelectedPath(e.target.value)}
          >
            {localBins.length === 0 ? (
              <option value="">plugins/ota_apps/ 暂无 .bin</option>
            ) : (
              localBins.map((b) => (
                <option key={b.path} value={b.path}>
                  {b.name} ({fmtKb(b.sizeBytes)}{b.projectName ? ` · ${b.projectName} ${b.version}` : ''})
                </option>
              ))
            )}
          </select>
          <label className="studio-btn cursor-pointer px-2.5 py-1 text-[11px]">
            选择自定义 .bin
            <input
              type="file"
              accept=".bin"
              className="hidden"
              onChange={(e) => {
                const f = e.target.files?.[0] ?? null;
                setCustomFile(f);
                if (f) toast.info(`已选择无线上传文件：${f.name}`);
              }}
            />
          </label>
        </div>
      )}

      <div className="flex flex-wrap items-center gap-2">
        <button type="button" disabled={busy} onClick={() => void handleInstallUsb()} className="studio-btn studio-btn-primary text-xs">
          <Usb className="h-3.5 w-3.5" /> 安装到插件槽 (USB)
        </button>
        <button type="button" disabled={busy || !customFile} onClick={() => void handleInstallWifi()} className="studio-btn text-xs">
          <UploadCloud className="h-3.5 w-3.5" /> 无线上传插件
        </button>
        <button type="button" disabled={busy} onClick={() => void handleLaunch()} className="studio-btn text-xs">
          <Play className="h-3.5 w-3.5 text-[var(--accent)]" /> 一键启动插件
        </button>
        <button type="button" disabled={busy} onClick={() => void handleErase()} className="studio-btn text-xs">
          <Trash2 className="h-3.5 w-3.5" /> 清空卸载插件
        </button>
        <button type="button" disabled={busy} onClick={() => void handleRecover()} className="studio-btn ml-auto text-xs text-amber-400">
          <LifeBuoy className="h-3.5 w-3.5" /> 恢复主固件引导（防砖保险）
        </button>
      </div>
    </section>
  );
}
