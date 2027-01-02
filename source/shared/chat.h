#ifndef RF_CHAT_H
#define RF_CHAT_H

/* Shared line breaker for measurement and painting. Keep UTF-8 intact and
 * reserve one inline cell per custom emoji, even before its texture arrives. */
typedef struct {
  App *app;
  const char *room, *event;
  int x, y, limit, used, widest, line, index, max_lines, clipped, muted;
} ChatFlow;

static void chat_break(ChatFlow *f)
{
  if (f->used > f->widest) f->widest = f->used;
  f->used = 0;
  ++f->line;
}

/* Mail and chat use the same cluster-safe word wrapping. A zero-length run
 * either starts a fresh line or consumes an explicit newline. */
enum { TEXT_RUN_BYTES = 512 };
static size_t text_run(const char *s, size_t len, int limit, int *width)
{
  size_t n=0, space=0;
  int w=0, before_space=0;
  while (n<len && s[n]!='\n' && n+4<TEXT_RUN_BYTES) {
    unsigned char c=(unsigned char)s[n];
    int advance=c>=128 || strchr("WM@%",c) ? 16 : strchr(" .,:;il!",c) ? 5 : 10;
    if (w+advance>limit) {
      if (space) { n=space; w=before_space; }
      break;
    }
    size_t bytes=text_cluster(s+n,len-n<TEXT_RUN_BYTES ? len-n : TEXT_RUN_BYTES);
    if (n+bytes>=TEXT_RUN_BYTES) {
      if (n) break;
      /* Pathological combining runs must still make progress. */
      bytes=1;
      while (bytes<len && bytes<4 && ((unsigned char)s[bytes]&192)==128) ++bytes;
    }
    w+=advance;
    n+=bytes;
    if (c==' ') { space=n; before_space=w; }
  }
  *width=w;
  return n;
}

static void chat_text(ChatFlow *f, const char *s, size_t len)
{
  while (len) {
    if (f->max_lines && f->line >= f->max_lines) { f->clipped = 1; break; }
    char run[TEXT_RUN_BYTES];
    int w;
    size_t n=text_run(s,len,f->limit-f->used,&w);
    int y = f->y + f->line * 23;
    if (n && f->app && y > -24 && y < f->app->height) {
      memcpy(run, s, n); run[n] = 0;
      rf_label(&f->app->ui, run, f->x + f->used, y, f->limit - f->used, 1, f->muted ? RF_BODY_MUTED : RF_BODY);
    }
    f->used += w;
    s += n; len -= n;
    if (len) {
      if (*s == '\n') { ++s; --len; }
      chat_break(f);
    }
  }
}

static SDL_Rect chat_fit(SDL_Rect box, int w, int h)
{
  if (w <= 0 || h <= 0) return (SDL_Rect){0};
  double scale = fmin((double)box.w / w, (double)box.h / h);
  int dw = (int)fmax(1, w * scale), dh = (int)fmax(1, h * scale);
  return (SDL_Rect){box.x + (box.w - dw)/2, box.y + (box.h - dh)/2, dw, dh};
}

static void chat_image_loading(App *app, SDL_Rect box)
{
  rf_icon(&app->ui,RF_ICON_HOURGLASS,box.x+box.w/2,box.y+box.h/2,app->theme->dim);
}

static int chat_image_at(App *app, const char *room, const char *event, int part, SDL_Rect box,RFPhotoZoom *zoom)
{
#ifdef RF_NOC_CLIENT
  char key[MEDIA_KEY_SIZE];
  if (rf_media_key_of(key, sizeof key, room, event, part)) return 0;
  int i = media_cache_find(app, key);
  if (i < 0) return media_failed(app, key) ? -1 : 0;
  SDL_Rect dest = zoom ? photo_rect(zoom,box,app->media_w[i],app->media_h[i]) :
    chat_fit(box,app->media_w[i],app->media_h[i]);
  app->media_tick[i] = ++app->media_clock;
  return SDL_RenderCopy(app->renderer, app->media_tex[i], NULL, &dest) == 0;
#else
  (void)app; (void)room; (void)event; (void)part; (void)box; (void)zoom;
  return 0;
#endif
}

static int chat_image(App *app,const char *room,const char *event,int part,SDL_Rect box)
{
  return chat_image_at(app,room,event,part,box,NULL);
}

#include "document_view.h"

static int chat_pack(App *app, const char *room, const RFSendArt *art, SDL_Rect box)
{
#ifdef RF_NOC_CLIENT
  int i = pack_texture(app, room, art->pack, art->asset, 0);
  if (i < 0) return -1;
  SDL_Rect dest = chat_fit(box, app->picker_w[i], app->picker_h[i]);
  app->picker_tick[i] = ++app->picker_clock;
  return SDL_RenderCopy(app->renderer, app->picker_tex[i], NULL, &dest) == 0 ? 1 : -1;
#else
  (void)app; (void)room; (void)art; (void)box;
  return -1;
#endif
}

