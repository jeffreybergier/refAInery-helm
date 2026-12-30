#ifndef RF_BUNK_INPUT_H
#define RF_BUNK_INPUT_H
// @relation(RF-SW-BUNK-UI, scope=range_start, role=Implementation)
static void copy_plain_text(App *app,const char *text);

static int bunk_open(App *a,RFDestination kind,const char *id)
{
  int depth=depth_of(a,a->pane);
  if (!go(a,depth+1)) return 0;
  Pane *p=a->pane;
  p->workspace=BUNK_VIEW;
  p->bunk.kind=kind;
  if (id) {
    strcpy(p->thread,id);
    strcpy(a->panes[depth].bunk.selected,id);
  }
  if (kind==LINK_DAY) p->bunk.day=rf_date_today();
  select_screen(a);
  bunk_prepare(a);
  return 1;
}

static void bunk_panel(App *a,BunkPanel panel,double position)
{
  Pane *p=a->pane;
  BunkView *v=&p->bunk;
  if (v->panel==BUNK_MAIN) v->saved=p->lv.pos;
  v->panel=panel;
  v->valid=0;
  rf_list_reset(&p->lv);
  p->lv.pos=position;
  a->dirty=1;
}

static void bunk_select(App *a,RFCivil day)
{
  RFCivil grid[42];
  if (!rf_date_grid(day,a->pane->bunk.monday,grid)) return;
  BunkView *v=&a->pane->bunk;
  if (v->panel!=BUNK_MAIN) bunk_panel(a,BUNK_MAIN,v->saved);
  v->day=day;
  v->selected[0]=0;
  v->agenda.seek=1;
  a->dirty=1;
}

static void bunk_preference(App *a,const char *sql,const char *id)
{
  sqlite3_stmt *s=bunk_query(a,sql,id);
  if (!s || sqlite3_step(s)!=SQLITE_DONE) a->pane->notice="Preference not saved";
  sqlite3_finalize(s);
  a->pane->bunk.valid=0;
  a->dirty=1;
}

static void bunk_copy(App *a,int row)
{
  Pane *p=a->pane;
  BunkView *v=&p->bunk;
  if (row<0 || row>=v->length || !v->lines[row].label) return;
  /* Copy the original, not a line fragment or a previously drawn value.
   * A changed publication between press and release cancels the operation. */
  sqlite3_stmt *s=bunk_query(a,"SELECT value FROM bunk_fields JOIN bunk_contacts USING(id),bunk_meta "
    "WHERE id=?1 AND ordinal=?2 AND ready=1 AND revision=?3",p->thread);
  if (s && sqlite3_bind_int(s,2,v->lines[row].ordinal)==SQLITE_OK &&
      sqlite3_bind_int64(s,3,v->meta.revision)==SQLITE_OK && sqlite3_step(s)==SQLITE_ROW && !bunk_denied(a))
    copy_plain_text(a,bunk_text(s,0));
  sqlite3_finalize(s);
}

static void bunk_activate(App *a,int id)
{
  Pane *p=a->pane;
  BunkView *v=&p->bunk;
  int row=id-ELEM_ROWS;
  if (v->kind==LINK_BUNK) {
    if (row==0 || row==1) bunk_open(a,row ? LINK_DAY : LINK_CONTACTS,NULL);
    return;
  }
  BunkMeta m;
  sqlite3_finalize(bunk_snapshot(a,&m));
  if (!v->valid || !m.ready || bunk_changed(v->meta,m)) {
    bunk_prepare(a); a->dirty=1; return;
  }
  BunkRow *r=bunk_at(v,row);
  if (v->kind==LINK_CONTACT) { bunk_copy(a,row); return; }
  if (bunk_detail(v)) return;
  if (a->leaf>depth_of(a,p) && (!r || v->panel!=BUNK_MAIN) && !go(a,depth_of(a,p))) return;
  if (id==BUNK_DONE) bunk_panel(a,BUNK_MAIN,v->saved);
  else if (v->panel==BUNK_SECTIONS) {
    if (r) bunk_panel(a,BUNK_MAIN,r->jump*RF_CELL_HEIGHT);
  } else if (v->panel==BUNK_SOURCES) {
    if (id==BUNK_SHOW) bunk_preference(a,"DELETE FROM bunk_hidden",NULL);
    else if (id==BUNK_HIDE)
      bunk_preference(a,"INSERT OR IGNORE INTO bunk_hidden SELECT id FROM bunk_calendars",NULL);
    else if (r) bunk_preference(a,r->visible ? "INSERT OR IGNORE INTO bunk_hidden VALUES(?1)" :
      "DELETE FROM bunk_hidden WHERE id=?1",r->id);
  } else if (v->panel==BUNK_MONTHS) {
    if (id==BUNK_PREV && v->year>1) --v->year;
    if (id==BUNK_NEXT && v->year<9999) ++v->year;
    if (row>=0 && row<12) bunk_select(a,rf_date_clamp_day((RFCivil){v->year,row+1,v->day.day}));
    a->dirty=1;
  } else if (r) {
    if (!*r->id) return;
    if (v->kind==LINK_DAY) v->agenda.selected=r->date;
    bunk_open(a,v->kind==LINK_DAY ? LINK_OCCURRENCE : LINK_CONTACT,r->id);
  } else if (v->kind==LINK_CONTACTS) {
    if (id==BUNK_INDEX) bunk_panel(a,BUNK_SECTIONS,0);
  } else if (id==BUNK_WEEK) {
    bunk_preference(a,"INSERT OR REPLACE INTO bunk_week VALUES(1,CAST(?1 AS INTEGER))",v->monday ? "0" : "1");
  } else if (id==BUNK_CALENDARS) bunk_panel(a,BUNK_SOURCES,0);
  else if (id==BUNK_MONTH) {
    v->year=v->day.year;
    bunk_panel(a,BUNK_MONTHS,(v->day.month-1)*48);
  } else if (id==BUNK_TODAY) bunk_select(a,rf_date_today());
  else if (id==BUNK_PREV || id==BUNK_NEXT) bunk_select(a,rf_date_add_months(v->day,id==BUNK_NEXT ? 1 : -1));
  else if (id>=BUNK_DAY && id<BUNK_DAY+v->days) bunk_select(a,v->grid[id-BUNK_DAY]);
}
// @relation(RF-SW-BUNK-UI, scope=range_end)
#endif
