#ifndef HELM_READER_H
#define HELM_READER_H
#include "markdown.h"
#include <limits.h>

typedef struct {
  char *text; /* sqlite snapshot, also the presentation lifetime token */
  RFMarkdown doc;
  int scroll,pending_scroll;
  unsigned char *file;
  int page,pages;
  RFDocState state;
  RFStoreVersion version; /* Committed authority for a FLOOR reader. */
  char pending_operation[RF_OPERATION_SIZE];
  char quote[RF_ID_SIZE], sender[RF_TITLE_SIZE];
  char selection[RF_ID_SIZE],source[RF_ID_SIZE];
  int source_tier;
} RFReader;

static const char *document_state(RFDocState state)
{
  switch (state) {
    case RF_DOC_RECONNECT: return "Reconnect to download this message";
    case RF_DOC_READY: return "";
    case RF_DOC_STALE: return "Body unavailable";
    case RF_DOC_PENDING: return "Body pending";
    case RF_DOC_OVERSIZED: return "Body too large";
    case RF_DOC_ATTACHMENT_ONLY: return "Attachments only";
    default: return "Body unavailable";
  }
}

static void reader_close(RFReader *r)
{
  free(r->file);
  sqlite3_free(r->text);
  rf_markdown_clear(&r->doc);
  *r=(RFReader){0};
}

/* Bound layout even for a file containing millions of short lines. Each
 * page uses the reader's literal (not authored Markdown) projection. */
enum { RF_FILE_PAGE=16384 };
static int reader_file_page(RFReader *r,int page)
{
  if (!r->file || page<0 || page>=r->pages) return 0;
  int start=page*RF_FILE_PAGE,end=start+RF_FILE_PAGE;
  while ((r->file[start]&192)==128) --start;
  if (page+1==r->pages) end=start+(int)strlen((char *)r->file+start);
  else while ((r->file[end]&192)==128) --end;
  char *text=end>start ? sqlite3_mprintf("%.*s",end-start,r->file+start) : sqlite3_mprintf("Empty file");
  if (!text) return 0;
  sqlite3_free(r->text);
  rf_markdown_clear(&r->doc);
  r->text=text;
  r->page=page;
  r->scroll=r->pending_scroll=0;
  return 1;
}

static size_t text_run(const char *s,size_t len,int limit,int *width);
enum { READER_TOP=NAV_BAR_H+6, READER_SCROLL_SLICE=8, READER_JUMP_ROWS=512, READER_JUMP_MS=3 };

static int reader_extend(RFMarkdown *doc,int base,int bottom,int pending)
{
  int next=SDL_min(bottom,base+READER_SCROLL_SLICE);
  /* Normal scroll and finite replacement anchors keep a deterministic
   * frontier, whether advanced by a clipped paint or a full viewport. */
  if (!pending || bottom-base<=READER_JUMP_ROWS) return rf_md_extend(doc,next);

  /* Keep the input frame small. On later frames a deep jump can advance
   * multiple slices, with both a time budget and an absolute row bound. */
  int limit=SDL_min(bottom,base+READER_JUMP_ROWS);
  Uint64 started=SDL_GetPerformanceCounter();
  Uint64 budget=SDL_GetPerformanceFrequency()*READER_JUMP_MS/1000;
  do {
    if (!rf_md_extend(doc,next)) return 0;
    if (!doc->flow || doc->rows>=limit) break;
    next=SDL_min(limit,doc->rows+READER_SCROLL_SLICE);
  } while (SDL_GetPerformanceCounter()-started<budget);
  return 1;
}

/* Layout for paint can stop at a shorter frontier during the slide. A
 * scroll request (including an anchor after reflow/replacement) still needs
 * the full logical viewport to resolve its position and end clamp. */
static int reader_limit(const RFReader *r,int height)
{
  return SDL_max(0,r->doc.rows*RF_MD_LINE+READER_TOP-height+(r->doc.flow ? 0 : 12));
}

static void reader_advance(RFReader *r,int width,int height,int layout_bottom,int delta)
{
  int row=r->scroll/RF_MD_LINE;
  if (!r->doc.serial) {
    /* Review, drafts and local notices are literal, never authored Markdown. */
    // @relation(RF-SW-DOC-001, scope=line, role=Implementation)
    if (!rf_md_piece(&r->doc,r->text,0,0)) {
      rf_markdown_clear(&r->doc);
      return;
    }
    if (!rf_md_start(&r->doc,width)) return;
  } else if (r->doc.width!=width) {
    if (!rf_md_reflow_reader(&r->doc,width,&row)) { r->scroll=r->pending_scroll=0; return; }
    r->scroll=row*RF_MD_LINE+r->scroll%RF_MD_LINE;
  }
  long long wanted=SDL_max(0,SDL_min(INT_MAX,(long long)r->scroll+r->pending_scroll+delta));
  int visible=SDL_max(1,(wanted ? height : layout_bottom)-READER_TOP);
  int bottom=(int)((wanted+visible+RF_MD_LINE-1)/RF_MD_LINE);
  /* A wheel jump or a sync replacement can point beyond the measured
   * prefix. Cover the laid-out viewport, then advance in small slices. */
  int current=SDL_min(r->scroll,r->doc.rows*RF_MD_LINE);
  int base=SDL_max(r->doc.rows,(current+visible+RF_MD_LINE-1)/RF_MD_LINE);
  if (!reader_extend(&r->doc,base,bottom,!delta && r->pending_scroll)) {
    r->scroll=r->pending_scroll=0;
    return;
  }
  int limit=reader_limit(r,height);
  r->scroll=(int)SDL_min(limit,wanted);
  r->pending_scroll=r->doc.flow ? (int)(wanted-r->scroll) : 0;
}

static void reader_scroll(RFReader *r,int width,int height,int delta)
{
  reader_advance(r,width,height,height,delta);
}

typedef struct {
  unsigned serial;
  int block,run,x,y,id;
  Uint32 when;
} RFDocTap;
#endif
