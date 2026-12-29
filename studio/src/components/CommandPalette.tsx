import { useEffect } from 'react';
import { Command } from 'cmdk';
import {
  Activity,
  Cpu,
  HardDriveUpload,
  LayoutGrid,
  MonitorPlay,
  Palette,
  Play,
  Plug,
  Radio,
  Sparkles,
  Wifi,
  X,
} from 'lucide-react';
import { VFD_APPS, type NavTab, type StudioSkin } from '../constants/apps';
import type { TransportMode } from '../transport/types';
import { isTauri } from '../transport/tauriEnv';

interface CommandPaletteProps {
  open: boolean;
  onOpenChange: (open: boolean) => void;
  skin: StudioSkin;
  mode: TransportMode;
  connected: boolean;
  grayMode?: number;
  onSelectApp: (appId: number) => void;
  onSelectNav: (tab: NavTab) => void;
  onToggleSkin: () => void;
  onToggleMode: (next: TransportMode) => void;
  onToggleConnect: () => void;
  onSendCmd: (cmd: string, label: string) => void;
}

/**
 * Global Ctrl+K command palette powered by cmdk (MIT).
 */
export function CommandPalette({
  open,
  onOpenChange,
  skin,
  mode,
  connected,
  grayMode,
  onSelectApp,
  onSelectNav,
  onToggleSkin,
  onToggleMode,
  onToggleConnect,
  onSendCmd,
}: CommandPaletteProps) {
  useEffect(() => {
    const onKeyDown = (e: KeyboardEvent) => {
      if ((e.ctrlKey || e.metaKey) && e.key.toLowerCase() === 'k') {
        e.preventDefault();
        onOpenChange(!open);
      }
    };
    window.addEventListener('keydown', onKeyDown);
    return () => window.removeEventListener('keydown', onKeyDown);
  }, [open, onOpenChange]);

  const run = (fn: () => void) => {
    fn();
    onOpenChange(false);
  };

  const desktopMode = isTauri();
  return (
    <Command.Dialog open={open} onOpenChange={onOpenChange} label="GP1247AI Studio 命令面板">
      <div className="relative flex items-center border-b border-[var(--border)] pr-2">
        <div className="min-w-0 flex-1">
          <Command.Input placeholder="输入指令、页面名称或设置… (Esc 关闭)" />
        </div>
        <button
          type="button"
          onClick={() => onOpenChange(false)}
          aria-label="关闭命令面板"
          className="flex h-7 w-7 shrink-0 cursor-pointer items-center justify-center rounded-md text-[var(--text-muted)] transition hover:bg-[var(--surface-hover)] hover:text-[var(--text)]"
        >
          <X className="h-4 w-4" />
        </button>
      </div>
      <Command.List>
        <Command.Empty>没有找到匹配的命令。</Command.Empty>

        <Command.Group heading="快捷动作">
          <Command.Item onSelect={() => run(() => onSendCmd('B:1', '试播开机动画'))}>
            <span className="flex items-center gap-2">
              <Play className="h-4 w-4" />
              试播开机动画
            </span>
            <span className="font-mono text-[11px] opacity-60">B:1</span>
          </Command.Item>
          <Command.Item onSelect={() => run(() => onSendCmd('W:1', '试播当前页亮屏动效'))}>
            <span className="flex items-center gap-2">
              <Sparkles className="h-4 w-4" />
              试播当前页亮屏动效
            </span>
            <span className="font-mono text-[11px] opacity-60">W:1</span>
          </Command.Item>
          <Command.Item
            onSelect={() =>
              run(() =>
                onSendCmd(
                  grayMode === 0 ? 'G:1' : 'G:0',
                  grayMode === 0 ? '已切换至 4-GRAY 真四级灰度' : '已切换至 1-BIT 60FPS 模式',
                ),
              )
            }
          >
            <span className="flex items-center gap-2">
              <Sparkles className="h-4 w-4 text-[var(--teal)]" />
              切换四级灰度 / 1-BIT（当前：{grayMode === 0 ? '1-BIT' : '4-GRAY'}）
            </span>
            <span className="font-mono text-[11px] opacity-60">{grayMode === 0 ? 'G:1' : 'G:0'}</span>
          </Command.Item>
          <Command.Item onSelect={() => run(onToggleSkin)}>
            <span className="flex items-center gap-2">
              <Palette className="h-4 w-4" />
              切换控制台皮肤（当前：{skin === 'rhine' ? '莱茵生命' : 'M3E 暗色'}）
            </span>
            <span className="font-mono text-[11px] opacity-60">SKIN</span>
          </Command.Item>
          <Command.Item onSelect={() => run(() => onToggleMode(mode === 'wifi' ? 'usb' : 'wifi'))}>
            <span className="flex items-center gap-2">
              {mode === 'wifi' ? <Plug className="h-4 w-4" /> : <Wifi className="h-4 w-4" />}
              切换通道至 {mode === 'wifi' ? (desktopMode ? 'USB 直连 (免弹窗原生)' : 'USB 直连 (Web Serial)') : 'Wi-Fi (WS :81)'}
            </span>
            <span className="font-mono text-[11px] opacity-60">LINK</span>
          </Command.Item>
          <Command.Item onSelect={() => run(onToggleConnect)}>
            <span className="flex items-center gap-2">
              <Radio className="h-4 w-4" />
              {connected ? '断开当前设备连接' : '立即连接设备'}
            </span>
            <span className="font-mono text-[11px] opacity-60">CONN</span>
          </Command.Item>
        </Command.Group>

        <Command.Group heading="切换 VFD 页面 (12 页)">
          {VFD_APPS.map((app) => (
            <Command.Item
              key={app.id}
              value={`${app.label} ${app.enLabel} ${app.id} ${app.short}`}
              onSelect={() => run(() => onSelectApp(app.id))}
            >
              <span className="flex items-center gap-2">
                <MonitorPlay className="h-4 w-4 opacity-75" />
                {app.label}
                <span className="text-xs opacity-55">{app.enLabel}</span>
              </span>
              <span className="font-mono text-[11px] opacity-60">A:{app.id}</span>
            </Command.Item>
          ))}
        </Command.Group>

        <Command.Group heading="跳转工作台视图">
          <Command.Item onSelect={() => run(() => onSelectNav('dashboard'))}>
            <span className="flex items-center gap-2"><MonitorPlay className="h-4 w-4" />屏幕镜像</span>
          </Command.Item>
          <Command.Item onSelect={() => run(() => onSelectNav('layout'))}>
            <span className="flex items-center gap-2"><LayoutGrid className="h-4 w-4" />设备设置</span>
          </Command.Item>
          <Command.Item onSelect={() => run(() => onSelectNav('companion'))}>
            <span className="flex items-center gap-2"><Radio className="h-4 w-4" />电脑联动</span>
          </Command.Item>
          <Command.Item onSelect={() => run(() => onSelectNav('hardware'))}>
            <span className="flex items-center gap-2"><Cpu className="h-4 w-4" />传感与接口</span>
          </Command.Item>
          <Command.Item onSelect={() => run(() => onSelectNav('flash'))}>
            <span className="flex items-center gap-2"><HardDriveUpload className="h-4 w-4" />刷机与视频</span>
          </Command.Item>
          <Command.Item onSelect={() => run(() => onSelectNav('diagnostics'))}>
            <span className="flex items-center gap-2"><Activity className="h-4 w-4" />自检与雷达</span>
          </Command.Item>
        </Command.Group>
      </Command.List>
    </Command.Dialog>
  );
}
