/* Committed FLOOR projections for HELMbench only. No worker or live profile. */
#define BENCH_GOAL "request-bench-rich"
#define BENCH_ROOT "bench-rich-root"
#define BENCH_CHILD "bench-rich-worker"
#define BENCH_PI "bench-pi-session"
#define BENCH_MESSAGE "bench-final-report"
#define BENCH_HEADING "Field report: basalt observatory"
#define BENCH_TAIL "End of synthetic field report 7Q4"
enum { BENCH_GOALS=384, BENCH_PI_SESSIONS=384, BENCH_MESSAGES=160, BENCH_SECTIONS=36 };

static int bench_floor_seed(RFStore *store)
{
  char *sql=sqlite3_mprintf(
    "BEGIN;"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d-1) "
    "INSERT OR REPLACE INTO requests(id,status,received,run,goal,root,priority) "
    "SELECT printf('request-bench-%%04d',i),'completed','2024-01-01T00:00:00Z',"
    "printf('bench-run-%%04d',i),printf('Synthetic goal %%04d: Review field samples',i),'survey','normal' FROM n;"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d-1) "
    "INSERT OR REPLACE INTO sessions(key,title,modified,unread,prompt,m_request,is_root) "
    "SELECT printf('bench-root-%%04d',i),printf('Goal session %%04d',i),1704067200+i,i%%3=0,"
    "'Compare sample notes and notify the synthetic team.',printf('request-bench-%%04d',i),1 FROM n;"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d-1) "
    "INSERT OR REPLACE INTO sessions(key,title,modified,unread,answer) "
    "SELECT printf('bench-pi-%%04d',i),printf('Synthetic Pi session %%04d',i),1704067200+i,i%%2,"
    "'Bench notes: checked station logs.' FROM n;"
    "INSERT OR REPLACE INTO requests(id,status,received,run,goal,root,priority) VALUES"
    "('" BENCH_GOAL "','completed','2024-01-02T00:00:00Z','bench-rich-run',"
    "'Basalt observatory field survey','survey','normal');"
    "INSERT OR REPLACE INTO sessions(key,title,modified,m_request,m_kind,m_agent,is_root,depth) VALUES"
    "('" BENCH_ROOT "','Basalt observatory field survey',1704153600,'" BENCH_GOAL "','lead','survey',1,0),"
    "('" BENCH_CHILD "','Sample review worker',1704153500,'" BENCH_GOAL "','worker','review',0,1),"
    "('" BENCH_PI "','Synthetic Pi field journal',1704153600,'','','',0,0);"
    "INSERT OR REPLACE INTO noc_transcripts(id,cursor,older,tier) VALUES"
    "('" BENCH_ROOT "','fixture',0,2),('" BENCH_PI "','fixture',0,2);"
    "DELETE FROM reading WHERE module=2 AND thread IN ('" BENCH_ROOT "','" BENCH_PI "');"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d-1) "
    "INSERT OR REPLACE INTO entries(module,thread,id,time,author,body,card,occurred_ms) "
    "SELECT 2,'" BENCH_ROOT "',printf('bench-message-%%03d',i),1704067200+i,"
    "CASE WHEN i%%3=0 THEN 'User' ELSE 'Survey agent' END,"
    "printf('**Station %%03d:** compare sample `B-%%04d` with the earlier checklist.',i,7*i),"
    "CASE WHEN i%%3=0 THEN 'prompt' ELSE 'answer' END,1704067200000+1000*i FROM n;"
    "INSERT OR REPLACE INTO documents SELECT 2,thread,id,'',0,'rf-md-1','desc:2',1,'',"
    "length(body),body,'[]','','' FROM entries WHERE module=2 AND thread='" BENCH_ROOT "' AND id LIKE 'bench-message-%%';"
    "INSERT OR REPLACE INTO entries(module,thread,id,time,author,body,card) VALUES"
    "(2,'" BENCH_ROOT "','" BENCH_MESSAGE "',1704067500,'Survey agent','','answer'),"
    "(2,'" BENCH_PI "','bench-pi-note',1704067500,'Observer','Station logs verified independently.','answer');"
    "COMMIT;", BENCH_GOALS, BENCH_GOALS, BENCH_PI_SESSIONS, BENCH_MESSAGES);
  int ok=sql && sqlite3_exec(store->db,sql,NULL,NULL,NULL)==SQLITE_OK;
  sqlite3_free(sql);
  if (!ok) return 0;

  /* Real authored document pieces, larger than the compact chat preview.
   * Vary every section so text raster caches don't see identical paragraphs. */
  sqlite3_str *markdown=sqlite3_str_new(store->db);
  sqlite3_str_appendall(markdown,"# " BENCH_HEADING "\n\n");
  for (int i=1; i<=BENCH_SECTIONS; ++i)
    sqlite3_str_appendf(markdown,
      "## Survey station %02d — 観測記録\n\n"
      "**Finding %03d:** sample B-%04d had a *distinct* texture after the evening rain. "
      "Compare the north ridge with the transect at marker `%03d`.\n\n"
      "> Check observer log %02d before archiving this result.\n\n"
      "- [x] Record sensor %03d\n- [ ] Revisit marker %03d\n\n"
      "| Transect | Count |\n| --- | ---: |\n| Ridge %02d | %d |\n\n"
      "```text\nstation=%02d samples=%03d status=verified\n```\n\n",
      i,3*i,1100+i,5*i,i,11*i,13*i,i,2*i,i,7*i);
  sqlite3_str_appendall(markdown,BENCH_TAIL);
  char *body=sqlite3_str_finish(markdown);
  if (!body) return 0;
  sqlite3_stmt *stmt=NULL;
  ok=sqlite3_prepare_v2(store->db,"INSERT OR REPLACE INTO documents VALUES"
    "(2,'" BENCH_ROOT "','" BENCH_MESSAGE "','',0,'rf-md-1','desc:2',1,'',?1,?2,'[]','','')",
    -1,&stmt,NULL)==SQLITE_OK && sqlite3_bind_int(stmt,1,(int)strlen(body))==SQLITE_OK &&
    sqlite3_bind_text(stmt,2,body,-1,SQLITE_STATIC)==SQLITE_OK && sqlite3_step(stmt)==SQLITE_DONE;
  sqlite3_finalize(stmt);
  sqlite3_free(body);
  return ok;
}

