// The ambient backdrop's rules (DESIGN.md Colors, EXPERIENCE.md "Artwork
// unavailable"): the color sampled from the track's artwork, which tints the
// stage glow, the progress glow and the backdrop's vignette, and the
// backdrop's background-image. ambientOf() and backdropImage() are pure;
// sampleArtwork() loads the artwork a second time, in an anonymous-CORS image
// of its own, so the sleeve, the label and the backdrop never depend on it.

// The sample's width and height, in pixels.
export const SAMPLE_SIZE = 16;

// The color of `data`, RGBA pixels as getImageData() gives them: the mean of
// the pixels at least half opaque, each weighted by its chroma (its largest
// channel minus its smallest), or their plain mean when every one is grey.
// "r, g, b" with each channel rounded, or null with no such pixel.
export function ambientOf(data) {
  const weighted = { r: 0, g: 0, b: 0, w: 0 };
  const plain = { r: 0, g: 0, b: 0, n: 0 };
  for (let i = 0; i + 3 < data.length; i += 4) {
    if (data[i + 3] < 128) {
      continue;
    }
    const r = data[i];
    const g = data[i + 1];
    const b = data[i + 2];
    const w = Math.max(r, g, b) - Math.min(r, g, b);
    weighted.r += r * w;
    weighted.g += g * w;
    weighted.b += b * w;
    weighted.w += w;
    plain.r += r;
    plain.g += g;
    plain.b += b;
    plain.n += 1;
  }
  if (plain.n === 0) {
    return null;
  }
  const [sums, total] = weighted.w > 0 ? [weighted, weighted.w] : [plain, plain.n];
  return [sums.r, sums.g, sums.b].map((sum) => Math.round(sum / total)).join(", ");
}

// The CSS background-image that shows `src`, with the characters that could
// end its quoted string, `"`, `\` and line breaks, percent-encoded.
export function backdropImage(src) {
  const escaped = src.replace(/["\\\n\r\f]/g, (char) => `%${char.charCodeAt(0).toString(16).toUpperCase().padStart(2, "0")}`);
  return `url("${escaped}")`;
}

// Loads `url` in an anonymous-CORS image made with `doc`, draws it on a
// SAMPLE_SIZE square canvas and reads its pixels. Resolves to ambientOf()
// those pixels, or to null when the image fails to load, which it does
// without CORS headers, or when its pixels cannot be read. Never rejects.
export function sampleArtwork(doc, url) {
  return new Promise((resolve) => {
    const image = doc.createElement("img");
    image.crossOrigin = "anonymous";
    image.decoding = "async";
    image.onload = () => {
      try {
        const canvas = doc.createElement("canvas");
        canvas.width = SAMPLE_SIZE;
        canvas.height = SAMPLE_SIZE;
        const context = canvas.getContext("2d", { willReadFrequently: true });
        context.drawImage(image, 0, 0, SAMPLE_SIZE, SAMPLE_SIZE);
        resolve(ambientOf(context.getImageData(0, 0, SAMPLE_SIZE, SAMPLE_SIZE).data));
      } catch {
        resolve(null);
      }
    };
    image.onerror = () => resolve(null);
    image.src = url;
  });
}
