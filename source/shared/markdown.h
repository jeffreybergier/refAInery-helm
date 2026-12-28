#ifndef RF_MARKDOWN_H
#define RF_MARKDOWN_H
/* Layout for REC's inert subset. Runs borrow byte ranges from the owned
 * buffer and are sorted by visual row. No parsing occurs while painting. */
// @relation(RF-SW-REC-010, scope=range_start, role=Implementation)
static size_t text_run(const char *s,size_t len,int limit,int *width);
typedef struct {
  const char *text,*url;
  int row,x,n,image,rule;
  RFTextStyle style;
} RFMarkdownRun;
typedef struct {
  char *text;
  RFMarkdownRun *runs;
  int rows,count,capacity,width;
} RFMarkdown;
static inline void rf_markdown_clear(RFMarkdown *d)
{
  free(d->text); free(d->runs); *d=(RFMarkdown){0};
}
static inline int rf_external_link(const char *s)
{
  if (!s || strlen(s)>2048 || strpbrk(s," \t\r\n\\\"<>")) return 0;
  for (const unsigned char *p=(const unsigned char *)s;*p;++p) if (*p<32 || *p==127) return 0;
  const char *host=!strncmp(s,"https://",8) ? s+8 : !strncmp(s,"http://",7) ? s+7 : NULL;
  return host && strcspn(host,"/?#") && strcspn(host,"@")>=strcspn(host,"/?#");
}
static inline int rf_md_push(RFMarkdown *d,RFMarkdownRun r)
{
  if (d->count>=65536) return 0;
  if (d->capacity==d->count) {
    int capacity=d->capacity ? 2*d->capacity : 64;
    RFMarkdownRun *runs=realloc(d->runs,(size_t)capacity*sizeof *runs);
    if (!runs) return 0;
    d->runs=runs; d->capacity=capacity;
  }
  d->runs[d->count++]=r;
  return 1;
}
static inline int rf_md_line(RFMarkdown *d,char *p,int *code)
{
  RFTextStyle base=RF_BODY;
  int x=0;
  if (!strncmp(p,"```",3)) { *code=!*code; return 1; }
  if (*code) base=RF_NOTE;
  else if (*p=='#' && p[strspn(p,"#")]==' ') {
    size_t level=strspn(p,"#"); p+=level+1; base=level>2 ? RF_HEADLINE : RF_ROW_TITLE;
  } else if (!strncmp(p,"> ",2)) { p+=2; base=RF_NOTE_MUTED; x=16; }
  else if (!strcmp(p,"---")) return rf_md_push(d,(RFMarkdownRun){.row=d->rows++,.rule=1});
  char *end=p+strlen(p);
  int row=d->rows,em=0,strong=0,tick=0;
  while (p<end) {
    const char *url=NULL;
    int image=0;
    char *s=p,*after=NULL;
    if (*code) p=end;
    else if (*p=='\\' && p+1<end) { s=p+1; p+=2; }
    else if (*p=='`') { tick=!tick; ++p; continue; }
    else if (!tick && *p=='*') {
      if (p[1]=='*') { strong=!strong; p+=2; } else { em=!em; ++p; }
      continue;
    } else if (!tick && (*p=='[' || (p[0]=='!' && p[1]=='['))) {
      char *start=p+1+(*p=='!');
      char *target=start;
      while (target<end && *target!='[' && *target!=']') {
        if (*target=='\\' && target+1<end) ++target;
        ++target;
      }
      char *close=!strncmp(target,"](",2) ? strchr(target+2,')') : NULL;
      if (close && close-target<=2050) {
        *close=0; after=close+1;
        url=target+2;
        image=*p=='!' && !strncmp(url,"rec:",4) && strlen(url)==68 && strspn(url+4,"0123456789abcdef")==64;
        if (!image && !rf_external_link(url)) url=NULL;
        s=start; p=start;
        for (char *q=start;q<target;++q) {
          if (*q=='\\' && q+1<target) ++q;
          *p++=*q;
        }
        if (x && url) { ++row; x=0; }
        if (image) {
          if (!rf_md_push(d,(RFMarkdownRun){.row=row,.url=url,.image=1})) return 0;
          row+=6;
        }
      } else ++p;
    } else { ++p; p+=strcspn(p,"\\`*[!"); }
    RFTextStyle style=url ? RF_ACCENT : tick ? RF_SIGNAL : strong ? RF_HEADLINE : em ? RF_NOTE_MUTED : base;
    while (s<p) {
      int used=0,limit=d->width-40-x;
      if (limit<18) { ++row; x=0; continue; }
      size_t n=text_run(s,(size_t)(p-s),style==RF_ROW_TITLE ? limit*4/5 : limit,&used);
      if (!n) { if (!x) return 0; ++row; x=0; continue; }
      if (style==RF_ROW_TITLE) used=used*5/4;
      if (!rf_md_push(d,(RFMarkdownRun){.text=s,.url=url,.row=row,.x=x,.n=(int)n,.style=style})) return 0;
      s+=n; x+=used;
      if (s<p) { ++row; x=0; }
    }
    if (after) {
      p=after;
      if (url && p<end) { ++row; x=0; }
    }
  }
  d->rows=row+1;
  return 1;
}
static inline int rf_markdown(RFMarkdown *d,const char *body,int width)
{
  rf_markdown_clear(d);
  if (!body || strlen(body)>262144) return 0;
  d->width=width<96 ? 96 : width;
  d->text=malloc(strlen(body)+1);
  if (!d->text) return 0;
  strcpy(d->text,body);
  int code=0;
  for (char *p=d->text;p;) {
    char *next=strchr(p,'\n');
    if (next) *next++=0;
    if (!rf_md_line(d,p,&code)) { rf_markdown_clear(d);return 0; }
    p=next;
  }
  return 1;
}
static inline int rf_md_first(const RFMarkdown *d,int row)
{
  int lo=0,hi=d->count;
  while (lo<hi) { int mid=lo+(hi-lo)/2; if (d->runs[mid].row<row) lo=mid+1; else hi=mid; }
  return lo;
}
// @relation(RF-SW-REC-010, scope=range_end)
#endif
