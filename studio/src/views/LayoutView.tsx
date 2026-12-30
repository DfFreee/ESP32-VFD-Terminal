import { useEffect, useState } from 'react';
import { arrayMove } from '@dnd-kit/sortable';
import type { DragEndEvent } from '@dnd-kit/core';
import { LayoutGrid, SlidersHorizontal, Wifi } from 'lucide-react';
import { DEFAULT_PAGE_ORDER } from '../constants/apps';
import type { DeviceStatus, SummaryCardItem } from '../transport/types';
import { isTauri, tauriInvoke } from '../transport/tauriEnv';
import {
  EMPTY_CARDS,
  DEFAULT_SUMMARY_ORDER,
  SOURCE_LABELS,
  SUMMARY_LAYOUTS,
  isValidSummaryOrder,
  type CityResultItem,
  type LayoutSubTab,
} from './layout/shared';
import { PagesBriefingTab } from './layout/PagesBriefingTab';
import { DisplayAudioTab } from './layout/DisplayAudioTab';
import { NetworkWeatherTab } from './layout/NetworkWeatherTab';

const SUB_TABS: Array<{ id: LayoutSubTab; label: string; icon: typeof LayoutGrid }> = [
  { id: 'pages', label: '页面与负一屏', icon: LayoutGrid },
  { id: 'display', label: '显示与声效', icon: SlidersHorizontal },
  { id: 'network', label: '网络与天气', icon: Wifi },
];

interface LayoutViewProps {
  status: DeviceStatus | null;
  deviceIp: string;
  onPostApi: (path: string, params: Record<string, string | number | boolean>, label?: string) => Promise<void>;
  onSendCmd: (cmd: string, label?: string) => void;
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
  const [cityResults, setCityResults] = useState<CityResultItem[]>([]);
  const [wxPrimed, setWxPrimed] = useState(false);
  const [summaryLayout, setSummaryLayout] = useState<0 | 1 | 2>(0);
  const [summaryOrder, setSummaryOrder] = useState<number[]>(DEFAULT_SUMMARY_ORDER);
  const [summaryDirty, setSummaryDirty] = useState(false);
  const [cards, setCards] = useState<SummaryCardItem[]>(EMPTY_CARDS);
  const [cardsLoaded, setCardsLoaded] = useState(false);