static void chat_emoji(ChatFlow *f, int index, const RFSendArt *art)
{
  if (f->used + 23 > f->limit) chat_break(f);
  SDL_Rect box = {f->x + f->used, f->y + f->line * 23, 21, 21};
  if (f->app) {
    int loaded = art ? chat_pack(f->app, f->room, art, box) :
                       chat_image(f->app, f->room, f->event, index, box);
    if (loaded <= 0) rf_icon(&f->app->ui,RF_ICON_IMAGE,box.x+box.w/2,box.y+box.h/2,f->app->theme->brass);
  }
  f->used += 23;
}

static int chat_part(const RFPart *part, void *context)
{
  ChatFlow *f = context;
  int i = f->index++;
  if (part->kind != 'e' || !part->avail) chat_text(f, part->data, part->len);
  else chat_emoji(f, i, NULL);
  return 0;
}

static int chat_art(const RFEntry *e)
{
  return !e || e->redacted ? 0 : !strcmp(e->media_kind, "image") ? 196 :
    !strcmp(e->media_kind, "sticker") ? 132 : 0;
}

static int chat_art_height(const RFEntry *e, const RFSend *send)
{
  return send && send->art_n && send->art[0].sticker ? 132 : chat_art(e);
}

static void chat_flow(ChatFlow *f, const RFEntry *e, const RFSend *send, const char *text)
{
  if (send && send->photo) text="Photo";
  if (send && send->art_n) {
    if (send->art[0].sticker) return;
    size_t start = 0;
    for (size_t i = 0; i < send->art_n; ++i) {
      const RFSendArt *art = &send->art[i];
      chat_text(f, text + start, art->byte - start);
      chat_emoji(f, 0, art);
      start = art->byte;
    }
    text += start;
  } else if (send && send->artwork[0] && !*text) text = "Artwork unavailable";
  if (e && e->redacted) text = "[Message redacted]";
  else if (e && e->parts[0] && text == e->text) { rf_parts_walk(e->parts, chat_part, f); return; }
  else if (e && chat_art(e) && (!strcmp(text, e->media_name) || !strcmp(text, "[Non-text message]") ||
                                !strcmp(text, "[Image]") || !strcmp(text, "[Sticker]"))) return;
  chat_text(f, text, strlen(text));
}

static struct tm chat_time(int64_t stamp)
{
  time_t t = (time_t)(stamp > 100000000000LL ? stamp / 1000 : stamp);
  struct tm tm = {0};
  (void)localtime_r(&t, &tm);
  return tm;
}

static int chat_day(int64_t stamp)
{
  struct tm tm=chat_time(stamp);
  return (tm.tm_year%1000000)*366+tm.tm_yday;
}

static void chat_clear(Pane *p)
{
  for (int i=0;i<OUTBOX_MAX;i++) rf_markdown_clear(p->pending_docs+i);
  for (size_t i = 0; i < WIN_ROWS; ++i) {
    rf_markdown_clear(p->documents+i);
  }
}

/* Slot ownership follows the intersection of two pages of the same
 * committed projection. MESS previews have separate gesture lifetimes. */
static int chat_keep_overlap(Pane *p, int first, int n)
{
  int start=SDL_max(first,p->win_first);
  int count=SDL_min(first+n,p->win_first+p->win_n)-start;
  if (count<=0) return 0;
  int from=start-p->win_first, to=start-first;
  RFMarkdown *docs=p->documents;
  for (int i=0;i<WIN_ROWS;i++)
    if (i<from || i>=from+count) rf_markdown_clear(docs+i);
  memmove(docs+to,docs+from,(size_t)count*sizeof *docs);
  memset(docs,0,(size_t)to*sizeof *docs);
  memset(docs+to+count,0,(size_t)(WIN_ROWS-to-count)*sizeof *docs);
  if (p->module==RF_MESS)
    for (int i=to;i<to+count;i++) docs[i].frame=0;
  return 1;
}

static int floor_mine(const RFEntry *e)
{
  if (*e->actor) return !strcmp(e->actor,"user") || !strcmp(e->actor,"harness");
  return !strcmp(e->card,"goal") || !strcmp(e->card,"prompt") || !strcmp(e->card,"spawn");
}

// @relation(RF-SW-HELM-022, scope=range_start, role=Implementation)
static SDL_Rect floor_badge(SDL_Rect bubble,int mine)
{
  return (SDL_Rect){mine ? bubble.x-42 : bubble.x+bubble.w+6,bubble.y+3,36,30};
}

static const char *badge_text(const RFEntry *e,int mine)
{
  if (mine) return e && (!strcmp(e->actor,"harness") || !strcmp(e->card,"spawn")) ? "HRN" : "YOU";
  return !strncmp(e->agent_ref,"agent-",6) ? e->agent_ref+6 : "—";
}
// @relation(RF-SW-HELM-022, scope=range_end)

