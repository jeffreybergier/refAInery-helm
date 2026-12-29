#ifndef RF_IOS_MEDIA_PLATFORM_H
#define RF_IOS_MEDIA_PLATFORM_H

#ifdef __OBJC__
#import <UIKit/UIKit.h>
#endif
#include "media_adapter.h"

typedef struct SDL_Window SDL_Window;
typedef struct SDL_Renderer SDL_Renderer;
/* Storage owns the exact complete file or immutable bytes until release.
 * Exactly one of path/memory is set. A path is absolute (never a URL);
 * memory contains copy.bytes bytes. Removal cannot invalidate a live lease. */
typedef struct {
  const char *path;
  void *token;
  const unsigned char *memory;
} RFIOSMediaLease;

typedef struct {
  /* Background serial lane; return a lease only with OK. Storage validates the
   * exact copy atomically (including length/revision) and refuses new leases
   * after deletion. No network or partial file. Inputs are borrowed for the call. */
  RFMediaResult (*acquire)(const char *, const RFMediaCopy *, RFIOSMediaLease *);
  /* Any thread, without filesystem I/O (defer cleanup if needed). Must not
   * need the app/worker to remain alive after session shutdown. */
  void (*release)(RFIOSMediaLease *);
} RFIOSMediaFiles;

/* Main thread, before session_open. Uses the SDL content view after the
 * theme/window wrapper is installed. Renderer is borrowed until close;
 * namespace/options are copied. After session_close pass four NULLs. */
RFMediaResult rf_ios_media_mount(SDL_Window *window, SDL_Renderer *renderer,
                                 const char *profile, const RFIOSMediaFiles *files);
/* Main thread, between completing a UI iteration and pumping UIKit again. */
void rf_ios_media_ui_yield(void);
#ifdef __OBJC__
/* Test seam. A NULL renderer interprets the surface in points. */
RFMediaResult rf_ios_media_mount_view(UIView *host, SDL_Renderer *renderer,
                                      const char *profile, const RFIOSMediaFiles *files);
#endif
#endif
