#include "text.h"
#include <math.h>

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>

static CFDictionaryRef font_attributes(int size, int face)
{
  /* Render thread only. Retain a bounded set of immutable face/size
   * dictionaries, never a shaped line or user text. Measurement and paint
   * still use exactly the same typesetter, fallback, and rounding as before. */
  enum { SLOTS = 24 };
  static struct { int size,face; CFDictionaryRef attrs; } cache[SLOTS];
  static unsigned next;
  face &= face & 4 ? 5 : 3;
  for (unsigned i = 0; i < SLOTS; ++i)
    if (cache[i].attrs && cache[i].size == size && cache[i].face == face) return cache[i].attrs;

  CFStringRef name = face & 4 ? (face & 1 ? CFSTR("Courier-Bold") : CFSTR("Courier")) :
    face & 2 ? (face & 1 ? CFSTR("HelveticaNeue-BoldItalic") : CFSTR("HelveticaNeue-Italic")) :
    face & 1 ? CFSTR("HelveticaNeue-Bold") : CFSTR("HelveticaNeue");
  CTFontRef font = CTFontCreateWithName(name, (CGFloat)size, NULL);
  if (!font) return NULL;
  const void *keys[] = { kCTFontAttributeName, kCTForegroundColorFromContextAttributeName };
  const void *values[] = { font, kCFBooleanTrue };
  CFDictionaryRef attrs = CFDictionaryCreate(NULL, keys, values, 2,
    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
  CFRelease(font);
  if (!attrs) return NULL;
  if (cache[next].attrs) CFRelease(cache[next].attrs);
  cache[next].size = size;
  cache[next].face = face;
  cache[next].attrs = attrs;
  next = (next + 1) % SLOTS;
  return attrs;
}

static CTTypesetterRef typesetter(const char *text, int size, int face)
{
  CFStringRef string = CFStringCreateWithCString(NULL, text, kCFStringEncodingUTF8);
  if (!string) return NULL;
  CFDictionaryRef attrs = font_attributes(size, face);
  CFAttributedStringRef attributed = attrs ? CFAttributedStringCreate(NULL, string, attrs) : NULL;
  CFRelease(string);
  if (!attributed) return NULL;
  CTTypesetterRef type = CTTypesetterCreateWithAttributedString(attributed);
  CFRelease(attributed);
  return type;
}

int rf_text_measure(const char *text, int size, int face)
{
  CTTypesetterRef type = typesetter(text, size, face);
  if (!type) return -1;
  CTLineRef line = CTTypesetterCreateLine(type, CFRangeMake(0, 0));
  int width = line ? (int)ceil(CTLineGetTypographicBounds(line, NULL, NULL, NULL)) : -1;
  if (line) CFRelease(line);
  CFRelease(type);
  return width;
}

static void paint(CGContextRef context, CTTypesetterRef type, int size,
                  int width, int lines, int height, int step, int pad, SDL_Color ink)
{
  CGContextSetTextMatrix(context, CGAffineTransformIdentity);
  CGContextSetRGBFillColor(context, ink.r / 255.0, ink.g / 255.0, ink.b / 255.0, 1);
  CFIndex offset = 0;
  for (int i = 0; i < lines; ++i) {
    CFIndex length = CTTypesetterSuggestLineBreak(type, offset, width);
    if (!length) length = CTTypesetterSuggestClusterBreak(type, offset, width);
    if (length <= 0) break;
    /* Core Text uses the remaining text for a zero-length range. On the
     * final line let it shape the ellipsis rather than cutting a cluster. */
    int last = i + 1 == lines;
    CTLineRef line = CTTypesetterCreateLine(type, CFRangeMake(offset, last ? 0 : length));
    if (!line) break;
    if (last && CTLineGetTypographicBounds(line, NULL, NULL, NULL) > width) {
      CTLineRef shorter = CTLineCreateTruncatedLine(line, width, kCTLineTruncationEnd, NULL);
      if (shorter) { CFRelease(line); line = shorter; }
    }
    CGContextSetTextPosition(context, 0, height - pad - size - i * step);
    CTLineDraw(line, context);
    CFRelease(line);
    offset += length;
  }
}

SDL_Texture *rf_text_bake(SDL_Renderer *renderer, const char *text,
                          int size, int width, int lines, int bold, SDL_Color ink, float scale, SDL_Rect *bounds)
{
  int step = rf_text_px(size + 5, scale), pad = rf_text_px(RF_TEXT_PAD, scale);
  int height = step * lines + 2 * pad;
  width = rf_text_px(width, scale);
  size = rf_text_px(size, scale);
  CTTypesetterRef type = typesetter(text, size, bold);
  if (!type) return NULL;
  SDL_Surface *surface = SDL_CreateRGBSurface(0, width, height, 32,
    0x00ff0000, 0x0000ff00, 0x000000ff, 0xff000000);
  SDL_Texture *texture = NULL;
  if (surface && SDL_LockSurface(surface) == 0) {
    CGColorSpaceRef color = CGColorSpaceCreateDeviceRGB();
    if (color) {
      CGContextRef context = CGBitmapContextCreate(surface->pixels,
        (size_t)width, (size_t)height, 8, (size_t)surface->pitch, color,
        kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
      if (context) {
        CGContextClearRect(context, CGRectMake(0, 0, width, height));
        paint(context, type, size, width, lines, height, step, pad, ink);
        CGContextRelease(context);
        for (int y = 0; y < height; ++y) {
          Uint32 *line = (Uint32 *)((unsigned char *)surface->pixels + y * surface->pitch);
          for (int x = 0; x < width; ++x) line[x] = rf_straight_argb(line[x]);
        }
        rf_ink_bounds(bounds,surface->pixels,surface->pitch,width,height);
        SDL_UnlockSurface(surface);
        texture = SDL_CreateTextureFromSurface(renderer, surface);
      } else {
        SDL_UnlockSurface(surface);
      }
      CGColorSpaceRelease(color);
    } else {
      SDL_UnlockSurface(surface);
    }
  }
  SDL_FreeSurface(surface);
  CFRelease(type);
  if (texture) (void)SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
  return texture;
}
