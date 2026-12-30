/**
 * Shared REST -> USB UsbBridge command/SET_KV mapper used by both
 * TauriUsbTransport (native Rust serialport) and UsbSerialTransport (Web Serial).
 */

export interface UsbPostApiDeps {
  sendCmd: (cmd: string) => Promise<boolean>;
  sendSetKv: (kv: string, timeoutLabel: string) => Promise<string>;
  emitLog: (line: string) => void;
}

export function maskWifiPassInKv(kv: string): string {
  return kv.replace(/wifiPass=[^&]*/g, 'wifiPass=***');
}

export async function dispatchUsbPostApi(
  path: string,
  params: Record<string, string | number | boolean>,
  deps: UsbPostApiDeps,
  unsupportedHint: string,
): Promise<string> {
  if (path === '/api/control') {
    if ('app' in params) await deps.sendCmd(`A:${params.app}`);
    if ('bootIntro' in params) await deps.sendCmd('B:1');
    if ('wakeFx' in params) await deps.sendCmd('W:1');
    if ('uiTheme' in params) await deps.sendCmd(`T:${params.uiTheme}`);
    if ('lang' in params) await deps.sendCmd(`L:${params.lang}`);
    if ('grayMode' in params) await deps.sendCmd(`G:${params.grayMode}`);
    return 'OK';
  }
  if (path.startsWith('/api/card')) {
    const m = path.match(/^\/api\/card\/([0-3])$/);
    const slot = m ? Number(m[1]) : Number(params.slot ?? 0);
    if (!Number.isInteger(slot) || slot < 0 || slot > 3) {
      throw new Error('无效的摘要卡槽号 (0..3)');
    }
    const title = String(params.title ?? '').replace(/\|/g, ' ');
    const value = String(params.value ?? '').replace(/\|/g, ' ');
    const sub = String(params.sub ?? '').replace(/\|/g, ' ');
    const qs = new URLSearchParams();
    qs.set(`card${slot}`, `${title}|${value}|${sub}`);
    const ack = await deps.sendSetKv(qs.toString(), 'USB 卡片保存应答超时 (2s)');
    if (ack.startsWith('ERR_')) throw new Error(`设备拒绝保存卡片: ${ack}`);
    return ack;
  }
  if (path === '/api/settings' || path === '/api/wifi') {
    const qs = new URLSearchParams();
    for (const [k, v] of Object.entries(params)) {
      if (path === '/api/wifi' && k === 'ssid') qs.set('wifiSsid', String(v));
      else if (path === '/api/wifi' && k === 'pass') qs.set('wifiPass', String(v));
      else qs.set(k, String(v));
    }
    const kv = qs.toString();
    const ack = await deps.sendSetKv(kv, 'USB SET_KV 应答超时 (2s)');
    if (ack.startsWith('ERR_')) throw new Error(`设备拒绝设置: ${ack}`);
    deps.emitLog(`[USB SET_KV] ${maskWifiPassInKv(kv)} -> ${ack}`);
    return ack;
  }
  throw new Error(unsupportedHint);
}
