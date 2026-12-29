#include "markdown.h"
#include "text.h"
#include "text_cluster.h"
#include "parts.h"
#include "../deps/md4c/md4c.h"
#include "../deps/md4c/entity.h"
#include <stdlib.h>
#include <limits.h>
#include <ctype.h>
#include <string.h>

// @relation(RF-SW-HELM-DOC-001, RF-SW-REC-010, scope=range_start, role=Implementation)
/* The plain arena contains one terminated string per copy boundary. All
 * offsets survive arena growth. Only laid-out runs borrow pointers. */
enum { BOLD=1, ITALIC=2, MONO=4, STRIKE=8, HEADER=16, CELL=32, IMAGE=64 };
struct RFDocSpan { int start,end,flags,url,art; };
typedef struct {
  RFMarkdown *d;
  RFDeclared allowed;
  void *owner;
  int quote,level,depth,active,cell,images,image_start;
  unsigned ordinal[65];
  int ordered[65];
  RFMarkdownTask task;
  char marker[16];
  RFDocSpan style,stack[64];
} Parser;

/* Reuse only a complete, link-free chat layout with identical parsed
 * content. Spans and blocks contain offsets, never borrowed pointers. */
int rf_md_same_preview(const RFMarkdown *a,const RFMarkdown *b)
{
  return a->serial && b->serial && a->compact && b->compact &&
    !a->incomplete && !b->incomplete && !a->targets && !b->targets &&
    a->width==b->width && a->rows==b->rows && a->count==b->count &&
    a->has_pieces==b->has_pieces && a->used && a->used==b->used &&
    a->nblocks && a->nblocks==b->nblocks && a->nspans && a->nspans==b->nspans &&
    !memcmp(a->text,b->text,(size_t)a->used) &&
    !memcmp(a->blocks,b->blocks,(size_t)a->nblocks*sizeof *a->blocks) &&
    !memcmp(a->spans,b->spans,(size_t)a->nspans*sizeof *a->spans);
}

/* Compare the authorized parser output, not the body snapshot (which does
 * not identify the individual FLOOR pieces), or the mutable run geometry. */
int rf_md_same_source(const RFMarkdown *a,const RFMarkdown *b)
{
  if (a->layout_failed || b->layout_failed || a->incomplete!=b->incomplete ||
      a->has_pieces!=b->has_pieces || a->used!=b->used || a->targets!=b->targets ||
      a->nblocks!=b->nblocks || a->nspans!=b->nspans ||
      (a->used && memcmp(a->text,b->text,(size_t)a->used)) ||
      (a->targets && memcmp(a->urls,b->urls,(size_t)a->targets)) ||
      (a->nspans && memcmp(a->spans,b->spans,(size_t)a->nspans*sizeof *a->spans))) return 0;
  for (int i=0;i<a->nblocks;i++) {
    const RFBlock *x=a->blocks+i,*y=b->blocks+i;
    if (x->start!=y->start || x->end!=y->end || x->first!=y->first || x->limit!=y->limit ||
        x->quote!=y->quote || x->level!=y->level || x->heading!=y->heading || x->task!=y->task ||
        x->code!=y->code || x->rule!=y->rule || x->cols!=y->cols || strcmp(x->marker,y->marker)) return 0;
  }
  return 1;
}

void rf_markdown_clear(RFMarkdown *d)
{
  free(d->text); free(d->urls); free(d->blocks); free(d->spans); free(d->runs); free(d->flow);
  *d=(RFMarkdown){0};
}

// @relation(RF-SW-HELM-DOC-013, scope=range_start, role=Implementation)
static void *reserve(void *data,int *capacity,int need,int max,size_t size)
{
  if (need>max) return NULL;
  if (need<=*capacity) return data;
  int cap=*capacity ? *capacity : 8;
  while (cap<need) cap*=2;
  void *p=realloc(data,(size_t)cap*size);
  if (p) *capacity=cap;
  return p;
}

static int valid(const char *body)
{
  if (!body || strnlen(body,RF_MD_BYTES+1)>RF_MD_BYTES) return 0;
  const unsigned char *p=(const unsigned char *)body;
  while (*p) {
    unsigned c=*p++;
    if (c<128) continue;
    if (c<194 || c>244 || (c==224 && *p<160) || (c==237 && *p>=160) ||
        (c==240 && *p<144) || (c==244 && *p>=144)) return 0;
    for (int n=1+(c>=224)+(c>=240);n;n--) if ((*p++&192)!=128) return 0;
  }
  return 1;
}
// @relation(RF-SW-HELM-DOC-013, scope=range_end)

