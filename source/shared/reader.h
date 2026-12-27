#ifndef HELM_READER_H
#define HELM_READER_H

/* The owned snapshot outlives the rolling window. Cache byte offsets, not
 * textures. Only visible lines go through the platform text backend. */
typedef struct {
  char *text;
  size_t *starts, lines, capacity;
  int width, scroll;
  char quote[RF_ID_SIZE];
  char selection[RF_ID_SIZE], source[RF_ID_SIZE];
  int source_tier;
} RFReader;

static void reader_close(RFReader *r)
{
  sqlite3_free(r->text);
  free(r->starts);
  *r = (RFReader){0};
}

/* Shared with the transcript and mail document (chat.h). */
static size_t text_run(const char *s,size_t len,int limit,int *width);

enum { READER_TOP=62, READER_LINE=23 };
static void reader_scroll(RFReader *r,int width,int height,int delta)
{
  if (r->width!=width) {
    int limit=(int)fmax(16,width-32);
    size_t len=strlen(r->text);
    r->lines=0;
    for (size_t off=0;off<len;) {
      if (r->lines+1>=r->capacity) {
        size_t cap=r->capacity ? r->capacity*2 : 128;
        size_t *lines=realloc(r->starts,cap*sizeof *lines);
        if (!lines) return;
        r->capacity=cap;
        r->starts=lines;
      }
      r->starts[r->lines++]=off;
      int used;
      off+=text_run(r->text+off,len-off,limit,&used);
      if (r->text[off]=='\n') ++off;
      r->starts[r->lines]=off;
    }
    r->width=width;
  }
  double limit=(double)r->lines*READER_LINE+READER_TOP+12-height;
  r->scroll=(int)fmax(0,fmin(limit,(double)r->scroll+delta));
}

static void reader_draw(RFReader *r,int width,int height,RFUIContext *ui)
{
  reader_scroll(r,width,height,0);
  int y=READER_TOP-r->scroll%READER_LINE;
  for (size_t i=r->scroll/READER_LINE;i<r->lines && y<height;++i,y+=READER_LINE) {
    char line[RF_TEXT_SIZE];
    size_t n=r->starts[i+1]-r->starts[i];
    if (n && r->text[r->starts[i]+n-1]=='\n') --n;
    memcpy(line,r->text+r->starts[i],n);
    line[n]=0;
    for (size_t j=0;j<n;++j) if (line[j]=='\r' || line[j]=='\t') line[j]=' ';
    rf_label(ui,line,16,y,width-32,1,RF_BODY);
  }
}
#endif