  useEffect(() => {
    if (!dirty && status?.pageOrder && status.pageOrder.length === 5) setOrder(status.pageOrder);
    if (!summaryDirty) {
      if (status?.summaryLayout === 0 || status?.summaryLayout === 1 || status?.summaryLayout === 2) {
        setSummaryLayout(status.summaryLayout);
      }
      if (isValidSummaryOrder(status?.summaryOrder)) setSummaryOrder([...status.summaryOrder]);
    }
    if (!cardsLoaded && status?.cards && status.cards.length === 4) {
      setCards([0, 1, 2, 3].map((slot) => {
        const hit = status.cards!.find((c) => c.slot === slot);
        return hit
          ? { slot, title: hit.title ?? '', value: hit.value ?? '', sub: hit.sub ?? '' }
          : { slot, title: '', value: '', sub: '' };
      }));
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
    await onPostApi('/api/settings', { pageOrder: order.join(',') }, `主页循环顺序已同步: [${order.join(', ')}]`);
    setDirty(false);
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
    await onPostApi(`/api/card/${slot}`, { slot, title: c.title, value: c.value, sub: c.sub }, `摘要槽 S${slot + 1} 已写入设备`);
  };

  const handleCitySearch = async () => {
    const q = cityQuery.trim() || wxCity.trim();
    if (!q) {
      setCityStatus({ ok: false, text: '请输入城市或区县关键词，例如：北京市海淀区 / 杭州市西湖区' });
      return;
    }
    setCitySearching(true);
    setCityStatus({ ok: true, text: `正在检索「${q}」…` });
    setCityResults([]);
    try {
      const data = isTauri()
        ? await tauriInvoke<{ ok?: boolean; source?: string; error?: string | null; results?: CityResultItem[] }>('city_search', {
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
          ).json()) as { ok?: boolean; source?: string; error?: string | null; results?: CityResultItem[] });
      const list = Array.isArray(data.results) ? data.results : [];
      setCityResults(list);
      const srcTxt = SOURCE_LABELS[data.source ?? ''] ?? data.source ?? '检索完成';
      setCityStatus(
        list.length > 0
          ? { ok: true, text: `命中 ${list.length} 条 · 来源：${srcTxt}${data.error ? `（和风提示：${data.error}）` : ''}` }
          : { ok: false, text: data.error ? `未找到结果：${data.error}` : `未找到与「${q}」匹配的城市，请尝试缩短关键词或配置和风 API Key` },
      );
    } catch (e) {
      setCityResults([]);
      setCityStatus({ ok: false, text: `搜索请求失败：${String(e)}` });
    } finally {
      setCitySearching(false);
    }
  };

  return (
    <div className="space-y-4">
      <div className="flex flex-wrap items-center gap-2">
        <div className="inline-flex rounded-xl border border-[var(--border)] bg-[var(--surface)] p-1">
          {SUB_TABS.map((t) => {
            const active = subTab === t.id;
            const Icon = t.icon;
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
                <Icon className="h-3.5 w-3.5" />
                {t.label}
              </button>
            );
          })}
        </div>
        <span className="ml-auto hidden text-xs text-[var(--text-muted)] sm:inline">
          当前主题：{status?.uiTheme === 1 ? '莱茵' : 'M3E'} · 音量：{buzVol}/8 · 城市：{status?.wxCity || '--'}
        </span>
      </div>

      {subTab === 'pages' && (
        <PagesBriefingTab
          status={status}
          order={order}
          dirty={dirty}
          summaryLayout={summaryLayout}
          summaryOrder={summaryOrder}
          summaryDirty={summaryDirty}
          cards={cards}
          onDragEnd={handleDragEnd}
          onSyncOrder={syncOrder}
          onResetOrder={() => { setOrder([...DEFAULT_PAGE_ORDER]); setDirty(true); }}
          onSummaryDragEnd={handleSummaryDragEnd}
          onApplySummaryLayout={applySummaryLayout}
          onSyncSummaryOrder={syncSummaryOrder}
          onResetSummary={() => {
            setSummaryLayout(0);
            setSummaryOrder([...DEFAULT_SUMMARY_ORDER]);
            setSummaryDirty(true);
          }}
          onCardChange={handleCardChange}
          onSaveCardSlot={saveCardSlot}
          onPostApi={onPostApi}
        />
      )}

      {subTab === 'display' && (
        <DisplayAudioTab
          status={status}
          manualLevel={manualLevel}
          setManualLevel={setManualLevel}
          buzVol={buzVol}
          setBuzVol={setBuzVol}
          onPostApi={onPostApi}
          onSendCmd={onSendCmd}
        />
      )}

      {subTab === 'network' && (
        <NetworkWeatherTab
          status={status}
          deviceIp={deviceIp}
          wifiSsid={wifiSsid}
          setWifiSsid={setWifiSsid}
          wifiPass={wifiPass}
          setWifiPass={setWifiPass}
          wxCity={wxCity}
          setWxCity={setWxCity}
          wxLat={wxLat}
          setWxLat={setWxLat}
          wxLon={wxLon}
          setWxLon={setWxLon}
          wxSource={wxSource}
          setWxSource={setWxSource}
          qwHost={qwHost}
          setQwHost={setQwHost}
          qwKey={qwKey}
          setQwKey={setQwKey}
          qwLocId={qwLocId}
          setQwLocId={setQwLocId}
          showQwKey={showQwKey}
          setShowQwKey={setShowQwKey}
          cityQuery={cityQuery}
          setCityQuery={setCityQuery}
          citySearching={citySearching}
          cityStatus={cityStatus}
          cityResults={cityResults}
          setCityResults={setCityResults}
          setCityStatus={setCityStatus}
          cloudSyncing={cloudSyncing}
          setCloudSyncing={setCloudSyncing}
          cloudNote={cloudNote}
          setCloudNote={setCloudNote}
          onCitySearch={handleCitySearch}
          onPostApi={onPostApi}
        />
      )}
    </div>
  );
}
