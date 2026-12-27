import { useEffect, useState } from 'react';
import {
  DndContext,
  KeyboardSensor,
  PointerSensor,
  closestCenter,
  useSensor,
  useSensors,
  type DragEndEvent,
} from '@dnd-kit/core';
import {
  SortableContext,
  arrayMove,
  sortableKeyboardCoordinates,
  useSortable,
  verticalListSortingStrategy,
} from '@dnd-kit/sortable';
import { CSS } from '@dnd-kit/utilities';
import { CloudSun, Columns2, Eye, EyeOff, GripVertical, Layers, RefreshCw, RotateCcw, Rows2, Save, Search, SlidersHorizontal, Square, Wifi } from 'lucide-react';
import { APP_BY_ID, DEFAULT_PAGE_ORDER } from '../constants/apps';
import type { DeviceStatus, SummaryCardItem } from '../transport/types';
import { InfoTip } from '../components/InfoTip';
import { CardPluginPanel } from '../components/CardPluginPanel';
import { TodoManagerCard } from '../components/TodoManagerCard';
import { isTauri, tauriInvoke } from '../transport/tauriEnv';

const DEFAULT_SUMMARY_ORDER = [0, 1, 2, 3];

const EMPTY_CARDS: SummaryCardItem[] = [
  { slot: 0, title: '', value: '', sub: '' },
  { slot: 1, title: '', value: '', sub: '' },
  { slot: 2, title: '', value: '', sub: '' },
  { slot: 3, title: '', value: '', sub: '' },
];

const SUMMARY_LAYOUTS: Array<{
  id: 0 | 1 | 2;
  name: string;
  badge: string;
  desc: string;
  icon: React.ReactNode;
}> = [
  {
    id: 0,
    name: '双卡并排',
    badge: '推荐 · 2 页',
    desc: '左右并排 2 张瑞士海报卡',
    icon: <Columns2 className="h-4 w-4" />,
  },
  {
    id: 1,
    name: '上下双栏',
    badge: '2 页 × 2 行',
    desc: '适合长标题与长副文案',
    icon: <Rows2 className="h-4 w-4" />,
  },
  {
    id: 2,
    name: '单卡巨幕',
    badge: '4 页 × 1 卡',
    desc: '超大数字单槽独占展示',
    icon: <Square className="h-4 w-4" />,
  },
];

function isValidSummaryOrder(arr?: number[]): arr is number[] {
  if (!arr || arr.length !== 4) return false;
  const s = new Set(arr);
  return s.size === 4 && [0, 1, 2, 3].every((n) => s.has(n));
}

function SortableSummaryCardItem({
  slot,
  posIdx,
  layout,
  card,
  onChange,
  onSaveCard,
}: {
  slot: number;
  posIdx: number;
  layout: 0 | 1 | 2;
  card: SummaryCardItem;
  onChange: (slot: number, field: 'title' | 'value' | 'sub', val: string) => void;
  onSaveCard: (slot: number) => void;
}) {
  const { attributes, listeners, setNodeRef, transform, transition, isDragging } = useSortable({ id: slot });
  const style: React.CSSProperties = {
    transform: CSS.Transform.toString(transform),
    transition,
    zIndex: isDragging ? 20 : undefined,
  };
  const pageTag =
    layout === 2
      ? `第 ${posIdx + 1}/4 页`
      : `第 ${Math.floor(posIdx / 2) + 1}/2 页 · ${posIdx % 2 === 0 ? (layout === 0 ? '左' : '上') : layout === 0 ? '右' : '下'}`;

  return (
    <div
      ref={setNodeRef}
      style={style}
      className={`rounded-lg border p-3 transition ${
        isDragging
          ? 'border-[var(--accent)] bg-[var(--surface)] shadow-lg'
          : 'border-[var(--border)] bg-[var(--surface-alt)]'
      }`}
    >
      <div className="mb-2 flex items-center gap-2">
        <button
          type="button"
          {...attributes}
          {...listeners}
          className="cursor-grab rounded p-1 text-[var(--text-muted)] hover:bg-[var(--surface-hover)] hover:text-[var(--accent)] active:cursor-grabbing"
          aria-label="拖拽排序摘要卡"
        >
          <GripVertical className="h-4 w-4" />
        </button>
        <span className="rounded bg-[var(--accent-soft)] px-1.5 py-0.5 font-mono text-[10px] font-semibold text-[var(--accent)]">
          槽位 S{slot + 1}
        </span>
        <span className="font-mono text-[11px] text-[var(--text-muted)]">{pageTag}</span>
        <button
          type="button"
          className="studio-btn ml-auto px-2 py-1 text-[11px]"
          onClick={() => onSaveCard(slot)}
        >
          <Save className="h-3 w-3" /> 保存此卡
        </button>
      </div>
      <div className="grid grid-cols-1 gap-2 sm:grid-cols-3">
        <input
          type="text"
          value={card.title}
          onChange={(e) => onChange(slot, 'title', e.target.value)}
          placeholder="标题（如 宿舍电费）"
          className="studio-input text-xs"
        />
        <input
          type="text"
          value={card.value}
          onChange={(e) => onChange(slot, 'value', e.target.value)}
          placeholder="数值（如 12.8 元）"
          className="studio-input font-mono text-xs"
        />
        <input
          type="text"
          value={card.sub}
          onChange={(e) => onChange(slot, 'sub', e.target.value)}
          placeholder="副文案（如 约 4.2 天）"
          className="studio-input text-xs"
        />
      </div>
    </div>
  );
}