// @relation(RF-SW-HELM-DOC-010, RF-SW-DOC-005, scope=range_start, role=Implementation)
int rf_external_link(const char *s)
{
  if (!s || strlen(s)>2048 || strpbrk(s," \\\"<>")) return 0;
  const char *host=!SDL_strncasecmp(s,"https://",8) ? s+8 :
                   !SDL_strncasecmp(s,"http://",7) ? s+7 : NULL;
  if (!host) return 0;
  const char *end=host+strcspn(host,"/?#");
  const char *p=host;
  int numeric=1,octets=0,ipv4=1;
  while (p<end && *p!=':') {
    size_t n=0;
    while (p+n<end && strchr("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-",p[n])) n++;
    if (!n || n>63 || p[0]=='-' || p[n-1]=='-') return 0;
    numeric&=strspn(p,"0123456789")==n;
    if (numeric) {
      ++octets;
      if (n>3 || (n>1 && *p=='0') || strtoul(p,NULL,10)>255) ipv4=0;
    }
    p+=n;
    if (p<end && *p!=':' && *p++!='.') return 0;
  }
  if (p==host || p-host>253 || (numeric && (!ipv4 || octets!=4))) return 0;
  if (p<end) {
    unsigned port=0;
    if (++p==end) return 0;
    for (;p<end;p++) {
      if (*p<'0' || *p>'9') return 0;
      port=port*10+(*p-'0');
      if (port>65535) return 0;
    }
    if (!port) return 0;
  }
  for (const unsigned char *q=(const unsigned char *)s;*q;q++) {
    if (*q<32 || *q==127 || (*q==194 && q[1]<160)) return 0;
    if (*q=='%' && (!isxdigit(q[1]) || !isxdigit(q[2]))) return 0;
  }
  return 1;
}

static int entity(const char *s,int n,char out[9])
{
  unsigned cp[2]={0};
  if (n>=4 && s[1]=='#') {
    int hex=s[2]=='x' || s[2]=='X';
    unsigned long value=strtoul(s+2+hex,NULL,hex ? 16 : 10);
    cp[0]=!value || value>0x10ffff || (value>=0xd800 && value<=0xdfff) ? 0xfffd : (unsigned)value;
  } else {
    const ENTITY *e=entity_lookup(s,(size_t)n);
    if (!e) return 0;
    memcpy(cp,e->codepoints,sizeof cp);
  }
  int used=0;
  for (int i=0;i<2 && cp[i];i++) {
    unsigned c=cp[i];
    int extra=(c>=128)+(c>=2048)+(c>=65536);
    out[used++]=(char)((int[]){0,192,224,240}[extra]|(c>>(6*extra)));
    while (extra) out[used++]=(char)(128|((c>>(6*--extra))&63));
  }
  return used;
}

static int target(Parser *p,MD_ATTRIBUTE a,int image)
{
  if (!a.size || a.size>2048) return 0;
  char url[2049]={0};
  int used=0;
  for (int i=0;a.substr_offsets[i]<a.size;i++) {
    const char *src=a.text+a.substr_offsets[i];
    int len=(int)(a.substr_offsets[i+1]-a.substr_offsets[i]);
    char decoded[9];
    if (a.substr_types[i]==MD_TEXT_ENTITY) {
      int n=entity(src,len,decoded);
      if (n) { src=decoded; len=n; }
    }
    if (len>2048-used) return 0;
    memcpy(url+used,src,(size_t)len);
    used+=len;
  }
  url[used]=0;
  if (image) {
    // @relation(RF-SW-HELM-DOC-011, RF-SW-DOC-005, scope=range_start, role=Implementation)
    if (!p->allowed || used!=68 || strncmp(url,"rec:",4) ||
        strspn(url+4,"0123456789abcdef")!=64 || !p->allowed(p->owner,url+4)) return 0;
    // @relation(RF-SW-HELM-DOC-011, RF-SW-DOC-005, scope=range_end)
  } else if (!rf_external_link(url)) return 0;
  RFMarkdown *d=p->d;
  char *urls=reserve(d->urls,&d->url_cap,d->targets+used+1,RF_MD_BYTES,1);
  if (!urls) return 1;
  d->urls=urls;
  memcpy(urls+d->targets,url,(size_t)used+1);
  p->style.url=d->targets+1;
  d->targets+=used+1;
  return 0;
}
// @relation(RF-SW-HELM-DOC-010, RF-SW-DOC-005, scope=range_end)

