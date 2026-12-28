#include "text.h"

#include <pango/pangocairo.h>

static void set_face(PangoLayout *layout,int size,int face)
{
  PangoFontDescription *font=pango_font_description_new();
  pango_font_description_set_family(font,face&4 ? "Monospace" : "Sans");
  pango_font_description_set_weight(font,face&1 ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL);
  pango_font_description_set_style(font,face&2 ? PANGO_STYLE_ITALIC : PANGO_STYLE_NORMAL);
  pango_font_description_set_absolute_size(font,(double)size*PANGO_SCALE);
  pango_layout_set_font_description(layout,font);
  pango_font_description_free(font);
}

int rf_text_measure(const char *text,int size,int face)
{
  PangoContext *ctx=pango_font_map_create_context(pango_cairo_font_map_get_default());
  PangoLayout *layout=pango_layout_new(ctx);
  set_face(layout,size,face);
  pango_layout_set_text(layout,text,-1);
  int width;
  pango_layout_get_pixel_size(layout,&width,NULL);
  g_object_unref(layout);
  g_object_unref(ctx);
  return width;
}

SDL_Texture *rf_text_bake(SDL_Renderer *renderer, const char *text,
                          int size, int width, int lines, int bold, SDL_Color ink, float scale, SDL_Rect *bounds)
{
  size = rf_text_px(size, scale);
  width = rf_text_px(width, scale);
  int pad = rf_text_px(RF_TEXT_PAD, scale);
  PangoFontMap *map = pango_cairo_font_map_get_default();
  PangoContext *context = pango_font_map_create_context(map);
  PangoLayout *layout = pango_layout_new(context);
  set_face(layout,size,bold);
  pango_layout_set_width(layout, width * PANGO_SCALE);
  pango_layout_set_height(layout, -lines);
  pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
  pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
  char *valid = g_utf8_make_valid(text, -1);
  pango_layout_set_text(layout, valid, -1);
  g_free(valid);
  int w = 0;
  int h = 0;
  pango_layout_get_pixel_size(layout, &w, &h);
  SDL_Texture *texture = NULL;
  if (w > 0 && h > 0) {
    h += 2 * pad;
    cairo_surface_t *image = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t *cr = cairo_create(image);
    cairo_set_source_rgb(cr, ink.r / 255.0, ink.g / 255.0, ink.b / 255.0);
    cairo_move_to(cr, 0, pad);
    pango_cairo_show_layout(cr, layout);
    cairo_destroy(cr);
    cairo_surface_flush(image);
    if (cairo_surface_status(image) == CAIRO_STATUS_SUCCESS) {
      SDL_Surface *surface = SDL_CreateRGBSurface(0, w, h, 32,
        0x00ff0000, 0x0000ff00, 0x000000ff, 0xff000000);
      if (surface && SDL_LockSurface(surface) == 0) {
        const unsigned char *pixels = cairo_image_surface_get_data(image);
        int stride = cairo_image_surface_get_stride(image);
        for (int y = 0; y < h; ++y) {
          Uint32 *out = (Uint32 *)((unsigned char *)surface->pixels + y * surface->pitch);
          const Uint32 *row = (const Uint32 *)(pixels + y * stride);
          for (int x = 0; x < w; ++x) out[x] = rf_straight_argb(row[x]);
        }
        rf_ink_bounds(bounds,surface->pixels,surface->pitch,w,h);
        SDL_UnlockSurface(surface);
        texture = SDL_CreateTextureFromSurface(renderer, surface);
      }
      SDL_FreeSurface(surface);
    }
    cairo_surface_destroy(image);
  }
  g_object_unref(layout);
  g_object_unref(context);
  if (texture) (void)SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
  return texture;
}
