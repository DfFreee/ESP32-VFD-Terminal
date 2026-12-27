import { useState } from 'react';
import { Activity, Copy, Radar, Send, Terminal, Trash2 } from 'lucide-react';
import { toast } from 'sonner';
import type { DeviceStatus, TransportMode } from '../transport/types';
import { InfoTip } from '../components/InfoTip';

interface DiagnosticsViewProps {
  status: DeviceStatus | null;
  mode: TransportMode;
  usbBridgeReady?: boolean;
  serialLogs: string[];
  onClearLogs: () => void;
  onSendRawSerial: (line: string) => Promise<void>;
}

export function DiagnosticsView({
  status,
  mode,
  usbBridgeReady,
  serialLogs,
  onClearLogs,
  onSendRawSerial,
}: DiagnosticsViewProps) {
  const [rawInput, setRawInput] = useState('');

  const moveDb = status?.radarMoveDb ?? Array.from({ length: 16 }, () => 0);
  const statDb = status?.radarStatDb ?? Array.from({ length: 16 }, () => 0);

  const handleCopy = async () => {
    try {
      await navigator.clipboard.writeText(serialLogs.join('\n'));
      toast.success('已复制终端日志');
    } catch {
      toast.error('剪贴板写入失败');
    }
  };

  const handleSend = async (e: React.FormEvent) => {
    e.preventDefault();
    const line = rawInput.trim();
    if (!line) return;
    setRawInput('');
    await onSendRawSerial(line);
  };

  return (
    <div className="space-y-4">
      {/* LD2410D 16-gate radar chart */}
      <section className="studio-card p-5">
        <div className="mb-4 flex flex-wrap items-center justify-between gap-2">
          <div className="flex items-center gap-2">
            <Radar className="h-4 w-4 text-[var(--accent)]" />
            <h2 className="text-sm font-semibold">LD2410D 16 门毫米波能量谱</h2>
            <InfoTip
              title="16 门距离分辨率与能量门限"
              text="每个距离门约对应 0.75m（共 16 门覆盖 0~12m，实际视雷达配置 maxCm 而定）。橙色柱代表运动目标能量 (MoveDb)，青色柱代表静止/呼吸微动能量 (StatDb)。"
            />
          </div>
          <div className="flex flex-wrap gap-3 font-mono text-[11px] text-[var(--text-muted)]">
            <span>UART: <strong className="text-[var(--text)]">{status?.radarUart ? '在线' : '离线'}</strong></span>
            <span>协议: <strong className="text-[var(--text)]">LD2410 ({status?.radarBaud ?? '--'})</strong></span>
            <span>目标: <strong className="text-[var(--accent)]">{status?.present ? '有人' : '无人'} · {status?.detectCm ?? 0} cm</strong></span>
            <span>最大量程: <strong className="text-[var(--text)]">{status?.radarMaxCm ?? '--'} cm</strong></span>
          </div>
        </div>

        <div className="grid grid-cols-8 gap-1.5 sm:grid-cols-16">
          {Array.from({ length: 16 }, (_, gate) => {
            const mv = Math.max(0, Math.min(100, moveDb[gate] ?? 0));
            const st = Math.max(0, Math.min(100, statDb[gate] ?? 0));
            return (
              <div
                key={gate}
                className="flex flex-col items-center rounded border border-[var(--border)] bg-[var(--surface-alt)] px-1 py-2"
                title={`门 ${gate}: Move=${mv} / Stat=${st}`}
              >
                <div className="flex h-28 w-full items-end justify-center gap-0.5">
                  <div
                    className="w-2 rounded-t bg-[var(--accent)] transition-all duration-200"
                    style={{ height: `${Math.max(2, mv)}%` }}
                  />
                  <div
                    className="w-2 rounded-t bg-[var(--teal)] transition-all duration-200"
                    style={{ height: `${Math.max(2, st)}%` }}
                  />
                </div>
                <span className="mt-1.5 font-mono text-[10px] text-[var(--text-muted)]">
                  G{gate}
                </span>
              </div>
            );
          })}
        </div>

        <div className="mt-3 flex flex-wrap items-center gap-4 text-[11px] text-[var(--text-muted)]">
          <span className="inline-flex items-center gap-1.5">
            <span className="h-2.5 w-2.5 rounded-sm bg-[var(--accent)]" /> 运动能量 (radarMoveDb)
          </span>
          <span className="inline-flex items-center gap-1.5">
            <span className="h-2.5 w-2.5 rounded-sm bg-[var(--teal)]" /> 静止能量 (radarStatDb)
          </span>
        </div>
      </section>

      {/* Loop & Driver Performance Diagnostics */}
      <section className="studio-card p-5">
        <div className="mb-3 flex items-center gap-2">
          <Activity className="h-4 w-4 text-[var(--teal)]" />
          <h3 className="text-sm font-semibold">主环路与驱动耗时遥测（#FW-26/27）</h3>
        </div>
        <div className="grid grid-cols-2 gap-3 sm:grid-cols-3 lg:grid-cols-6">
          <DiagCell label="loopMaxMs" value={status?.loopMaxMs ?? 0} suffix=" ms" />
          <DiagCell label="buildUs" value={status?.buildUs ?? 0} suffix=" µs" />
          <DiagCell label="lastFrameUs" value={status?.lastFrameUs ?? 0} suffix=" µs" />
          <DiagCell label="vfdIntHz" value={status?.vfdIntHz ?? 0} suffix=" Hz" />
          <DiagCell label="intRejected" value={status?.intRejected ?? 0} suffix="" />
          <DiagCell label="wsClients" value={status?.wsClients ?? 0} suffix="" />
        </div>
        <div className="mt-3 grid grid-cols-2 gap-3 sm:grid-cols-4">
          <DiagCell label="loopSensUs" value={status?.loopSensUs ?? 0} suffix=" µs" compact />
          <DiagCell label="loopPortalUs" value={status?.loopPortalUs ?? 0} suffix=" µs" compact />
          <DiagCell label="loopVfdUs" value={status?.loopVfdUs ?? 0} suffix=" µs" compact />
          <DiagCell label="loopRenderUs" value={status?.loopRenderUs ?? 0} suffix=" µs" compact />
        </div>
        <div className="mt-3 flex flex-wrap gap-4 font-mono text-[11px] text-[var(--text-muted)]">
          <span>AHT20: <strong className="text-[var(--text)]">{status?.ahtOk ? 'OK' : 'FAIL'}</strong></span>
          <span>RX8025T: <strong className="text-[var(--text)]">{status?.rtcOk ? 'OK' : 'FAIL'}</strong></span>
          <span>SD卡: <strong className="text-[var(--text)]">{status?.sdOk ? `${status.sdUsedKB ?? 0}/${status.sdTotalKB ?? 0} KB` : '未挂载'}</strong></span>
          <span>WS 帧/差分: <strong className="text-[var(--text)]">{status?.wsFrames ?? 0} / {status?.wsDiffFrames ?? 0}</strong></span>
        </div>
      </section>

      {/* Serial Log Console */}
      <section className="studio-card p-5">
        <div className="mb-3 flex flex-wrap items-center justify-between gap-2">
          <div className="flex items-center gap-2">
            <Terminal className="h-4 w-4 text-[var(--accent)]" />
            <h3 className="text-sm font-semibold">
              {mode === 'usb' ? 'USB 实时串口终端（ESP32-S3 VID:303A）' : '连接与运行事件终端'}
            </h3>
            {mode === 'usb' && (
              <span className="rounded bg-[var(--accent-soft)] px-2 py-0.5 text-[11px] text-[var(--accent)]">
                {usbBridgeReady ? 'UsbBridge 已激活' : '等待 #STUDIO-02 UsbBridge 固件'}
              </span>
            )}
          </div>
          <div className="flex items-center gap-2">
            <button className="studio-btn text-xs" onClick={() => void handleCopy()}>
              <Copy className="h-3.5 w-3.5" /> 复制
            </button>
            <button className="studio-btn text-xs" onClick={onClearLogs}>
              <Trash2 className="h-3.5 w-3.5" /> 清空
            </button>
          </div>
        </div>

        <div className="h-56 overflow-y-auto rounded-lg border border-[#1d3438] bg-[#060f11] p-3 font-mono text-xs leading-relaxed text-[#a8f5e6]">
          {serialLogs.length === 0 ? (
            <div className="text-[#4b7c77]">
              {mode === 'usb'
                ? '尚未打开 USB 串口。点击顶部「连接」选择 ESP32-S3 (COM / VID:303A) 即可查看实时日志；固件升级至 #STUDIO-02 后自动解锁 USB 60FPS 镜像与免 Wi-Fi 操控。'
                : '暂无事件日志。连接 Wi-Fi 设备或切换操作后，连接事件与响应将在此滚动显示。'}
            </div>
          ) : (
            serialLogs.map((line, i) => (
              <div key={i} className="whitespace-pre-wrap break-all">
                {line}
              </div>
            ))
          )}
        </div>

        {mode === 'usb' && (
          <form onSubmit={(e) => void handleSend(e)} className="mt-3 flex gap-2">
            <input
              type="text"
              value={rawInput}
              onChange={(e) => setRawInput(e.target.value)}
              placeholder="发送原始串口指令（例如 K:ok 或 A:0）…"
              className="studio-input flex-1 font-mono"
            />
            <button type="submit" className="studio-btn studio-btn-primary">
              <Send className="h-3.5 w-3.5" /> 发送
            </button>
          </form>
        )}
      </section>
    </div>
  );
}

function DiagCell({
  label,
  value,
  suffix,
  compact = false,
}: {
  label: string;
  value: number;
  suffix: string;
  compact?: boolean;
}) {
  const safeVal = Number.isFinite(value) ? value : 0;
  return (
    <div className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] px-3 py-2.5">
      <div className="font-mono text-[10px] text-[var(--text-muted)]">{label}</div>
      <div className={`mt-1 font-mono font-semibold tabular-nums ${compact ? 'text-sm' : 'text-lg'}`}>
        {safeVal.toLocaleString('en-US')}
        {suffix}
      </div>
    </div>
  );
}