static int begin(Parser *p)
{
  RFMarkdown *d=p->d;
  RFBlock *blocks=reserve(d->blocks,&d->block_cap,d->nblocks+1,d->compact ? 256 : 32768,sizeof *blocks);
  if (!blocks) return 1;
  d->blocks=blocks;
  RFBlock *b=blocks+d->nblocks++;
  *b=(RFBlock){.start=d->used,.first=d->nspans,.quote=p->quote,.level=p->level,.task=p->task};
  strcpy(b->marker,p->marker);
  p->marker[0]=0; p->task=RF_MD_NO_TASK; p->active=1;
  return 0;
}

static int append(Parser *p,const char *s,int n)
{
  RFMarkdown *d=p->d;
  if (!p->active && begin(p)) return 1;
  char *text=reserve(d->text,&d->text_cap,d->used+n+1,RF_MD_BYTES*2,1);
  if (!text) return 1;
  d->text=text;
  memcpy(text+d->used,s,(size_t)n);
  RFDocSpan *last=d->nspans ? d->spans+d->nspans-1 : NULL;
  if (last && last->end==d->used && last->flags==p->style.flags &&
      last->url==p->style.url && last->art==p->style.art && !(last->flags&(CELL|IMAGE))) {
    last->end+=n;
  } else {
    RFDocSpan *spans=reserve(d->spans,&d->span_cap,d->nspans+1,d->compact ? 1024 : 131072,sizeof *spans);
    if (!spans) return 1;
    d->spans=spans;
    RFDocSpan *span=spans+d->nspans++;
    *span=p->style;
    span->start=d->used; span->end=d->used+n;
  }
  d->used+=n;
  text[d->used]=0;
  return 0;
}

static int finish(Parser *p)
{
  if (!p->active) return 0;
  RFMarkdown *d=p->d;
  RFBlock *b=d->blocks+d->nblocks-1;
  if (b->first==d->nspans && append(p,"",0)) return 1;
  if (b->code && d->used>b->start && d->text[d->used-1]=='\n') {
    d->text[--d->used]=0;
    d->spans[d->nspans-1].end--;
  }
  b->end=d->used++; b->limit=d->nspans;
  p->active=0;
  return 0;
}

// @relation(RF-SW-HELM-DOC-004, scope=range_start, role=Implementation)
static int enter_block(MD_BLOCKTYPE t,void *detail,void *data)
{
  Parser *p=data;
  RFMarkdown *d=p->d;
  if (t<=MD_BLOCK_TABLE && finish(p)) return 1;
  if (t==MD_BLOCK_P && p->level && !p->task && !p->marker[0] && d->nblocks) {
    RFBlock *prior=d->blocks+d->nblocks-1;
    if (prior->level==p->level && prior->quote==p->quote &&
        !prior->code && !prior->heading && !prior->rule && !prior->cols) {
      /* A loose list can have several paragraphs in one item. */
      p->active=1;
      d->used--;
      return append(p,"\n\n",2);
    }
  }
  switch (t) {
    case MD_BLOCK_QUOTE: p->quote++; break;
    case MD_BLOCK_OL: case MD_BLOCK_UL:
      if (++p->level+p->quote>64) return 1;
      p->ordered[p->level]=t==MD_BLOCK_OL;
      p->ordinal[p->level]=t==MD_BLOCK_OL ? ((MD_BLOCK_OL_DETAIL *)detail)->start : 0;
      break;
    case MD_BLOCK_LI: {
      MD_BLOCK_LI_DETAIL *li=detail;
      if (li->is_task)
        p->task=li->task_mark==' ' ? RF_MD_TASK_OPEN : RF_MD_TASK_DONE;
      else if (p->ordered[p->level])
        snprintf(p->marker,sizeof p->marker,"%u.",p->ordinal[p->level]);
      else strcpy(p->marker,"•");
      p->ordinal[p->level]++;
      break;
    }
    case MD_BLOCK_TABLE: case MD_BLOCK_H: case MD_BLOCK_HR: case MD_BLOCK_CODE: case MD_BLOCK_P: {
      if (begin(p)) return 1;
      RFBlock *b=d->blocks+d->nblocks-1;
      if (t==MD_BLOCK_H) b->heading=(int)((MD_BLOCK_H_DETAIL *)detail)->level;
      if (t==MD_BLOCK_TABLE) {
        b->cols=(int)((MD_BLOCK_TABLE_DETAIL *)detail)->col_count;
        if (b->cols<1 || b->cols>256) return 1;
        p->cell=0;
      }
      b->code=t==MD_BLOCK_CODE; b->rule=t==MD_BLOCK_HR;
      break;
    }
    case MD_BLOCK_TH: case MD_BLOCK_TD:
      if (p->cell) {
        p->style.flags=CELL;
        if (append(p,p->cell%d->blocks[d->nblocks-1].cols ? "\t" : "\n",1)) return 1;
      }
      p->style.flags=t==MD_BLOCK_TH ? HEADER|BOLD : 0;
      p->cell++;
      break;
    default: break;
  }
  return 0;
}

