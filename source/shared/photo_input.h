#ifndef RF_PHOTO_INPUT_H
#define RF_PHOTO_INPUT_H
#include "store.h"
/* The platform owns both buffers until this main-thread callback returns. */
enum { RF_PICK_CANCEL,RF_PICK_INVALID,RF_PICK_LARGE,RF_PICK_DENIED,RF_PICK_READY,RF_PICK_BUSY };
void rf_photo_complete(unsigned token,int result,const unsigned char *bytes,int n,const void *rgba,int w,int h);
#ifdef __IPHONEOS__
#include <SDL.h>
int rf_ios_photo_sources(void);
int rf_ios_photo_open(SDL_Window *,unsigned token,int document);
#endif
#endif
