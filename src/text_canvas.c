#include "text.h"

#include <emscripten.h>
#include <stdlib.h>

EM_JS(void, bake_mask, (const char *text, int size, int w, int h, int lines,
                       int bold, unsigned int *pixels), {
  const canvas = Module.rfTextCanvas || (Module.rfTextCanvas = document.createElement("canvas"));
  canvas.width = w;
  canvas.height = h;
  const context = canvas.getContext("2d", { willReadFrequently: true });
  context.font = (bold ? "700 " : "400 ") + size + "px system-ui, sans-serif";
  context.textBaseline = "top";
  context.fillStyle = "#fff";
  const value = UTF8ToString(text);
  const segments = typeof Intl.Segmenter === "function"
    ? new Intl.Segmenter(undefined, { granularity: "grapheme" }).segment(value)
    : Array.from(value);
  let row = "";
  let line = 0;
  for (const segment of segments) {
    const glyph = typeof segment === "string" ? segment : segment.segment;
    if (glyph === "\n" || (row && context.measureText(row + glyph).width > w)) {
      context.fillText(row, 0, line * (size + 5));
      row = "";
      if (++line === lines) break;
    }
    if (glyph !== "\n") row += glyph;
  }
  if (line < lines) context.fillText(row, 0, line * (size + 5));
  const bytes = context.getImageData(0, 0, w, h).data;
  const first = pixels >>> 2;
  for (let i = 0; i < w * h; i++) HEAPU32[first + i] = 0x00ffffff | (bytes[i * 4 + 3] << 24);
});

SDL_Texture *rf_text_bake(SDL_Renderer *renderer, const char *text,
                          int size, int width, int lines, int bold)
{
  int height = (size + 5) * lines;
  unsigned int *pixels = malloc((size_t)width * (size_t)height * sizeof *pixels);
  if (!pixels) return NULL;
  bake_mask(text, size, width, height, lines, bold, pixels);
  SDL_Texture *texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
    SDL_TEXTUREACCESS_STATIC, width, height);
  if (texture && SDL_UpdateTexture(texture, NULL, pixels, width * (int)sizeof *pixels) < 0) {
    SDL_DestroyTexture(texture);
    texture = NULL;
  }
  free(pixels);
  if (texture) (void)SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
  return texture;
}