static int leave_block(MD_BLOCKTYPE t,void *detail,void *data)
{
  (void)detail;
  Parser *p=data;
  if (t<=MD_BLOCK_TABLE && finish(p)) return 1;
  if (t==MD_BLOCK_QUOTE) p->quote--;
  if (t==MD_BLOCK_OL || t==MD_BLOCK_UL) p->level--;
  if (t==MD_BLOCK_LI) { p->marker[0]=0; p->task=RF_MD_NO_TASK; }
  if (t==MD_BLOCK_TABLE) { p->style.flags=0; p->cell=0; }
  return 0;
}
// @relation(RF-SW-HELM-DOC-004, scope=range_end)

static int enter_span(MD_SPANTYPE t,void *detail,void *data)
{
  Parser *p=data;
  if (p->depth+p->level+p->quote>=64) return 1;
  p->stack[p->depth++]=p->style;
  if (t==MD_SPAN_EM) p->style.flags|=ITALIC;
  if (t==MD_SPAN_STRONG) p->style.flags|=BOLD;
  if (t==MD_SPAN_CODE) p->style.flags|=MONO;
  if (t==MD_SPAN_DEL) p->style.flags|=STRIKE;
  if (t==MD_SPAN_A && !p->images) return target(p,((MD_SPAN_A_DETAIL *)detail)->href,0);
  if (t==MD_SPAN_IMG && p->images++==0) {
    p->style.url=0;
    /* Illustrations reserve a full-width slot; keep the alt inline inside cells. */
    if (!p->cell && target(p,((MD_SPAN_IMG_DETAIL *)detail)->src,1)) return 1;
    if (p->style.url) {
      p->style.flags|=IMAGE;
      if (append(p,"",0)) return 1;
      p->style.flags&=~IMAGE; p->style.url=0;
    }
    p->image_start=p->d->used;
  }
  return 0;
}

static int leave_span(MD_SPANTYPE t,void *detail,void *data)
{
  (void)detail;
  Parser *p=data;
  if (t==MD_SPAN_IMG && !--p->images && p->image_start==p->d->used &&
      append(p,"[Image]",7)) return 1;
  p->style=p->stack[--p->depth];
  return 0;
}

static int characters(MD_TEXTTYPE t,const char *s,MD_SIZE n,void *data)
{
  Parser *p=data;
  if (t==MD_TEXT_BR) return append(p,"\n",1);
  if (t==MD_TEXT_SOFTBR) return append(p," ",1);
  if (t==MD_TEXT_ENTITY) {
    char decoded[9];
    int len=entity(s,(int)n,decoded);
    if (len) return append(p,decoded,len);
  }
  return append(p,s,(int)n);
}

static int parse(Parser *p,const char *s,size_t len)
{
  // @relation(RF-SW-DOC-003, scope=range_start, role=Implementation)
  const MD_PARSER parser={.flags=MD_FLAG_NOHTML|MD_FLAG_TABLES|MD_FLAG_STRIKETHROUGH|
      MD_FLAG_TASKLISTS|MD_FLAG_PERMISSIVEURLAUTOLINKS,
    .enter_block=enter_block,.leave_block=leave_block,.enter_span=enter_span,
    .leave_span=leave_span,.text=characters};
  return md_parse(s,(MD_SIZE)len,&parser,p);
  // @relation(RF-SW-DOC-003, scope=range_end)
}
// @relation(RF-SW-HELM-DOC-001, RF-SW-REC-010, scope=range_end)

// @relation(RF-SW-HELM-DOC-008, scope=range_start, role=Implementation)
const char *rf_md_copy(const RFMarkdown *d,int block)
{
  return d->incomplete || d->layout_failed || block<0 || block>=d->nblocks || d->blocks[block].rule ?
    NULL : d->text+d->blocks[block].start;
}
// @relation(RF-SW-HELM-DOC-008, scope=range_end)

int rf_md_piece(RFMarkdown *d,const char *s,int authored,int art)
{
  if (!valid(s)) return 0;
  Parser p={.d=d};
  if (authored) return !parse(&p,s,strlen(s));
  p.style.art=art;
  return !append(&p,s,(int)strlen(s)) && !finish(&p);
}

static int inline_block(const RFBlock *b)
{
  return !(b->level || b->quote || b->heading || b->rule || b->code || b->cols);
}

