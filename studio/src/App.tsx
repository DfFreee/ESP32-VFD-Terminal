import { useCallback, useEffect, useRef, useState } from 'react';
import { Toaster, toast } from 'sonner';
import {
  Activity,
  HardDriveUpload,
  LayoutGrid,
  MonitorPlay,
  Palette,
  Plug,
  Radar,
  Radio,
  RefreshCw,
  Search,
  Unplug,
  Wifi,
  Wrench,
} from 'lucide-react';
import { APP_BY_ID, type NavTab, type StudioSkin } from './constants/apps';
import { tauriInvoke } from './transport/tauriEnv';
import { useDeviceConnection, DEFAULT_HOST } from './hooks/useDeviceConnection';
import { CommandPalette } from './components/CommandPalette';
import { InfoTip } from './components/InfoTip';
import { DashboardView } from './views/DashboardView';
import { LayoutView } from './views/LayoutView';
import { CompanionView } from './views/CompanionView';
import { HardwareDebugView } from './views/HardwareDebugView';
import { FlashView } from './views/FlashView';
import { DiagnosticsView } from './views/DiagnosticsView';

const LS_SKIN = 'vfd_studio_skin';

const NAV_ITEMS: Array<{ id: NavTab; label: string; sub: string; icon: React.ReactNode }> = [
  { id: 'dashboard', label: '屏幕镜像', sub: '实时预览 · 远控', icon: <MonitorPlay className="h-4 w-4" /> },
  { id: 'layout', label: '设备设置', sub: '页面 · 声光 · 网络', icon: <LayoutGrid className="h-4 w-4" /> },
  { id: 'companion', label: '电脑联动', sub: '歌词 · 监控 · 通知', icon: <Radio className="h-4 w-4" /> },
  { id: 'hardware', label: '传感与接口', sub: '传感器 · 本地 API', icon: <Wrench className="h-4 w-4" /> },
  { id: 'flash', label: '刷机与视频', sub: 'USB 烧录 · 视频转码', icon: <HardDriveUpload className="h-4 w-4" /> },
  { id: 'diagnostics', label: '自检与雷达', sub: '雷达 16 门 · 串口', icon: <Activity className="h-4 w-4" /> },
];

