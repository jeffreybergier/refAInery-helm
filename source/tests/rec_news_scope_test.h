/* Included by rec_view_test.c; build the same committed projection as sync.
 * The oracle reads raw staged tables, with explicit expected source sets. */
static void news_fixture_sql(RFStore *db,const char *sql)
{
  assert(sqlite3_exec(db->db,sql,NULL,NULL,NULL)==SQLITE_OK);
}

static sqlite3_stmt *news_oracle(RFStore *db,const char *members,int unread,int limit,int first)
{
  char *sql=sqlite3_mprintf(
    "WITH visible AS (SELECT b.id,b.title,s.title AS publisher,b.stamp,"
    "coalesce((SELECT desired FROM rec_pending p WHERE p.id=b.id ORDER BY rowid DESC LIMIT 1),b.read,0) seen "
    "FROM rec_items b JOIN rec_sources s ON s.stage=0 AND s.id=b.source "
    "WHERE b.stage=0 AND b.source IN (%s)) "
    "SELECT id,title,publisher,stamp,seen FROM visible WHERE %d=0 OR seen=0 "
    "ORDER BY -stamp,id LIMIT %d OFFSET %d",members,unread,limit,first);
  sqlite3_stmt *s=rec_query(db,sql,"");
  sqlite3_free(sql);
  assert(s);
  return s;
}

static int news_oracle_count(RFStore *db,const char *members,int unread)
{
  sqlite3_stmt *s=news_oracle(db,members,unread,-1,0);
  int n=0,rc;
  while ((rc=sqlite3_step(s))==SQLITE_ROW) ++n;
  assert(rc==SQLITE_DONE);
  sqlite3_finalize(s);
  return n;
}

static int check_news_page(RFStore *db,const char *scope,const char *members,int unread,
                           int total,int first,int direction)
{
  RFRecRow rows[RF_PAGE_MAX];
  int limit=RF_PAGE_MAX;
  RFRecSeek seek={.direction=direction};
  if (direction) {
    int at=direction<0 ? first+limit-1 : first;
    sqlite3_stmt *s=news_oracle(db,members,unread,1,at);
    assert(sqlite3_step(s)==SQLITE_ROW && sqlite3_column_type(s,3)!=SQLITE_NULL);
    seek.stamp=-sqlite3_column_int64(s,3);
    snprintf(seek.id,sizeof seek.id,"%s",rec_column(s,0));
    sqlite3_finalize(s);
  }
  int work=0;
  sqlite3_progress_handler(db->db,100,count_vm,&work);
  assert(rec_count(db,scope)==total);
  int n=rec_fetch(db,rows,limit,scope,first,seek);
  if (direction) assert(rec_position(db,scope,seek.id)==(direction<0 ? first+limit-1 : first));
  sqlite3_progress_handler(db->db,0,NULL,NULL);
  assert(n==SDL_min(limit,total-first));
  sqlite3_stmt *s=news_oracle(db,members,unread,limit,first);
  for (int i=0;i<n;++i) {
    assert(sqlite3_step(s)==SQLITE_ROW);
    assert(!strcmp(rows[i].id,rec_column(s,0)) && !strcmp(rows[i].title,rec_column(s,1)));
    assert(!strncmp(rows[i].sub,rec_column(s,2),strlen(rec_column(s,2))));
    assert(rows[i].stamp==sqlite3_column_int64(s,3) && rows[i].order==-rows[i].stamp);
    assert(rows[i].unread==!sqlite3_column_int(s,4));
  }
  assert(sqlite3_step(s)==SQLITE_DONE);
  sqlite3_finalize(s);
  return work*100;
}

