#ifndef RF_FILE_HANDOFF_H
#define RF_FILE_HANDOFF_H

#include <stddef.h>
#include <string.h>
#include <strings.h>

enum { RF_FILE_NAME=200 };
typedef enum {
  RF_FILE_FAILED, RF_FILE_STARTED, RF_FILE_CONFIRM, RF_FILE_NO_VIEWER, RF_FILE_BUSY, RF_FILE_DOWNLOADING
} RFFileResult;

/* Only local document names reach the OS. Never interpret a sender path as
 * a URL. Keep the suffix when shortening a name, including on UTF-8 input. */
static inline int rf_file_name(char out[RF_FILE_NAME],const char *source,const unsigned char *data,size_t n)
{
  static const char *const blocked[]={
    "app","command","sh","bash","zsh","csh","ksh","tool","workflow","scpt","scptd","applescript",
    "js","jse","mjs","vbs","py","pl","rb","jar","class","exe","com","bat","cmd","ps1","msi",
    "pkg","mpkg","dmg","ipa","deb","mobileconfig","prefpane","plugin","bundle","kext","dylib",
    "lnk","url","webloc","inetloc","fileloc","alias","desktop","shortcut","terminal","term",
    "html","htm","xhtml","svg","svgz","hta",NULL
  };
  static const unsigned char magic[][4]={
    {0xfe,0xed,0xfa,0xce},{0xce,0xfa,0xed,0xfe},{0xfe,0xed,0xfa,0xcf},{0xcf,0xfa,0xed,0xfe},
    {0xca,0xfe,0xba,0xbe},{0xbe,0xba,0xfe,0xca},{0xca,0xfe,0xba,0xbf},{0xbf,0xba,0xfe,0xca},
    {0x7f,'E','L','F'},{'J','o','y','!'},{'x','a','r','!'},{'L',0,0,0}
  };
  if (!data || !n || (n>=2 && (!memcmp(data,"MZ",2) || !memcmp(data,"#!",2)))) return 0;
  for (size_t i=0;n>=4 && i<sizeof magic/sizeof *magic;i++) if (!memcmp(data,magic[i],4)) return 0;
  const char *base=source;
  for (const char *p=source;*p;p++) if (strchr("/\\:",*p)) base=p+1;
  while (*base=='.' || *base==' ') ++base;
  size_t len=strlen(base);
  while (len && ((unsigned char)base[len-1]<=32 || base[len-1]=='.')) --len;
  if (!len) { base="Attachment"; len=strlen(base); }
  size_t dot=len;
  while (dot && base[dot-1]!='.') --dot;
  if (dot) for (int i=0;blocked[i];i++)
    if (strlen(blocked[i])==len-dot && !strncasecmp(base+dot,blocked[i],len-dot)) return 0;
  size_t stem=dot ? dot-1 : len;
  /* Never let truncation expose an earlier suffix as the final one. */
  const char *extension=n>=5 && !memcmp(data,"%PDF-",5) ? ".pdf" : len-stem>48 ? ".bin" : NULL;
  size_t suffix=extension ? strlen(extension) : len-stem;
  if (stem+suffix>=RF_FILE_NAME) {
    stem=RF_FILE_NAME-1-suffix;
    while (stem && ((unsigned char)base[stem]&192)==128) --stem;
  }
  memcpy(out,base,stem);
  memcpy(out+stem,extension ? extension : base+len-suffix,suffix);
  out[stem+suffix]=0;
  for (char *p=out;*p;p++) {
    if ((unsigned char)*p<32 || strchr("\177<>\"|?*",*p)) *p='_';
    if ((unsigned char)*p==0xe2 && (unsigned char)p[1]==0x80 &&
        (unsigned char)p[2]>=0xaa && (unsigned char)p[2]<=0xae) return 0;
  }
  return *out!=0;
}

struct SDL_Window;
/* The adapter must consume or copy bytes before returning. Coordinates are
 * SDL window points, not pixels. CONFIRM retains only the current selection. */
#if defined(__APPLE__) || defined(__EMSCRIPTEN__) || defined(RF_FILE_TEST)
RFFileResult rf_file_present(struct SDL_Window *,const char *,const unsigned char *,size_t,
                             int x,int y,int width,int height,int confirmed);
#else
static inline RFFileResult rf_file_present(struct SDL_Window *window,const char *name,const unsigned char *data,
                                           size_t n,int x,int y,int width,int height,int confirmed)
{
  (void)window; (void)name; (void)data; (void)n; (void)x; (void)y; (void)width; (void)height; (void)confirmed;
  return RF_FILE_NO_VIEWER;
}
#endif
#ifdef __APPLE__
void rf_file_cleanup(void);
#endif
#endif
