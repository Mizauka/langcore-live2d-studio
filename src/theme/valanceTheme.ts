import type { ThemeModeOptions } from '@mizauka/valance-ui-react';
import type { Locale } from '../i18n/translations';

export const VALANCE_THEME_CONFIG: ThemeModeOptions = {
  themeStorageKey: 'langcore-valance-theme',
  accentStorageKey: 'langcore-valance-accent',
  paletteStorageKey: 'langcore-valance-palette',
  monetSeedStorageKey: 'langcore-valance-monet-seed',
  monetHarmonyStorageKey: 'langcore-valance-monet-harmony',
  monetHueShiftStorageKey: 'langcore-valance-monet-hue-shift',
  monetFollowSystemStorageKey: 'langcore-valance-monet-follow-system',
  surfaceModeStorageKey: 'langcore-valance-surface',
  defaultTheme: 'system',
  defaultAccent: 'default',
  defaultPalette: 'valance',
  defaultMonetHarmony: 'counterpoint',
  defaultSurfaceMode: 'monet',
  syncMetaThemeColor: true,
};

export const VALANCE_PALETTE_NAMES: Record<string, Record<Locale, string>> = {
  valance: {
    'zh-CN': '暖橙青碧',
    'zh-TW': '暖橙青碧',
    en: 'Warm Orange',
    ja: 'オレンジ・ティール',
    ko: '웜 오렌지',
  },
  crimson: {
    'zh-CN': '绯樱靛蓝',
    'zh-TW': '緋櫻靛藍',
    en: 'Crimson Indigo',
    ja: 'クリムゾン・インディゴ',
    ko: '크림슨 인디고',
  },
  cobalt: {
    'zh-CN': '晴空茶金',
    'zh-TW': '晴空茶金',
    en: 'Sky Cobalt',
    ja: 'コバルト・ゴールド',
    ko: '스카이 코발트',
  },
  forest: {
    'zh-CN': '松林暖杏',
    'zh-TW': '松林暖杏',
    en: 'Forest Apricot',
    ja: 'フォレスト・アプリコット',
    ko: '포레스트 애프리콧',
  },
  violet: {
    'zh-CN': '鸢尾海蓝',
    'zh-TW': '鳶尾海藍',
    en: 'Iris Azure',
    ja: 'アイリス・アジュール',
    ko: '아이리스 아주르',
  },
  rose: {
    'zh-CN': '山茶丁香',
    'zh-TW': '山茶丁香',
    en: 'Camellia Lilac',
    ja: 'カメリア・ライラック',
    ko: '카멜리아 라일락',
  },
};

export const VALANCE_UI_COPY: Record<
  Locale,
  {
    sectionTitle: string;
    paletteLabel: string;
    prideLabel: string;
    monetLabel: string;
    surfaceLabel: string;
    swapAccent: string;
    surfaces: { monet: string; simple: string; oled: string };
    harmonies: { counterpoint: string; botanical: string; prism: string };
  }
> = {
  'zh-CN': {
    sectionTitle: 'Valance 外观主题',
    paletteLabel: '标准配色',
    prideLabel: 'Pride 配色',
    monetLabel: '莫奈种子取色',
    surfaceLabel: '背景表面',
    swapAccent: '主副色对调',
    surfaces: { monet: 'Monet', simple: 'Simple', oled: 'OLED' },
    harmonies: { counterpoint: '冷暖矿石', botanical: '茶木柔搭', prism: '晴空邻阶' },
  },
  'zh-TW': {
    sectionTitle: 'Valance 外觀主題',
    paletteLabel: '標準配色',
    prideLabel: 'Pride 配色',
    monetLabel: '莫內種子取色',
    surfaceLabel: '背景表面',
    swapAccent: '主副色對調',
    surfaces: { monet: 'Monet', simple: 'Simple', oled: 'OLED' },
    harmonies: { counterpoint: '冷暖礦石', botanical: '茶木柔搭', prism: '晴空鄰階' },
  },
  en: {
    sectionTitle: 'Valance Theme',
    paletteLabel: 'Palettes',
    prideLabel: 'Pride Palettes',
    monetLabel: 'Monet Seed Color',
    surfaceLabel: 'Surface',
    swapAccent: 'Swap Accents',
    surfaces: { monet: 'Monet', simple: 'Simple', oled: 'OLED' },
    harmonies: { counterpoint: 'Counterpoint', botanical: 'Botanical', prism: 'Prism' },
  },
  ja: {
    sectionTitle: 'Valance テーマ',
    paletteLabel: '標準パレット',
    prideLabel: 'Pride パレット',
    monetLabel: 'モネ・シードカラー',
    surfaceLabel: 'サーフェス',
    swapAccent: 'アクセント入替',
    surfaces: { monet: 'Monet', simple: 'Simple', oled: 'OLED' },
    harmonies: { counterpoint: 'コントラスト', botanical: 'ボタニカル', prism: 'プリズム' },
  },
  ko: {
    sectionTitle: 'Valance 테마',
    paletteLabel: '기본 팔레트',
    prideLabel: 'Pride 팔레트',
    monetLabel: '모네 시드 컬러',
    surfaceLabel: '표면 모드',
    swapAccent: '강조색 반전',
    surfaces: { monet: 'Monet', simple: 'Simple', oled: 'OLED' },
    harmonies: { counterpoint: '대비', botanical: '보태니컬', prism: '프리즘' },
  },
};