static void check_news_scope_scaling(void)
{
  RFStore db={0};
  assert(rf_store_open(&db,":memory:")==SQLITE_OK && rf_noc_outbox_init(&db));
  news_fixture_sql(&db,
    "BEGIN;INSERT INTO rec_sources VALUES"
    "(0,'shared','Unread',1,1,0),(0,'wire','alpha',1,0,0),(0,'parent','Alpha',1,0,0),"
    "(0,'old','Retired',0,0,0),(0,'old2','Retired shared',0,0,0),"
    "(0,'pod','Podcast only',0,0,0),(0,'empty','Empty',1,0,0),(1,'staged','Staged',1,0,0);"
    "INSERT INTO rec_news_known VALUES(0,'shared'),(0,'wire'),(0,'old'),(0,'old2'),(1,'pod');"
    "INSERT INTO rec_shows VALUES(0,'shared','Shared show',1,1),(0,'old2','Retired show',0,1),"
    "(0,'pod','Podcast only',1,1);"
    /* 'parent' is both a folder and a feed. Shared is placed in both levels. */
    "INSERT INTO rec_folders VALUES(0,'shared','parent','Parent',''),(0,'shared','child','Child','parent'),"
    "(0,'wire','parent','Parent',''),(0,'parent','parent','Parent',''),"
    "(0,'old','child','Child','parent'),(1,'pod','parent','Parent','');"
    "WITH RECURSIVE seq(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM seq WHERE i<2560) "
    "INSERT INTO rec_items SELECT 0,printf('%064x',i),"
    "CASE i%5 WHEN 0 THEN 'shared' WHEN 1 THEN 'wire' WHEN 2 THEN 'parent' WHEN 3 THEN 'old' ELSE 'old2' END,"
    "1700000000000+(i/10)*60000,printf('Item %d',i),'Author','','Summary','full','ref',i%7!=0 FROM seq;"
    "INSERT INTO rec_items VALUES(0,'pod-item','pod',1800000000000,'Hidden podcast','','','','full','ref',0),"
    "(0,'orphan','missing',1800000000000,'Orphan','','','','full','ref',0),"
    "(1,'staged','staged',1800000000000,'Staged','','','','full','ref',0);"
    "INSERT INTO rec_podcasts(stage,id,ref,eligible,duration) SELECT 0,id,id,1,1800000 FROM rec_items "
    "WHERE stage=0 AND source IN ('shared','old2','pod');"
    /* Latest local overlays can hide a server-unread row or add a server-read row. */
    "INSERT INTO rec_pending VALUES(printf('%064x',2550),'older',1,NULL),"
    "(printf('%064x',2550),'newer',0,NULL),(printf('%064x',2541),'newer',1,NULL);COMMIT;");

  RFRecRow menu[RF_PAGE_MAX];
  assert(rec_count(&db,"")==9 && rec_fetch(&db,menu,RF_PAGE_MAX,"",0,(RFRecSeek){0})==9);
  assert(menu[0].role==REC_ALL && menu[1].role==REC_UNREAD && menu[2].role==REC_HISTORY);
  assert(menu[0].unread==news_oracle_count(&db,"'wire','shared','parent'",1));
  assert(menu[1].unread==menu[0].unread && menu[2].unread==news_oracle_count(&db,"'old','old2'",1));
  assert(menu[3].role==REC_FOLDER && !strcmp(menu[3].id,"parent"));
  assert(menu[4].role==REC_FOLDER && !strcmp(menu[4].title,"Parent / Child"));
  assert(menu[5].role==REC_FEED && menu[5].divider && !strcmp(menu[5].id,"parent"));
  assert(!strcmp(menu[6].id,"wire") && !menu[6].divider);
  assert(menu[8].role==REC_FEED && !strcmp(menu[8].title,"Unread") && !strcmp(menu[8].sub,"Feed unavailable"));

  static const struct {const char *scope,*members; int unread;} cases[]={
    {"all","'wire','shared','parent'",0}, {"unread","'wire','shared','parent'",1},
    {"history","'old','old2'",0}, {"shared","'shared'",0},
    {"parent","'wire','shared','parent'",0}, {"child","'shared'",0},
    {"old","NULL",0}, {"pod","NULL",0}, {"staged","NULL",0}
  };
  int baseline[SDL_arraysize(cases)][4], failed=0;
  for (int scaled=0;scaled<=3;++scaled) {
    if (scaled) {
      /* 12k timestamp-interleaved episodes across 64 podcast-only feeds,
       * then read archives in an empty Unread feed and an eligible feed. */
      if (scaled==1) news_fixture_sql(&db,
        "WITH RECURSIVE seq(i) AS (VALUES(0) UNION ALL SELECT i+1 FROM seq WHERE i<63) "
        "INSERT INTO rec_sources SELECT 0,printf('pod-%02d',i),'Podcast only',0,0,0 FROM seq;"
        "INSERT INTO rec_shows SELECT stage,id,title,1,1 FROM rec_sources WHERE id LIKE 'pod-%';");
      if (scaled==2) news_fixture_sql(&db,
        "INSERT INTO rec_sources VALUES(0,'quiet','Read Archive',1,0,0);"
        "INSERT INTO rec_news_known VALUES(0,'quiet');");
      const char *source=scaled==1 ? "printf('pod-%02d',i%64)" : scaled==2 ? "'quiet'" : "'shared'";
      char *sql=sqlite3_mprintf(
        "BEGIN;WITH RECURSIVE seq(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM seq WHERE i<12000) "
        "INSERT INTO rec_items SELECT 0,printf('%%064x',%d+i),%s,1700000000000+(i/45)*60000,"
        "'Ballast','','','','full','ref',%d FROM seq;COMMIT;",scaled*20000,source,scaled>=2);
      news_fixture_sql(&db,sql);
      sqlite3_free(sql);
    }
    news_fixture_sql(&db,"PRAGMA query_only=ON");
    for (size_t c=0;c<SDL_arraysize(cases);++c) {
      if (scaled>=2 && !cases[c].unread && strcmp(cases[c].scope,"history")) continue;
      const char *scope=cases[c].scope,*members=cases[c].members;
      int unread=cases[c].unread,total=news_oracle_count(&db,members,unread);
      int anchors[]={0, total ? 17 : 0, total ? 33 : 0, total*2/3};
      int directions[]={0, total ? 1 : 0, total ? -1 : 0, 0};
      for (int page=0;page<4;++page) {
        int work=check_news_page(&db,scope,members,unread,total,anchors[page],directions[page]);
        if (!scaled) baseline[c][page]=work;
        if (scaled && page==0 && c<3)
          fprintf(stderr,"News %s cold page (ballast %d): ~%d -> ~%d VM steps\n",
                  scope,scaled,baseline[c][page],work);
        /* Inside an eligible feed, the existing source/date index cannot
         * skip arbitrary runs of read keys. Check parity but not scale there. */
        if (!(scaled==3 && unread) &&
            ((page<3 && work>18000) || (scaled && work>baseline[c][page]+4000))) {
          fprintf(stderr,"News %s page %d (ballast %d): ~%d -> ~%d VM steps\n",
                  scope,page,scaled,baseline[c][page],work);
          failed=1;
        }
      }
      (void)check_news_page(&db,scope,members,unread,total,SDL_max(0,total-5),0);
    }
    news_fixture_sql(&db,"PRAGMA query_only=OFF");
  }
  assert(!failed);
  /* Undated records in old caches precede dated ones. Include two NULL
   * keys from one feed and one from a different feed to exercise the merge. */
  news_fixture_sql(&db,
    "INSERT INTO rec_items VALUES(0,'null-a','wire',NULL,'First undated','','','','full','ref',0),"
    "(0,'null-b','shared',NULL,'Other feed','','','','full','ref',0),"
    "(0,'null-c','wire',NULL,'Second undated','','','','full','ref',0);");
  const char *active="'wire','shared','parent','quiet'";
  (void)check_news_page(&db,"all",active,0,news_oracle_count(&db,active,0),0,0);
  (void)check_news_page(&db,"unread",active,1,news_oracle_count(&db,active,1),2,0);
  rf_store_close(&db);
}