/* Independently parse slots first. Adjacent paragraph edges belong to the
 * same message line, including repeated and unavailable emoji. */
int rf_md_chat_piece(RFMarkdown *d,const char *s,int authored,int art)
{
  int index=d->nblocks;
  if (!rf_md_piece(d,s,authored,art)) return 0;
  if (!index || index==d->nblocks) return 1;
  RFBlock *b=d->blocks+index;
  if (!inline_block(b-1) || !inline_block(b)) return 1;
  memmove(d->text+b->start-1,d->text+b->start,(size_t)(d->used-b->start));
  d->used--;
  for (int i=b->first;i<d->nspans;i++) {
    d->spans[i].start--; d->spans[i].end--;
  }
  for (int i=index;i<d->nblocks;i++) {
    d->blocks[i].start--; d->blocks[i].end--;
  }
  b[-1].end=b->end;
  b[-1].limit=b->limit;
  d->nblocks--;
  memmove(b,b+1,(size_t)(d->nblocks-index)*sizeof *b);
  return 1;
}

static int layout_document(RFMarkdown *d,const char *body,int width,int authored,int reading,
                           RFDeclared allowed,void *owner)
{
  rf_markdown_clear(d);
  d->reading=reading;
  Parser p={.d=d,.allowed=allowed,.owner=owner};
  int ok=authored ? valid(body) && !parse(&p,body,strlen(body)) : rf_md_piece(d,body,0,0);
  if (ok && rf_md_reflow(d,width,NULL)) return 1;
  rf_markdown_clear(d);
  return 0;
}

int rf_md_article(RFMarkdown *d,const char *body,int width,RFDeclared allowed,void *owner)
{
  return layout_document(d,body,width,1,0,allowed,owner);
}

int rf_md_reading(RFMarkdown *d,const char *body,int width,int authored,RFDeclared allowed,void *owner)
{
  return layout_document(d,body,width,authored,1,allowed,owner);
}

int rf_markdown(RFMarkdown *d,const char *body,int width)
{
  return rf_md_article(d,body,width,NULL,NULL);
}

int rf_md_literal(RFMarkdown *d,const char *body,int width)
{
  return layout_document(d,body,width,0,0,NULL,NULL);
}

// @relation(RF-SW-HELM-DOC-002, RF-SW-HELM-DOC-003, scope=range_start, role=Implementation)
/* The exact-measurement cache borrows bytes only during one layout call.
 * Keep the resumable cursor small; it owns no text or font objects. */
typedef struct { const char *text; int size,face,width,n; } Measure;
typedef struct RFDocFlow {
  RFMarkdown *d;
  Measure *cache;
  int block,row,x,left,right,high,col,cell_row;
  int first,table_first,span,at,end,carry,indent;
} Flow;

static int measure(Flow *f,const char *s,int n,int size,int face)
{
  if (!n) return 0;
  unsigned hash=(unsigned)n+size*5+face;
  for (int i=0;i<n;i++) hash=hash*33+(unsigned char)s[i];
  Measure *m=&f->cache[hash%32];
  for (unsigned i=0;i<4;i++) {
    Measure *slot=&f->cache[(hash+i)%32];
    if (!slot->size) { m=slot; break; }
    if (slot->size==size && slot->face==face && slot->n==n && !memcmp(slot->text,s,(size_t)n))
      return slot->width;
  }
  char line[RF_MD_RUN];
  memcpy(line,s,(size_t)n);
  line[n]=0;
  *m=(Measure){.text=s,.size=size,.face=face,.n=n,.width=rf_text_measure(line,size,face)};
  return m->width;
}

static int push(Flow *f,RFMarkdownRun r)
{
  RFMarkdown *d=f->d;
  RFMarkdownRun *runs=reserve(d->runs,&d->capacity,d->count+1,d->compact ? 1024 : 131072,sizeof *runs);
  if (!runs) return 0;
  d->runs=runs;
  r.row=f->row; r.x=f->x; r.block=f->block;
  runs[d->count++]=r;
  f->x+=r.w;
  RFBlock *b=d->blocks+r.block;
  if (b->code) b->code_width=SDL_max(b->code_width,f->x-f->left);
  return 1;
}

static void newline(Flow *f)
{
  ++f->row;
  f->x=f->left;
}

static int punctuation(const char *s,int n,const char *set)
{
  if (n!=3) return 0;
  for (;*set;set+=3) if (!memcmp(set,s,3)) return 1;
  return 0;
}

enum { WRAP_CLUSTERS=160 };

