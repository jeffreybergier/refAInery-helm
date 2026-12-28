#include "text.h"

#include <emscripten.h>
#include <stdlib.h>

EM_JS(int, rf_text_measure, (const char *text, int size, int face), {
  const ctx = Module.rfMeasure || (Module.rfMeasure = document.createElement("canvas").getContext("2d"));
  ctx.font = (face & 2 ? "italic " : "") + (face & 1 ? "700 " : "400 ") + size +
             (face & 4 ? "px monospace" : "px system-ui, sans-serif");
  return Math.ceil(ctx.measureText(UTF8ToString(text)).width);
});

EM_JS(int, bake_rgba, (const char *text, int size, int w, int h, int lines,
                       int step, int pad, float scale, int bold, int r, int g, int b, unsigned int *pixels), {
  const canvas = Module.rfTextCanvas || (Module.rfTextCanvas = document.createElement("canvas"));
  canvas.width = w;
  canvas.height = h;
  const context = canvas.getContext("2d", { willReadFrequently: true });
  context.font = (bold & 2 ? "italic " : "") + (bold & 1 ? "700 " : "400 ") + size +
                 (bold & 4 ? "px monospace" : "px system-ui, sans-serif");
  context.textBaseline = "alphabetic";
  context.fillStyle = "rgb(" + r + "," + g + "," + b + ")";
  const value = UTF8ToString(text);
  const segments = typeof Intl.Segmenter === "function"
    ? new Intl.Segmenter(undefined, { granularity: "grapheme" }).segment(value)
    : Array.from(value);
  let row = "";
  let line = 0;
  let used = 1;
  const boundaries = [];
  const paint = () => {
    const metrics = context.measureText(row);
    used = Math.max(used, Math.ceil(metrics.actualBoundingBoxRight || metrics.width) + 1);
    context.fillText(row, 0, pad + size + line * step);
  };
  for (const segment of segments) {
    const glyph = typeof segment === "string" ? segment : segment.segment;
    if (glyph === "\n" || (row && context.measureText(row + glyph).width > w)) {
      if (line + 1 === lines && glyph !== "\n") {
        while (boundaries.length && context.measureText(row + "…").width > w)
          row = row.slice(0, boundaries.pop());
        row += "…";
      }
      paint();
      row = "";
      boundaries.length = 0;
      if (++line === lines) break;
    }
    if (glyph !== "\n") { boundaries.push(row.length); row += glyph; }
  }
  if (line < lines) paint();
  // Avoid caching a full pane of transparent pixels for a short label.
  // Crop on a logical pixel boundary so SDL need not stretch an odd width at 2x.
  used = Math.min(w, Math.round(Math.ceil(used / scale) * scale));
  HEAPU8.set(context.getImageData(0, 0, used, h).data, pixels);
  return used;
});

SDL_Texture *rf_text_bake(SDL_Renderer *renderer, const char *text,
                          int size, int width, int lines, int bold, SDL_Color ink, float scale, SDL_Rect *bounds)
{
  int step = rf_text_px(size + 5, scale), pad = rf_text_px(RF_TEXT_PAD, scale);
  int height = step * lines + 2 * pad;
  width = rf_text_px(width, scale);
  unsigned int *pixels = malloc((size_t)width * (size_t)height * sizeof *pixels);
  if (!pixels) return NULL;
  width = bake_rgba(text, rf_text_px(size, scale), width, height, lines, step, pad, scale,
                    bold, ink.r, ink.g, ink.b, pixels);
  rf_ink_bounds(bounds,pixels,width*4,width,height);
  SDL_Texture *texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
    SDL_TEXTUREACCESS_STATIC, width, height);
  if (texture && SDL_UpdateTexture(texture, NULL, pixels, width * (int)sizeof *pixels) < 0) {
    SDL_DestroyTexture(texture);
    texture = NULL;
  }
  free(pixels);
  if (texture) (void)SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
  return texture;
}