static int bench_floor_list(const App *app)
{
  const Pane *p=app->pane;
  if (!sessions_mode(app)) return 0;
  const RFUnit *first=p->smodel.units;
  if (p->q.scope==RF_SCOPE_MANAGED)
    return p->smodel.count==BENCH_GOALS && p->count==BENCH_GOALS && first->has_session &&
      !strcmp(first->key,BENCH_GOAL) && !strcmp(first->session_key,BENCH_ROOT) &&
      !strcmp(first->title,"Basalt observatory field survey");
  return p->q.scope==RF_SCOPE_PI && p->smodel.count==BENCH_PI_SESSIONS &&
    p->count==BENCH_PI_SESSIONS && first->has_session && !strcmp(first->session_key,BENCH_PI) &&
    !strcmp(first->title,"Synthetic Pi field journal");
}

static int bench_goals(App *app)
{ return app->pane->q.scope==RF_SCOPE_MANAGED && bench_floor_list(app); }

static int bench_sessions(App *app)
{ return app->pane->q.scope==RF_SCOPE_PI && bench_floor_list(app); }

static int bench_scope(App *app)
{
  SDL_Rect box;
  return bench_goals(app) && app->pane->list_menu==ELEM_SCOPE &&
    box_for(app,ELEM_SCOPE_OPTION,&box) && box.y+box.h+app->pane->presentation.offset<=app->height;
}

static int bench_chat(App *app)
{
  const Pane *p=app->pane;
  if (p->module!=RF_FLOOR || p->screen!=DETAIL || !p->session_detail || !p->session_managed ||
      p->request_only || strcmp(p->thread,BENCH_ROOT) || strcmp(p->request_id,BENCH_GOAL) ||
      p->tier!=2 || p->count!=BENCH_MESSAGES) return 0;
  RFRange visible=rf_list_range(&p->lv,area_height(app),row_height(app),total_rows(app));
  RFRange rows=rf_rows_span(RF_ROWS_ENTRIES,(size_t)p->count,visible);
  return bench_window_contains(rows,p->win_first,p->win_n) &&
    p->win_entries[rows.first-(size_t)p->win_first].doc_state==RF_DOC_READY;
}

