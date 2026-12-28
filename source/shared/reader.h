#ifndef HELM_READER_H
#define HELM_READER_H
#include "markdown.h"

typedef struct {
  char *text; /* sqlite snapshot, also the presentation lifetime token */
  RFMarkdown doc;
  int scroll;
  RFDocState state;
  char quote[RF_ID_SIZE];
  char selection[RF_ID_SIZE],source[RF_ID_SIZE];
  int source_tier;
} RFReader;

static const char *document_state(RFDocState state)
{
  switch (state) {
    case RF_DOC_RECONNECT: return "Reconnect to download this message";
    case RF_DOC_READY: return "";
    case RF_DOC_STALE: return "Offline copy · Not refreshed";
    case RF_DOC_PENDING: return "Body pending";
    case RF_DOC_OVERSIZED: return "Body too large";
    case RF_DOC_ATTACHMENT_ONLY: return "Attachments only";
    default: return "Body unavailable";
  }
}

static void reader_close(RFReader *r)
{
  sqlite3_free(r->text);
  rf_markdown_clear(&r->doc);
  *r=(RFReader){0};
}

static size_t text_run(const char *s,size_t len,int limit,int *width);
enum { READER_TOP=62 };
static void reader_scroll(RFReader *r,int width,int height,int delta)
{
  int row=r->scroll/RF_MD_LINE;
  if (!r->doc.serial) {
    /* Review, drafts and local notices are literal, never authored Markdown. */
    // @relation(RF-SW-DOC-001, scope=line, role=Implementation)
    if (!rf_md_literal(&r->doc,r->text,width)) return;
  } else if (r->doc.width!=width) {
    if (!rf_md_reflow(&r->doc,width,&row)) return;
    r->scroll=row*RF_MD_LINE+r->scroll%RF_MD_LINE;
  }
  int limit=r->doc.rows*RF_MD_LINE+READER_TOP+12-height;
  r->scroll=(int)fmax(0,fmin(limit,(double)r->scroll+delta));
}

typedef struct {
  unsigned serial;
  int block,run,x,y,id;
  Uint32 when;
} RFDocTap;
#endif
