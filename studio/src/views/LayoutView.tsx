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
import {
  CloudSun,
  Columns2,
  Eye,
  EyeOff,
  GripVertical,
  Layers,
  LayoutGrid,
  RefreshCw,
  RotateCcw,
  Rows2,
  Save,
  Search,
  SlidersHorizontal,
  Square,
  Wifi,
} from 'lucide-react';
import { APP_BY_ID, DEFAULT_PAGE_ORDER } from '../constants/apps';
import type { DeviceStatus, SummaryCardItem } from '../transport/types';
import { InfoTip } from '../components/InfoTip';
import { CardPluginPanel } from '../components/CardPluginPanel';
import { LocalCardPluginsCard } from '../components/LocalCardPluginsCard';
import { TodoManagerCard } from '../components/TodoManagerCard';
import { isTauri, tauriInvoke } from '../transport/tauriEnv';

type LayoutSubTab = 'pages' | 'display' | 'network';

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
    desc: '左右并排 2 张卡片',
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
    desc: '超大数字单槽独占',
    icon: <Square className="h-4 w-4" />,
  },
];

const SOURCE_LABELS: Record<string, string> = {
  qweather: '和风 GeoAPI',
  'open-meteo': 'Open-Meteo',
  'offline-fallback': '本地城市库',
  'not-found': '未找到匹配城市',
};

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
          className="studio-btn ml-auto whitespace-nowrap px-2 py-1 text-[11px]"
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
  deviceIp?: string;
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

