import { useCallback, useEffect, useRef, useState } from 'react';
import { toast } from 'sonner';
import { WifiTransport } from '../transport/wifiTransport';
import { UsbSerialTransport } from '../transport/usbSerialTransport';
import { TauriUsbTransport } from '../transport/tauriUsbTransport';
import { isTauri, tauriInvoke } from '../transport/tauriEnv';
import type {
  DeviceStatus,
  DeviceTransport,
  TransportMode,
  TransportStateInfo,
  VfdFramePacket,
} from '../transport/types';

export const LS_HOST = 'vfd_studio_host';
export const DEFAULT_HOST = 'vfd.local';

export interface DiscoveredDevice {
  ip: string;
  host?: string;
  source?: string;
  rttMs?: number;
  apMode?: boolean;
  uiTheme?: number;
  wifiSsid?: string;
  appName?: string;
}

export function isValidLanIpStr(ip: string): boolean {
  const parts = ip.trim().split('.').map(Number);
  if (parts.length !== 4 || parts.some((n) => !Number.isInteger(n) || n < 0 || n > 255)) return false;
  const [a, b, , d] = parts;
  if (a === 0 || a === 127 || a >= 224 || d === 0 || d === 255) return false;
  if (a === 169 && b === 254) return false;
  return a === 10 || (a === 192 && b === 168) || (a === 172 && b >= 16 && b <= 31);
}

