import { useCallback, useEffect, useState } from 'react';
import { Code2, Copy, KeyRound } from 'lucide-react';
import { toast } from 'sonner';
import { isTauri, tauriInvoke } from '../transport/tauriEnv';
import { bytesToBase64 } from '../lib/format';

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

interface OpenApiServerCardProps {
  wifiHost: string;
}

export function OpenApiServerCard({ wifiHost }: OpenApiServerCardProps) {
  const desktopMode = isTauri();
  const [apiSt, setApiSt] = useState<OpenApiState | null>(null);
  const [apiPortInput, setApiPortInput] = useState(41740);
  const [apiKeyInput, setApiKeyInput] = useState('');

  const fetchOpenApi = useCallback(async () => {
    if (!desktopMode) return;
    try {
      const st = await tauriInvoke<OpenApiState>('open_api_status');
      setApiSt(st);
      setApiPortInput(st.port);
      setApiKeyInput(st.apiKey);
    } catch {
      /* silent */
    }
  }, [desktopMode]);

  useEffect(() => {
    if (!desktopMode) return;
    void fetchOpenApi();
    const id = window.setInterval(() => {
      if (document.visibilityState === 'visible') void fetchOpenApi();
    }, 3000);
    return () => window.clearInterval(id);
  }, [desktopMode, fetchOpenApi]);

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
    const hdr = apiSt?.requireKey && apiSt.apiKey ? ` -H "X-API-Key: ${apiSt.apiKey}"` : '';
    const txt =
      kind === 'curl'
        ? `curl -X POST http://127.0.0.1:${port}/v1/notify -H "Content-Type: application/json"${hdr} -d "{\\"title\\":\\"Build OK\\",\\"body\\":\\"CI passed\\",\\"priority\\":1}"`
        : `import requests\nrequests.post("http://127.0.0.1:${port}/v1/notify", headers=${JSON.stringify(
            apiSt?.requireKey && apiSt.apiKey ? { 'X-API-Key': apiSt.apiKey } : {},
          )}, json={"title": "Build OK", "body": "CI passed", "priority": 1})`;
    void navigator.clipboard.writeText(txt).then(() => toast.success(`已复制 ${kind.toUpperCase()} 示例`));
  };

  const pushGray4TestFrame = () => {
    if (!apiSt) return;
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
    const hdrs: Record<string, string> = { 'Content-Type': 'application/json' };
    if (apiSt.requireKey && apiSt.apiKey) hdrs['X-API-Key'] = apiSt.apiKey;
    void fetch(`http://127.0.0.1:${apiSt.port}/v1/canvas/frame`, {
      method: 'POST',
      headers: hdrs,
      body: JSON.stringify({ pixels: bytesToBase64(px) }),
    })
      .then((r) => (r.ok ? toast.success('已推送 4 阶灰度测试图（5秒无新帧自动归还）') : toast.error(`推送失败 HTTP ${r.status}`)))
      .catch(() => toast.error('推送失败，请确认设备已连接'));
  };

  const releaseCanvas = () => {
    if (!apiSt) return;
    const hdrs: Record<string, string> = { 'Content-Type': 'application/json' };
    if (apiSt.requireKey && apiSt.apiKey) hdrs['X-API-Key'] = apiSt.apiKey;
    void fetch(`http://127.0.0.1:${apiSt.port}/v1/canvas/release`, {
      method: 'POST',
      headers: hdrs,
      body: '{}',
    })
      .then((r) => (r.ok ? toast.success('已释放外部画布，恢复时钟显示') : toast.error(`释放失败 HTTP ${r.status}`)))
      .catch(() => toast.error('释放失败'));
  };

  return (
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
            <button type="button" className="studio-btn text-[11px]" onClick={pushGray4TestFrame}>
              测试推 4 阶灰度图
            </button>
            <button type="button" className="studio-btn text-[11px]" onClick={releaseCanvas}>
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
  );
}
