export interface VfdAppMeta {
  id: number;
  label: string;
  enLabel: string;
  group: 'main' | 'minus' | 'lab';
  short: string;
}

export const VFD_APPS: VfdAppMeta[] = [
  { id: 0, label: '天气时钟', enLabel: 'CHRONO', group: 'main', short: 'RL-01/02/03' },
  { id: 2, label: '音频监测', enLabel: 'ACOUSTIC', group: 'main', short: '4 视图' },
  { id: 3, label: '性能监测', enLabel: 'PCMON', group: 'main', short: 'UDP 4210' },
  { id: 5, label: '番茄专注', enLabel: 'FOCUS', group: 'main', short: '5 预设' },
  { id: 6, label: '硬件自检', enLabel: 'DIAGNOSTICS', group: 'main', short: '系统/雷达' },
  { id: 8, label: '日常简报', enLabel: 'BRIEFING', group: 'minus', short: '负一屏 6 卡' },
  { id: 9, label: '通知中心', enLabel: 'DISPATCH', group: 'minus', short: '双击 SW2' },
  { id: 4, label: '复古视频', enLabel: 'VFDV', group: 'lab', short: 'Bad Apple' },
  { id: 7, label: '护屏洗屏', enLabel: 'WASH', group: 'lab', short: '防烧屏' },
  { id: 10, label: '3D 线框', enLabel: 'LAB 3D', group: 'lab', short: '60 FPS' },
  { id: 11, label: '音乐盒', enLabel: 'MUSICBOX', group: 'lab', short: '8-bit' },
  { id: 12, label: '宽屏游戏', enLabel: 'BREAKOUT', group: 'lab', short: '打砖块' },
];

export const DEFAULT_PAGE_ORDER = [0, 2, 3, 5, 6];

export const APP_BY_ID = new Map<number, VfdAppMeta>(VFD_APPS.map((a) => [a.id, a]));

export type NavTab = 'dashboard' | 'layout' | 'companion' | 'hardware' | 'flash' | 'diagnostics';
export type StudioSkin = 'rhine' | 'm3e';
