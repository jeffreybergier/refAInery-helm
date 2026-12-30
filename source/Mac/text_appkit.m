/* HELM's render-thread text adapter. No AppKit objects escape a call. */
#import <AppKit/AppKit.h>
#include "text.h"
#include <float.h>
#include <limits.h>
#include <math.h>

static NSFont *font_for(int size, int face)
{
  NSFont *font = (face & 4) ? [NSFont userFixedPitchFontOfSize:size]
                            : [NSFont systemFontOfSize:size];
  NSFontTraitMask traits = 0;
  if (face & 1) traits |= NSBoldFontMask;
  if (face & 2) traits |= NSItalicFontMask;
  if (traits) {
    NSFont *variant = [[NSFontManager sharedFontManager] convertFont:font toHaveTrait:traits];
    if (variant) font = variant;
  }
  return font;
}

int rf_text_measure(const char *text, int size, int face)
{
  if (!text || size <= 0) return -1;
  NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
  NSString *string = [NSString stringWithUTF8String:text];
  NSDictionary *attrs = [NSDictionary dictionaryWithObject:font_for(size, face)
                                                    forKey:NSFontAttributeName];
  double width = string ? [string sizeWithAttributes:attrs].width : -1;
  int result = width <= INT_MAX ? (int)ceil(width) : -1;
  [pool drain];
  return result;
}

/* Tiger lacks NSStringDrawingTruncatesLastVisibleLine. Let AppKit choose
 * wrap points but place each row on HELM's grid: CJK fallback can make
 * a second line too tall for a two-row text container on Tiger. */
static void draw(NSString *string, NSFont *font, SDL_Color ink,
                 int width, int lines, int step, int pad)
{
  NSMutableParagraphStyle *style = [[NSMutableParagraphStyle alloc] init];
  [style setMinimumLineHeight:step];
  [style setMaximumLineHeight:step];
  [style setLineBreakMode:NSLineBreakByTruncatingTail];
  NSColor *color = [NSColor colorWithDeviceRed:ink.r / 255.0 green:ink.g / 255.0
                                         blue:ink.b / 255.0 alpha:1];
  NSDictionary *attrs = [NSDictionary dictionaryWithObjectsAndKeys:
    font, NSFontAttributeName, color, NSForegroundColorAttributeName,
    style, NSParagraphStyleAttributeName, nil];
  NSRect rect = NSMakeRect(0, pad + step * (lines - 1), width, step);
  if (lines == 1) {
    [string drawInRect:rect withAttributes:attrs];
  } else {
    NSDictionary *wrap = [NSDictionary dictionaryWithObject:font forKey:NSFontAttributeName];
    NSTextStorage *storage = [[NSTextStorage alloc] initWithString:string attributes:wrap];
    NSLayoutManager *layout = [[NSLayoutManager alloc] init];
    NSTextContainer *box = [[NSTextContainer alloc] initWithContainerSize:NSMakeSize(width, FLT_MAX)];
    [box setLineFragmentPadding:0];
    [layout addTextContainer:box];
    [storage addLayoutManager:layout];
    NSUInteger count = [layout numberOfGlyphs], glyph = 0;
    for (int row = 0; row < lines && glyph < count; ++row) {
      NSRange fragment;
      [layout lineFragmentRectForGlyphAtIndex:glyph effectiveRange:&fragment];
      if (!fragment.length) break;
      NSRange chars = [layout characterRangeForGlyphRange:fragment actualGlyphRange:NULL];
      NSString *line = row == lines - 1 ? [string substringFromIndex:chars.location]
                                       : [string substringWithRange:chars];
      [line drawInRect:rect withAttributes:attrs];
      glyph = NSMaxRange(fragment);
      rect.origin.y -= step;
    }
    [box release];
    [layout release];
    [storage release];
  }
  [style release];
}

SDL_Texture *rf_text_bake(SDL_Renderer *renderer, const char *text,
                          int size, int width, int lines, int face,
                          SDL_Color ink, float scale, SDL_Rect *bounds)
{
  if (!renderer || !text || size <= 0 || size > INT_MAX - 5 || width <= 0 ||
      lines <= 0 || !(scale > 0) || (double)(size + 5) * scale >= INT_MAX / 8 ||
      (double)width * scale >= INT_MAX / 8) return NULL;
  int step = rf_text_px(size + 5, scale), pad = rf_text_px(RF_TEXT_PAD, scale);
  width = rf_text_px(width, scale);
  size = rf_text_px(size, scale);
  if (!width || !size || lines > (INT_MAX / (4 * width) - 2 * pad) / step) return NULL;
  int height = step * lines + 2 * pad;
  NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
  NSString *string = [NSString stringWithUTF8String:text];
  NSBitmapImageRep *bitmap = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL
    pixelsWide:width pixelsHigh:height bitsPerSample:8 samplesPerPixel:4
    hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
    bytesPerRow:width * 4 bitsPerPixel:32];
  NSGraphicsContext *context = bitmap ? [NSGraphicsContext graphicsContextWithBitmapImageRep:bitmap] : nil;
  SDL_Texture *texture = NULL;
  if (context && string) {
    Uint8 *pixels = [bitmap bitmapData];
    int pitch = (int)[bitmap bytesPerRow];
    memset(pixels, 0, pitch * height);
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:context];
    draw(string, font_for(size, face), ink, width, lines, step, pad);
    [NSGraphicsContext restoreGraphicsState];
    /* AppKit supplies premultiplied RGBA bytes. SDL wants straight ARGB
     * words in host order, including on big-endian PowerPC. */
    for (int y = 0; y < height; ++y) {
      Uint8 *p = pixels + y * pitch;
      for (int x = 0; x < width; ++x, p += 4) {
        Uint32 pixel = ((Uint32)p[3] << 24) | (p[0] << 16) | (p[1] << 8) | p[2];
        *(Uint32 *)p = rf_straight_argb(pixel);
      }
    }
    rf_ink_bounds(bounds, pixels, pitch, width, height);
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
                                SDL_TEXTUREACCESS_STATIC, width, height);
    if (texture && (SDL_UpdateTexture(texture, NULL, pixels, pitch) < 0 ||
                    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND) < 0)) {
      SDL_DestroyTexture(texture);
      texture = NULL;
    }
  }
  [bitmap release];
  [pool drain];
  return texture;
}
