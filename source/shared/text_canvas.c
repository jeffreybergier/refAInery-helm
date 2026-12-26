#include "text.h"

#include <emscripten.h>
#include <stdlib.h>

EM_JS(void, bake_rgba, (const char *text, int size, int w, int h, int lines,
                       int bold, int r, int g, int b, unsigned int *pixels), {
  const canvas = Module.rfTextCanvas || (Module.rfTextCanvas = document.createElement("canvas"));
  canvas.width = w;
  canvas.height = h;
  const context = canvas.getContext("2d", { willReadFrequently: true });
  context.font = (bold ? "700 " : "400 ") + size + "px system-ui, sans-serif";
  context.textBaseline = "top";
  context.fillStyle = "rgb(" + r + "," + g + "," + b + ")";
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
  HEAPU8.set(bytes, pixels);
});

SDL_Texture *rf_text_bake(SDL_Renderer *renderer, const char *text,
                          int size, int width, int lines, int bold, SDL_Color ink)
{
  int height = (size + 5) * lines;
  unsigned int *pixels = malloc((size_t)width * (size_t)height * sizeof *pixels);
  if (!pixels) return NULL;
  bake_rgba(text, size, width, height, lines, bold, ink.r, ink.g, ink.b, pixels);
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