export function useDeviceConnection() {
  const desktopMode = isTauri();
  const [mode, setMode] = useState<TransportMode>('wifi');
  const [hostInput, setHostInput] = useState(() => localStorage.getItem(LS_HOST) || DEFAULT_HOST);
  const [connState, setConnState] = useState<TransportStateInfo>({
    mode: 'wifi',
    state: 'disconnected',
    detail: '未连接',
    target: DEFAULT_HOST,
  });
  const [status, setStatus] = useState<DeviceStatus | null>(null);
  const [serialLogs, setSerialLogs] = useState<string[]>([]);
  const [discovering, setDiscovering] = useState(false);
  const [discovered, setDiscovered] = useState<DiscoveredDevice[]>([]);
  const [showDiscMenu, setShowDiscMenu] = useState(false);

  const latestPacketRef = useRef<VfdFramePacket | null>(null);
  const frameVersionRef = useRef(0);
  const wifiRef = useRef<WifiTransport | null>(null);
  const usbRef = useRef<UsbSerialTransport | TauriUsbTransport | null>(null);
  const refreshTimerRef = useRef<number | null>(null);
  const autoScanDoneRef = useRef(false);
  const tzSyncedKeyRef = useRef<string>('');

  if (!wifiRef.current) wifiRef.current = new WifiTransport(hostInput);
  if (!usbRef.current) usbRef.current = isTauri() ? new TauriUsbTransport() : new UsbSerialTransport();

  const getTransport = useCallback(
    (m: TransportMode): DeviceTransport => (m === 'wifi' ? wifiRef.current! : usbRef.current!),
    [],
  );

  // Attach listeners to active transport
  useEffect(() => {
    const transport = getTransport(mode);
    const unFrame = transport.onFrame((pkt) => {
      latestPacketRef.current = pkt;
      frameVersionRef.current++;
    });
    const unState = transport.onStateChange((info) => {
      setConnState(info);
    });
    const unLog = transport.onSerialLog((line) => {
      const ts = new Date().toLocaleTimeString('zh-CN', { hour12: false });
      setSerialLogs((prev) => {
        const next = [...prev, `[${ts}] ${line}`];
        return next.length > 300 ? next.slice(next.length - 300) : next;
      });
    });
    return () => {
      unFrame();
      unState();
      unLog();
    };
  }, [mode, getTransport]);

  // Cleanup transports on unmount
  useEffect(() => {
    return () => {
      wifiRef.current?.dispose();
      usbRef.current?.dispose();
      if (refreshTimerRef.current !== null) window.clearTimeout(refreshTimerRef.current);
    };
  }, []);

  const refreshStatus = useCallback(async () => {
    if (mode === 'wifi') {
      try {
        setStatus(await wifiRef.current!.fetchStatus());
      } catch {
        // Quietly skip transient poll errors
      }
      return;
    }
    if (mode === 'usb' && usbRef.current!.getState().usbBridgeReady) {
      try {
        setStatus(await usbRef.current!.fetchStatus());
      } catch {
        // Quietly skip transient USB query timeout
      }
    }
  }, [mode]);

  const scheduleRefresh = useCallback(
    (delayMs = 450) => {
      if (refreshTimerRef.current !== null) window.clearTimeout(refreshTimerRef.current);
      refreshTimerRef.current = window.setTimeout(() => {
        refreshTimerRef.current = null;
        void refreshStatus();
      }, delayMs);
    },
    [refreshStatus],
  );

  // Poll /api/status when connected
  useEffect(() => {
    if (connState.state !== 'connected') return;
    if (mode === 'usb' && !connState.usbBridgeReady) return;
    void refreshStatus();
    const intervalMs = mode === 'usb' ? 1500 : 2500;
    const id = window.setInterval(() => {
      if (document.visibilityState === 'visible') void refreshStatus();
    }, intervalMs);
    return () => window.clearInterval(id);
  }, [mode, connState.state, connState.usbBridgeReady, refreshStatus]);

  // Silent PC timezone + live satellite cloud sync
  useEffect(() => {
    if (connState.state !== 'connected') {
      tzSyncedKeyRef.current = '';
      return;
    }
    if (mode === 'usb' && !connState.usbBridgeReady) return;
    const targetIp = mode === 'wifi' ? (hostInput.trim() || DEFAULT_HOST) : (status?.ip?.trim() || '');
    const key = `${mode}:${targetIp}`;
    if (tzSyncedKeyRef.current !== key) {
      tzSyncedKeyRef.current = key;
      const tzMin = -new Date().getTimezoneOffset();
      void getTransport(mode).postApi('/api/settings', { tzMin }).catch(() => undefined);
    }
    if (!isTauri() || !targetIp || targetIp === '0.0.0.0') return;
    const syncCloudsQuiet = () => {
      void tauriInvoke('earth_clouds_sync', { ip: targetIp }).catch(() => undefined);
    };
    const t0 = window.setTimeout(syncCloudsQuiet, 3000);
    const iv = window.setInterval(syncCloudsQuiet, 30 * 60 * 1000);
    return () => {
      window.clearTimeout(t0);
      window.clearInterval(iv);
    };
  }, [mode, connState.state, connState.usbBridgeReady, hostInput, status?.ip, getTransport]);

  const connectWifiTo = useCallback(
    async (ip: string, showToast = true) => {
      const clean = ip.trim() || DEFAULT_HOST;
      setHostInput(clean);
      localStorage.setItem(LS_HOST, clean);
      wifiRef.current!.setHost(clean);
      try {
        await wifiRef.current!.connect();
        const st = wifiRef.current!.getState();
        if (st.state === 'connected') {
          if (showToast) toast.success(`Wi-Fi 实时通道已连接：${clean}:81`);
          void refreshStatus();
          return true;
        }
        return false;
      } catch {
        return false;
      }
    },
    [refreshStatus],
  );

  const runDiscovery = useCallback(
    async (silent = false, autoConnect = true) => {
      setDiscovering(true);
      try {
        let list: DiscoveredDevice[] = [];
        if (desktopMode) {
          list = await tauriInvoke<DiscoveredDevice[]>('discover_vfd_devices', {
            lastIp: hostInput.trim() || null,
          });
        } else {
          const qs = hostInput.trim() ? `?lastIp=${encodeURIComponent(hostInput.trim())}` : '';
          const res = await fetch(`/studio-api/discover${qs}`, { cache: 'no-store' });
          const j = (await res.json()) as { devices?: DiscoveredDevice[] };
          list = Array.isArray(j.devices) ? j.devices : [];
        }
        setDiscovered(list);
        if (list.length === 0) {
          if (!silent) toast.warning('未探测到在线的 GP1247AI 设备，请检查热点或 AP 连接');
          return;
        }
        const best = list[0];
        if (!silent && list.length > 1) {
          setShowDiscMenu(true);
          toast.info(`探测到 ${list.length} 台设备，请选择连接`);
          return;
        }
        if (autoConnect) {
          const ok = await connectWifiTo(best.ip, false);
          if (ok) {
            toast.success(`已自动发现设备 ${best.ip}`, {
              description: `${best.apMode ? 'AP 热点' : 'STA 局域网'} · ${best.rttMs}ms · ${best.appName || 'GP1247AI'}`,
            });
          } else if (!silent) {
            setShowDiscMenu(true);
          }
        } else if (!silent) {
          setShowDiscMenu(true);
        }
      } catch (err) {
        if (!silent) toast.error(`探测失败: ${err instanceof Error ? err.message : String(err)}`);
      } finally {
        setDiscovering(false);
      }
    },
    [desktopMode, hostInput, connectWifiTo],
  );

  // USB -> Wi-Fi IP sync
  useEffect(() => {
    const devIp = status?.ip?.trim() || '';
    if (mode !== 'usb' || !isValidLanIpStr(devIp) || devIp === '192.168.4.1') return;
    if (devIp !== hostInput.trim()) {
      setHostInput(devIp);
      localStorage.setItem(LS_HOST, devIp);
      wifiRef.current?.setHost(devIp);
    }
  }, [mode, status?.ip, hostInput]);

  // First mount auto-connect + silent discovery fallback
  useEffect(() => {
    const wifi = wifiRef.current!;
    wifi.setHost(hostInput);
    void wifi.connect().then(async () => {
      const st = wifi.getState();
      if (st.state === 'connected') {
        toast.success(`已连接至 GP1247AI (${wifi.getHost()})`);
        void refreshStatus();
      } else if (!autoScanDoneRef.current) {
        autoScanDoneRef.current = true;
        await runDiscovery(true, true);
      }
    });
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, []);

  const handleToggleMode = useCallback(
    async (next: TransportMode) => {
      if (next === mode) return;
      await getTransport(mode).disconnect();
      latestPacketRef.current = null;
      setMode(next);
      toast.info(
        next === 'wifi'
          ? '已切换至 Wi-Fi 通道（WS :81 + /vfd-api 代理）'
          : '已切换至 USB 直连通道（Web Serial 0x303A）',
      );
    },
    [mode, getTransport],
  );

  const handleConnectToggle = useCallback(async () => {
    const transport = getTransport(mode);
    if (connState.state === 'connected' || connState.state === 'connecting') {
      await transport.disconnect();
      toast.info('已断开设备连接');
      return;
    }
    if (mode === 'wifi') {
      const clean = hostInput.trim() || DEFAULT_HOST;
      localStorage.setItem(LS_HOST, clean);
      wifiRef.current!.setHost(clean);
      try {
        await wifiRef.current!.connect();
        const st = wifiRef.current!.getState();
        if (st.state === 'connected') {
          toast.success(`Wi-Fi 实时通道已连接：${clean}:81`);
          void refreshStatus();
        } else {
          toast.error(`无法连接 ${clean}:81，请检查设备 IP 或热点`);
        }
      } catch (err) {
        toast.error(`连接失败: ${err instanceof Error ? err.message : String(err)}`);
      }
    } else {
      try {
        await usbRef.current!.connect();
        const st = usbRef.current!.getState();
        if (st.usbBridgeReady) {
          toast.success('USB 60FPS 直连已就绪！', { description: st.detail });
          void refreshStatus();
        } else {
          toast.info('已建立 USB 串口日志连接（升级至支持 USB 直连桥的固件即可解锁 60FPS）');
        }
      } catch (err) {
        toast.error(`USB 连接失败: ${err instanceof Error ? err.message : String(err)}`);
      }
    }
  }, [mode, connState.state, hostInput, getTransport, refreshStatus]);

  const writeRawUsbLine = useCallback(async (line: string): Promise<boolean> => {
    return await usbRef.current!.writeRawLine(line);
  }, []);

  return {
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
    refreshStatus,
    scheduleRefresh,
    connectWifiTo,
    runDiscovery,
    handleToggleMode,
    handleConnectToggle,
    writeRawUsbLine,
  };
}
