import { SlidersHorizontal } from 'lucide-react';
import type { DeviceStatus } from '../../transport/types';
import { InfoTip } from '../../components/InfoTip';

interface DisplayAudioTabProps {
  status: DeviceStatus | null;
  manualLevel: number;
  setManualLevel: (v: number) => void;
  buzVol: number;
  setBuzVol: (v: number) => void;
  onPostApi: (path: string, params: Record<string, string | number | boolean>, label?: string) => Promise<void>;
  onSendCmd: (cmd: string, label?: string) => void;
}

export function DisplayAudioTab({
  status, manualLevel, setManualLevel, buzVol, setBuzVol, onPostApi, onSendCmd,
}: DisplayAudioTabProps) {
  return (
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
  );
}
