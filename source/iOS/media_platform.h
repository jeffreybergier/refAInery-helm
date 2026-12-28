#ifndef RF_IOS_MEDIA_PLATFORM_H
#define RF_IOS_MEDIA_PLATFORM_H

#ifdef __OBJC__
#import <UIKit/UIKit.h>
typedef UIImage RFIOSMediaImage;
#else
typedef struct UIImage RFIOSMediaImage;
#endif
#include "media_adapter.h"

typedef struct SDL_Window SDL_Window;
typedef struct SDL_Renderer SDL_Renderer;
/* Storage owns the token and immutable, absolute filesystem path until release.
 * The path must keep naming this exact complete file until the decoder detaches,
 * even after removal from the storage index. No file:// or remote URL strings. */
typedef struct {
  const char *path;
  void *token;
} RFIOSMediaLease;

typedef struct {
  /* Background serial lane; return a lease only with OK. Storage validates the
   * exact copy atomically (including length/revision) and refuses new leases
   * after deletion. No network or partial file. Inputs are borrowed for the call. */
  RFMediaResult (*acquire)(const char *, const RFMediaCopy *, RFIOSMediaLease *);
  /* Any thread, nonblocking (defer filesystem cleanup if needed). Must not
   * need the app/worker to remain alive after session shutdown. */
  void (*release)(RFIOSMediaLease *);
  /* Optional main-thread lookup of already cached, authorized artwork only.
   * Borrowed result; nil for a cache miss. Never do disk or network I/O here. */
  RFIOSMediaImage *(*artwork)(const char *, const RFMediaKey *);
} RFIOSMediaFiles;

/* Main thread, before session_open. Uses the SDL content view after the
 * theme/window wrapper is installed. Renderer is borrowed until close;
 * namespace/options are copied. After session_close pass four NULLs. */
RFMediaResult rf_ios_media_mount(SDL_Window *window, SDL_Renderer *renderer,
                                 const char *profile, const RFIOSMediaFiles *files);
#ifdef __OBJC__
/* Test seam. A NULL renderer interprets the surface in points. */
RFMediaResult rf_ios_media_mount_view(UIView *host, SDL_Renderer *renderer,
                                      const char *profile, const RFIOSMediaFiles *files);
#endif
#endif