export function LayoutView({ status, deviceIp, onPostApi, onSendCmd }: LayoutViewProps) {
  const [subTab, setSubTab] = useState<LayoutSubTab>('pages');
  const [cloudSyncing, setCloudSyncing] = useState(false);
  const [cloudNote, setCloudNote] = useState<string | null>(null);
  const [order, setOrder] = useState<number[]>(DEFAULT_PAGE_ORDER);
  const [dirty, setDirty] = useState(false);
  const [manualLevel, setManualLevel] = useState(6);
  const [buzVol, setBuzVol] = useState(5);
  const [wifiSsid, setWifiSsid] = useState('');
  const [wifiPass, setWifiPass] = useState('');
  const [wxCity, setWxCity] = useState('');
  const [wxLat, setWxLat] = useState<number | null>(null);
  const [wxLon, setWxLon] = useState<number | null>(null);
  const [wxSource, setWxSource] = useState<0 | 1>(1);
  const [qwHost, setQwHost] = useState('');
  const [qwKey, setQwKey] = useState('');
  const [qwLocId, setQwLocId] = useState('');
  const [showQwKey, setShowQwKey] = useState(false);
  const [cityQuery, setCityQuery] = useState('');
  const [citySearching, setCitySearching] = useState(false);
  const [cityStatus, setCityStatus] = useState<{ ok: boolean; text: string } | null>(null);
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
    if (typeof status?.buzVol === 'number') setBuzVol(Math.max(0, Math.min(8, status.buzVol)));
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
    if (!q) {
      setCityStatus({ ok: false, text: '请输入城市或区县关键词，例如：枣庄市市中区 / 杭州市西湖区' });
      return;
    }
    setCitySearching(true);
    setCityStatus({ ok: true, text: `正在检索「${q}」…` });
    setCityResults([]);
    try {
      const data = isTauri()
        ? await tauriInvoke<{
            ok?: boolean;
            source?: string;
            error?: string | null;
            results?: Array<{ name: string; adm1: string; adm2: string; country: string; lat: number; lon: number; locId: string }>;
          }>('city_search', {
            q,
            source: wxSource,
            qwHost: qwHost.trim() || null,
            qwKey: qwKey.trim() || null,
          })
        : ((await (
            await fetch(
              `/studio-api/city-search?${new URLSearchParams({
                q,
                source: String(wxSource),
                ...(qwHost.trim() ? { qwHost: qwHost.trim() } : {}),
                ...(qwKey.trim() ? { qwKey: qwKey.trim() } : {}),
              }).toString()}`,
              { cache: 'no-store' },
            )
          ).json()) as {
            ok?: boolean;
            source?: string;
            error?: string | null;
            results?: Array<{ name: string; adm1: string; adm2: string; country: string; lat: number; lon: number; locId: string }>;
          });
      const list = Array.isArray(data.results) ? data.results : [];
      setCityResults(list);
      const srcTxt = SOURCE_LABELS[data.source ?? ''] ?? data.source ?? '检索完成';
      if (list.length > 0) {
        setCityStatus({
          ok: true,
          text: `命中 ${list.length} 条 · 来源：${srcTxt}${data.error ? `（和风提示：${data.error}）` : ''}`,
        });
      } else {
        setCityStatus({
          ok: false,
          text: data.error ? `未找到结果：${data.error}` : `未找到与「${q}」匹配的城市，请尝试缩短关键词或配置和风 API Key`,
        });
      }
    } catch (e) {
      setCityResults([]);
      setCityStatus({ ok: false, text: `搜索请求失败：${String(e)}` });
    } finally {
      setCitySearching(false);
    }
  };

  const SUB_TABS: Array<{ id: LayoutSubTab; label: string; icon: React.ReactNode }> = [
    { id: 'pages', label: '页面与负一屏', icon: <LayoutGrid className="h-3.5 w-3.5" /> },
    { id: 'display', label: '显示与声效', icon: <SlidersHorizontal className="h-3.5 w-3.5" /> },
    { id: 'network', label: '网络与天气', icon: <Wifi className="h-3.5 w-3.5" /> },
  ];

  return (
    <div className="space-y-4">
      {/* #STUDIO-07: Segmented 3-sub-tab bar — each screen fits cleanly without endless scrolling */}
      <div className="flex flex-wrap items-center gap-2">
        <div className="inline-flex rounded-xl border border-[var(--border)] bg-[var(--surface)] p-1">
          {SUB_TABS.map((t) => {
            const active = subTab === t.id;
            return (
              <button
                key={t.id}
                type="button"
                onClick={() => setSubTab(t.id)}
                className={`inline-flex items-center gap-1.5 whitespace-nowrap rounded-lg px-3.5 py-1.5 text-xs font-semibold transition ${
                  active
                    ? 'bg-[var(--accent)] text-[#0a0f12] shadow-sm'
                    : 'text-[var(--text-muted)] hover:bg-[var(--surface-hover)] hover:text-[var(--text)]'
                }`}
              >
                {t.icon}
                {t.label}
              </button>
            );
          })}
        </div>
        <span className="ml-auto hidden text-xs text-[var(--text-muted)] sm:inline">
          当前主题：{status?.uiTheme === 1 ? '莱茵' : 'M3E'} · 音量：{buzVol}/8 · 城市：{status?.wxCity || '--'}
        </span>
      </div>

      {/* Sub-tab 1: Pages & Briefing (balanced left/right equal height) */}
      {subTab === 'pages' && (
        <div className="space-y-4">
          <div className="grid gap-4 lg:grid-cols-12">
            {/* Left: Main 5-page ring order */}
            <section className="studio-card flex flex-col p-5 lg:col-span-5">
              <div className="mb-4 flex flex-wrap items-center justify-between gap-2">
                <div>
                  <div className="flex items-center gap-1.5">
                    <h2 className="text-sm font-semibold">主环 5 页顺序编排</h2>
                    <InfoTip
                      title="SW3 拨轮循环顺序"
                      text="拖动左侧手柄可自由调整拨轮左右切换的主页面顺序，点击「同步到设备」后将通过 /api/settings 写入 ESP32-S3 NVS 持久化保存。"
                    />
                  </div>
                  <p className="mt-0.5 text-xs text-[var(--text-muted)]">
                    支持拖拽与键盘方向键调整循环顺序
                  </p>
                </div>
                {dirty && (
                  <span className="whitespace-nowrap rounded bg-[var(--accent-soft)] px-2 py-0.5 text-[11px] font-medium text-[var(--accent)]">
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

              <div className="mt-auto flex flex-wrap items-center gap-2 pt-4">
                <button className="studio-btn studio-btn-primary whitespace-nowrap" onClick={() => void syncOrder()}>
                  <Save className="h-4 w-4" /> 同步到设备
                </button>
                <button className="studio-btn whitespace-nowrap" onClick={resetOrder}>
                  <RotateCcw className="h-4 w-4" /> 恢复默认
                </button>
                <span className="ml-auto font-mono text-[11px] text-[var(--text-muted)]">
                  [{order.join(',')}]
                </span>
              </div>
            </section>

            {/* Right: Minus-one 6-node summary layout & 4-card editor */}
            <section className="studio-card p-5 lg:col-span-7">
              <div className="mb-3 flex flex-wrap items-center justify-between gap-2">
                <div>
                  <div className="flex items-center gap-1.5">
                    <Layers className="h-4 w-4 text-[var(--accent)]" />
                    <h2 className="text-sm font-semibold">负一屏 6 节点 · 05/06 摘要卡编排</h2>
                    <InfoTip
                      title="3 种布局 + 4 槽自由分组"
                      text="支持双卡并排 / 上下双栏 / 单卡巨幕三种模式。拖动任意两张卡到前两位即可同屏显示在第 1 页。"
                    />
                  </div>
                  <p className="mt-0.5 text-xs text-[var(--text-muted)]">
                    2/4 等分分页指示 · 拖动卡片自由配对
                  </p>
                </div>
                {summaryDirty && (
                  <span className="whitespace-nowrap rounded bg-[var(--accent-soft)] px-2 py-0.5 text-[11px] font-medium text-[var(--accent)]">
                    顺序待同步
                  </span>
                )}
              </div>

              <div className="mb-3 grid grid-cols-1 gap-2 sm:grid-cols-3">
                {SUMMARY_LAYOUTS.map((m) => {
                  const active = summaryLayout === m.id;
                  return (
                    <button
                      key={m.id}
                      type="button"
                      onClick={() => void applySummaryLayout(m.id)}
                      className={`flex flex-col gap-1.5 rounded-lg border p-2.5 text-left transition ${
                        active
                          ? 'border-[var(--accent)] bg-[var(--accent-soft)] shadow-sm'
                          : 'border-[var(--border)] bg-[var(--surface-alt)] hover:border-[var(--border-strong)]'
                      }`}
                    >
                      <div className="flex items-center justify-between gap-1.5">
                        <span className="flex items-center gap-1 whitespace-nowrap text-xs font-semibold">
                          <span className={active ? 'text-[var(--accent)]' : 'text-[var(--text-muted)]'}>{m.icon}</span>
                          {m.name}
                        </span>
                        <span className="whitespace-nowrap rounded bg-[var(--surface)] px-1.5 py-0.5 font-mono text-[10px] text-[var(--text-muted)]">
                          {m.badge}
                        </span>
                      </div>
                      <span className="text-[11px] text-[var(--text-muted)]">{m.desc}</span>
                    </button>
                  );
                })}
              </div>

              <DndContext sensors={sensors} collisionDetection={closestCenter} onDragEnd={handleSummaryDragEnd}>
                <SortableContext items={summaryOrder} strategy={verticalListSortingStrategy}>
                  <div className="space-y-2">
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

              <div className="mt-3 flex flex-wrap items-center gap-2">
                <button className="studio-btn studio-btn-primary whitespace-nowrap" onClick={() => void syncSummaryOrder()}>
                  <Save className="h-4 w-4" /> 同步布局与顺序
                </button>
                <button
                  className="studio-btn whitespace-nowrap"
                  onClick={() => {
                    setSummaryLayout(0);
                    setSummaryOrder([...DEFAULT_SUMMARY_ORDER]);
                    setSummaryDirty(true);
                  }}
                >
                  <RotateCcw className="h-4 w-4" /> 恢复默认双卡
                </button>
              </div>
            </section>
          </div>

          <div className="grid gap-4 lg:grid-cols-2">
            <CardPluginPanel onPostApi={onPostApi} />
            <TodoManagerCard status={status} onPostApi={onPostApi} />
          </div>
          <LocalCardPluginsCard onPostApi={onPostApi} />
        </div>
      )}

      {/* Sub-tab 2: Display, Theme, Brightness, Buzzer (0..8) & Wheel Preferences */}
      {subTab === 'display' && (
        <div className="grid gap-4 lg:grid-cols-2">
          <section className="studio-card space-y-4 p-5">
            <div className="flex items-center gap-2">
              <SlidersHorizontal className="h-4 w-4 text-[var(--accent)]" />
              <h2 className="text-sm font-semibold">主题、语言与时钟制式</h2>
            </div>

            <div className="grid grid-cols-1 gap-3 sm:grid-cols-3">
              <div className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-3">
                <div className="mb-2 text-[11px] font-medium text-[var(--text-muted)]">板端 UI 主题</div>
                <div className="flex gap-1.5">
                  <button
                    className={`studio-btn flex-1 whitespace-nowrap px-2.5 text-xs ${status?.uiTheme === 1 ? 'studio-btn-primary' : ''}`}
                    onClick={() => onSendCmd('T:1', '板端主题切换为莱茵')}
                  >
                    莱茵
                  </button>
                  <button
                    className={`studio-btn flex-1 whitespace-nowrap px-2.5 text-xs ${status?.uiTheme === 0 ? 'studio-btn-primary' : ''}`}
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
                    className={`studio-btn flex-1 whitespace-nowrap px-2.5 text-xs ${status?.lang === 0 ? 'studio-btn-primary' : ''}`}
                    onClick={() => onSendCmd('L:0', '板端语言切换为中文')}
                  >
                    中文
                  </button>
                  <button
                    className={`studio-btn flex-1 whitespace-nowrap px-2.5 text-xs ${status?.lang === 1 ? 'studio-btn-primary' : ''}`}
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
                    className={`studio-btn flex-1 whitespace-nowrap px-2.5 text-xs ${status?.clock24h !== false ? 'studio-btn-primary' : ''}`}
                    onClick={() => void onPostApi('/api/settings', { clock24h: 1 }, '已启用 24 小时制')}
                  >
                    24H
                  </button>
                  <button
                    className={`studio-btn flex-1 whitespace-nowrap px-2.5 text-xs ${status?.clock24h === false ? 'studio-btn-primary' : ''}`}
                    onClick={() => void onPostApi('/api/settings', { clock24h: 0 }, '已启用 12 小时制')}
                  >
                    12H
                  </button>
                </div>
              </div>
            </div>

            <div className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-4 space-y-3">
              <div className="flex flex-wrap items-center justify-between gap-2">
                <div className="flex items-center gap-1.5">
                  <span className="text-xs font-semibold">自动亮度曲线与手动档位</span>
                  <InfoTip
                    title="LDR 自动调光曲线"
                    text="开启后根据板载光敏电阻（LDR）实时照度自动平滑调节亮度；关闭时采用 1..10 手动亮度档位。"
                  />
                </div>
                <button
                  className={`studio-btn whitespace-nowrap text-xs ${status?.autoB ? 'studio-btn-primary' : ''}`}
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
                <span className="w-16 whitespace-nowrap text-right font-mono text-xs font-semibold">
                  L{manualLevel} / 10
                </span>
              </div>
              <div className="flex flex-wrap gap-4 text-[11px] text-[var(--text-muted)]">
                <span>当前 PWM: <strong className="font-mono text-[var(--text)]">{status?.brightness ?? '--'}</strong></span>
                <span>环境照度: <strong className="font-mono text-[var(--text)]">{status?.ldrLux ?? '--'} lux</strong></span>
                <span>目标值: <strong className="font-mono text-[var(--text)]">{status?.autoTarget ?? '--'}</strong></span>
              </div>
            </div>
          </section>

          <section className="studio-card space-y-4 p-5">
            <h2 className="text-sm font-semibold">蜂鸣器声效与拨轮偏好</h2>

            <div className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-4 space-y-3">
              <div className="flex items-center justify-between text-xs font-semibold">
                <span>蜂鸣器音量（与板端菜单一致）</span>
                <span className="font-mono">{buzVol}/8</span>
              </div>
              <input
                type="range"
                min={0}
                max={8}
                step={1}
                value={buzVol}
                onChange={(e) => setBuzVol(Number(e.target.value))}
                onMouseUp={() =>
                  void onPostApi('/api/settings', { buzVol }, `蜂鸣器音量设为 ${buzVol}/8`)
                }
                onTouchEnd={() =>
                  void onPostApi('/api/settings', { buzVol }, `蜂鸣器音量设为 ${buzVol}/8`)
                }
                onKeyUp={() =>
                  void onPostApi('/api/settings', { buzVol }, `蜂鸣器音量设为 ${buzVol}/8`)
                }
                className="w-full accent-[var(--accent)]"
              />
              <div className="flex flex-wrap gap-2">
                <button
                  className={`studio-btn flex-1 whitespace-nowrap text-xs ${status?.buzClick ? 'studio-btn-primary' : ''}`}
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
                  className={`studio-btn flex-1 whitespace-nowrap text-xs ${status?.dndMute ? 'studio-btn-primary' : ''}`}
                  onClick={() =>
                    void onPostApi(
                      '/api/settings',
                      { dndMute: status?.dndMute ? 0 : 1 },
                      status?.dndMute ? '免打扰静音已关闭' : '免打扰静音已开启',
                    )
                  }
                >
                  免打扰静音：{status?.dndMute ? '开' : '关'}
                </button>
              </div>
              <div className="pt-2 space-y-2 border-t border-[var(--border)]">
                <div className="flex flex-wrap items-center justify-between gap-2">
                  <span className="text-[11px] font-semibold text-[var(--text)]">蜂鸣器音效触发开关（9 项自定义）</span>
                  <div className="flex flex-wrap gap-1">
                    <button
                      type="button"
                      className="studio-btn px-2 py-0.5 text-[10px]"
                      onClick={() => void onPostApi('/api/settings', { buzzerMask: 0x1ff }, '已开启全部 9 项音效')}
                    >
                      全部开启
                    </button>
                    <button
                      type="button"
                      className="studio-btn px-2 py-0.5 text-[10px]"
                      onClick={() => void onPostApi('/api/settings', { buzzerMask: 0x0e0 }, '已切换为仅留重要提醒')}
                    >
                      仅留重要提醒
                    </button>
                    <button
                      type="button"
                      className="studio-btn px-2 py-0.5 text-[10px]"
                      onClick={() => void onPostApi('/api/settings', { buzzerMask: 0x001 }, '已静音其他音效（保留按键）')}
                    >
                      全静音(保留按键)
                    </button>
                  </div>
                </div>
                <div className="grid grid-cols-3 gap-1.5">
                  {([
                    [0, '拨轮按键音'],
                    [1, '开机旋律'],
                    [2, '启辉电弧音'],
                    [3, '雷暴闪电音效'],
                    [4, '界面过渡音'],
                    [5, '番茄完成音'],
                    [6, '待办与久坐'],
                    [7, '消息通知音'],
                    [8, '音乐与小游戏'],
                  ] as const).map(([bit, label]) => {
                    const mask = typeof status?.buzzerMask === 'number' ? status.buzzerMask : 0x1ff;
                    const enabled = (mask & (1 << bit)) !== 0;
                    const nextMask = enabled ? (mask & ~(1 << bit)) : (mask | (1 << bit));
                    return (
                      <button
                        key={bit}
                        type="button"
                        className={`studio-btn whitespace-nowrap px-2 py-1 text-[11px] ${enabled ? 'studio-btn-primary' : ''}`}
                        onClick={() =>
                          void onPostApi('/api/settings', { buzzerMask: nextMask }, `${label}已${enabled ? '关闭' : '开启'}`)
                        }
                      >
                        {label}：{enabled ? '开' : '关'}
                      </button>
                    );
                  })}
                </div>
              </div>
            </div>

            <div className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-4 space-y-2.5">
              <div className="flex items-center gap-1.5 text-xs font-semibold">
                <span>拨轮方向与开机动画</span>
                <InfoTip
                  title="PCB1 V2.2 拨轮方向"
                  text="默认 wheelSwap=0 适配正式版 PCB1 V2.2（WS-001）。若你的 DIY 焊接反向，可切到 1 反转左右。"
                />
              </div>
              <div className="flex flex-col gap-2">
                <button
                  className={`studio-btn justify-between whitespace-nowrap text-xs ${status?.rhineBootAnim ? 'studio-btn-primary' : ''}`}
                  onClick={() =>
                    void onPostApi(
                      '/api/settings',
                      { rhineBootAnim: status?.rhineBootAnim ? 0 : 1 },
                      status?.rhineBootAnim ? '已关闭开机动画' : '已开启开机动画',
                    )
                  }
                >
                  <span>开机动画</span>
                  <span>{status?.rhineBootAnim ? '开启' : '关闭'}</span>
                </button>
                <button
                  className="studio-btn justify-between whitespace-nowrap text-xs"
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

            <div className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-4 space-y-3">
              <div className="flex items-center justify-between gap-2">
                <div className="flex items-center gap-1.5 text-xs font-semibold">
                  <span>荧光管物理动效</span>
                  <InfoTip
                    title="老式荧光管启辉与镇流器老化"
                    text="独立控制启辉电弧音效、稳态镇流器老化单管抽搐及触发频率，所有变更即时写入设备 NVS。"
                  />
                </div>
                <span className="font-mono text-[10px] text-[var(--text-muted)]">NVS 持久化</span>
              </div>
              <div className="flex flex-wrap gap-2">
                <button
                  className={`studio-btn flex-1 whitespace-nowrap text-xs ${(status?.bootSfxEn ?? true) ? 'studio-btn-primary' : ''}`}
                  onClick={() => {
                    const next = !(status?.bootSfxEn ?? true);
                    void onPostApi(
                      '/api/settings',
                      { bootSfxEn: next ? 1 : 0 },
                      next ? '启辉电弧音效已开启' : '启辉电弧音效已关闭',
                    );
                  }}
                >
                  启辉电弧音效：{(status?.bootSfxEn ?? true) ? '开' : '关'}
                </button>
                <button
                  className={`studio-btn flex-1 whitespace-nowrap text-xs ${(status?.ballastAgingEn ?? true) ? 'studio-btn-primary' : ''}`}
                  onClick={() => {
                    const next = !(status?.ballastAgingEn ?? true);
                    void onPostApi(
                      '/api/settings',
                      { ballastAgingEn: next ? 1 : 0 },
                      next ? '镇流器老化闪烁已开启' : '镇流器老化闪烁已关闭',
                    );
                  }}
                >
                  镇流器老化闪烁：{(status?.ballastAgingEn ?? true) ? '开' : '关'}
                </button>
              </div>
              <div className="space-y-1.5">
                <div className="text-[11px] text-[var(--text-muted)]">镇流器老化频率</div>
                <div className="grid grid-cols-4 gap-1.5">
                  {[
                    { v: 0, label: '极低' },
                    { v: 1, label: '低' },
                    { v: 2, label: '中' },
                    { v: 3, label: '高' },
                  ].map((opt) => {
                    const cur = status?.ballastAgingFreq ?? 1;
                    const active = cur === opt.v;
                    return (
                      <button
                        key={opt.v}
                        type="button"
                        className={`studio-btn justify-center px-2 py-1.5 text-xs ${active ? 'studio-btn-primary' : ''}`}
                        onClick={() =>
                          void onPostApi(
                            '/api/settings',
                            { ballastAgingFreq: opt.v },
                            `镇流器老化频率设为「${opt.label}」`,
                          )
                        }
                      >
                        {opt.label}
                      </button>
                    );
                  })}
                </div>
              </div>
              <div className="space-y-1.5">
                <div className="text-[11px] text-[var(--text-muted)]">亮屏动画风格（息屏 → 亮屏）</div>
                <div className="grid grid-cols-2 gap-1.5">
                  {[
                    { v: 0, label: '柔光快醒（320ms 默认）' },
                    { v: 1, label: '老式荧光管启辉（680ms）' },
                  ].map((opt) => {
                    const cur = status?.wakeAnimMode ?? 0;
                    const active = cur === opt.v;
                    return (
                      <button
                        key={opt.v}
                        type="button"
                        className={`studio-btn justify-center px-2 py-1.5 text-xs ${active ? 'studio-btn-primary' : ''}`}
                        onClick={() =>
                          void onPostApi(
                            '/api/settings',
                            { wakeAnimMode: opt.v },
                            `亮屏动画风格已切换为「${opt.v === 1 ? '老式启辉' : '柔光快醒'}」`,
                          )
                        }
                      >
                        {opt.label}
                      </button>
                    );
                  })}
                </div>
              </div>
            </div>
          </section>
        </div>
      )}

      {/* Sub-tab 3: Network, City Search & QWeather API (spacious, non-truncated!) */}
      {subTab === 'network' && (
        <div className="grid gap-4 lg:grid-cols-12">
          <section className="studio-card space-y-4 p-5 lg:col-span-5">
            <div className="flex items-center gap-2">
              <Wifi className="h-4 w-4 text-[var(--accent)]" />
              <h2 className="text-sm font-semibold">Wi-Fi 配网（支持 USB 免配网直写）</h2>
            </div>
            <div className="space-y-3">
              <div>
                <label className="mb-1 block text-[11px] font-medium text-[var(--text-muted)]">Wi-Fi 名称 (SSID)</label>
                <input
                  type="text"
                  value={wifiSsid}
                  onChange={(e) => setWifiSsid(e.target.value)}
                  placeholder="输入 2.4GHz Wi-Fi 名称"
                  className="studio-input w-full text-xs"
                />
              </div>
              <div>
                <label className="mb-1 block text-[11px] font-medium text-[var(--text-muted)]">Wi-Fi 密码（留空不改）</label>
                <input
                  type="password"
                  value={wifiPass}
                  onChange={(e) => setWifiPass(e.target.value)}
                  placeholder="留空则保持设备内原密码"
                  className="studio-input w-full text-xs"
                />
              </div>
              <div className="rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] px-3 py-2 text-[11px] text-[var(--text-muted)]">
                当前 SSID：<strong className="font-mono text-[var(--text)]">{status?.ssid || '--'}</strong>
                <span className="mx-2">·</span>
                IP：<strong className="font-mono text-[var(--text)]">{status?.ip || '--'}</strong>
              </div>
            </div>
          </section>

          <section className="studio-card space-y-3.5 p-5 lg:col-span-7">
            <div className="flex flex-wrap items-center justify-between gap-2">
              <div className="flex items-center gap-2">
                <CloudSun className="h-4 w-4 text-[var(--accent)]" />
                <h2 className="text-sm font-semibold">城市搜索与和风天气 API</h2>
              </div>
              <div className="inline-flex rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-0.5">
                <button
                  type="button"
                  onClick={() => setWxSource(0)}
                  className={`whitespace-nowrap rounded-md px-2.5 py-1 text-[11px] font-medium transition ${
                    wxSource === 0 ? 'bg-[var(--accent)] text-[#0a0f12]' : 'text-[var(--text-muted)] hover:text-[var(--text)]'
                  }`}
                >
                  和风天气优先
                </button>
                <button
                  type="button"
                  onClick={() => setWxSource(1)}
                  className={`whitespace-nowrap rounded-md px-2.5 py-1 text-[11px] font-medium transition ${
                    wxSource === 1 ? 'bg-[var(--accent)] text-[#0a0f12]' : 'text-[var(--text-muted)] hover:text-[var(--text)]'
                  }`}
                >
                  仅 Open-Meteo
                </button>
              </div>
            </div>

            {/* Smart city search */}
            <div className="flex gap-2">
              <input
                type="text"
                value={cityQuery}
                onChange={(e) => setCityQuery(e.target.value)}
                onKeyDown={(e) => { if (e.key === 'Enter') void handleCitySearch(); }}
                placeholder="输入城市或区县（如 枣庄市市中区 / 杭州市西湖区 / 北京）"
                className="studio-input flex-1 text-xs"
              />
              <button
                type="button"
                disabled={citySearching}
                className="studio-btn whitespace-nowrap text-xs"
                onClick={() => void handleCitySearch()}
              >
                <Search className="h-3.5 w-3.5" /> {citySearching ? '搜索中…' : '搜索城市'}
              </button>
            </div>

            {cityStatus && (
              <div
                className={`rounded-lg border px-3 py-1.5 text-[11px] ${
                  cityStatus.ok
                    ? 'border-[var(--border)] bg-[var(--surface-alt)] text-[var(--teal)]'
                    : 'border-amber-500/40 bg-amber-500/10 text-amber-300'
                }`}
              >
                {cityStatus.text}
              </div>
            )}

            {cityResults.length > 0 && (
              <div className="max-h-40 space-y-1 overflow-y-auto rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] p-1.5">
                {cityResults.map((c, idx) => (
                  <button
                    key={`${c.name}-${c.locId}-${idx}`}
                    type="button"
                    onClick={() => {
                      setWxCity(c.name);
                      setQwLocId(c.locId || '');
                      setWxLat(Number.isFinite(c.lat) ? c.lat : null);
                      setWxLon(Number.isFinite(c.lon) ? c.lon : null);
                      setCityResults([]);
                      setCityStatus({ ok: true, text: `已选中：${c.name}${c.adm2 ? `（${c.adm1} · ${c.adm2}）` : ''}${c.locId ? ` · ID:${c.locId}` : ''}` });
                    }}
                    className="flex w-full items-center justify-between rounded px-2.5 py-1.5 text-left text-xs hover:bg-[var(--surface-hover)]"
                  >
                    <span className="font-medium">
                      {c.name}{' '}
                      <span className="text-[var(--text-muted)]">
                        {[c.adm1, c.adm2, c.country].filter(Boolean).join(' · ')}
                      </span>
                    </span>
                    <span className="whitespace-nowrap font-mono text-[10px] text-[var(--text-muted)]">
                      {c.locId ? `ID:${c.locId}` : `${c.lat.toFixed(2)},${c.lon.toFixed(2)}`}
                    </span>
                  </button>
                ))}
              </div>
            )}

            {/* Spacious non-truncated API Host + City + Location ID */}
            <div className="grid grid-cols-1 gap-2.5 sm:grid-cols-2">
              <div>
                <label className="mb-1 block text-[11px] font-medium text-[var(--text-muted)]">城市名</label>
                <input
                  type="text"
                  value={wxCity}
                  onChange={(e) => setWxCity(e.target.value)}
                  placeholder="如 市中区 / 枣庄"
                  className="studio-input w-full text-xs"
                />
              </div>
              <div>
                <label className="mb-1 block text-[11px] font-medium text-[var(--text-muted)]">Location ID（可选）</label>
                <input
                  type="text"
                  value={qwLocId}
                  onChange={(e) => setQwLocId(e.target.value)}
                  placeholder="如 101121402"
                  className="studio-input w-full font-mono text-xs"
                />
              </div>
              <div className="sm:col-span-2">
                <label className="mb-1 block text-[11px] font-medium text-[var(--text-muted)]">和风 API Host（专属域名或 devapi.qweather.com）</label>
                <input
                  type="text"
                  value={qwHost}
                  onChange={(e) => setQwHost(e.target.value)}
                  placeholder="如 xxx.re.qweatherapi.com 或 devapi.qweather.com"
                  className="studio-input w-full font-mono text-xs"
                />
              </div>
              <div className="sm:col-span-2">
                <label className="mb-1 block text-[11px] font-medium text-[var(--text-muted)]">和风 API Key (X-QW-Api-Key)</label>
                <div className="flex items-center gap-2">
                  <input
                    type={showQwKey ? 'text' : 'password'}
                    value={qwKey}
                    onChange={(e) => setQwKey(e.target.value)}
                    placeholder={status?.qwKeySet ? `已存密钥 ${status.qwKeyMask || '****'}（留空不覆盖）` : '留空将使用 Open-Meteo 免 Key 数据源'}
                    className="studio-input flex-1 font-mono text-xs"
                  />
                  <button
                    type="button"
                    className="studio-btn whitespace-nowrap px-2.5 text-xs"
                    onClick={() => setShowQwKey((s) => !s)}
                  >
                    {showQwKey ? <EyeOff className="h-3.5 w-3.5" /> : <Eye className="h-3.5 w-3.5" />}
                  </button>
                </div>
              </div>
            </div>

            <div className="flex flex-wrap items-center gap-2 pt-1">
              <button
                className="studio-btn studio-btn-primary whitespace-nowrap text-xs"
                onClick={() => {
                  const payload: Record<string, string | number> = { wxSource };
                  if (wifiSsid.trim()) payload.wifiSsid = wifiSsid.trim();
                  if (wifiPass.length > 0) payload.wifiPass = wifiPass;
                  if (wxCity.trim()) payload.wxCity = wxCity.trim();
                  if (qwHost.trim()) payload.qwHost = qwHost.trim();
                  if (qwKey.trim()) payload.qwKey = qwKey.trim();
                  if (qwLocId.trim()) payload.qwLocId = qwLocId.trim();
                  else payload.qwLocId = '';
                  if (wxLat !== null && wxLon !== null) {
                    payload.lat = wxLat.toFixed(4);
                    payload.lon = wxLon.toFixed(4);
                  }
                  void onPostApi('/api/settings', payload, '已写入网络 / 和风天气配置并立即刷新天气');
                }}
              >
                <Save className="h-3.5 w-3.5" /> 写入设备 NVS
              </button>
              <button
                type="button"
                className="studio-btn whitespace-nowrap text-xs"
                onClick={() => void onPostApi('/api/settings', { wxRefresh: 1 }, '已触发设备立即刷新天气')}
              >
                <RefreshCw className="h-3.5 w-3.5" /> 立即刷新天气
              </button>
            </div>
            <div className="mt-3 flex flex-wrap items-center justify-between gap-2 rounded-lg border border-[var(--border)] bg-[var(--surface-2)] px-3 py-2 text-[11px]">
              <div className="flex flex-col gap-0.5">
                <span className="text-[var(--text-muted)]">
                  卫星云图：
                  <strong className={status?.liveCloudsOk ? 'text-emerald-400' : 'text-[var(--text)]'}>
                    {status?.liveCloudsOk ? '实时已同步' : '内置 NASA 兜底'}
                  </strong>
                  {status?.liveCloudsOk && typeof status?.liveCloudsAgeSec === 'number'
                    ? `（${Math.round(status.liveCloudsAgeSec / 60)} 分钟前）`
                    : ''}
                </span>
                {cloudNote && (
                  <span className="text-[10px] text-[var(--text-muted)]">{cloudNote}</span>
                )}
              </div>
              <button
                type="button"
                className="studio-btn whitespace-nowrap px-2.5 py-1 text-[11px]"
                disabled={cloudSyncing || !isTauri()}
                onClick={() => {
                  const target = (deviceIp || status?.ip || '').trim();
                  if (!isTauri()) {
                    setCloudNote('实时卫星云图同步仅支持桌面端 Studio');
                    return;
                  }
                  setCloudSyncing(true);
                  setCloudNote(null);
                  void tauriInvoke<{
                    ok: boolean;
                    pushedToDevice: boolean;
                    activeSources: string[];
                    coveragePct: number;
                    clearPct: number;
                    thinPct: number;
                    midPct: number;
                    thickPct: number;
                    error?: string | null;
                  }>('earth_clouds_sync', { ip: target || null })
                    .then((res) => {
                      if (res.ok && res.pushedToDevice) {
                        setCloudNote(
                          `已推送 ${res.activeSources.join('+')}（覆盖 ${res.coveragePct}% · 晴${res.clearPct}%/薄${res.thinPct}%/中${res.midPct}%/厚${res.thickPct}%）`,
                        );
                      } else if (res.ok) {
                        setCloudNote(`已拉取云图，等待设备在线后推送${res.error ? `（${res.error}）` : ''}`);
                      } else {
                        setCloudNote('当前离线，已自动使用内置 NASA 云层');
                      }
                    })
                    .catch(() => setCloudNote('当前离线，已自动使用内置 NASA 云层'))
                    .finally(() => setCloudSyncing(false));
                }}
              >
                <RefreshCw className={`h-3 w-3 ${cloudSyncing ? 'animate-spin' : ''}`} />
                {cloudSyncing ? '同步中…' : '立即同步云图'}
              </button>
            </div>
          </section>
        </div>
      )}
    </div>
  );
}