static int bench_pi(App *app)
{
  const Pane *p=app->pane;
  return p->module==RF_FLOOR && p->screen==DETAIL && p->session_detail && !p->session_managed &&
    !strcmp(p->thread,BENCH_PI) && p->count==1 && p->win_n==1 &&
    !strcmp(p->win_entries[0].id,"bench-pi-note") &&
    !strcmp(p->win_entries[0].text,"Station logs verified independently.");
}

static int bench_agents(App *app)
{
  const Pane *p=app->pane;
  return bench_chat(app) && p->agent_count==2 && p->agent_begin>=0 &&
    (size_t)p->agent_begin<p->smodel.children_count &&
    !strcmp(p->smodel.children[p->agent_begin].key,BENCH_CHILD) &&
    sheet_bounds(app).y+68+RF_CELL_HEIGHT+p->presentation.offset<=app->height;
}

static int bench_markdown(App *app)
{
  const Pane *p=app->pane;
  const RFReader *r=&p->reader;
  const RFMarkdown *d=&r->doc;
  if (!bench_chat(app) || !r->text || strcmp(r->selection,BENCH_MESSAGE) ||
      strcmp(r->source,BENCH_ROOT) || r->state!=RF_DOC_READY || !d->has_pieces ||
      d->frame!=app->frame || d->incomplete || d->nblocks<6*BENCH_SECTIONS ||
      !d->blocks[0].heading) return 0;
  /* The entire body is parsed, but only a prefix has row geometry. Verify
   * the authored tail and structure without extending the layout. */
  const char *title=rf_md_copy(d,0),*tail=rf_md_copy(d,d->nblocks-1);
  if (!title || !tail || strcmp(title,BENCH_HEADING) || strcmp(tail,BENCH_TAIL)) return 0;
  int table=0,code=0;
  for (int i=1; i<16; ++i) {
    table |= d->blocks[i].cols>0;
    code |= d->blocks[i].code;
  }
  if (!table || !code) return 0;

  /* Readiness also requires painted text in the reader viewport, not just
   * parsed blocks or a modal that is still below the screen. */
  int bottom=SDL_min(reader_height(app),app->height-p->presentation.offset);
  int end=SDL_min(d->rows,(bottom-READER_TOP+r->scroll)/RF_MD_LINE);
  for (int i=rf_md_first(d,r->scroll/RF_MD_LINE); i<d->count && d->runs[i].row<end; ++i)
    if (d->runs[i].n>0) return 1;
  return 0;
}

static int bench_markdown_top(App *app)
{ return !app->pane->reader.scroll && bench_markdown(app); }

static int bench_markdown_point(App *app, SDL_Rect *out)
{
  const Pane *p=app->pane;
  for (int j=0; j<p->win_n; ++j) {
    const RFMarkdown *d=p->documents+j;
    if (strcmp(p->win_entries[j].id,BENCH_MESSAGE) || p->win_entries[j].doc_state!=RF_DOC_READY ||
        !d->serial || d->frame!=app->frame) continue;
    SDL_Rect area={0,list_top(app),app->width,list_height(app)},body;
    if (!SDL_IntersectRect(&area,&d->box,&body)) return 0;
    /* Use a real, visible document block. Reject any link or other row. */
    int id=ELEM_ROWS+(int)(p->count-1-p->win_first-j);
    int x=body.x+body.w/2;
    for (int y=body.y+8; y<body.y+body.h; y+=12) {
      if (hit(app,x,y)!=id) continue;
      RFDocTap tap=document_target(app,x,y,id);
      if (tap.serial==d->serial && (tap.run<0 || !d->runs[tap.run].url)) {
        *out=(SDL_Rect){x,y,1,1};
        return 1;
      }
    }
  }
  return 0;
}
