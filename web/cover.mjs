// Generated fallback artwork (UX-DR9): one of the mockup's four cover designs,
// picked by the FNV-1a hash of the track's title and artist so a song always
// gets the same cover, drawn in the current theme's Catppuccin palette,
// Macchiato or Latte. The designs carry no text, so a generated cover never
// names another record. While one shows, its accent tints the stage.

import { themeOf } from "./theme.mjs";

// The mockup's cover palette for each theme.
export const PALETTES = Object.freeze({
  macchiato: Object.freeze({
    crust: "#181926",
    base: "#24273a",
    mauve: "#c6a0f6",
    pink: "#f5bde6",
    lavender: "#b7bdf8",
    peach: "#f5a97f",
    red: "#ed8796",
    teal: "#8bd5ca",
    sky: "#91d7e3",
    blue: "#8aadf4",
    gold: "#eed49f",
  }),
  latte: Object.freeze({
    crust: "#dce0e8",
    base: "#eff1f5",
    mauve: "#8839ef",
    pink: "#ea76cb",
    lavender: "#7287fd",
    peach: "#fe640b",
    red: "#d20f39",
    teal: "#179299",
    sky: "#04a5e5",
    blue: "#1e66f5",
    gold: "#4c4f69",
  }),
});

// The stage's ambient color when no other applies: each theme's mauve.
export const DEFAULT_AMBIENT_RGB = Object.freeze({
  macchiato: "198, 160, 246",
  latte: "136, 57, 239",
});

// Each design names its accent, a palette key, and draws its layers in a
// palette.
export const DESIGNS = Object.freeze([
  Object.freeze({
    name: "heptagram",
    accent: "mauve",
    layers: (p) => `
      <circle cx="125" cy="125" r="88" fill="none" stroke="${p.mauve}" stroke-width="1.8" stroke-opacity="0.85"/>
      <circle cx="125" cy="125" r="68" fill="none" stroke="${p.pink}" stroke-width="1.2" stroke-dasharray="3 4"/>
      <polygon points="125,36 198,182 44,88 206,88 52,182" fill="none" stroke="${p.mauve}" stroke-width="2.1"/>
      <polygon points="125,214 198,68 44,162 206,162 52,68" fill="none" stroke="${p.lavender}" stroke-width="1.3" stroke-opacity="0.8"/>
      <circle cx="125" cy="125" r="14" fill="${p.base}" stroke="${p.mauve}" stroke-width="1.8"/>
      <circle cx="125" cy="125" r="4.5" fill="${p.mauve}"/>`,
  }),
  Object.freeze({
    name: "tuningfork",
    accent: "peach",
    layers: (p) => `
      <circle cx="125" cy="125" r="84" fill="none" stroke="${p.peach}" stroke-width="2.1"/>
      <circle cx="125" cy="125" r="60" fill="none" stroke="${p.red}" stroke-width="1.4" stroke-dasharray="8 4"/>
      <path d="M102 52 V116 C102 135 148 135 148 116 V52" fill="none" stroke="${p.gold}" stroke-width="8.5" stroke-linecap="round"/>
      <line x1="125" y1="131" x2="125" y2="200" stroke="${p.gold}" stroke-width="8.5" stroke-linecap="round"/>
      <path d="M86 66 Q 74 90 86 114 M164 66 Q 176 90 164 114" fill="none" stroke="${p.peach}" stroke-width="2"/>`,
  }),
  Object.freeze({
    name: "peaks",
    accent: "teal",
    layers: (p) => `
      <circle cx="182" cy="56" r="14" fill="${p.red}" fill-opacity="0.92"/>
      <polygon points="12,186 68,76 118,150 162,58 236,186" fill="${p.sky}" fill-opacity="0.24" stroke="${p.teal}" stroke-width="2"/>
      <polygon points="38,196 96,106 144,164 192,96 242,196" fill="${p.crust}" fill-opacity="0.72" stroke="${p.sky}" stroke-width="1.5"/>
      <line x1="12" y1="186" x2="238" y2="186" stroke="${p.teal}" stroke-width="1.8"/>`,
  }),
  Object.freeze({
    name: "oscilloscope",
    accent: "blue",
    layers: (p) => `
      <circle cx="125" cy="125" r="88" fill="none" stroke="${p.blue}" stroke-width="1.3" stroke-opacity="0.55"/>
      <circle cx="125" cy="125" r="64" fill="none" stroke="${p.teal}" stroke-width="1.8"/>
      <path d="M18 125 Q 55 38, 90 125 T 160 125 T 232 125" fill="none" stroke="${p.teal}" stroke-width="2.5"/>
      <path d="M18 125 Q 55 212, 90 125 T 160 125 T 232 125" fill="none" stroke="${p.mauve}" stroke-width="2.1"/>`,
  }),
]);

const encoder = new TextEncoder();

// 32-bit FNV-1a over the UTF-8 bytes of `text`.
export function fnv1a32(text) {
  let hash = 0x811c9dc5;
  for (const byte of encoder.encode(text)) {
    hash ^= byte;
    hash = Math.imul(hash, 0x01000193) >>> 0;
  }
  return hash >>> 0;
}

// The track's title and artist; empty when there is no track.
export function coverKey(track) {
  return track ? `${track.title}\u0000${track.artist}` : "";
}

export function designFor(track) {
  return DESIGNS[fnv1a32(coverKey(track)) % DESIGNS.length];
}

function paletteOf(theme) {
  return PALETTES[themeOf(theme)];
}

// The design's accent in `theme`, as "r, g, b".
export function accentRgb(design, theme) {
  const hex = paletteOf(theme)[design.accent];
  return [1, 3, 5].map((at) => parseInt(hex.slice(at, at + 2), 16)).join(", ");
}

export function coverSvg(design, theme) {
  const p = paletteOf(theme);
  return `<svg viewBox="0 0 250 250" xmlns="http://www.w3.org/2000/svg">
    <defs>
      <radialGradient id="bg" cx="50%" cy="48%" r="70%">
        <stop offset="0%" stop-color="${p[design.accent]}" stop-opacity="0.28"/>
        <stop offset="55%" stop-color="${p.base}"/>
        <stop offset="100%" stop-color="${p.crust}"/>
      </radialGradient>
    </defs>
    <rect width="250" height="250" fill="url(#bg)"/>${design.layers(p)}
  </svg>`;
}

// An inline image of the design in `theme`, so it needs nothing from the
// network.
export function coverDataUri(design, theme) {
  const svg = coverSvg(design, theme).replace(/\s+/g, " ").trim();
  return `data:image/svg+xml;charset=utf-8,${encodeURIComponent(svg)}`;
}