static void check_news_deep_ties(void)
{
  RFStore db={0};
  assert(rf_store_open(&db,":memory:")==SQLITE_OK && rf_noc_outbox_init(&db));
  news_fixture_sql(&db,
    "BEGIN;INSERT INTO rec_sources VALUES(0,'shared','Shared',1,0,0),(0,'other','Other',1,0,0);"
    "INSERT INTO rec_items(stage,id,source,stamp,title,read) VALUES"
    "(0,'a','shared',100,'First',0),(0,'b','other',100,'Anchor',0),(0,'c','other',100,'After',0);"
    "WITH RECURSIVE seq(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM seq WHERE i<5000) "
    "INSERT INTO rec_items(stage,id,source,stamp,title,read) "
    "SELECT 0,printf('z%063x',i),'other',100,'Later tie',0 FROM seq;COMMIT;");
  int work=0;
  sqlite3_progress_handler(db.db,100,count_vm,&work);
  assert(rec_position(&db,"all","b")==1 && rec_position(&db,"unread","b")==1);
  sqlite3_progress_handler(db.db,0,NULL,NULL);
  fprintf(stderr,"News rank across 5,000 later ties: ~%d VM steps\n",work*100);
  assert(work<25);
  /* A disjoint jump still walks the offset in the index, but must not
   * look up article payloads for the thousands of skipped keys. */
  work=check_news_page(&db,"other","'other'",0,5002,4990,0);
  fprintf(stderr,"News deep feed jump: ~%d VM steps\n",work);
  assert(work<35000);
  /* Two unread keys amid a large read archive: when the whole unread
   * index is small, use it for both the page and the anchor rank. */
  news_fixture_sql(&db,"UPDATE rec_items SET read=1,stamp=200 WHERE id>='c'");
  work=check_news_page(&db,"unread","'shared','other'",1,2,0,0);
  int rank_work=0;
  sqlite3_progress_handler(db.db,100,count_vm,&rank_work);
  assert(rec_position(&db,"unread","b")==1);
  sqlite3_progress_handler(db.db,0,NULL,NULL);
  work+=rank_work*100;
  assert(work<2500);
  fprintf(stderr,"News sparse unread amid 5,000 read keys: within VM budget\n");
  rf_store_close(&db);
}
