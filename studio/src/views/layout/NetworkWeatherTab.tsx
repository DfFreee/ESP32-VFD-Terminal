import { CloudSun, Eye, EyeOff, RefreshCw, Save, Search, Wifi } from 'lucide-react';
import type { DeviceStatus } from '../../transport/types';
import { isTauri, tauriInvoke } from '../../transport/tauriEnv';
import type { CityResultItem } from './shared';

interface NetworkWeatherTabProps {
  status: DeviceStatus | null;
  deviceIp: string;
  wifiSsid: string;
  setWifiSsid: (v: string) => void;
  wifiPass: string;
  setWifiPass: (v: string) => void;
  wxCity: string;
  setWxCity: (v: string) => void;
  wxLat: number | null;
  setWxLat: (v: number | null) => void;
  wxLon: number | null;
  setWxLon: (v: number | null) => void;
  wxSource: 0 | 1;
  setWxSource: (v: 0 | 1) => void;
  qwHost: string;
  setQwHost: (v: string) => void;
  qwKey: string;
  setQwKey: (v: string) => void;
  qwLocId: string;
  setQwLocId: (v: string) => void;
  showQwKey: boolean;
  setShowQwKey: (v: boolean | ((p: boolean) => boolean)) => void;
  cityQuery: string;
  setCityQuery: (v: string) => void;
  citySearching: boolean;
  cityStatus: { ok: boolean; text: string } | null;
  cityResults: CityResultItem[];
  setCityResults: (v: CityResultItem[]) => void;
  setCityStatus: (v: { ok: boolean; text: string } | null) => void;
  cloudSyncing: boolean;
  setCloudSyncing: (v: boolean) => void;
  cloudNote: string | null;
  setCloudNote: (v: string | null) => void;
  onCitySearch: () => Promise<void>;
  onPostApi: (path: string, params: Record<string, string | number | boolean>, label?: string) => Promise<void>;
}

export function NetworkWeatherTab(props: NetworkWeatherTabProps) {
  const {
    status, deviceIp,
    wifiSsid, setWifiSsid, wifiPass, setWifiPass,
    wxCity, setWxCity, wxLat, setWxLat, wxLon, setWxLon,
    wxSource, setWxSource, qwHost, setQwHost, qwKey, setQwKey,
    qwLocId, setQwLocId, showQwKey, setShowQwKey,
    cityQuery, setCityQuery, citySearching, cityStatus,
    cityResults, setCityResults, setCityStatus,
    cloudSyncing, setCloudSyncing, cloudNote, setCloudNote,
    onCitySearch: handleCitySearch,
    onPostApi,
  } = props;

  return (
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
                placeholder="输入城市或区县（如 北京市海淀区 / 杭州市西湖区 / 上海）"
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
                  placeholder="如 西湖区 / 北京"
                  className="studio-input w-full text-xs"
                />
              </div>
              <div>
                <label className="mb-1 block text-[11px] font-medium text-[var(--text-muted)]">Location ID（可选）</label>
                <input
                  type="text"
                  value={qwLocId}
                  onChange={(e) => setQwLocId(e.target.value)}
                  placeholder="如 101210101"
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
  );
}