// @relation(RF-SW-HELM-035, scope=range_start, role=Implementation)
static int delegation_card(const RFEntry *e)
{
  return e && (!strcmp(e->card,"spawn") || (!strcmp(e->card,"report") && *e->delegate));
}

static void delegation_draw(App *app,const RFEntry *e,int x,int y,int w,const RFTheme *theme)
{
  int returned=!strcmp(e->card,"report");
  const char *id=!strncmp(e->delegate,"agent-",6) ? e->delegate+6 : e->delegate;
  char heading[128];
  snprintf(heading,sizeof heading,"%s %s",returned ? "Returned from" : "Delegated to",*id ? id : "Unknown Agent");
  /* Split the display context from the right: the title can contain dots.
   * Neither the title nor the displayed number is a navigation key. */
  static const char delimiter[]=" · ";
  char context[RF_TITLE_SIZE],title[RF_TITLE_SIZE];
  strcpy(context,e->context);
  char *last=NULL,*prior=NULL;
  for (char *s=context;(s=strstr(s,delimiter));s+=sizeof delimiter-1) { prior=last; last=s; }
  char *sep=returned && prior ? prior : last;
  if (sep) *sep=0;
  floor_task_title(title,context);
  rf_fill(app->renderer,(SDL_Rect){x,y+1,w,*e->delegate_key ? 89 : 113},theme->dark);
  rf_label(&app->ui,heading,x+10,y+5,w-30,1,e->failed ? RF_ACCENT : RF_SIGNAL);
  rf_label(&app->ui,title,x+10,y+26,w-26,2,RF_CAPTION);
  rf_label(&app->ui,sep ? sep+sizeof delimiter-1 : "",x+10,y+65,w-20,1,e->failed ? RF_ACCENT : RF_DETAIL);
  if (*e->delegate_key) rf_icon(&app->ui,RF_ICON_NEXT,x+w-13,y+16,theme->brass);
  else rf_label(&app->ui,"Transcript unavailable",x+10,y+88,w-20,1,RF_NOTE_MUTED);
}
// @relation(RF-SW-HELM-035, scope=range_end)

// @relation(RF-SW-HELM-022, scope=range_start, role=Implementation)
static int agent_activity(const RFEntry *e)
{
  return e && !e->redacted && !strcmp(e->card,"agent-activity");
}

/* FLOOR may group counts with newlines. Reflow whole counts for this pane,
 * never separating a number from its label. NULL ui measures the same layout. */
static int activity_counts(RFUIContext *ui,const RFEntry *e,int x,int y,int width)
{
  char text[RF_TITLE_SIZE],line[RF_TITLE_SIZE]="";
  strcpy(text,e->context);
  int rows=0;
  for (char *count=text;count && rows<7;) {
    char *dot=strstr(count," · "),*end=strchr(count,'\n');
    if (dot && (!end || dot<end)) end=dot;
    char *next=end ? end+(end==dot ? sizeof " · "-1 : 1) : NULL;
    if (end) *end=0;
    size_t n=strlen(line);
    if (n) {
      int added=snprintf(line+n,sizeof line-n," · %s",count);
      if (added<0 || (size_t)added>=sizeof line-n || rf_text_measure(line,13,0)>width) {
        line[n]=0;
        if (ui) rf_label(ui,line,x,y+rows*18,width,1,RF_DETAIL);
        rows++;
        line[0]=0;
      }
    }
    if (!*line) strcpy(line,count);
    count=next;
  }
  if (ui) rf_label(ui,line,x,y+rows*18,width,1,RF_DETAIL);
  return rows+1;
}
// @relation(RF-SW-HELM-022, scope=range_end)

static int compact_card(const RFEntry *e)
{
  return e && (!strcmp(e->card,"call") || !strcmp(e->card,"result") ||
    !strcmp(e->card,"spawn") || !strcmp(e->card,"activity") || !strcmp(e->card,"usage"));
}

static int chat_has_document(const RFEntry *e,int art)
{
  return e && !delegation_card(e) && !agent_activity(e) && !e->redacted && (e->doc_state!=RF_DOC_STALE || !e->parts[0]) &&
    (!art || (*e->text && strcmp(e->text,e->media_name)));
}

static int floor_preview_pieces(App *app,FloorDocument *build)
{
  Pane *p=app->pane;
  unsigned char wanted[WIN_ROWS]={0};
  int any=0;
  for (int i=0;i<p->win_n;i++) {
    RFEntry *e=p->win_entries+i;
    RFMarkdown *doc=p->documents+i;
    if (!doc->serial && e->doc_state!=RF_DOC_STALE && chat_has_document(e,chat_art(e))) {
      any=wanted[i]=1;
      doc->compact=1;
      build[i]=(FloorDocument){.doc=doc,.left=RF_FLOOR_PREVIEW_BYTES};
    }
  }
  return !any || rf_doc_floor_window(&app->store,p->thread,p->win_entries,(size_t)p->win_n,
                                     wanted,floor_window_piece,build);
}

