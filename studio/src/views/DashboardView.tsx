import { useState } from 'react';
import NumberFlow, { type Format } from '@number-flow/react';
import {
  ChevronLeft,
  ChevronRight,
  CircleDot,
  CloudSun,
  Cpu,
  Droplets,
  Gauge,
  Grid2x2,
  Play,
  Radar,
  RotateCcw,
  Sparkles,
  Sun,
  Thermometer,
  Users,
} from 'lucide-react';
import { APP_BY_ID, VFD_APPS } from '../constants/apps';
import type { DeviceStatus, TransportMode, VfdFramePacket } from '../transport/types';
import { InfoTip } from '../components/InfoTip';
import { VfdMirrorCanvas, type MirrorStats } from '../components/VfdMirrorCanvas';

interface DashboardViewProps {
  status: DeviceStatus | null;
  connected: boolean;
  mode: TransportMode;
  usbBridgeReady?: boolean;
  latestPacketRef: React.MutableRefObject<VfdFramePacket | null>;
  frameVersionRef: React.MutableRefObject<number>;
  onSendCmd: (cmd: string, label: string) => void;
}

export function DashboardView({
  status,
  connected,
  mode,
  usbBridgeReady,
  latestPacketRef,
  frameVersionRef,
  onSendCmd,
}: DashboardViewProps) {
  const [smoothBuffer, setSmoothBuffer] = useState(false);
  const [showGrid, setShowGrid] = useState(true);
  const [flushNonce, setFlushNonce] = useState(0);
  const [wxPreview, setWxPreview] = useState<string>('off');
  const [mirrorStats, setMirrorStats] = useState<MirrorStats>({
    fps: 0,
    avgBytes: 0,
    seq: 0,
    lastFlags: 0,
    lastDtMs: 0,
    queued: 0,
    hasFrame: false,
  });

  const fire = (cmd: string, label: string) => {
    setFlushNonce((n) => n + 1);
    onSendCmd(cmd, label);
  };

  const activeApp = status ? APP_BY_ID.get(status.app) : undefined;
  const heapKb = status?.heap ? Math.round(status.heap / 1024) : 0;
  const isGray4 = status?.grayMode !== undefined ? status.grayMode !== 0 : Boolean(mirrorStats.isGray2);
  const bamHzNum = status?.bamHz && status.bamHz > 0 ? Math.round(status.bamHz) : 75;
  const activeWxKey = status?.wxDemoKey ?? wxPreview;
  const WX_DEMO_ITEMS: Array<{ key: string; label: string }> = [
    { key: 'sunny', label: '晴天日晕' },
    { key: 'cloudy', label: '多云体积云' },
    { key: 'overcast', label: '阴天厚云' },
    { key: 'light_rain', label: '小雨' },
    { key: 'storm', label: '暴雨雷暴' },
    { key: 'light_snow', label: '小雪' },
    { key: 'heavy_snow', label: '大雪积雪' },
    { key: 'fog', label: '大雾柔光' },
    { key: 'clear_night', label: '晴夜弯月' },
  ];
  const triggerWxDemo = (key: string, label: string) => {
    setWxPreview(key);
    fire(`WXDEMO:${key}`, key === 'off' ? '已恢复真实天气' : `天气试播：${label}`);
  };

  return (
    <div className="space-y-4">
      {/* Live VFD Mirror Card */}
      <section className="studio-card p-4 sm:p-5">
        <div className="mb-3 flex flex-wrap items-center justify-between gap-2">
          <div className="flex items-center gap-2.5">
            <span className="inline-block h-2 w-2 rounded-full bg-[var(--accent)]" />
            <h2 className="text-sm font-semibold tracking-wide">
              实时 505nm 玻璃镜像
            </h2>
            <span className="rounded bg-[var(--surface-alt)] px-2 py-0.5 font-mono text-[11px] text-[var(--text-muted)]">
              253×63 · GP1247AI
            </span>
            {activeApp && (
              <span className="rounded bg-[var(--accent-soft)] px-2 py-0.5 text-[11px] font-medium text-[var(--accent)]">
                {activeApp.label} · {activeApp.enLabel}
              </span>
            )}
            <button
              type="button"
              onClick={() => fire(isGray4 ? 'G:0' : 'G:1', isGray4 ? '已切回 1-BIT 60FPS 模式' : '已切换为 4-GRAY 75Hz 真四级灰度')}
              title="点击热切换 2-bit BAM 四级灰度与 1-bit 高速模式"
              className={`cursor-pointer rounded border px-2 py-0.5 font-mono text-[11px] font-semibold transition ${
                isGray4
                  ? 'border-[var(--teal)] bg-[var(--surface-alt)] text-[var(--teal)] hover:opacity-85'
                  : 'border-[var(--border)] bg-[var(--surface-alt)] text-[var(--text-muted)] hover:border-[var(--accent)] hover:text-[var(--text)]'
              }`}
            >
              {isGray4 ? `4-GRAY ${bamHzNum}Hz` : '1-BIT 60FPS'}
            </button>
          </div>

          <div className="flex flex-wrap items-center gap-3 text-xs text-[var(--text-muted)]">
            <span className="font-mono text-[var(--teal)]">
              {connected && mirrorStats.hasFrame
                ? `${mode === 'usb' && usbBridgeReady ? 'USB 60FPS · COM 直连' : 'WS :81'} · ${mirrorStats.isGray2 ? '2B-' : ''}${(mirrorStats.lastFlags & 1) === 1 ? 'XOR-RLE' : 'FULL'} · ${mirrorStats.fps.toFixed(1)} fps · ${(mirrorStats.avgBytes / 1024).toFixed(2)} KB/帧`
                : mode === 'usb' && !usbBridgeReady && connected
                  ? 'USB 串口日志模式'
                  : '等待视频流…'}
            </span>
            <label className="inline-flex cursor-pointer items-center gap-1.5 select-none">
              <input
                type="checkbox"
                checked={showGrid}
                onChange={(e) => setShowGrid(e.target.checked)}
                className="accent-[var(--accent)]"
              />
              栅格
            </label>
            <label className="inline-flex cursor-pointer items-center gap-1.5 select-none">
              <input
                type="checkbox"
                checked={smoothBuffer}
                onChange={(e) => setSmoothBuffer(e.target.checked)}
                className="accent-[var(--accent)]"
              />
              平滑缓冲
              <InfoTip
                title="0 延迟跟手 vs 轻平滑缓冲"
                text="默认关闭：收到二进制帧立即绘制到 Canvas，按键/切页零额外延迟。开启后启用最多 4 帧（≤65ms）小环形缓冲，可在热点聚包时观感更柔顺；按下任意虚拟按键会自动瞬间清空缓冲。"
              />
            </label>
          </div>
        </div>

        <VfdMirrorCanvas
          latestPacketRef={latestPacketRef}
          frameVersionRef={frameVersionRef}
          smoothBuffer={smoothBuffer}
          flushNonce={flushNonce}
          showGrid={showGrid}
          onStats={setMirrorStats}
        />

        {/* Virtual controls row */}
        <div className="mt-4 flex flex-wrap items-center justify-between gap-3">
          <div className="flex flex-wrap items-center gap-2">
            <span className="mr-1 font-mono text-[11px] uppercase tracking-wider text-[var(--text-muted)]">
              SW3 拨轮
            </span>
            <button className="studio-btn" onClick={() => fire('K:longleft', '拨轮长左')} title="长拨左">
              « 长左
            </button>
            <button className="studio-btn" onClick={() => fire('K:left', '拨轮左拨')}>
              <ChevronLeft className="h-4 w-4" /> 左
            </button>
            <button className="studio-btn studio-btn-primary" onClick={() => fire('K:ok', '拨轮短按 OK')}>
              <CircleDot className="h-4 w-4" /> OK
            </button>
            <button className="studio-btn" onClick={() => fire('K:double', '拨轮双击')}>
              双击
            </button>
            <button className="studio-btn" onClick={() => fire('K:longok', '拨轮长按 OK')}>
              长按
            </button>
            <button className="studio-btn" onClick={() => fire('K:right', '拨轮右拨')}>
              右 <ChevronRight className="h-4 w-4" />
            </button>
            <button className="studio-btn" onClick={() => fire('K:longright', '拨轮长右')}>
              长右 »
            </button>
          </div>

          <div className="flex flex-wrap items-center gap-2">
            <span className="mr-1 font-mono text-[11px] uppercase tracking-wider text-[var(--text-muted)]">
              SW2 侧键
            </span>
            <button className="studio-btn" onClick={() => fire('S:single', 'SW2 单击')}>单击</button>
            <button className="studio-btn" onClick={() => fire('S:double', 'SW2 双击（通知）')}>双击</button>
            <button className="studio-btn" onClick={() => fire('S:long', 'SW2 长按')}>长按</button>
          </div>
        </div>
      </section>

      {/* #FW-39 / #STUDIO-07: Single-click live weather FX preview (NO auto-cycle button!) */}
      <section className="studio-card px-4 py-3.5 sm:px-5">
        <div className="mb-2.5 flex flex-wrap items-center justify-between gap-2">
          <div className="flex items-center gap-2">
            <CloudSun className="h-4 w-4 text-[var(--accent)]" />
            <h3 className="text-sm font-semibold">实机天气特效试播</h3>
            <span className="rounded bg-[var(--surface-alt)] px-2 py-0.5 text-[11px] text-[var(--text-muted)]">
              不写 NVS · 自动切至时钟主表盘
            </span>
          </div>
          <div className="flex flex-wrap items-center gap-2">
            <button
              type="button"
              onClick={() => fire('FX:COLDSTART', '已触发老式荧光管冷启动启辉')}
              className="studio-btn whitespace-nowrap px-2.5 py-1 text-xs"
            >
              ⚡ 试播老式启辉
            </button>
            <button
              type="button"
              onClick={() => fire('FX:EMP', '已注入 EMP 电磁干扰脉冲')}
              className="studio-btn whitespace-nowrap px-2.5 py-1 text-xs"
            >
              📡 注入 EMP 脉冲
            </button>
            <button
              type="button"
              onClick={() => triggerWxDemo('off', '恢复真实天气')}
              className={`studio-btn whitespace-nowrap px-2.5 py-1 text-xs ${
                activeWxKey === 'off' ? '' : 'studio-btn-primary'
              }`}
            >
              <RotateCcw className="h-3.5 w-3.5" /> 恢复真实天气
            </button>
          </div>
        </div>
        <div className="flex flex-wrap gap-2">
          {WX_DEMO_ITEMS.map((item) => {
            const active = activeWxKey === item.key;
            return (
              <button
                key={item.key}
                type="button"
                onClick={() => triggerWxDemo(item.key, item.label)}
                className={`studio-btn whitespace-nowrap px-2.5 py-1.5 text-xs ${
                  active ? 'studio-btn-primary' : ''
                }`}
              >
                {item.label}
              </button>
            );
          })}
        </div>
      </section>

      {/* Rolling telemetry strip powered by @number-flow/react */}
      <section className="grid grid-cols-2 gap-3 sm:grid-cols-4 xl:grid-cols-7">
        <MetricCard
          icon={<Gauge className="h-3.5 w-3.5" />}
          label="镜像帧率"
          value={mirrorStats.hasFrame ? mirrorStats.fps : (status?.fps ?? 0)}
          suffix=" fps"
          format={{ maximumFractionDigits: 1, minimumFractionDigits: 1 }}
          animate={false}
        />
        <MetricCard
          icon={<Thermometer className="h-3.5 w-3.5" />}
          label="室内温度"
          value={status?.temp ?? 0}
          suffix=" °C"
          format={{ maximumFractionDigits: 1, minimumFractionDigits: 1 }}
        />
        <MetricCard
          icon={<Droplets className="h-3.5 w-3.5" />}
          label="室内湿度"
          value={status?.rh ?? 0}
          suffix=" %"
          format={{ maximumFractionDigits: 0 }}
        />
        <MetricCard
          icon={<Sun className="h-3.5 w-3.5" />}
          label="荧光亮度"
          value={status?.brightness ?? 0}
          suffix="/500"
          format={{ maximumFractionDigits: 0 }}
        />
        <MetricCard
          icon={<Radar className="h-3.5 w-3.5" />}
          label="雷达距离"
          value={status?.detectCm ?? 0}
          suffix=" cm"
          format={{ maximumFractionDigits: 0 }}
          animate={false}
        />
        <MetricCard
          icon={<Cpu className="h-3.5 w-3.5" />}
          label="SoC 温度"
          value={status?.socTemp ?? 0}
          suffix=" °C"
          format={{ maximumFractionDigits: 1, minimumFractionDigits: 1 }}
          animate={false}
        />
        <MetricCard
          icon={<Users className="h-3.5 w-3.5" />}
          label={status?.bili?.enabled ? 'B站粉丝' : '空闲 Heap'}
          value={status?.bili?.enabled ? (status.bili.follower ?? 0) : heapKb}
          suffix={status?.bili?.enabled ? '' : ' KB'}
          format={{ maximumFractionDigits: 0 }}
          animate={false}
        />
      </section>

      {/* 12-app quick switch + boot intro / wake FX */}
      <section className="studio-card p-4 sm:p-5">
        <div className="mb-3 flex flex-wrap items-center justify-between gap-2">
          <div className="flex items-center gap-2">
            <Grid2x2 className="h-4 w-4 text-[var(--accent)]" />
            <h3 className="text-sm font-semibold">12 页零延迟一键切换</h3>
          </div>
          <div className="flex flex-wrap items-center gap-2">
            <button
              className="studio-btn"
              onClick={() => fire('B:1', '试播开机动画')}
            >
              <Play className="h-3.5 w-3.5 text-[var(--accent)]" /> 试播开机动画
            </button>
            <button
              className="studio-btn"
              onClick={() => fire('W:1', '试播亮屏动效')}
            >
              <Sparkles className="h-3.5 w-3.5 text-[var(--teal)]" /> 试播亮屏动效
            </button>
            <button
              className="studio-btn"
              onClick={() => {
                const next = status?.uiTheme === 1 ? 0 : 1;
                fire(`T:${next}`, next === 1 ? '切换至莱茵主题' : '切换至 M3E 主题');
              }}
            >
              板端主题：{status?.uiTheme === 1 ? '莱茵' : 'M3E'}
            </button>
            <button
              className="studio-btn"
              onClick={() => {
                const next = status?.lang === 1 ? 0 : 1;
                fire(`L:${next}`, next === 1 ? '切换至 English' : '切换至中文');
              }}
            >
              语言：{status?.lang === 1 ? 'EN' : '中文'}
            </button>
          </div>
        </div>

        <div className="grid grid-cols-2 gap-2 sm:grid-cols-3 lg:grid-cols-6">
          {VFD_APPS.map((app) => {
            const active = status?.app === app.id;
            return (
              <button
                key={app.id}
                onClick={() => fire(`A:${app.id}`, `切换至 ${app.label}`)}
                className={`group flex flex-col items-start rounded-lg border px-3 py-2.5 text-left transition ${
                  active
                    ? 'border-[var(--accent)] bg-[var(--accent-soft)]'
                    : 'border-[var(--border)] bg-[var(--surface-alt)] hover:border-[var(--border-strong)] hover:bg-[var(--surface-hover)]'
                }`}
              >
                <div className="flex w-full items-center justify-between">
                  <span className={`text-sm font-semibold ${active ? 'text-[var(--accent)]' : ''}`}>
                    {app.label}
                  </span>
                  <span className="font-mono text-[10px] text-[var(--text-muted)]">
                    #{app.id}
                  </span>
                </div>
                <div className="mt-0.5 flex w-full items-center justify-between text-[11px] text-[var(--text-muted)]">
                  <span>{app.enLabel}</span>
                  <span>{app.short}</span>
                </div>
              </button>
            );
          })}
        </div>
      </section>
    </div>
  );
}

function MetricCard({
  icon,
  label,
  value,
  suffix,
  format,
  animate = true,
}: {
  icon: React.ReactNode;
  label: string;
  value: number;
  suffix: string;
  format: Format;
  animate?: boolean;
}) {
  const safeVal = Number.isFinite(value) ? value : 0;
  return (
    <div className="studio-card px-3.5 py-3">
      <div className="flex items-center gap-1.5 text-[11px] font-medium text-[var(--text-muted)]">
        {icon}
        <span>{label}</span>
      </div>
      <div className="mt-1.5 font-mono text-xl font-semibold tabular-nums">
        {animate ? (
          <NumberFlow value={safeVal} format={format} suffix={suffix} />
        ) : (
          <span>
            {safeVal.toLocaleString('en-US', format)}
            {suffix}
          </span>
        )}
      </div>
    </div>
  );
}
