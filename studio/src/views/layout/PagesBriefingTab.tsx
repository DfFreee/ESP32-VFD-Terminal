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
  sortableKeyboardCoordinates,
  useSortable,
  verticalListSortingStrategy,
} from '@dnd-kit/sortable';
import { CSS } from '@dnd-kit/utilities';
import { GripVertical, Layers, RotateCcw, Save } from 'lucide-react';
import { APP_BY_ID } from '../../constants/apps';
import type { DeviceStatus, SummaryCardItem } from '../../transport/types';
import { InfoTip } from '../../components/InfoTip';
import { CardPluginPanel } from '../../components/CardPluginPanel';
import { LocalCardPluginsCard } from '../../components/LocalCardPluginsCard';
import { TodoManagerCard } from '../../components/TodoManagerCard';
import { SUMMARY_LAYOUTS } from './shared';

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


interface PagesBriefingTabProps {
  status: DeviceStatus | null;
  order: number[];
  dirty: boolean;
  summaryLayout: 0 | 1 | 2;
  summaryOrder: number[];
  summaryDirty: boolean;
  cards: SummaryCardItem[];
  onDragEnd: (e: DragEndEvent) => void;
  onSyncOrder: () => Promise<void>;
  onResetOrder: () => void;
  onSummaryDragEnd: (e: DragEndEvent) => void;
  onApplySummaryLayout: (layout: 0 | 1 | 2) => Promise<void>;
  onSyncSummaryOrder: () => Promise<void>;
  onResetSummary: () => void;
  onCardChange: (slot: number, field: 'title' | 'value' | 'sub', val: string) => void;
  onSaveCardSlot: (slot: number) => Promise<void>;
  onPostApi: (path: string, params: Record<string, string | number | boolean>, label?: string) => Promise<void>;
}

export function PagesBriefingTab(props: PagesBriefingTabProps) {
  const {
    status, order, dirty, summaryLayout, summaryOrder, summaryDirty, cards,
    onDragEnd: handleDragEnd,
    onSyncOrder: syncOrder,
    onResetOrder: resetOrder,
    onSummaryDragEnd: handleSummaryDragEnd,
    onApplySummaryLayout: applySummaryLayout,
    onSyncSummaryOrder: syncSummaryOrder,
    onResetSummary,
    onCardChange: handleCardChange,
    onSaveCardSlot: saveCardSlot,
    onPostApi,
  } = props;

  const sensors = useSensors(
    useSensor(PointerSensor, { activationConstraint: { distance: 4 } }),
    useSensor(KeyboardSensor, { coordinateGetter: sortableKeyboardCoordinates }),
  );

  return (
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
                  onClick={onResetSummary}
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
  );
}