static void chat_measure(App *app, int area, int kept)
{
  Pane *p = app->pane;
  RFListView *v = &p->lv;
  long total = p->count + (long)p->pending_n;
  int old_max = rf_list_y(v, total, CHAT_ESTIMATE) - area;
  long first = p->count - p->win_first - p->win_n;
  long anchor = rf_list_index(v, (int)v->pos, CHAT_ESTIMATE);
  int floor = p->module == RF_FLOOR;
  /* A drag or fling can enter estimated older rows while measured bubbles
   * are still on screen. Preserve the first visible bubble in the overlap,
   * not the inset into an estimate. Jumps and changed projections still
   * resolve the requested top row below. */
  int overlap = 0;
  if (floor && kept && v->continuous && v->pos > 0 && anchor < v->first) {
    long shared = SDL_max(first, v->first);
    if (shared < SDL_min(first+p->win_n, v->first+v->measured) &&
        rf_list_y(v, shared, CHAT_ESTIMATE) < v->pos + area) {
      anchor = shared;
      overlap = 1;
    }
  }
  int old_y = rf_list_y(v, anchor, CHAT_ESTIMATE);
  int pinned = !p->down && !p->reader.text && !v->fling && v->pos >= old_max - 2;
  /* A background poll can rebuild the entire window during the double-tap
   * interval. Hold at most the tapped preview until its replacement is known. */
  RFMarkdown tapped={0};
  unsigned serial=p->down && !p->dragged ? p->press.serial : p->tap.serial;
  if (!kept && serial && *p->tap_event &&
      (p->module==RF_MESS || (floor && p->tap_tier==p->tier)) &&
      !strcmp(p->tap_room,p->thread) && !strcmp(p->tap_root,p->view_root)) {
    for (int i=0;i<WIN_ROWS;i++) if (p->documents[i].serial==serial) {
      tapped=p->documents[i];
      p->documents[i]=(RFMarkdown){0};
      break;
    }
  }
  if (!kept) chat_clear(p);
  v->first = first;
  v->measured = p->win_n + (!p->win_first ? (int)p->pending_n : 0);
  p->chat_width = app->width;
  FloorDocument pieces[WIN_ROWS]={0};
  int pieces_ok=!floor || floor_preview_pieces(app,pieces);
  int limit = app->width * 4 / 5 - 24;
  if (limit < 24) limit = 24;
  for (int i = 0; i < v->measured; ++i) {
    int k = p->win_n - 1 - i;
    RFEntry *e = k >= 0 ? &p->win_entries[k] : NULL;
    RFSend *send = e ? NULL : &p->win_pending[(int)p->pending_n + k];
    const char *text = e ? e->text : send->text;
    int art = chat_art_height(e, send);
    RFMarkdown *doc=chat_has_document(e,art) ? p->documents+k : NULL;
    ChatFlow f = {.limit = limit, .max_lines = floor ? 4 : 8};
    /* Use the same compact line metrics as the eventual echo. Outbox text
     * is literal, not an authorized document or a source of link targets. */
    if (send && !send->artwork[0] && *text) {
      doc=p->pending_docs+(send-p->win_pending);
      doc->compact=1;
      if (!doc->serial && (!rf_md_piece(doc,text,0,0) || !rf_md_preview(doc,limit+40,f.max_lines+1))) {
        rf_markdown_clear(doc);
        doc=NULL;
        chat_flow(&f,e,send,text);
      }
    } else if (doc && !doc->serial) {
      char *full=NULL;
      int truncated=strlen(text)>=RF_TEXT_SIZE-4;
      int grouped=group_view(p);
      /* Authorized FLOOR pieces supply their own text. A full body is
       * useful only for the legacy literal or the MESS fallback. */
      int uses_body=!floor || e->doc_state==RF_DOC_STALE;
      if (truncated && uses_body && !grouped)
        full=rf_store_body(&app->store,p->module,p->thread,p->view_root,e->id);
      int ok=pieces[k].doc ? entry_document_finish(doc,e,text,limit+40,1,pieces[k].pieces,
                                                   pieces_ok && !pieces[k].failed) :
        entry_document(app,doc,e,full ? full : text,limit+40,1);
      if (!ok) p->notice="Document unavailable";
      if (truncated && !full && (uses_body || grouped)) doc->incomplete=1;
      sqlite3_free(full);
      if (tapped.serial && e->doc_state==RF_DOC_READY && !strcmp(p->tap_event,e->id)) {
        if (floor) {
          /* Preserve the gesture, not its cached layout or authority. The
           * newly authorized preview must have the same text and targets. */
          if (doc->serial && !tapped.incomplete && !doc->incomplete &&
              tapped.width==doc->width && rf_md_same_source(&tapped,doc))
            doc->serial=tapped.serial;
        } else if (rf_md_same_preview(&tapped,doc)) {
          rf_markdown_clear(doc);
          *doc=tapped;
          doc->frame=0;
          tapped=(RFMarkdown){0};
        }
      }
    } else if (!doc && !delegation_card(e) && !agent_activity(e)) chat_flow(&f, e, send, text);
    int w = doc ? limit : f.widest > f.used ? f.widest : f.used;
    if (doc && doc->rows==1 && doc->count && !doc->blocks[0].overflow &&
        !doc->blocks[0].cols && !doc->blocks[0].rule && !doc->incomplete) {
      const RFMarkdownRun *last=&doc->runs[doc->count-1];
      w=SDL_min(limit,last->x+last->w+4);
    }
    if (art > w) w = art;
    if (send && send->photo) w=156;
    if (w < 110) w = 110;
    if (floor && w < 172) w = 172;
    if (w > limit || delegation_card(e)) w = limit;
    v->bubble[i] = w + 24;
    int64_t stamp = e ? (floor ? e->occurred_ms : e->key.time) : send->created;
    int day=chat_day(stamp);
    const RFEntry *previous=e && (i || p->win_older) ? &p->win_entries[k+1] : NULL;
    v->date[i]=(!floor || stamp) && (i ? day!=v->day[i-1] :
      previous ? day!=chat_day(previous->key.time) : !v->first);
    v->day[i]=day;
    v->name[i]=floor ? e && (!compact_card(e) || doc) && (!floor_mine(e) || !strcmp(e->card,"steering")) :
      e && !e->from_me && (!previous || v->date[i] || previous->from_me || strcmp(e->author,previous->author));
    int lines = f.clipped ? f.max_lines : f.line + (f.used || !art);
    int h = CHAT_MIN_HEIGHT + lines * 23 + art + v->date[i] * 25 + v->name[i] * 19;
    if (doc) h=CHAT_MIN_HEIGHT+SDL_min(doc->rows,f.max_lines)*RF_MD_LINE+art+v->date[i]*25+v->name[i]*19;
    if (floor && compact_card(e) && !doc) h = 52 + v->date[i] * 25;
    if (floor && delegation_card(e)) h=98+v->date[i]*25+(*e->delegate_key ? 0 : 24);
    if (floor && agent_activity(e)) {
      v->name[i]=0;
      v->bubble[i]=app->width-28;
      h=42+activity_counts(NULL,e,0,0,v->bubble[i]-20)*18+v->date[i]*25;
    }
    v->flags[i]=e && (p->flags[k].seen || p->flags[k].count) ? 24 : 0;
    v->offset[i+1] = v->offset[i] + h + v->flags[i];
  }
  rf_markdown_clear(&tapped);
  double prior = v->pos;
  if (pinned) v->pos = fmax(0, rf_list_y(v, total, CHAT_ESTIMATE) - area);
  else if (!floor) v->pos += rf_list_y(v, anchor, CHAT_ESTIMATE) - old_y;
  else {
    int top=rf_list_y(v,anchor,CHAT_ESTIMATE);
    double inset=prior-old_y;
    /* A jumped-to estimate can shrink. Keep its inset inside that row;
     * a negative inset to a measured bubble is a screen offset instead. */
    if (anchor<total) {
      int height=rf_list_y(v,anchor+1,CHAT_ESTIMATE)-top;
      if (height>0 && inset>=height) inset=height-1;
    }
    v->pos=top+inset;
    /* A shrinking estimate at the top must not create a new overscroll. */
    if (overlap && v->pos < 0) v->pos = 0;
  }
  v->drag_anchor += v->pos - prior;
}