interface LayoutViewProps {
  status: DeviceStatus | null;
  onPostApi: (path: string, params: Record<string, string | number | boolean>, label: string) => Promise<void>;
  onSendCmd: (cmd: string, label: string) => void;
}

function SortablePageItem({ id, index }: { id: number; index: number }) {
  const { attributes, listeners, setNodeRef, transform, transition, isDragging } = useSortable({ id });
  const meta = APP_BY_ID.get(id);

  const style: React.CSSProperties = {
    transform: CSS.Transform.toString(transform),
    transition,
    zIndex: isDragging ? 20 : undefined,
  };

  return (
    <div
      ref={setNodeRef}
      style={style}
      className={`flex items-center gap-3 rounded-lg border px-3.5 py-2.5 transition ${
        isDragging
          ? 'border-[var(--accent)] bg-[var(--surface)] shadow-lg'
          : 'border-[var(--border)] bg-[var(--surface-alt)]'
      }`}
    >
      <button
        type="button"
        {...attributes}
        {...listeners}
        className="cursor-grab rounded p-1 text-[var(--text-muted)] hover:bg-[var(--surface-hover)] hover:text-[var(--accent)] active:cursor-grabbing"
        aria-label="拖拽排序"
      >
        <GripVertical className="h-4 w-4" />
      </button>
      <span className="flex h-6 w-6 items-center justify-center rounded bg-[var(--accent-soft)] font-mono text-xs font-semibold text-[var(--accent)]">
        {index + 1}
      </span>
      <div className="flex-1">
        <div className="text-sm font-semibold">{meta?.label ?? `页面 #${id}`}</div>
        <div className="text-[11px] text-[var(--text-muted)]">
          {meta?.enLabel ?? 'APP'} · {meta?.short ?? ''}
        </div>
      </div>
      <span className="font-mono text-xs text-[var(--text-muted)]">id={id}</span>
    </div>
  );
}