export function App() {
  const [skin, setSkin] = useState<StudioSkin>(() => {
    const saved = localStorage.getItem(LS_SKIN);
    return saved === 'm3e' ? 'm3e' : 'rhine';
  });
  const [navTab, setNavTab] = useState<NavTab>('dashboard');
  const [cmdOpen, setCmdOpen] = useState(false);
  const discWrapRef = useRef<HTMLDivElement | null>(null);
  const [desktopPrefs, setDesktopPrefs] = useState<{ minimizeToTray: boolean; autostartEnabled: boolean; startMinimized: boolean }>({
    minimizeToTray: true,
    autostartEnabled: false,
    startMinimized: true,
  });

  const {
    desktopMode,
    mode,
    hostInput,
    setHostInput,
    connState,
    status,
    serialLogs,
    setSerialLogs,
    discovering,
    discovered,
    showDiscMenu,
    setShowDiscMenu,
    latestPacketRef,
    frameVersionRef,
    getTransport,
    scheduleRefresh,
    connectWifiTo,
    runDiscovery,
    handleToggleMode,
    handleConnectToggle,
    writeRawUsbLine,
  } = useDeviceConnection();

  useEffect(() => {
    if (!desktopMode) return;
    void tauriInvoke<{ minimizeToTray: boolean; autostartEnabled: boolean; startMinimized: boolean }>('get_desktop_prefs')
      .then((p) => setDesktopPrefs(p))
      .catch(() => {});
  }, [desktopMode]);

  useEffect(() => {
    if (!desktopMode) return;
    const tMode =
      connState.state === 'connected'
        ? mode === 'usb' && connState.usbBridgeReady
          ? 'usb'
          : mode === 'wifi'
            ? 'wifi'
            : 'disconnected'
        : 'disconnected';
    void tauriInvoke('open_api_set_transport', {
      mode: tMode,
      wifiHost: hostInput.trim() || DEFAULT_HOST,
    }).catch(() => {});
  }, [desktopMode, mode, connState.state, connState.usbBridgeReady, hostInput]);

  useEffect(() => {
    document.documentElement.dataset.skin = skin;
    localStorage.setItem(LS_SKIN, skin);
  }, [skin]);

  useEffect(() => {
    if (!showDiscMenu) return;
    const onDown = (ev: MouseEvent) => {
      if (discWrapRef.current && !discWrapRef.current.contains(ev.target as Node)) {
        setShowDiscMenu(false);
      }
    };
    window.addEventListener('mousedown', onDown);
    return () => window.removeEventListener('mousedown', onDown);
  }, [showDiscMenu, setShowDiscMenu]);

  const updateDesktopPref = useCallback(
    async (patch: Partial<{ minimizeToTray: boolean; autostartEnabled: boolean; startMinimized: boolean }>) => {
      const next = { ...desktopPrefs, ...patch };
      try {
        const saved = await tauriInvoke<{ minimizeToTray: boolean; autostartEnabled: boolean; startMinimized: boolean }>(
          'set_desktop_prefs',
          { prefs: next },
        );
        setDesktopPrefs(saved);
        toast.success('桌面偏好已保存');
      } catch (err) {
        toast.error(err instanceof Error ? err.message : '保存桌面偏好失败');
      }
    },
    [desktopPrefs],
  );

  const handleSendCmd = useCallback(
    (cmd: string, label: string) => {
      const transport = getTransport(mode);
      void transport
        .sendCmd(cmd)
        .then((ok) => {
          if (ok) {
            toast.success(label, { description: `指令 ${cmd}`, duration: 1500 });
            if (mode === 'wifi' || connState.usbBridgeReady) scheduleRefresh(350);
          } else {
            toast.warning(`当前通道未就绪，未能发送 ${cmd}`);
          }
        })
        .catch((err) => {
          toast.error(`发送失败 (${cmd}): ${err instanceof Error ? err.message : String(err)}`);
        });
    },
    [mode, getTransport, scheduleRefresh, connState.usbBridgeReady],
  );

  const handlePostApi = useCallback(
    async (path: string, params: Record<string, string | number | boolean>, label: string) => {
      try {
        await getTransport(mode).postApi(path, params);
        toast.success(label);
        if (mode === 'wifi' || connState.usbBridgeReady) scheduleRefresh(250);
      } catch (err) {
        toast.error(err instanceof Error ? err.message : '接口调用失败');
      }
    },
    [mode, getTransport, scheduleRefresh, connState.usbBridgeReady],
  );

  const handleUploadFile = useCallback(
    async (
      path: string,
      file: File,
      fieldName: string,
      onProgress: (pct: number) => void,
    ): Promise<string> => {
      return await getTransport(mode).uploadFile(path, file, fieldName, onProgress);
    },
    [mode, getTransport],
  );

  const handleSendRawSerial = useCallback(async (line: string) => {
    const ok = await writeRawUsbLine(line);
    if (ok) {
      toast.success(`已发送串口指令：${line}`);
    } else {
      toast.warning('USB 串口未打开');
    }
  }, [writeRawUsbLine]);

  const toggleSkin = useCallback(() => {
    setSkin((prev) => {
      const next = prev === 'rhine' ? 'm3e' : 'rhine';
      toast.info(next === 'rhine' ? '已切换至莱茵生命工程纸皮肤' : '已切换至 M3E 现代暗色皮肤');
      return next;
    });
  }, []);

  const connected = connState.state === 'connected';
  const activeApp = status ? APP_BY_ID.get(status.app) : undefined;

  return (
    <div className="flex min-h-screen flex-col">
      <Toaster position="bottom-right" richColors closeButton />

      {/* Top Global Connection Bar */}
      <header className="sticky top-0 z-40 border-b border-[var(--border)] bg-[var(--surface)]/92 backdrop-blur-md">
        <div className="mx-auto flex max-w-[1440px] flex-wrap items-center justify-between gap-3 px-4 py-2.5">
          {/* Left: Brand + Dual Mode Toggle + Target Input */}
          <div className="flex flex-wrap items-center gap-3">
            <div className="flex items-center gap-2 pr-1">
              <div className="flex h-8 w-8 items-center justify-center rounded-lg bg-[var(--accent)] font-mono text-base font-bold text-[var(--accent-ink)]">
                ∞
              </div>
              <div className="leading-tight">
                <div className="font-mono text-sm font-bold tracking-tight">
                  GP1247AI STUDIO
                </div>
                <div className="text-[10px] tracking-wider text-[var(--text-muted)]">
                  {desktopMode ? `DESKTOP NATIVE · v${__APP_VERSION__}` : `OPEN-SOURCE CONSOLE · v${__APP_VERSION__}`}
                </div>
              </div>
            </div>

            {/* Dual Mode Capsule */}
            <div className="inline-flex items-center rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-0.5">
              <button
                type="button"
                onClick={() => void handleToggleMode('wifi')}
                className={`inline-flex items-center gap-1.5 rounded-md px-2.5 py-1 text-xs font-medium transition ${
                  mode === 'wifi'
                    ? 'bg-[var(--surface)] text-[var(--accent)] shadow-sm'
                    : 'text-[var(--text-muted)] hover:text-[var(--text)]'
                }`}
              >
                <Wifi className="h-3.5 w-3.5" /> Wi-Fi
              </button>
              <button
                type="button"
                onClick={() => void handleToggleMode('usb')}
                className={`inline-flex items-center gap-1.5 rounded-md px-2.5 py-1 text-xs font-medium transition ${
                  mode === 'usb'
                    ? 'bg-[var(--surface)] text-[var(--accent)] shadow-sm'
                    : 'text-[var(--text-muted)] hover:text-[var(--text)]'
                }`}
              >
                <Plug className="h-3.5 w-3.5" /> USB 直连
              </button>
            </div>
            <InfoTip
              title="Wi-Fi / USB 统一传输层"
              text="Wi-Fi 模式直连 ws://<host>:81 并通过代理消除 CORS；USB 模式通过原生串口或 Web Serial 打开 ESP32-S3 实时日志与 60FPS 二进制通道。"
            />

            {/* Host input + Auto-Discovery Radar + Connect/Disconnect */}
            {mode === 'wifi' ? (
              <div ref={discWrapRef} className="relative flex items-center gap-1.5">
                <input
                  type="text"
                  value={hostInput}
                  onChange={(e) => setHostInput(e.target.value)}
                  onKeyDown={(e) => {
                    if (e.key === 'Enter' && !connected) void handleConnectToggle();
                  }}
                  placeholder="vfd.local 或 192.168.x.x"
                  className="studio-input w-36 font-mono text-xs sm:w-40"
                />
                <button
                  type="button"
                  onClick={() => void runDiscovery(false, true)}
                  disabled={discovering}
                  title="自动探测局域网 GP1247AI 设备（mDNS + ARP + 热点快扫）"
                  className="studio-btn px-2 text-xs"
                >
                  <Radar className={`h-3.5 w-3.5 text-[var(--accent)] ${discovering ? 'animate-spin' : ''}`} />
                </button>
                <button
                  type="button"
                  onClick={() => void handleConnectToggle()}
                  className={`studio-btn text-xs ${connected ? '' : 'studio-btn-primary'}`}
                >
                  {connected ? <Unplug className="h-3.5 w-3.5" /> : <RefreshCw className="h-3.5 w-3.5" />}
                  {connected ? '断开' : connState.state === 'connecting' ? '连接中…' : '连接'}
                </button>

                {showDiscMenu && discovered.length > 0 && (
                  <div className="absolute left-0 top-full z-50 mt-1.5 w-72 rounded-lg border border-[var(--border-strong)] bg-[var(--surface)] p-1.5 shadow-xl">
                    <div className="flex items-center justify-between px-2 py-1 text-[10px] font-medium text-[var(--text-muted)]">
                      <span>已探测到 {discovered.length} 台设备</span>
                      <button
                        type="button"
                        onClick={() => setShowDiscMenu(false)}
                        className="hover:text-[var(--text)]"
                      >
                        关闭
                      </button>
                    </div>
                    {discovered.map((d) => (
                      <button
                        key={d.ip}
                        type="button"
                        onClick={() => {
                          setShowDiscMenu(false);
                          void connectWifiTo(d.ip, true);
                        }}
                        className="flex w-full items-center justify-between rounded-md px-2.5 py-2 text-left text-xs hover:bg-[var(--accent-soft)]"
                      >
                        <div>
                          <div className="font-mono font-semibold text-[var(--text)]">{d.ip}</div>
                          <div className="text-[10px] text-[var(--text-muted)]">
                            {d.apMode ? 'AP 热点' : 'STA 局域网'} · {d.appName || 'GP1247AI'} · {d.source}
                          </div>
                        </div>
                        <span className="rounded border border-[var(--border)] bg-[var(--surface-alt)] px-1.5 py-0.5 font-mono text-[10px] text-[var(--accent)]">
                          {d.rttMs}ms
                        </span>
                      </button>
                    ))}
                  </div>
                )}
              </div>
            ) : (
              <button
                type="button"
                onClick={() => void handleConnectToggle()}
                className={`studio-btn text-xs ${connected ? '' : 'studio-btn-primary'}`}
              >
                <Plug className="h-3.5 w-3.5" />
                {connected ? '断开串口' : desktopMode ? '一键直连 ESP32-S3' : '选择 ESP32-S3 串口'}
              </button>
            )}

            {/* Status dot */}
            <span
              className="hidden items-center gap-1.5 text-xs text-[var(--text-muted)] xl:inline-flex"
              title={connState.detail}
            >
              <span
                className={`h-2 w-2 rounded-full ${
                  connState.state === 'connected'
                    ? 'bg-[var(--ok)]'
                    : connState.state === 'connecting'
                      ? 'animate-pulse bg-[var(--warn)]'
                      : connState.state === 'error'
                        ? 'bg-[var(--danger)]'
                        : 'bg-[var(--text-muted)]'
                }`}
              />
              <span className="max-w-[200px] truncate">{connState.detail}</span>
            </span>
          </div>

          {/* Right: Ctrl+K + Skin toggle + Device pill */}
          <div className="flex items-center gap-2">
            <button
              type="button"
              onClick={() => setCmdOpen(true)}
              className="studio-btn text-xs text-[var(--text-muted)]"
            >
              <Search className="h-3.5 w-3.5" />
              <span className="hidden sm:inline">命令面板</span>
              <kbd className="rounded border border-[var(--border)] bg-[var(--surface)] px-1.5 py-0.5 font-mono text-[10px]">
                Ctrl+K
              </kbd>
            </button>

            <button
              type="button"
              onClick={toggleSkin}
              className="studio-btn text-xs"
              title="切换皮肤"
            >
              <Palette className="h-3.5 w-3.5 text-[var(--accent)]" />
              <span className="hidden sm:inline">{skin === 'rhine' ? '莱茵' : 'M3E'}</span>
            </button>

            {status && (
              <div className="hidden items-center gap-2 rounded-full border border-[var(--border)] bg-[var(--surface-alt)] px-3 py-1 font-mono text-[11px] md:inline-flex">
                <span>{status.time ?? '--:--'}</span>
                <span className="text-[var(--border-strong)]">|</span>
                <span className="text-[var(--accent)]">{activeApp?.enLabel ?? `APP ${status.app}`}</span>
              </div>
            )}
          </div>
        </div>
      </header>

      {/* Main Layout: Left nav rail + Content */}
      <div className="mx-auto flex w-full max-w-[1440px] flex-1 flex-col gap-4 p-4 lg:flex-row">
        <nav className="flex gap-1.5 overflow-x-auto lg:w-52 lg:shrink-0 lg:flex-col lg:overflow-visible">
          {NAV_ITEMS.map((item) => {
            const active = navTab === item.id;
            return (
              <button
                key={item.id}
                type="button"
                onClick={() => setNavTab(item.id)}
                className={`flex shrink-0 items-center gap-3 rounded-lg border px-3 py-2.5 text-left transition ${
                  active
                    ? 'border-[var(--accent)] bg-[var(--accent-soft)] text-[var(--accent)]'
                    : 'border-transparent bg-transparent text-[var(--text-muted)] hover:border-[var(--border)] hover:bg-[var(--surface)] hover:text-[var(--text)]'
                }`}
              >
                {item.icon}
                <div className="leading-tight">
                  <div className="text-sm font-semibold">{item.label}</div>
                  <div className="text-[10px] opacity-75">{item.sub}</div>
                </div>
              </button>
            );
          })}

          <div className="mt-auto hidden rounded-lg border border-[var(--border)] bg-[var(--surface)] p-3 text-[11px] leading-relaxed text-[var(--text-muted)] lg:block">
            <div className="font-mono font-semibold text-[var(--text)]">
              GP1247AI Studio v{__APP_VERSION__}
            </div>
            {desktopMode ? (
              <div className="mt-2 space-y-2">
                <label className="flex cursor-pointer items-center justify-between gap-2 text-[11px] text-[var(--text)]">
                  <span>关闭缩进托盘</span>
                  <input
                    type="checkbox"
                    checked={desktopPrefs.minimizeToTray}
                    onChange={(e) => void updateDesktopPref({ minimizeToTray: e.target.checked })}
                    className="h-3.5 w-3.5 accent-[var(--accent)]"
                  />
                </label>
                <label className="flex cursor-pointer items-center justify-between gap-2 text-[11px] text-[var(--text)]">
                  <span>开机自启动</span>
                  <input
                    type="checkbox"
                    checked={desktopPrefs.autostartEnabled}
                    onChange={(e) => void updateDesktopPref({ autostartEnabled: e.target.checked })}
                    className="h-3.5 w-3.5 accent-[var(--accent)]"
                  />
                </label>
                <div className="font-mono text-[10px] opacity-80">
                  桌面原生版 v{__APP_VERSION__} · 真四级灰度
                </div>
              </div>
            ) : (
              <>
                <div className="mt-1">
                  预留 Tauri v2 桌面壳适配层，当前纯浏览器直跑。
                </div>
                <div className="mt-1.5 font-mono text-[10px] opacity-80">
                  桌面网页版 v{__APP_VERSION__} · 真四级灰度
                </div>
              </>
            )}
          </div>
        </nav>

        <main className="min-w-0 flex-1">
          {navTab === 'dashboard' && (
            <DashboardView
              status={status}
              connected={connected}
              mode={mode}
              usbBridgeReady={connState.usbBridgeReady}
              latestPacketRef={latestPacketRef}
              frameVersionRef={frameVersionRef}
              onSendCmd={handleSendCmd}
            />
          )}
          {navTab === 'layout' && (
            <LayoutView
              status={status}
              deviceIp={mode === 'wifi' ? (hostInput.trim() || DEFAULT_HOST) : (status?.ip?.trim() || '')}
              onPostApi={handlePostApi as (path: string, params: Record<string, string | number | boolean>, label?: string) => Promise<void>}
              onSendCmd={handleSendCmd as (cmd: string, label?: string) => void}
            />
          )}
          {navTab === 'companion' && (
            <CompanionView status={status} defaultHost={hostInput} onPostApi={handlePostApi} />
          )}
          {navTab === 'hardware' && (
            <HardwareDebugView
              status={status}
              mode={mode}
              wifiHost={hostInput.trim() || DEFAULT_HOST}
              onPostApi={handlePostApi}
            />
          )}
          {navTab === 'flash' && (
            <FlashView
              status={status}
              mode={mode}
              wifiHost={hostInput.trim() || DEFAULT_HOST}
              onUploadFile={handleUploadFile}
            />
          )}
          {navTab === 'diagnostics' && (
            <DiagnosticsView
              status={status}
              mode={mode}
              usbBridgeReady={connState.usbBridgeReady}
              serialLogs={serialLogs}
              onClearLogs={() => setSerialLogs([])}
              onSendRawSerial={handleSendRawSerial}
            />
          )}
        </main>
      </div>

      <CommandPalette
        open={cmdOpen}
        onOpenChange={setCmdOpen}
        skin={skin}
        mode={mode}
        connected={connected}
        grayMode={status?.grayMode}
        onSelectApp={(id) => handleSendCmd(`A:${id}`, `切换至 ${APP_BY_ID.get(id)?.label ?? id}`)}
        onSelectNav={setNavTab}
        onToggleSkin={toggleSkin}
        onToggleMode={(next) => void handleToggleMode(next)}
        onToggleConnect={() => void handleConnectToggle()}
        onSendCmd={handleSendCmd}
      />
    </div>
  );
}