static SDL_Rect chat_bubble(const RFListView *v,int i,int mine,int width,int y)
{
  int w=v->bubble[i],date=v->date[i] ? 25 : 0;
  return (SDL_Rect){mine ? width-14-w : 14,y+date,w,v->offset[i+1]-v->offset[i]-4-date-v->flags[i]};
}

static SDL_Color chat_mix(SDL_Color a,SDL_Color b,double t)
{
  return (SDL_Color){(Uint8)round(a.r+(b.r-a.r)*t),(Uint8)round(a.g+(b.g-a.g)*t),
                     (Uint8)round(a.b+(b.b-a.b)*t),255};
}

/* Leave room for the personal marker, the context label and an overflow badge.
 * Badges that cannot fit in full remain available in the reader list. */
static int chat_badges(const RFChatFlag *f,int width,int floor)
{
  int left=width-28-(f->seen ? (floor ? 98 : 56) : 0)-(floor ? 84 : 0);
  int n=0;
  for (;n<f->count && n<RF_BADGES;n++) {
    int w=rf_text_measure(f->names[n],12,1)+18;
    if (w+(n+1<f->count ? 52 : 0)>left) break;
    left-=w;
  }
  return n;
}

static void chat_flag(App *a,const char *name,int x,int y,int w,SDL_Color color,const RFTheme *t)
{
  rf_round_fill(&a->ui,(SDL_Rect){x,y,w,19},chat_mix(t->plate,color,.16),7,0);
  rf_text_draw(&a->ui,name,x+6,y+2,w-12,12,1,1,color);
}