export function LayoutView({ status, onPostApi, onSendCmd }: LayoutViewProps) {
  const [order, setOrder] = useState<number[]>(DEFAULT_PAGE_ORDER);
  const [dirty, setDirty] = useState(false);
  const [manualLevel, setManualLevel] = useState(6);
  const [buzVol, setBuzVol] = useState(2);
  const [wifiSsid, setWifiSsid] = useState('');
  const [wifiPass, setWifiPass] = useState('');
  const [wxCity, setWxCity] = useState('');
  const [wxSource, setWxSource] = useState<0 | 1>(1);
  const [qwHost, setQwHost] = useState('');
  const [qwKey, setQwKey] = useState('');
  const [qwLocId, setQwLocId] = useState('');
  const [showQwKey, setShowQwKey] = useState(false);
  const [cityQuery, setCityQuery] = useState('');
  const [citySearching, setCitySearching] = useState(false);
  const [cityResults, setCityResults] = useState<
    Array<{ name: string; adm1: string; adm2: string; country: string; lat: number; lon: number; locId: string }>
  >([]);
  const [wxPrimed, setWxPrimed] = useState(false);
  const [summaryLayout, setSummaryLayout] = useState<0 | 1 | 2>(0);
  const [summaryOrder, setSummaryOrder] = useState<number[]>(DEFAULT_SUMMARY_ORDER);
  const [summaryDirty, setSummaryDirty] = useState(false);
  const [cards, setCards] = useState<SummaryCardItem[]>(EMPTY_CARDS);
  const [cardsLoaded, setCardsLoaded] = useState(false);

  useEffect(() => {
    if (!dirty && status?.pageOrder && status.pageOrder.length === 5) {
      setOrder(status.pageOrder);
    }
    if (!summaryDirty) {
      if (status?.summaryLayout === 0 || status?.summaryLayout === 1 || status?.summaryLayout === 2) {
        setSummaryLayout(status.summaryLayout);
      }
      if (isValidSummaryOrder(status?.summaryOrder)) {
        setSummaryOrder([...status.summaryOrder]);
      }
    }
    if (!cardsLoaded && status?.cards && status.cards.length === 4) {
      setCards(
        [0, 1, 2, 3].map((slot) => {
          const hit = status.cards!.find((c) => c.slot === slot);
          return hit
            ? { slot, title: hit.title ?? '', value: hit.value ?? '', sub: hit.sub ?? '' }
            : { slot, title: '', value: '', sub: '' };
        }),
      );
      setCardsLoaded(true);
    }
    if (typeof status?.manualLevel === 'number') setManualLevel(status.manualLevel);
    if (typeof status?.buzVol === 'number') setBuzVol(status.buzVol);
    if (status?.ssid && !wifiSsid) setWifiSsid(status.ssid);
    if (status?.wxCity && !wxCity) setWxCity(status.wxCity);
    if (status && !wxPrimed) {
      if (status.wxSrc === 0 || status.wxSrc === 1) setWxSource(status.wxSrc);
      if (status.qwHost) setQwHost(status.qwHost);
      if (status.qwLocId) setQwLocId(status.qwLocId);
      setWxPrimed(true);
    }
  }, [status, dirty, summaryDirty, cardsLoaded, wxPrimed, wifiSsid, wxCity]);

  const sensors = useSensors(
    useSensor(PointerSensor, { activationConstraint: { distance: 4 } }),
    useSensor(KeyboardSensor, { coordinateGetter: sortableKeyboardCoordinates }),
  );

  const handleDragEnd = (event: DragEndEvent) => {
    const { active, over } = event;
    if (!over || active.id === over.id) return;
    setOrder((prev) => {
      const oldIdx = prev.indexOf(Number(active.id));
      const newIdx = prev.indexOf(Number(over.id));
      if (oldIdx < 0 || newIdx < 0) return prev;
      setDirty(true);
      return arrayMove(prev, oldIdx, newIdx);
    });
  };

  const syncOrder = async () => {
    await onPostApi(
      '/api/settings',
      { pageOrder: order.join(',') },
      `主页循环顺序已同步: [${order.join(', ')}]`,
    );
    setDirty(false);
  };

  const resetOrder = () => {
    setOrder([...DEFAULT_PAGE_ORDER]);
    setDirty(true);
  };

  const handleSummaryDragEnd = (event: DragEndEvent) => {
    const { active, over } = event;
    if (!over || active.id === over.id) return;
    setSummaryOrder((prev) => {
      const oldIdx = prev.indexOf(Number(active.id));
      const newIdx = prev.indexOf(Number(over.id));
      if (oldIdx < 0 || newIdx < 0) return prev;
      setSummaryDirty(true);
      return arrayMove(prev, oldIdx, newIdx);
    });
  };

  const applySummaryLayout = async (nextLayout: 0 | 1 | 2) => {
    setSummaryLayout(nextLayout);
    await onPostApi(
      '/api/settings',
      { summaryLayout: nextLayout, summaryOrder: summaryOrder.join(',') },
      `摘要布局已切换为「${SUMMARY_LAYOUTS[nextLayout].name}」`,
    );
    setSummaryDirty(false);
  };

  const syncSummaryOrder = async () => {
    await onPostApi(
      '/api/settings',
      { summaryLayout, summaryOrder: summaryOrder.join(',') },
      `摘要卡布局与顺序已同步: [${summaryOrder.join(', ')}]`,
    );
    setSummaryDirty(false);
  };

  const handleCardChange = (slot: number, field: 'title' | 'value' | 'sub', val: string) => {
    setCards((prev) => prev.map((c) => (c.slot === slot ? { ...c, [field]: val } : c)));
  };

  const saveCardSlot = async (slot: number) => {
    const c = cards.find((it) => it.slot === slot);
    if (!c) return;
    await onPostApi(
      `/api/card/${slot}`,
      { slot, title: c.title, value: c.value, sub: c.sub },
      `摘要槽 S${slot + 1} 已写入设备`,
    );
  };

  const handleCitySearch = async () => {
    const q = cityQuery.trim() || wxCity.trim();
    if (!q) return;
    setCitySearching(true);
    try {
      if (isTauri()) {
        const j = await tauriInvoke<{
          results?: Array<{ name: string; adm1: string; adm2: string; country: string; lat: number; lon: number; locId: string }>;
        }>('city_search', {
          q,
          source: wxSource,
          qwHost: qwHost.trim() || null,
          qwKey: qwKey.trim() || null,
        });
        setCityResults(Array.isArray(j.results) ? j.results : []);
      } else {
        const qs = new URLSearchParams({
          q,
          source: String(wxSource),
          ...(qwHost.trim() ? { qwHost: qwHost.trim() } : {}),
          ...(qwKey.trim() ? { qwKey: qwKey.trim() } : {}),
        });
        const res = await fetch(`/studio-api/city-search?${qs.toString()}`, { cache: 'no-store' });
        const j = (await res.json()) as {
          results?: Array<{ name: string; adm1: string; adm2: string; country: string; lat: number; lon: number; locId: string }>;
        };
        setCityResults(Array.isArray(j.results) ? j.results : []);
      }
    } catch {
      setCityResults([]);
    } finally {
      setCitySearching(false);
    }
  };

  return (
    <div className="grid gap-4 lg:grid-cols-2">
      {/* dnd-kit drag-and-drop page order editor */}
      <section className="studio-card p-5">
        <div className="mb-4 flex flex-wrap items-center justify-between gap-2">
          <div>
            <div className="flex items-center gap-1.5">
              <h2 className="text-sm font-semibold">主环 5 页顺序编排</h2>
              <InfoTip
                title="SW3 拨轮循环顺序"
                text="拖动左侧手柄可自由调整拨轮左右切换的主页面顺序，点击「同步到设备」后将通过 /api/settings 写入 ESP32-S3 NVS v22 持久化保存。"
              />
            </div>
            <p className="mt-0.5 text-xs text-[var(--text-muted)]">
              使用 <span className="font-mono">@dnd-kit</span> 拖拽调整，支持键盘方向键操作
            </p>
          </div>
          {dirty && (
            <span className="rounded bg-[var(--accent-soft)] px-2 py-0.5 text-[11px] font-medium text-[var(--accent)]">
              有未保存更改
            </span>
          )}
        </div>

        <DndContext sensors={sensors} collisionDetection={closestCenter} onDragEnd={handleDragEnd}>
          <SortableContext items={order} strategy={verticalListSortingStrategy}>
            <div className="space-y-2">
              {order.map((id, idx) => (
                <SortablePageItem key={id} id={id} index={idx} />
              ))}
            </div>
          </SortableContext>
        </DndContext>

        <div className="mt-4 flex flex-wrap items-center gap-2">
          <button className="studio-btn studio-btn-primary" onClick={() => void syncOrder()}>
            <Save className="h-4 w-4" /> 同步到设备
          </button>
          <button className="studio-btn" onClick={resetOrder}>
            <RotateCcw className="h-4 w-4" /> 恢复默认
          </button>
          <span className="ml-auto font-mono text-[11px] text-[var(--text-muted)]">
            pageOrder={order.join(',')}
          </span>
        </div>
      </section>

      {/* Display / Theme / Audio quick controls */}
      <section className="studio-card p-5 space-y-5">
        <div className="flex items-center gap-2">
          <SlidersHorizontal className="h-4 w-4 text-[var(--accent)]" />
          <h2 className="text-sm font-semibold">显示、主题与声效参数</h2>
        </div>

        {/* Theme + Language + 24h */}
        <div className="grid grid-cols-1 gap-3 sm:grid-cols-3">
          <div className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-3">
            <div className="mb-2 text-[11px] font-medium text-[var(--text-muted)]">板端 UI 主题</div>
            <div className="flex gap-1.5">
              <button
                className={`studio-btn flex-1 text-xs ${status?.uiTheme === 1 ? 'studio-btn-primary' : ''}`}
                onClick={() => onSendCmd('T:1', '板端主题切换为莱茵《孤星》')}
              >
                莱茵
              </button>
              <button
                className={`studio-btn flex-1 text-xs ${status?.uiTheme === 0 ? 'studio-btn-primary' : ''}`}
                onClick={() => onSendCmd('T:0', '板端主题切换为 M3E')}
              >
                M3E
              </button>
            </div>
          </div>

          <div className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-3">
            <div className="mb-2 text-[11px] font-medium text-[var(--text-muted)]">系统语言</div>
            <div className="flex gap-1.5">
              <button
                className={`studio-btn flex-1 text-xs ${status?.lang === 0 ? 'studio-btn-primary' : ''}`}
                onClick={() => onSendCmd('L:0', '板端语言切换为中文')}
              >
                中文
              </button>
              <button
                className={`studio-btn flex-1 text-xs ${status?.lang === 1 ? 'studio-btn-primary' : ''}`}
                onClick={() => onSendCmd('L:1', '板端语言切换为 EN')}
              >
                EN
              </button>
            </div>
          </div>

          <div className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-3">
            <div className="mb-2 text-[11px] font-medium text-[var(--text-muted)]">时钟制式</div>
            <div className="flex gap-1.5">
              <button
                className={`studio-btn flex-1 text-xs ${status?.clock24h !== false ? 'studio-btn-primary' : ''}`}
                onClick={() => void onPostApi('/api/settings', { clock24h: 1 }, '已启用 24 小时制')}
              >
                24H
              </button>
              <button
                className={`studio-btn flex-1 text-xs ${status?.clock24h === false ? 'studio-btn-primary' : ''}`}
                onClick={() => void onPostApi('/api/settings', { clock24h: 0 }, '已启用 12 小时制')}
              >
                12H
              </button>
            </div>
          </div>
        </div>

        {/* Brightness curve */}
        <div className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-4 space-y-3">
          <div className="flex items-center justify-between">
            <div className="flex items-center gap-1.5">
              <span className="text-xs font-semibold">自动亮度曲线与手动档位</span>
              <InfoTip
                title="LDR 自动调光曲线"
                text="开启后根据板载光敏电阻（LDR）实时照度自动在 minB..maxB 间平滑插值；关闭时采用 1..10 手动亮度档位（对应约 40..500 GP1247AI 荧光 PWM 占空比）。"
              />
            </div>
            <button
              className={`studio-btn text-xs ${status?.autoB ? 'studio-btn-primary' : ''}`}
              onClick={() =>
                void onPostApi(
                  '/api/settings',
                  { autoB: status?.autoB ? 0 : 1 },
                  status?.autoB ? '已关闭自动亮度' : '已开启自动亮度',
                )
              }
            >
              自动调光：{status?.autoB ? '开启' : '关闭'}
            </button>
          </div>
          <div className="flex items-center gap-3">
            <input
              type="range"
              min={1}
              max={10}
              value={manualLevel}
              onChange={(e) => setManualLevel(Number(e.target.value))}
              onMouseUp={() =>
                void onPostApi('/api/settings', { manualLevel }, `手动亮度档位已设为 L${manualLevel}`)
              }
              onTouchEnd={() =>
                void onPostApi('/api/settings', { manualLevel }, `手动亮度档位已设为 L${manualLevel}`)
              }
              className="flex-1 accent-[var(--accent)]"
            />
            <span className="w-16 text-right font-mono text-xs font-semibold">
              L{manualLevel} / 10
            </span>
          </div>
          <div className="flex flex-wrap gap-4 text-[11px] text-[var(--text-muted)]">
            <span>当前 PWM: <strong className="font-mono text-[var(--text)]">{status?.brightness ?? '--'}</strong></span>
            <span>环境照度: <strong className="font-mono text-[var(--text)]">{status?.ldrLux ?? '--'} lux</strong></span>
            <span>目标值: <strong className="font-mono text-[var(--text)]">{status?.autoTarget ?? '--'}</strong></span>
          </div>
        </div>

        {/* Buzzer & Boot intro */}
        <div className="grid grid-cols-1 gap-3 sm:grid-cols-2">
          <div className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-3.5 space-y-2.5">
            <div className="flex items-center justify-between text-xs font-semibold">
              <span>蜂鸣器音量</span>
              <span className="font-mono">{buzVol}/4</span>
            </div>
            <input
              type="range"
              min={0}
              max={4}
              value={buzVol}
              onChange={(e) => setBuzVol(Number(e.target.value))}
              onMouseUp={() =>
                void onPostApi('/api/settings', { buzVol }, `蜂鸣器音量设为 ${buzVol}`)
              }
              className="w-full accent-[var(--accent)]"
            />
            <div className="flex gap-2">
              <button
                className={`studio-btn flex-1 text-xs ${status?.buzClick ? 'studio-btn-primary' : ''}`}
                onClick={() =>
                  void onPostApi(
                    '/api/settings',
                    { buzClick: status?.buzClick ? 0 : 1 },
                    status?.buzClick ? '按键音已关闭' : '按键音已开启',
                  )
                }
              >
                按键音：{status?.buzClick ? '开' : '关'}
              </button>
              <button
                className={`studio-btn flex-1 text-xs ${status?.dndMute ? 'studio-btn-primary' : ''}`}
                onClick={() =>
                  void onPostApi(
                    '/api/settings',
                    { dndMute: status?.dndMute ? 0 : 1 },
                    status?.dndMute ? '免打扰静音已关闭' : '免打扰静音已开启',
                  )
                }
              >
                静音：{status?.dndMute ? '开' : '关'}
              </button>
            </div>
          </div>

          <div className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-3.5 space-y-2.5">
            <div className="flex items-center gap-1.5 text-xs font-semibold">
              <span>拨轮与动画偏好</span>
              <InfoTip
                title="PCB1 V2.2 拨轮方向"
                text="NVS v22 默认 wheelSwap=0 适配正式版 PCB1 V2.2（WS-001）。若你的 DIY 焊接反向，可切到 1 反转左右。"
              />
            </div>
            <div className="flex flex-col gap-2">
              <button
                className={`studio-btn justify-between text-xs ${status?.rhineBootAnim ? 'studio-btn-primary' : ''}`}
                onClick={() =>
                  void onPostApi(
                    '/api/settings',
                    { rhineBootAnim: status?.rhineBootAnim ? 0 : 1 },
                    status?.rhineBootAnim ? '已关闭莱茵开机大片' : '已开启莱茵开机大片',
                  )
                }
              >
                <span>莱茵开机大片</span>
                <span>{status?.rhineBootAnim ? '启用' : '关闭'}</span>
              </button>
              <button
                className="studio-btn justify-between text-xs"
                onClick={() =>
                  void onPostApi(
                    '/api/settings',
                    { wheelSwap: status?.wheelSwap === 1 ? 0 : 1 },
                    status?.wheelSwap === 1 ? '拨轮方向已恢复默认 (0)' : '拨轮左右已反转 (1)',
                  )
                }
              >
                <span>拨轮左右方向</span>
                <span className="font-mono">{status?.wheelSwap === 1 ? '反转 (1)' : '正常 (0)'}</span>
              </button>
            </div>
          </div>
        </div>

        {/* USB / Wi-Fi Network, City Search & QWeather API Provisioning (#STUDIO-05) */}
        <div className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-4 space-y-3">
          <div className="flex items-center gap-1.5 text-xs font-semibold">
            <Wifi className="h-3.5 w-3.5 text-[var(--accent)]" />
            <span>Wi-Fi 配网、城市搜索与和风天气 API（支持 USB 免配网直写）</span>
            <InfoTip
              title="纯 USB 串口配网 + 和风高精度"
              text="通过 USB 直连模式 (#FW-32 UsbBridge SET_KV) 可免 Wi-Fi 直接写入 SSID/密码、天气源、和风 API Host/Key 与城市 LocationID。和风 Key 留空将保留设备中已存密钥。"
            />
          </div>
          <div className="grid grid-cols-1 gap-2 sm:grid-cols-2">
            <input
              type="text"
              value={wifiSsid}
              onChange={(e) => setWifiSsid(e.target.value)}
              placeholder="Wi-Fi SSID"
              className="studio-input text-xs"
            />
            <input
              type="password"
              value={wifiPass}
              onChange={(e) => setWifiPass(e.target.value)}
              placeholder="Wi-Fi 密码（留空不改）"
              className="studio-input text-xs"
            />
          </div>

          {/* Weather Source Toggle */}
          <div className="flex flex-wrap items-center gap-2 pt-1">
            <CloudSun className="h-3.5 w-3.5 text-[var(--accent)]" />
            <span className="text-[11px] font-semibold">天气数据源：</span>
            <button
              type="button"
              onClick={() => setWxSource(0)}
              className={`studio-btn px-2.5 py-1 text-[11px] ${wxSource === 0 ? 'studio-btn-primary' : ''}`}
            >
              和风天气优先（Auto 回退）
            </button>
            <button
              type="button"
              onClick={() => setWxSource(1)}
              className={`studio-btn px-2.5 py-1 text-[11px] ${wxSource === 1 ? 'studio-btn-primary' : ''}`}
            >
              仅 Open-Meteo（免 Key）
            </button>
          </div>

          {/* City smart search */}
          <div className="flex gap-2">
            <input
              type="text"
              value={cityQuery}
              onChange={(e) => setCityQuery(e.target.value)}
              onKeyDown={(e) => { if (e.key === 'Enter') void handleCitySearch(); }}
              placeholder="搜索城市（如 上海 / 杭州 / 朝阳区）"
              className="studio-input flex-1 text-xs"
            />
            <button type="button" className="studio-btn text-xs" onClick={() => void handleCitySearch()}>
              <Search className="h-3.5 w-3.5" /> {citySearching ? '搜索中…' : '搜索城市'}
            </button>
          </div>
          {cityResults.length > 0 && (
            <div className="max-h-36 space-y-1 overflow-y-auto rounded-lg border border-[var(--border)] bg-[var(--surface)] p-1.5">
              {cityResults.map((c, idx) => (
                <button
                  key={`${c.name}-${c.locId}-${idx}`}
                  type="button"
                  onClick={() => {
                    setWxCity(c.name);
                    if (c.locId) setQwLocId(c.locId);
                    setCityResults([]);
                  }}
                  className="flex w-full items-center justify-between rounded px-2.5 py-1.5 text-left text-xs hover:bg-[var(--surface-alt)]"
                >
                  <span className="font-medium">
                    {c.name}{' '}
                    <span className="text-[var(--text-muted)]">
                      {[c.adm1, c.adm2, c.country].filter(Boolean).join(' · ')}
                    </span>
                  </span>
                  <span className="font-mono text-[10px] text-[var(--text-muted)]">
                    {c.locId ? `ID:${c.locId}` : `${c.lat.toFixed(2)},${c.lon.toFixed(2)}`}
                  </span>
                </button>
              ))}
            </div>
          )}

          {/* QWeather API Config */}
          <div className="grid grid-cols-1 gap-2 sm:grid-cols-3">
            <input
              type="text"
              value={wxCity}
              onChange={(e) => setWxCity(e.target.value)}
              placeholder="城市名（如 上海）"
              className="studio-input text-xs"
            />
            <input
              type="text"
              value={qwHost}
              onChange={(e) => setQwHost(e.target.value)}
              placeholder="和风 Host (如 devapi.qweather.com)"
              className="studio-input font-mono text-xs"
            />
            <input
              type="text"
              value={qwLocId}
              onChange={(e) => setQwLocId(e.target.value)}
              placeholder="Location ID (可选)"
              className="studio-input font-mono text-xs"
            />
          </div>
          <div className="flex items-center gap-2">
            <input
              type={showQwKey ? 'text' : 'password'}
              value={qwKey}
              onChange={(e) => setQwKey(e.target.value)}
              placeholder={status?.qwKeySet ? `已存密钥 ${status.qwKeyMask || '****'}（留空不覆盖）` : '和风 API Key (X-QW-Api-Key)'}
              className="studio-input flex-1 font-mono text-xs"
            />
            <button type="button" className="studio-btn px-2.5 text-xs" onClick={() => setShowQwKey((s) => !s)}>
              {showQwKey ? <EyeOff className="h-3.5 w-3.5" /> : <Eye className="h-3.5 w-3.5" />}
            </button>
          </div>

          <div className="flex flex-wrap gap-2">
            <button
              className="studio-btn studio-btn-primary text-xs"
              onClick={() => {
                const payload: Record<string, string | number> = { wxSource };
                if (wifiSsid.trim()) payload.wifiSsid = wifiSsid.trim();
                if (wifiPass.length > 0) payload.wifiPass = wifiPass;
                if (wxCity.trim()) payload.wxCity = wxCity.trim();
                if (qwHost.trim()) payload.qwHost = qwHost.trim();
                if (qwKey.trim()) payload.qwKey = qwKey.trim();
                if (qwLocId.trim()) payload.qwLocId = qwLocId.trim();
                void onPostApi('/api/settings', payload, '已写入网络 / 和风天气配置（如改 Wi-Fi 设备将自动重启）');
              }}
            >
              <Save className="h-3.5 w-3.5" /> 写入设备 NVS
            </button>
            <button
              type="button"
              className="studio-btn text-xs"
              onClick={() => void onPostApi('/api/settings', { wxRefresh: 1 }, '已触发设备立即刷新天气')}
            >
              <RefreshCw className="h-3.5 w-3.5" /> 立即刷新天气
            </button>
            <span className="self-center font-mono text-[11px] text-[var(--text-muted)]">
              SSID: {status?.ssid || '--'} · 城市: {status?.wxCity || '--'}
            </span>
          </div>
        </div>
      </section>

      {/* #STUDIO-04: Minus-One 05/06 Summary Cards visual layout & @dnd-kit editor */}
      <section className="studio-card p-5 lg:col-span-2">
        <div className="mb-4 flex flex-wrap items-center justify-between gap-2">
          <div>
            <div className="flex items-center gap-1.5">
              <Layers className="h-4 w-4 text-[var(--accent)]" />
              <h2 className="text-sm font-semibold">负一屏 05/06 摘要卡布局与编辑</h2>
              <InfoTip
                title="3 种布局 + 4 槽自由分组"
                text="NVS v23 新增 summaryLayout（0=双卡并排，1=上下双栏，2=单卡巨幕）与 summaryOrder[4]。双卡模式下拖动任意两张卡到前两位即可同屏排在「第 1 页」，同时支持 Wi-Fi / USB 双通道直接改写 4 槽卡片内容。"
              />
            </div>
            <p className="mt-0.5 text-xs text-[var(--text-muted)]">
              真实 2/4 等分分页条 · 告别假 /100 进度条 · 拖动卡片自由配对第 1 页 / 第 2 页
            </p>
          </div>
          {summaryDirty && (
            <span className="rounded bg-[var(--accent-soft)] px-2 py-0.5 text-[11px] font-medium text-[var(--accent)]">
              顺序待同步
            </span>
          )}
        </div>

        {/* 3 visual layout cards */}
        <div className="mb-4 grid grid-cols-1 gap-3 sm:grid-cols-3">
          {SUMMARY_LAYOUTS.map((m) => {
            const active = summaryLayout === m.id;
            return (
              <button
                key={m.id}
                type="button"
                onClick={() => void applySummaryLayout(m.id)}
                className={`flex flex-col gap-2 rounded-lg border p-3.5 text-left transition ${
                  active
                    ? 'border-[var(--accent)] bg-[var(--accent-soft)] shadow-sm'
                    : 'border-[var(--border)] bg-[var(--surface-alt)] hover:border-[var(--border-strong)]'
                }`}
              >
                <div className="flex items-center justify-between gap-2">
                  <span className="flex items-center gap-1.5 text-sm font-semibold">
                    <span className={active ? 'text-[var(--accent)]' : 'text-[var(--text-muted)]'}>{m.icon}</span>
                    {m.name}
                  </span>
                  <span className="rounded bg-[var(--surface)] px-1.5 py-0.5 font-mono text-[10px] text-[var(--text-muted)]">
                    {m.badge}
                  </span>
                </div>
                {/* Mini VFD schematic */}
                <div className="flex h-10 items-center justify-center rounded border border-[#1d3b38] bg-[#051616] p-1.5">
                  {m.id === 0 && (
                    <div className="flex h-full w-full items-center gap-1.5">
                      <div className="h-full flex-1 rounded-[2px] border border-[#62FFDE]/60 bg-[#62FFDE]/15" />
                      <div className="h-full w-px bg-[#62FFDE]/70" />
                      <div className="h-full flex-1 rounded-[2px] border border-[#62FFDE]/60 bg-[#62FFDE]/15" />
                    </div>
                  )}
                  {m.id === 1 && (
                    <div className="flex h-full w-full flex-col gap-1">
                      <div className="flex-1 rounded-[2px] border border-[#62FFDE]/60 bg-[#62FFDE]/15" />
                      <div className="flex-1 rounded-[2px] border border-[#62FFDE]/60 bg-[#62FFDE]/15" />
                    </div>
                  )}
                  {m.id === 2 && (
                    <div className="h-full w-full rounded-[2px] border border-[#62FFDE]/80 bg-[#62FFDE]/20" />
                  )}
                </div>
                <span className="text-[11px] text-[var(--text-muted)]">{m.desc}</span>
              </button>
            );
          })}
        </div>

        {/* Drag-and-drop 4 summary card editor */}
        <DndContext sensors={sensors} collisionDetection={closestCenter} onDragEnd={handleSummaryDragEnd}>
          <SortableContext items={summaryOrder} strategy={verticalListSortingStrategy}>
            <div className="grid grid-cols-1 gap-2.5 lg:grid-cols-2">
              {summaryOrder.map((slot, posIdx) => {
                const c = cards.find((it) => it.slot === slot) ?? { slot, title: '', value: '', sub: '' };
                return (
                  <SortableSummaryCardItem
                    key={slot}
                    slot={slot}
                    posIdx={posIdx}
                    layout={summaryLayout}
                    card={c}
                    onChange={handleCardChange}
                    onSaveCard={(s) => void saveCardSlot(s)}
                  />
                );
              })}
            </div>
          </SortableContext>
        </DndContext>

        <div className="mt-4 flex flex-wrap items-center gap-2">
          <button className="studio-btn studio-btn-primary" onClick={() => void syncSummaryOrder()}>
            <Save className="h-4 w-4" /> 同步布局与顺序
          </button>
          <button
            className="studio-btn"
            onClick={() => {
              setSummaryLayout(0);
              setSummaryOrder([...DEFAULT_SUMMARY_ORDER]);
              setSummaryDirty(true);
            }}
          >
            <RotateCcw className="h-4 w-4" /> 恢复默认双卡
          </button>
          <span className="ml-auto font-mono text-[11px] text-[var(--text-muted)]">
            summaryLayout={summaryLayout} · summaryOrder={summaryOrder.join(',')}
          </span>
        </div>
      </section>

      <CardPluginPanel onPostApi={onPostApi} />
      <TodoManagerCard status={status} onPostApi={onPostApi} />
    </div>
  );
}