/* The grapheme search backs up to a space for printable ASCII. Search
 * those boundaries directly, using exact shaped prefixes (not summed
 * glyph widths). Keep the grapheme search for complex shaping and for a
 * first word that doesn't fit, including long URLs and unbroken text. */
static int word_fit(Flow *f,RFMarkdownRun r,int n,int limit,int full)
{
  if (limit<=0 || n<16) return 0;
  const char *s=r.text;
  int cuts[WRAP_CLUSTERS],count=0,guess=0;
  int estimated=(int)((long long)n*limit/full);
  for (int i=0;i<n;i++) {
    if ((unsigned char)s[i]<32 || (unsigned char)s[i]>126) return 0;
    if (s[i]==' ' && i+1<n) {
      cuts[count++]=i+1;
      if (i+1<=estimated) guess=count;
    }
  }
  int lo=0,hi=count+1; /* Empty prefix fits; full prefix is too wide. */
  int m=SDL_max(1,guess),near=1;
  while (hi-lo>1) {
    int width=measure(f,s,cuts[m-1],r.size,r.face);
    if (width<0) return 0;
    if (width<=limit) lo=m;
    else hi=m;
    /* Check the neighbor of the estimate first, then bisect if needed. */
    m=near && hi-lo>1 ? m+(width<=limit ? 1 : -1) : (lo+hi)/2;
    near=0;
  }
  return lo ? cuts[lo-1] : 0;
}

/* Find the largest fitting prefix, then prefer a word or Japanese
 * punctuation boundary. A code line is tiled, never wrapped. */
static int fragment(Flow *f,RFMarkdownRun r,int available,int code)
{
  const char *s=r.text;
  int ends[RF_MD_RUN]={0},count=0,n=0;
  int cap=code ? 64 : SDL_min(WRAP_CLUSTERS,available/3+4);
  while (n<r.n && s[n]!='\n' && s[n]!='\t' && count<cap) {
    size_t bytes=text_cluster(s+n,(size_t)(r.n-n));
    if (!bytes || bytes>=RF_MD_RUN) return -1;
    /* Raster tiles are bounded even for a single very long code line. */
    if (n+(int)bytes>=RF_MD_RUN) break;
    n+=(int)bytes;
    ends[++count]=n;
  }
  if (!count) return -1;
  int lo=0,hi=count;
  int limit=code ? 640 : available;
  int full=measure(f,s,n,r.size,r.face);
  if (full<=limit) lo=count;
  else if (f->d->reading && !code) {
    int end=word_fit(f,r,n,limit,full);
    if (end) lo=hi=end; /* Printable ASCII: one byte per grapheme. */
  }
  while (lo<hi) {
    int m=(lo+hi+1)/2;
    if (measure(f,s,ends[m],r.size,r.face)<=limit) lo=m;
    else hi=m-1;
  }
  if (!lo && !code && f->x!=f->left) return 0;
  if (!code && lo<count) {
    for (int i=lo;i>0;i--) {
      int a=ends[i-1],b=ends[i];
      if (s[a]==' ' || ((unsigned char)s[a]>=128 &&
          !punctuation(s+a,b-a,"「『（【［〈《〔") &&
          !punctuation(s+b,ends[i+1]-b,"、。，．！？：；」』）】］〉》〕ーぁぃぅぇぉっゃゅょ"))) {
        lo=i; break;
      }
    }
  }
  r.n=ends[lo ? lo : 1];
  r.w=measure(f,s,r.n,r.size,r.face);
  if (r.w<0 || r.w>2048 || !push(f,r)) return -1;
  if (!code && lo<count) newline(f);
  return r.n;
}
// @relation(RF-SW-HELM-DOC-002, RF-SW-HELM-DOC-003, scope=range_end)

// @relation(RF-SW-HELM-DOC-005, RF-SW-HELM-DOC-006, scope=range_start, role=Implementation)
static int compare_run(const void *a,const void *b)
{
  const RFMarkdownRun *x=a,*y=b;
  return x->row!=y->row ? x->row-y->row : x->x-y->x;
}

static void start_block(Flow *f,RFBlock *b)
{
  RFMarkdown *d=f->d;
  int width=SDL_max(40,d->width-40);
  int indent=SDL_min(width/3,b->quote*9+b->level*24);
  if (b->task) indent=SDL_max(indent,RF_MD_TASK_ADVANCE+4);
  else if (b->marker[0]) indent=SDL_max(indent,measure(f,b->marker,(int)strlen(b->marker),14,BOLD)+4);
  b->row=f->row=f->high=f->cell_row=d->rows;
  f->indent=f->left=f->x=indent; f->right=width; f->col=0;
  f->first=f->table_first=d->count; f->span=b->first; f->at=-1; f->carry=0;
  b->overflow=b->partial=0;
  if (b->cols) {
    b->cell=SDL_max(112,(width-indent)/b->cols);
    b->overflow=SDL_max(0,indent+b->cell*b->cols-width);
    f->left=f->x=indent+5; f->right=indent+b->cell-5;
  }
}