static void chat_divider(App *a,const RFEntry *e,const RFChatFlag *f,int floor,int x,int y,int width,const RFTheme *t)
{
  rf_fill(a->renderer,(SDL_Rect){x+10,y+9,width-20,1},t->edge);
  if (f->seen) {
    char seen[40]="Seen";
    if (floor && group_view(a->pane)) snprintf(seen,sizeof seen,"Seen · %.6s",*e->origin ? e->origin : a->pane->thread);
    chat_flag(a,seen,x+14,y,floor ? 94 : 48,t->dim,t);
  }
  if (!f->count) return;
  int right=x+width-14;
  if (floor || !f->grouped) {
    int w=floor ? 80 : 48;
    chat_flag(a,floor ? "In context" : "Read",right-w,y,w,t->signal,t);
    right-=w+4;
    if (!f->grouped) return;
  }
  int n=chat_badges(f,width,floor);
  if (n<f->count) {
    char more[16]; snprintf(more,sizeof more,"+%d",f->count-n);
    chat_flag(a,more,right-48,y,48,t->signal,t);
    right-=52;
  }
  for (int j=n-1;j>=0;j--) {
    int w=rf_text_measure(f->names[j],12,1)+14;
    SDL_Color color=chat_mix(t->signal,t->brass,(f->colors[j]%7)/6.0);
    chat_flag(a,f->names[j],right-w,y,w,color,t);
    right-=w+4;
  }
}

static ChatDelivery chat_style(const Pane *p,const RFSend *s,const RFEntry *e)
{
  ChatDelivery d={0};
  if (s) {
    if (p) {
      const ChatSend *current=p->motion.sends+(s-p->win_pending);
      if (!strcmp(current->operation,s->operation) && current->delivery.state==s->status) return current->delivery;
    }
    chat_delivery(&d,s->status,0,0);
  } else if (p && e && p->module==RF_MESS && p->motion.active) {
    for (int j=0;j<OUTBOX_MAX;j++) {
      const ChatEcho *echo=p->motion.echoes+j;
      if (echo->delivery.moving && !strcmp(echo->id,e->id)) return echo->delivery;
    }
  }
  return d;
}

/* The row still accepts scroll gestures, but only its bubble activates. */
static int chat_bubble_hit(App *app,const RFListView *shown,int row,int x,int y)
{
  Pane *p=app->pane;
  const RFListView *v=&p->lv;
  int i=(int)(row-v->first);
  if (i<0 || i>=v->measured) return 0;
  int k=rf_rows_slot(row_source(app),p->count-1-row);
  if (row<p->count && k<0) return 0;
  const RFEntry *e=row<p->count ? p->win_entries+k : NULL;
  const RFSend *send=e ? NULL : &p->win_pending[p->pending_n-1-(row-p->count)];
  ChatDelivery d=chat_style(p,send,e);
  int top=list_top(app)+rf_list_y(shown,row,row_height(app))-(int)shown->pos;
  SDL_Rect box=chat_bubble(v,i,!e || e->from_me,app->width,top);
  box.x-=(int)round(d.left*CHAT_GUTTER);
  if (send && send->status==RF_FAILED) box.w=app->width-box.x;
  return x>=box.x && x<box.x+box.w && y>=box.y && y<box.y+box.h;
}

