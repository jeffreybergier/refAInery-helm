/* BUNK paints its real cached replica and never loads a profile. */
#define BENCH_BOOK "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
#define BENCH_CAL "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc"
#define BENCH_CONTACT "dddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddddd"
#define BENCH_EVENT "eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee"
#define BENCH_CONTACT_NAME "Mina Surveyor"
#define BENCH_EVENT_TITLE "Ridge instrument review"
static RFCivil bench_day;
enum { BENCH_CONTACTS=768, BENCH_EVENTS=16 };

static int bench_bunk_seed(RFStore *store)
{
  /* Relative to the device's local date, not the SSH client's time zone. */
  bench_day=rf_date_today();
  char day[11]; rf_date_format(bench_day,day);
  char *sql=sqlite3_mprintf(
    "BEGIN;UPDATE bunk_meta SET ready=1,stale=0,failed=0,revision=1,"
    "first_day=date(%Q,'-1 year'),last_day=date(%Q,'+1 year'),zone='Fixture';"
    "INSERT OR REPLACE INTO bunk_books VALUES('" BENCH_BOOK "','Survey contacts');"
    "INSERT OR REPLACE INTO bunk_contacts VALUES('" BENCH_CONTACT "','" BENCH_BOOK "','" BENCH_CONTACT_NAME "','Mina',1);"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d-1) "
    "INSERT OR REPLACE INTO bunk_contacts SELECT printf('%%064x',i),'" BENCH_BOOK "',"
    "printf('%%s Survey contact %%03d',char(65+i%%26),i),printf('%%s %%03d',char(65+i%%26),i),0 FROM n;"
    "DELETE FROM bunk_hidden;DELETE FROM bunk_week;"
    "INSERT OR REPLACE INTO bunk_calendars VALUES('" BENCH_CAL "','Survey calendar','#2eaa99'),"
    "('" BENCH_BOOK "','Training calendar','#db906e');"
    "INSERT OR REPLACE INTO bunk_occurrences VALUES('" BENCH_EVENT "','" BENCH_CAL "',"
    "'" BENCH_EVENT_TITLE "','Basalt observatory',%Q,%Q,1,0,%Q,%Q,'','');"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d-1) "
    "INSERT OR REPLACE INTO bunk_occurrences SELECT printf('%%064x',3000+i),'" BENCH_BOOK "',"
    "printf('Synthetic event %%02d',i),'North ridge',%Q,%Q,0,0,%Q,%Q,'10:00','11:00' FROM n;"
    "INSERT OR REPLACE INTO bunk_fields VALUES('" BENCH_CONTACT "',0,'Name','" BENCH_CONTACT_NAME "'),"
    "('" BENCH_CONTACT "',1,'Team','Spectral survey'),('" BENCH_EVENT "',0,'Title','" BENCH_EVENT_TITLE "'),"
    "('" BENCH_EVENT "',1,'Location','Basalt observatory');"
    "WITH RECURSIVE n(i) AS (VALUES(2) UNION ALL SELECT i+1 FROM n WHERE i<30) "
    "INSERT OR REPLACE INTO bunk_fields SELECT '" BENCH_CONTACT "',i,printf('Note %%02d',i),"
    "printf('Assigned to synthetic station %%03d for the evening watch.',i*7) FROM n;"
    "COMMIT;",day,day,BENCH_CONTACTS,day,day,day,day,BENCH_EVENTS,day,day,day,day);
  int ok=sql && bench_sql(store,sql);
  sqlite3_free(sql);
  return ok;
}

static int bench_bunk_route(App *app,RFDestination kind,BunkPanel panel)
{
  const Pane *p=app->pane;
  const BunkView *v=&p->bunk;
  return p->module==RF_BUNK && p->workspace==BUNK_VIEW && v->kind==kind && v->panel==panel &&
    (kind==LINK_BUNK || (v->valid && v->meta.ready && !v->message));
}

static const BunkRow *bench_bunk_row(App *app)
{
  BunkView *v=&app->pane->bunk;
  RFRange rows=bench_visible_rows(app);
  return bench_window_contains(rows,v->first,v->n) ? bunk_at(v,(int)rows.first) : NULL;
}

static int bench_bunk_menu(App *app)
{ return bench_bunk_route(app,LINK_BUNK,BUNK_MAIN) && app->pane->count==2; }

static int bench_contacts(App *app)
{
  if (!bench_bunk_route(app,LINK_CONTACTS,BUNK_MAIN) || app->pane->count!=BENCH_CONTACTS) return 0;
  const BunkRow *r=bench_bunk_row(app);
  return r && !strcmp(r->sub,"Survey contacts") &&
    (!strcmp(r->id,BENCH_CONTACT) ? !strcmp(r->title,BENCH_CONTACT_NAME) : strstr(r->title,"Survey contact ")!=NULL);
}

static int bench_sections(App *app)
{
  if (!bench_bunk_route(app,LINK_CONTACTS,BUNK_SECTIONS) || app->pane->count!=27) return 0;
  const BunkRow *r=bench_bunk_row(app);
  return r && !strcmp(r->title,"My Card");
}

static int bench_contact(App *app)
{
  const Pane *p=app->pane;
  const BunkView *v=&p->bunk;
  RFRange rows=bench_visible_rows(app);
  return bench_bunk_route(app,LINK_CONTACT,BUNK_MAIN) && !strcmp(p->thread,BENCH_CONTACT) &&
    v->length>=60 && bench_window_contains(rows,0,v->length) && v->lines[rows.first].text[0] &&
    !strcmp(v->lines[1].text,BENCH_CONTACT_NAME) && !strcmp(v->lines[3].text,"Spectral survey");
}

static int bench_calendar(App *app)
{
  const BunkView *v=&app->pane->bunk;
  if (!bench_bunk_route(app,LINK_DAY,BUNK_MAIN) || rf_date_compare(v->day,bench_day) || v->days<28 ||
      app->pane->count!=BENCH_EVENTS) return 0;
  const BunkRow *r=bench_bunk_row(app);
  if (!r || (!strcmp(r->id,BENCH_EVENT) ? strcmp(r->title,BENCH_EVENT_TITLE) :
      strncmp(r->title,"Synthetic event ",16))) return 0;
  for (int i=0;i<v->days;i++)
    if (!rf_date_compare(v->grid[i],bench_day)) return v->dots[i]==2;
  return 0;
}

static int bench_calendars(App *app)
{
  if (!bench_bunk_route(app,LINK_DAY,BUNK_SOURCES) || app->pane->count!=2) return 0;
  const BunkRow *r=bench_bunk_row(app);
  return r && r->visible && !strcmp(r->title,"Survey calendar");
}

static int bench_months(App *app)
{
  const BunkView *v=&app->pane->bunk;
  RFRange rows=bench_visible_rows(app);
  return bench_bunk_route(app,LINK_DAY,BUNK_MONTHS) && v->year==bench_day.year && app->pane->count==12 &&
    rows.first<=(size_t)bench_day.month-1 && rows.end>(size_t)bench_day.month-1;
}

static int bench_occurrence(App *app)
{
  const Pane *p=app->pane;
  const BunkView *v=&p->bunk;
  return bench_bunk_route(app,LINK_OCCURRENCE,BUNK_MAIN) && !strcmp(p->thread,BENCH_EVENT) &&
    v->length==4 && !strcmp(v->lines[1].text,BENCH_EVENT_TITLE) && !strcmp(v->lines[3].text,"Basalt observatory");
}