static void publish_block(Flow *f,RFBlock *b,int bottom,int partial)
{
  b->partial=partial;
  f->d->rows=b->bottom=bottom;
  /* Code is never wrapped. Retain the widest measured line across
   * reflow, even when it is outside the new prefix. */
  if (b->code) b->overflow=SDL_max(0,f->left+b->code_width-f->right);
  if (!partial || !b->code) b->pan=rf_md_visible_pan(b);
}

static int layout_block(Flow *f,int rows)
{
  RFMarkdown *d=f->d;
  RFBlock *b=d->blocks+f->block;
  if (d->laid==f->block) {
    start_block(f,b);
    d->laid++;
  }
  /* Code discovers wider lines as they are laid out without moving the
   * current pan. Tables publish only complete logical rows: the cells
   * within one row can wrap independently and produce out-of-order runs. */
  for (;f->span<b->limit;f->span++,f->at=-1) {
    RFDocSpan *s=d->spans+f->span;
    int flags=s->flags;
    if (flags&CELL) {
      f->high=SDL_max(f->high,f->row);
      if (++f->col==b->cols) {
        f->row=f->high;
        if (!push(f,(RFMarkdownRun){.grid=1})) return 0;
        qsort(d->runs+f->table_first,(size_t)(d->count-f->table_first),sizeof *d->runs,compare_run);
        f->table_first=d->count;
        f->col=0; f->cell_row=f->high+1;
      }
      f->row=f->cell_row;
      f->left=f->x=f->indent+5+f->col*b->cell; f->right=f->left+b->cell-10;
      if (!f->col && f->row>=rows) {
        ++f->span;
        f->at=-1;
        goto frontier;
      }
      continue;
    }
    RFMarkdownRun r={.face=(flags&7)|(b->heading ? BOLD : 0)|(b->code ? MONO : 0),
      .size=b->heading ? 22-b->heading : 15,.strike=!!(flags&STRIKE),.header=!!(flags&HEADER),
      .url=s->url ? d->urls+s->url-1 : NULL,.cell=f->col,.rule=b->rule,.art=s->art};
    r.style=b->heading ? RF_ROW_TITLE : flags&BOLD ? RF_HEADLINE : RF_BODY;
    if (flags&IMAGE) {
      if (f->x!=f->left) newline(f);
      r.image=1;
      if (!push(f,r)) return 0;
      f->row+=6;
      continue;
    }
    if (r.art) {
      r.w=23; r.text=d->text+s->start; r.n=s->end-s->start;
      if (f->x+23>f->right) newline(f);
      if (!push(f,r)) return 0;
      continue;
    }
    if (f->at<0) {
      f->at=SDL_max(f->carry,s->start); f->end=s->end;
      /* An entity or formatting delimiter can fall inside a grapheme.
       * Assign the whole cluster to its first style. */
      if (f->end>f->at && f->end<b->end && (unsigned char)d->text[f->end]>=128) {
        int pos=f->at;
        while (pos<f->end) pos+=(int)text_cluster(d->text+pos,(size_t)(b->end-pos));
        f->end=f->carry=pos;
      }
    }
    while (f->at<f->end) {
      if (!b->cols && f->row>=rows) goto frontier;
      r.text=d->text+f->at; r.n=f->end-f->at;
      if (*r.text=='\n') { newline(f); f->at++; continue; }
      if (*r.text=='\t') {
        int tab=4*SDL_max(1,measure(f," ",1,r.size,r.face));
        int advance=tab-(f->x-f->left)%tab;
        if (!b->code && f->x+advance>f->right) newline(f);
        r.n=0; r.w=advance;
        if (!push(f,r)) return 0;
        f->at++; continue;
      }
      int n=fragment(f,r,SDL_max(0,f->right-f->x),b->code);
      if (n<0) return 0;
      if (!n) newline(f);
      f->at+=n;
    }
  }
  if (f->first==d->count && !push(f,(RFMarkdownRun){.rule=b->rule})) return 0;
  if (b->cols) {
    f->row=SDL_max(f->high,f->row);
    if (!push(f,(RFMarkdownRun){.grid=1})) return 0;
    qsort(d->runs+f->table_first,(size_t)(d->count-f->table_first),sizeof *d->runs,compare_run);
  }
  publish_block(f,b,SDL_max(f->high,f->row)+1,0);
  if (!b->level && f->block+1<d->nblocks) d->rows++;
  f->block++;
  return 1;

frontier:
  publish_block(f,b,f->row,1);
  return 1;
}

