#ifndef RF_MARKDOWN_H
#define RF_MARKDOWN_H
#include "ui.h"

enum { RF_MD_LINE=24, RF_MD_BYTES=2097152, RF_MD_RUN=512 };
enum { RF_MD_TASK_SIDE=10, RF_MD_TASK_ADVANCE=13 };
typedef enum { RF_MD_NO_TASK, RF_MD_TASK_OPEN, RF_MD_TASK_DONE } RFMarkdownTask;
typedef struct {
  int start,end,first,limit,row,bottom,quote,level,heading,code,rule,cols;
  int pan,overflow,cell,partial;
  int code_width; /* Widest measured code line, excluding indent. */
  RFMarkdownTask task; /* Generated marker, never an authored Unicode glyph. */
  char marker[16]; /* Bullet or ordinal. */
} RFBlock;
typedef struct {
  const char *text,*url;
  int row,x,n,image,rule,block,w,size,face,strike,header,cell,art;
  int grid,texture; /* cell-row divider; prepared image slot + 1 */
  RFTextStyle style;
} RFMarkdownRun;
typedef struct RFDocSpan RFDocSpan;
typedef struct RFDocFlow RFDocFlow;
typedef struct RFMarkdown {
  char *text,*urls;
  RFBlock *blocks;
  RFDocSpan *spans;
  RFMarkdownRun *runs;
  RFDocFlow *flow; /* Non-NULL while the reader can extend the exact row prefix. */
  int rows,laid,count,capacity,width,nblocks,nspans,used,targets;
  int block_cap,span_cap,text_cap,url_cap;
  unsigned serial,frame;
  SDL_Rect box,bubble; /* Text layout and optional MESS gesture bounds. */
  int incomplete,compact,has_pieces,layout_failed,reading;
} RFMarkdown;

typedef int (*RFDeclared)(void *owner,const char *id);
void rf_markdown_clear(RFMarkdown *d);
int rf_md_same_preview(const RFMarkdown *a,const RFMarkdown *b);
int rf_markdown(RFMarkdown *d,const char *body,int width);
int rf_md_article(RFMarkdown *d,const char *body,int width,RFDeclared allowed,void *owner);
int rf_md_literal(RFMarkdown *d,const char *body,int width);
/* REC and Mail use exact extent for the list scrollbar and direct jumps. */
int rf_md_reading(RFMarkdown *d,const char *body,int width,int authored,RFDeclared allowed,void *owner);
/* Append an independent projected piece before reflow. art=part index+1
 * only for a structured Matrix slot. No Markdown can set it. */
int rf_md_piece(RFMarkdown *d,const char *s,int authored,int art);
int rf_md_chat_piece(RFMarkdown *d,const char *s,int authored,int art);
/* Layout reads the immutable parsed arenas. Rows already exposed and their
 * run indices remain stable until a new layout starts. */
int rf_md_start(RFMarkdown *d,int width);
int rf_md_extend(RFMarkdown *d,int rows);
int rf_md_preview(RFMarkdown *d,int width,int rows);
int rf_md_same_source(const RFMarkdown *a,const RFMarkdown *b);
int rf_md_reflow(RFMarkdown *d,int width,int *anchor);
int rf_md_reflow_reader(RFMarkdown *d,int width,int *anchor);
int rf_md_pan(RFMarkdown *d,int block,int delta);
/* Paint and hit testing use the measured extent; a partial code block
 * may still grow enough to satisfy the retained pan request. */
static inline int rf_md_visible_pan(const RFBlock *b)
{
  return SDL_min(b->pan,b->overflow);
}
int rf_md_first(const RFMarkdown *d,int row);
int rf_md_hit(const RFMarkdown *d,int row,int x);
const char *rf_md_copy(const RFMarkdown *d,int block);
int rf_external_link(const char *s);
#endif