static void chat_draw(RowCtx *rc, int row, int y, int width, int dx, const RFTheme *theme)
{
  App *app = rc->app;
  const View *view = rc->view;
  const RFListView *v = view->lv;
  int i = (int)(row - v->first);
  if (i < 0 || i >= v->measured) return;
  int k = rf_rows_slot(view->rows, view->count - 1 - row);
  if (row < view->count && k < 0) return;
  const RFEntry *e = row < view->count ? &view->rows.entries[k] : NULL;
  const RFSend *send = e ? NULL : &view->rows.pending[view->pending_n - 1 - (row - view->count)];
  int floor = view->module == RF_FLOOR;
  int mine = !e || (floor ? floor_mine(e) : e->from_me), art = chat_art_height(e, send);
  SDL_Rect bubble=chat_bubble(v,i,mine,width,y);
  Pane *p=app->pane;
  ChatDelivery d=chat_style(rc->outgoing ? NULL : p,send,e);
  int x=dx+bubble.x-(int)round(d.left*CHAT_GUTTER),w=bubble.w,bottom=bubble.y+bubble.h;
  if (v->flags[i] && e && !rc->outgoing) chat_divider(app,e,p->flags+k,floor,dx,bottom+3,width,theme);
  struct tm tm = chat_time(e ? (floor ? e->occurred_ms : e->key.time) : send->created);
  char label[128] = "";
  if (v->date[i]) {
    strftime(label, sizeof label, "%a, %b %d, %Y", &tm);
    rf_label(&app->ui, label, dx + width/2 - 56, y + 4, 145, 1, RF_CAPTION);
  }
  y=bubble.y;
  RFMarkdown *doc=e && !rc->outgoing && app->pane->documents[k].serial ? app->pane->documents+k : NULL;
  if (send && !rc->outgoing && p->pending_docs[send-p->win_pending].serial)
    doc=p->pending_docs+(send-p->win_pending);
  if (floor && agent_activity(e)) {
    rf_fill(app->renderer,(SDL_Rect){x,y+1,w,bubble.h-5},theme->dark);
    rf_label(&app->ui,"Agent Activity",x+10,y+5,w-30,1,RF_SIGNAL);
    rf_icon(&app->ui,RF_ICON_NEXT,x+w-13,y+16,theme->brass);
    activity_counts(&app->ui,e,x+10,y+26,w-20);
    return;
  }
  int managed=floor && p->session_managed;
  if (managed) {
    SDL_Rect badge=floor_badge(bubble,mine);
    badge.x+=dx;
    rf_round_fill(&app->ui,badge,theme->plate,6,0);
    rf_center_label(&app->ui,badge,badge_text(e,mine),12,mine ? theme->brass : theme->signal);
  }
  if (floor && delegation_card(e)) {
    delegation_draw(app,e,x,y,w,theme);
    return;
  }
  if (floor && compact_card(e) && !doc) {
    int left = managed ? x : dx+22, span = managed ? w : width-44;
    rf_fill(app->renderer, (SDL_Rect){left, y+1, span, 45}, theme->dark);
    rf_fill(app->renderer, (SDL_Rect){left, y+4, 3, 38}, e->failed ? theme->brass : theme->signal);
    char caption[RF_TITLE_SIZE * 3],role[RF_TITLE_SIZE],kind[RF_TITLE_SIZE];
    floor_task_title(role,e->speaker);
    floor_task_title(kind,e->author);
    snprintf(caption, sizeof caption, "%s%s%s%s%s",role,*role ? " · " : "",kind,*e->context ? " · " : "",e->context);
    rf_label(&app->ui, caption, left+11, y+5, span-34, 1, e->failed ? RF_ACCENT : RF_SIGNAL);
    rf_label(&app->ui, *e->preview ? e->preview : "No additional details", left+11, y+24, span-34, 1, RF_CAPTION);
    rf_icon(&app->ui,RF_ICON_NEXT,left+span-13,y+23,theme->brass);
    return;
  }
  int thinking = floor && e && !strcmp(e->card,"thinking");
  SDL_Color warning=theme==&rf_cleanroom ? (SDL_Color){182,36,56,255} : (SDL_Color){255,133,139,255};
  if (d.left>0) {
    int unknown=send && send->status==RF_UNKNOWN && !d.moving;
    RFIcon icon=unknown || d.red>=.5 ? RF_ICON_WARNING : RF_ICON_HOURGLASS;
    Uint8 fade=app->ui.texture_fade;
    app->ui.texture_fade=255-(Uint8)round((255-fade)*d.left);
    rf_icon(&app->ui,icon,dx+width-21,y+bubble.h/2,unknown ? theme->brass : chat_mix(theme->dim,warning,d.red));
    app->ui.texture_fade=fade;
  }
  if (art != 132) {
    SDL_Color tint = thinking ? theme->dark : theme->plate;
    if (mine) {
      tint=chat_mix(tint,theme->brass,.25-.14*d.left);
      tint=chat_mix(tint,warning,.30*d.red);
    }
    rf_round_fill(&app->ui,(SDL_Rect){x,y,w,bottom-y},tint,7,0);
  }
  if (doc && !floor) doc->bubble=(SDL_Rect){x,y,w,bottom-y};
  x += 12; y += 6;
  if (v->name[i]) {
    const char *who = e->author;
    char caption[RF_TITLE_SIZE * 2 + 8],role[RF_TITLE_SIZE],kind[RF_TITLE_SIZE];
    if (floor) {
      floor_task_title(kind,e->author);
      floor_task_title(role,*e->speaker ? e->speaker : p->participant);
      who=kind;
      if (managed && !strcmp(e->card,"report") && *e->agent_ref) {
        snprintf(caption,sizeof caption,"%s · Report",e->agent_ref);
        who=caption;
      } else if (managed && !strcmp(e->card,"goal") && !strcmp(e->actor,"agent")) {
        snprintf(caption,sizeof caption,"%s · Assignment",e->agent_ref);
        who=caption;
      } else if (managed && !strcmp(e->actor,"harness")) {
        snprintf(caption,sizeof caption,"%s · %s",kind,e->agent_ref);
        who=caption;
      } else if (!strcmp(e->card,"answer")) who=*role ? role : "Agent";
      else if (*e->speaker) {
        snprintf(caption,sizeof caption,"%s · %s",role,kind);
        who=caption;
      } else if (*e->context) {
        snprintf(caption, sizeof caption, "%s · %s", kind, e->context);
        who = !strcmp(e->card,"report") && !strcmp(e->author,"Agent returned") ? e->context : caption;
      }
    }
    rf_label(&app->ui, who, x, y, w-24, 1, floor && !e->failed ? RF_SIGNAL : RF_ACCENT);
    y += 19;
  }
  if (art) {
    SDL_Rect box = {x, y, w-24, art-4};
    int loaded = send ? chat_pack(app, view->thread, &send->art[0], box) :
      e->media_available ? chat_image(app, view->thread, e->id, -1, box) : -1;
    if (!loaded) chat_image_loading(app,box);
    else if (loaded < 0) rf_label(&app->ui,"Image unavailable",x,y+art/2,w-24,1,RF_NOTE_MUTED);
    y += art;
  }
  const char *text = e ? e->text : send->text;
  if (e && rc->outgoing) text=e->preview;
  ChatFlow flow = {.app=app, .room=view->thread, .event=e ? e->id : NULL, .x=x, .y=y, .limit=width*4/5-24};
  if (flow.limit < 24) flow.limit = 24;
  flow.max_lines=floor ? 4 : 8;
  flow.muted=thinking;
  if (doc) {
    int rows=SDL_min(doc->rows,floor ? 4 : 8);
    for (int j=0;j<rows;j++)
      document_row(app,doc,j,x,y+j*RF_MD_LINE,w-24,view->thread,e ? e->id : "");
    doc->box.h=rows*RF_MD_LINE;
    /* Keep the image itself available to the photo viewer. */
    if (!floor && art) { doc->bubble.y=y; doc->bubble.h=bottom-y; }
    flow.clipped=doc->rows>rows || doc->incomplete;
  } else if (e && !e->redacted && e->doc_state!=RF_DOC_STALE && !rc->outgoing) {
    if (!art) chat_text(&flow,"Document unavailable",20);
  } else chat_flow(&flow, e, send, text);
  int more=0;
  if (floor) {
    if (doc) doc->bubble=(SDL_Rect){0};
    label[0] = 0;
    if (send || e->occurred_ms) strftime(label, sizeof label, managed ? "%H:%M:%S" : "%H:%M", &tm);
    if (flow.clipped || (e && strlen(text) >= RF_TEXT_SIZE - 4)) {
      size_t used = strlen(label);
      snprintf(label+used, sizeof label-used, "%sRead More", used ? "   ·   " : "");
      more=1;
      if (doc) doc->bubble=(SDL_Rect){x,bottom-19,w-24,19};
    }
  } else if (send) strftime(label, sizeof label, "%H:%M", &tm);
  else strftime(label, sizeof label, e->edited ? "%H:%M · edited" : e->reply_to[0] ? "%H:%M · reply" : "%H:%M", &tm);
  if (send && send->photo) {
    const char *status=send->status==RF_QUEUED ? "Queued" : send->status==RF_SENDING ? "Sending" :
      send->status==RF_UNKNOWN ? "Status unknown" : send->status==RF_ACCEPTED ? "Matrix accepted" : "Not sent";
    snprintf(label,sizeof label,"%s",status); more=0;
  } else if (send && send->status==RF_UNKNOWN && !d.moving) { strcpy(label,"Status unknown"); more=0; }
  else if (e && doc && !floor && flow.clipped) { strcpy(label,"Read more"); more=1; }
  if (e && !rc->outgoing && app->pane->reactions[k][0]) {
    size_t used = strlen(label);
    if (used + strlen(app->pane->reactions[k]) + 2 <= sizeof label)
      snprintf(label + used, sizeof label - used, " %s", app->pane->reactions[k]);
  }
  SDL_Color ink=send && send->status==RF_FAILED ? theme->brass : theme->dim;
  if (more) rf_text_icon(&app->ui,label,x,bottom-19,w-24,12,0,ink,RF_ICON_INLINE_NEXT);
  else rf_label(&app->ui,label,x,bottom-19,w-24,1,send && send->status==RF_FAILED ? RF_CAPTION_ALERT : RF_CAPTION);
}
#endif