int rf_md_pan(RFMarkdown *d,int block,int delta)
{
  if (block<0 || block>=d->nblocks || !d->blocks[block].overflow) return 0;
  RFBlock *b=d->blocks+block;
  long long wanted=(long long)rf_md_visible_pan(b)+delta;
  b->pan=(int)SDL_max(0,SDL_min(b->overflow,wanted));
  return 1;
}
// @relation(RF-SW-HELM-DOC-005, RF-SW-HELM-DOC-006, scope=range_end)

int rf_md_first(const RFMarkdown *d,int row)
{
  int lo=0,hi=d->count;
  while (lo<hi) {
    int m=(lo+hi)/2;
    if (d->runs[m].row<row) lo=m+1;
    else hi=m;
  }
  return lo;
}

int rf_md_hit(const RFMarkdown *d,int row,int x)
{
  for (int i=rf_md_first(d,row);i<d->count && d->runs[i].row==row;i++) {
    const RFMarkdownRun *r=d->runs+i;
    int local=x+rf_md_visible_pan(d->blocks+r->block)-r->x;
    if (local>=0 && local<r->w) return i;
  }
  return -1;
}

static void stop_flow(RFMarkdown *d)
{
  free(d->flow);
  d->flow=NULL;
}

int rf_md_start(RFMarkdown *d,int width)
{
  static unsigned serial;
  stop_flow(d);
  d->rows=d->laid=d->count=0;
  d->width=width;
  if (!++serial) ++serial;
  d->serial=serial;
  d->frame=0;
  if (d->nblocks) d->flow=calloc(1,sizeof *d->flow);
  d->layout_failed=d->nblocks && !d->flow;
  return !d->layout_failed;
}

int rf_md_extend(RFMarkdown *d,int rows)
{
  Flow *f=d->flow;
  if (!f || d->rows>=rows) return !d->layout_failed;
  Measure cache[32]={0};
  f->d=d; f->cache=cache;
  while (f->block<d->nblocks && d->rows<rows) {
    if (!layout_block(f,rows)) {
      stop_flow(d);
      d->rows=d->laid=d->count=0;
      d->frame=0;
      d->layout_failed=1;
      return 0;
    }
  }
  f->d=NULL; f->cache=NULL;
  if (f->block==d->nblocks) stop_flow(d);
  return 1;
}

int rf_md_preview(RFMarkdown *d,int width,int rows)
{
  int ok=rf_md_start(d,width) && rf_md_extend(d,rows);
  stop_flow(d);
  return ok;
}

// @relation(RF-SW-HELM-DOC-012, scope=range_start, role=Implementation)
static int reflow(RFMarkdown *d,int width,int *anchor,int eager)
{
  int block=-1,offset=-1;
  if (anchor && *anchor>=0 && d->count) {
    int i=SDL_min(d->count-1,rf_md_first(d,*anchor));
    block=d->runs[i].block;
    if (d->runs[i].text) offset=(int)(d->runs[i].text-d->text);
  }
  if (!rf_md_start(d,width) || (eager && !rf_md_extend(d,INT_MAX))) return 0;
  if (block<0) return 1;
  /* An unmeasured tail cannot contain an anchor from the old viewport.
   * Rebuild only through the anchor in a lazy reader, not to the end. */
  int first=0;
  do {
    if (d->laid>block) {
      *anchor=d->blocks[block].row;
      if (offset<0) return 1;
      first=SDL_max(first,rf_md_first(d,*anchor));
      /* Skip any runs whose rows have not yet been published. */
      for (;first<d->count && d->runs[first].row<d->rows && d->runs[first].block==block;first++) {
        RFMarkdownRun *r=d->runs+first;
        if (r->text && r->text-d->text<=offset && offset<r->text-d->text+r->n) {
          *anchor=r->row;
          return 1;
        }
      }
    }
    if (!d->flow || d->flow->block>block) break;
    if (!rf_md_extend(d,d->rows+32)) return 0;
  } while (1);
  return 1;
}

int rf_md_reflow(RFMarkdown *d,int width,int *anchor)
{
  return reflow(d,width,anchor,1);
}

int rf_md_reflow_reader(RFMarkdown *d,int width,int *anchor)
{
  return reflow(d,width,anchor,0);
}
// @relation(RF-SW-HELM-DOC-012, scope=range_end)
