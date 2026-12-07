// The console's two themes (UX-DR1, EXPERIENCE.md theme toggle): Catppuccin
// Macchiato, the default, and Latte, which this browser remembers once
// chosen. A stored value other than "latte", no storage, or a storage that
// throws all give Macchiato. theme-boot.js repeats the key and the value, so
// a reload in Latte paints Latte first. Pure, so the rules can be tested
// without a browser.

export const THEME_STORAGE_KEY = "picoloco_catppuccin_theme";
export const DEFAULT_THEME = "macchiato";

// Each theme's name, for the pill's aria-label, and its toast.
export const THEME_COPY = Object.freeze({
  macchiato: Object.freeze({ name: "Macchiato", toast: "Catppuccin Macchiato" }),
  latte: Object.freeze({ name: "Latte", toast: "Catppuccin Latte" }),
});

// The theme `value` names: Latte for "latte", else Macchiato.
export function themeOf(value) {
  return value === "latte" ? "latte" : DEFAULT_THEME;
}

// The theme the pill and T switch to from `theme`.
export function otherTheme(theme) {
  return themeOf(theme) === "latte" ? DEFAULT_THEME : "latte";
}

// The pill's aria-label.
export function themeLabel(theme) {
  return `Theme: ${THEME_COPY[themeOf(theme)].name}`;
}

// The theme `storage`, a Storage or null, holds.
export function loadTheme(storage) {
  try {
    return themeOf(storage?.getItem(THEME_STORAGE_KEY));
  } catch {
    return DEFAULT_THEME;
  }
}

// Stores `theme` in `storage`, a Storage or null; a write that fails is
// ignored, so the theme then lasts only as long as the page.
export function saveTheme(storage, theme) {
  try {
    storage?.setItem(THEME_STORAGE_KEY, themeOf(theme));
  } catch {
    // Storage is full, disabled or denied.
  }
}
