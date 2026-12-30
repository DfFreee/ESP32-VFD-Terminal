import type React from 'react';
import { Columns2, Rows2, Square } from 'lucide-react';
import type { SummaryCardItem } from '../../transport/types';

export type LayoutSubTab = 'pages' | 'display' | 'network';

export interface CityResultItem {
  name: string;
  adm1: string;
  adm2: string;
  country: string;
  lat: number;
  lon: number;
  locId: string;
}

export const DEFAULT_SUMMARY_ORDER = [0, 1, 2, 3];

export const EMPTY_CARDS: SummaryCardItem[] = [
  { slot: 0, title: '', value: '', sub: '' },
  { slot: 1, title: '', value: '', sub: '' },
  { slot: 2, title: '', value: '', sub: '' },
  { slot: 3, title: '', value: '', sub: '' },
];

export const SUMMARY_LAYOUTS: Array<{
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

export const SOURCE_LABELS: Record<string, string> = {
  qweather: '和风 GeoAPI',
  'open-meteo': 'Open-Meteo',
  'offline-fallback': '本地城市库',
  'not-found': '未找到匹配城市',
};

export function isValidSummaryOrder(arr?: number[]): arr is number[] {
  if (!arr || arr.length !== 4) return false;
  const s = new Set(arr);
  return s.size === 4 && [0, 1, 2, 3].every((n) => s.has(n));
}

