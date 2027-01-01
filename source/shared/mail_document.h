#ifndef RF_MAIL_DOCUMENT_H
#define RF_MAIL_DOCUMENT_H

/* The message is a normal scrollable pane, not the modal chat text inspector.
 * Keep byte boundaries for the current width; rasterize only visible lines. */
static void mail_download_clear(RFMailDocument *d)
{
  if (!d->download) return;
  d->parts[d->download_index].status=NULL;
  free(d->download);
  d->download=NULL;
}

static void mail_document_clear(RFMailDocument *d)
{
  sqlite3_free(d->text);
  if (d->doc) rf_markdown_clear(d->doc);
  free(d->doc);
  free(d->lines);
  mail_download_clear(d);
  free(d->parts);
  *d=(RFMailDocument){0};
}

static void mail_reflow(Pane *p,int width)
{
  RFMailDocument *d=&p->mail.document;
  if (!d->text || d->width==width) return;
  int first=(int)(p->lv.pos/MAIL_LINE_HEIGHT);
  int row=d->header_rows ? first-d->header_rows : -1;
  unsigned anchor=first>0 && first<d->header_rows-d->part_rows && d->lines ? d->lines[first] : 0;
  size_t len=d->body,offset=0,count=0;
  if (d->doc->width!=width && !rf_md_reflow(d->doc,width,&row)) {
    p->mail.status="Document unavailable"; p->count=1; return;
  }
  p->lv.pos=0;
  for (;;) {
    if (!d->lines || count>=d->capacity) {
      size_t capacity=d->capacity ? 2*d->capacity : 64;
      unsigned *lines=realloc(d->lines,capacity*sizeof *lines);
      if (!lines) {
        mail_document_clear(d);
        p->count=1;
        p->mail.status="Message unavailable";
        return;
      }
      d->lines=lines;
      d->capacity=capacity;
    }
    d->lines[count]=(unsigned)offset;
    if (offset==len) break; /* final boundary, including for an empty string */
    if (offset<=anchor) p->lv.pos=(double)count*MAIL_LINE_HEIGHT;
    ++count;
    int limit=width-40, used;
    if (offset<d->meta) limit=limit*4/5; /* larger, bold subject */
    offset+=text_run(d->text+offset,len-offset,limit<16 ? 16 : limit,&used);
    if (d->text[offset]=='\n') ++offset;
  }
  d->width=width;
  d->header_rows=(int)count+d->part_rows;
  if (row>=0) p->lv.pos=(double)(row+d->header_rows)*MAIL_LINE_HEIGHT;
  p->count=(long)d->header_rows+d->doc->rows;
}

static inline void mail_document_open(Pane *p,int width,const char *subject,const char *details,
                                      const char *body,RFDocState state)
{
  RFMailDocument *d=&p->mail.document;
  /* A background revalidation of this placement must not jump to the
   * subject. A different selection has already reset its list. */
  double previous=d->doc ? p->lv.pos : 0;
  mail_document_clear(d);
  if (!subject || !*subject) subject="(No subject)";
  heading_copy(p->title,subject);
  if (!details) details="";
  if (!strncmp(details,"Unread  ",8)) details+=8;
  while (*details==' ') ++details;
  d->meta=strlen(subject)+1;
  d->body=d->meta+strlen(details)+2;
  d->state=state;
  d->text=sqlite3_mprintf("%s\n%s\n\n",subject,details);
  d->doc=calloc(1,sizeof *d->doc);
  p->count=1;
  if (!body) body="";
  // @relation(RF-SW-DOC-001, RF-SW-HELM-006, RF-SW-MAIL-DOC-001, scope=range_start, role=Implementation)
  int ready=state==RF_DOC_READY;
  int ok=d->doc && d->text;
  if (ok && ready && *body) ok=rf_md_reading(d->doc,body,width,1,NULL,NULL);
  else if (ok) {
    char *plain=state==RF_DOC_STALE && *body ?
      sqlite3_mprintf("%s",body) :
      sqlite3_mprintf("%s",ready ? "Empty message" : document_state(state));
    if (plain) {
      char *out=plain;
      for (const char *c=plain;*c;c++) {
        if (*c=='\r' && c[1]=='\n') continue;
        *out++=*c=='\r' ? '\n' : *c;
      }
      *out=0;
    }
    ok=plain && rf_md_reading(d->doc,plain,width,0,NULL,NULL);
    sqlite3_free(plain);
    if (ok) d->doc->incomplete=!ready;
  // @relation(RF-SW-DOC-001, RF-SW-HELM-006, RF-SW-MAIL-DOC-001, scope=range_end)
  }
  if (!ok) {
    mail_document_clear(d); p->mail.status="Message unavailable"; return;
  }
  p->mail.status=NULL;
  mail_reflow(p,width);
  if (previous>0) p->lv.pos=fmin(previous,fmax(0,p->count-1)*MAIL_LINE_HEIGHT);
}

static int mail_part_at(const RFMailDocument *d,int row)
{
  int line=row-(d->header_rows-d->part_rows);
  return line>=0 && line<2*d->part_count ? line/2 : -1;
}

static void mail_document_draw(App *app,const RFMailDocument *d,int row,int x,int y,int width)
{
  if (row>=d->header_rows) {
    document_row(app,d->doc,row-d->header_rows,x+20,y,width-40,NULL,NULL);
    return;
  }
  int part_line=row-(d->header_rows-d->part_rows);
  if (part_line>=0) {
    int i=mail_part_at(d,row);
    if (i<0) rf_label(&app->ui,"Attachment list unavailable",x+20,y+2,width-40,1,RF_NOTE_MUTED);
    else {
      const RFMailPart *part=d->parts+i;
      if (!(part_line%2)) {
        rf_label(&app->ui,part->name,x+20,y+2,width-60,1,RF_ROW_TITLE);
        if (!part->oversized) rf_label(&app->ui,"›",x+width-32,y+2,20,1,RF_BODY);
      } else {
        char info[208],size[48]="";
        if (part->size>=0) snprintf(size,sizeof size," · %lld B",(long long)part->size);
        snprintf(info,sizeof info,"%s%s%s",part->oversized ? "Too large · " : "",
                 *part->mime ? part->mime : "Attachment",size);
        rf_label(&app->ui,part->status ? part->status : info,x+20,y+2,width-40,1,RF_NOTE_MUTED);
      }
    }
    return;
  }
  size_t start=d->lines[row], end=d->lines[row+1];
  if (start+1==d->body) {
    rf_fill(app->renderer,(SDL_Rect){x+20,y+11,width-40,1},app->theme->edge);
    return;
  }
  while (end>start && (d->text[end-1]=='\n' || d->text[end-1]==' ')) --end;
  char line[TEXT_RUN_BYTES];
  if (end==start || end-start>=sizeof line) return;
  memcpy(line,d->text+start,end-start);
  line[end-start]=0;
  rf_label(&app->ui,line,x+20,y+2,width-40,1,
    start<d->meta ? RF_ROW_TITLE : start<d->body ? RF_NOTE_MUTED : RF_BODY);
}
#endif
