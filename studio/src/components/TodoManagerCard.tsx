import { useState } from 'react';
import { CheckSquare, Plus, Square, Trash2 } from 'lucide-react';
import { toast } from 'sonner';
import type { DeviceStatus } from '../transport/types';

interface TodoManagerCardProps {
  status: DeviceStatus | null;
  onPostApi: (path: string, params: Record<string, string | number | boolean>, label: string) => Promise<void>;
}

export function TodoManagerCard({ status, onPostApi }: TodoManagerCardProps) {
  const [text, setText] = useState('');
  const [time, setTime] = useState('');
  const todos = Array.isArray(status?.todos) ? status.todos : [];

  const addTodo = async () => {
    const t = text.trim();
    if (!t) return;
    try {
      await onPostApi(
        '/api/todo',
        { act: 'add', text: t, ...(time ? { time } : {}) },
        '已添加待办并同步到 VFD 负一屏 06/06',
      );
      setText('');
      setTime('');
    } catch (err) {
      toast.error(err instanceof Error ? err.message : '添加失败（请确认已通过 Wi-Fi 连接）');
    }
  };

  return (
    <section className="studio-card p-5 lg:col-span-2">
      <div className="mb-3 flex flex-wrap items-center justify-between gap-2">
        <div className="flex items-center gap-2">
          <CheckSquare className="h-4 w-4 text-[var(--teal)]" />
          <h2 className="text-sm font-semibold">负一屏 06/06 待办事项管理</h2>
        </div>
        <span className="font-mono text-[11px] text-[var(--text-muted)]">
          共 {todos.length} 条 · 未完成 {todos.filter((t) => !t.done).length} 条
        </span>
      </div>

      <div className="mb-3 flex flex-wrap gap-2">
        <input
          type="text"
          value={text}
          onChange={(e) => setText(e.target.value)}
          onKeyDown={(e) => {
            if (e.key === 'Enter') void addTodo();
          }}
          placeholder="输入新待办事项，按回车快速添加到设备…"
          className="studio-input min-w-[200px] flex-1 text-xs"
        />
        <input
          type="time"
          value={time}
          onChange={(e) => setTime(e.target.value)}
          className="studio-input w-28 font-mono text-xs"
        />
        <button type="button" onClick={() => void addTodo()} className="studio-btn studio-btn-primary cursor-pointer text-xs">
          <Plus className="h-3.5 w-3.5" /> 添加待办
        </button>
      </div>

      {todos.length === 0 ? (
        <div className="rounded-lg border border-dashed border-[var(--border)] bg-[var(--surface-alt)] py-4 text-center text-xs text-[var(--text-muted)]">
          暂无待办事项（可通过 Wi-Fi 连接添加并实时同步至负一屏 06/06）
        </div>
      ) : (
        <div className="space-y-1.5">
          {todos.map((it) => (
            <div
              key={it.id}
              className="flex items-center gap-2.5 rounded-lg border border-[var(--border)] bg-[var(--surface-alt)] px-3 py-2 text-xs transition hover:border-[var(--accent)]/50"
            >
              <button
                type="button"
                onClick={() => void onPostApi('/api/todo', { act: 'toggle', id: it.id }, it.done ? '已设为未完成' : '已完成')}
                className="cursor-pointer text-[var(--accent)]"
                aria-label="切换完成状态"
              >
                {it.done ? <CheckSquare className="h-4 w-4" /> : <Square className="h-4 w-4 text-[var(--text-muted)]" />}
              </button>
              <span className={`flex-1 ${it.done ? 'line-through opacity-55' : ''}`}>{it.text}</span>
              {it.time && <span className="font-mono text-[10px] text-[var(--text-muted)]">{it.time}</span>}
              <button
                type="button"
                onClick={() => void onPostApi('/api/todo', { act: 'del', id: it.id }, '已删除待办')}
                className="cursor-pointer text-[var(--text-muted)] transition hover:text-[var(--danger)]"
                aria-label="删除待办"
              >
                <Trash2 className="h-3.5 w-3.5" />
              </button>
            </div>
          ))}
        </div>
      )}
    </section>
  );
}
