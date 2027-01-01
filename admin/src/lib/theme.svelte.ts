export type ThemeName = 'light' | 'dark'
export type PaletteName = 'mantis' | 'ocean' | 'gold' | 'ember' | 'slate'

export const DEFAULT_PALETTE: PaletteName = 'mantis'
export const PALETTES: { id: PaletteName; label: string; swatch: string }[] = [
  { id: 'mantis', label: 'Mantis', swatch: '#5fd068' },
  { id: 'ocean', label: 'Ocean', swatch: '#2f8fd4' },
  { id: 'gold', label: 'Gold', swatch: '#d4a017' },
  { id: 'ember', label: 'Ember', swatch: '#e07a2f' },
  { id: 'slate', label: 'Slate', swatch: '#5c7ea3' },
]

export const appearanceState = $state({
  palette: DEFAULT_PALETTE as PaletteName,
  theme: 'light' as ThemeName,
})

export function isPalette(value: unknown): value is PaletteName {
  return value === 'mantis' || value === 'ocean' || value === 'gold' || value === 'ember' || value === 'slate'
}

export function paletteFromSettings(value: unknown): PaletteName {
  return isPalette(value) ? value : DEFAULT_PALETTE
}

export function themeFromSettings(darkMode: unknown): ThemeName {
  return darkMode === true ? 'dark' : 'light'
}

export function applyAppearance(palette: PaletteName, theme: ThemeName): void {
  appearanceState.palette = palette
  appearanceState.theme = theme
  document.documentElement.dataset.palette = palette
  document.documentElement.dataset.theme = theme
  document.documentElement.style.colorScheme = theme
}
