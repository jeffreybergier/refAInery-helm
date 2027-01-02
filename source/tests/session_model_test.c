#include "session_model.h"

#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static void set_session(RFSession *s, const char *key, const char *title,
                        int64_t modified, const char *run, int root,
                        const char *kind, const char *status, int unread,
                        const char *cwd, const char *prompt)
{
  memset(s, 0, sizeof *s);
  (void)snprintf(s->key, sizeof s->key, "%s", key);
  (void)snprintf(s->title, sizeof s->title, "%s", title);
  s->modified = modified;
  (void)snprintf(s->m_run, sizeof s->m_run, "%s", run ? run : "");
  (void)snprintf(s->m_kind, sizeof s->m_kind, "%s", kind ? kind : "");
  (void)snprintf(s->m_status, sizeof s->m_status, "%s", status ? status : "");
  s->is_root = root;
  s->unread = unread;
  (void)snprintf(s->cwd, sizeof s->cwd, "%s", cwd ? cwd : "");
  (void)snprintf(s->prompt, sizeof s->prompt, "%s", prompt ? prompt : "");
}

static void set_request(RFRequest *r, const char *id, const char *status,
                        const char *received, const char *goal, int cancel)
{
  memset(r, 0, sizeof *r);
  (void)snprintf(r->id, sizeof r->id, "%s", id);
  (void)snprintf(r->status, sizeof r->status, "%s", status);
  (void)snprintf(r->received, sizeof r->received, "%s", received);
  (void)snprintf(r->goal, sizeof r->goal, "%s", goal);
  (void)snprintf(r->root, sizeof r->root, "agent-001");
  r->cancel = cancel;
}

static RFSession sessions[8];
static RFRequest requests[4];

static RFSessionQuery base_query(void)
{
  RFSessionQuery q = { .scope = RF_SCOPE_MANAGED, .sort = RF_SORT_NEWEST };
  return q;
}

static void sql(RFStore *store, const char *statement)
{
  assert(sqlite3_exec(store->db, statement, NULL, NULL, NULL) == SQLITE_OK);
}

/* Fingerprint public fields, not padding or unused string tails. The golden
 * value comes from the pre-catalog model at 7db5aff on this adversarial input. */
static uint64_t fingerprint(uint64_t hash, const char *s)
{
  do { hash = (hash ^ (unsigned char)*s) * UINT64_C(1099511628211); } while (*s++);
  return hash;
}

static uint64_t fingerprint_number(uint64_t hash, int64_t value)
{
  char text[32];
  snprintf(text, sizeof text, "%" PRId64, value);
  return fingerprint(hash, text);
}

static uint64_t fingerprint_model(uint64_t hash, const RFSessionModel *model)
{
  hash = fingerprint_number(hash, model->count);
  hash = fingerprint_number(hash, model->children_count);
  for (size_t i = 0; i < model->count; ++i) {
    const RFUnit *u = &model->units[i];
    const char *strings[] = {u->key, u->title, u->status, u->agent, u->preview, u->participant,
                            u->session_key, u->request_id, u->run_id};
    const int64_t numbers[] = {u->managed, u->unread, u->has_session, u->has_entries,
                               u->has_request, u->created_ms, u->updated};
    for (size_t j = 0; j < sizeof strings / sizeof *strings; ++j) hash = fingerprint(hash, strings[j]);
    for (size_t j = 0; j < sizeof numbers / sizeof *numbers; ++j) hash = fingerprint_number(hash, numbers[j]);
  }
  for (size_t i = 0; i < model->children_count; ++i) {
    const RFUnitChild *c = &model->children[i];
    hash = fingerprint_number(hash, c->unit);
    hash = fingerprint_number(hash, c->depth);
    hash = fingerprint(fingerprint(fingerprint(fingerprint(hash, c->key), c->title), c->participant), c->agent);
  }
  return hash;
}

static void catalog_parity(void)
{
  RFStore db;
  assert(rf_store_open(&db, ":memory:") == SQLITE_OK);
  sql(&db, "INSERT INTO requests(id,status,received,run,goal,root) VALUES"
    "('request-a','','2024-01-01T00:00:01.900Z','shared','Original goal','Survey'),"
    "('request-b','queued','','shared','Second goal','Root B'),"
    "('request-only','done','2024-01-01T00:00:01.900Z','','Only goal',''),"
    "('request-invalid!','running','','orphan','Ignored goal','');"
    "INSERT INTO sessions(key,title,modified,unread,m_request,m_run,m_kind,m_agent,m_status,is_root,depth) VALUES"
    "('root-z','Tied older root',100,1,'request-a','explicit','lead','loser','queued',1,0),"
    "('root-a','Winner via run',100,0,'','shared','lead','winner','running',1,0),"
    "('other-root','Other root',70,0,'request-b','shared','lead','','waiting',1,0),"
    "('request-b','Pi collides with goal',110,0,'','','','','',0,0),"
    "('worker-z','needle worker',120,2,'request-a','wrong','worker','Fern','',0,2),"
    "('worker-a','unread worker',120,0,'','shared','worker','Pine','',0,0),"
    "('pi','Pi title',40,0,'','','','','',0,0),"
    "('pi-child','Child of unmanaged key',60,1,'pi','','assist','Child','',0,0),"
    "('loose','Orphan run root',50,0,'','orphan','worker','','blocked',1,0),"
    "('no-parent','Discarded child',50,1,'missing','','worker','','',0,0),"
    "('standalone','',0,0,'','','','','',0,0),"
    "('old','Old',10,1,'','','','','',1,0),"
    "('mixed-root','Managed key collision',20,0,'','mixed','worker','M','waiting',1,0),"
    "('mixed','Pi wins collision',25,0,'','','','','',0,0);"
    "INSERT INTO sessions(key,title,modified) VALUES"
    "(printf('%0128d',0)||'A','long first',80),(printf('%0128d',0)||'B','long second',80);"
    "UPDATE sessions SET answer='line'||char(13,10)||'BREAK',goal='context',cwd='/needle' WHERE key='worker-z';"
    "UPDATE sessions SET prompt='Hidden prompt' WHERE key='worker-a';"
    "UPDATE sessions SET answer='Selected preview',j_root='Job agent',j_status='finished',"
    "j_received='2024-01-01T00:00:01.100Z',d_first='2024-01-01T00:00:00.100Z' WHERE key='request-b';"
    "UPDATE sessions SET j_status='job wins',j_received='invalid',d_first='2024-01-01T00:00:01.900Z' WHERE key='loose';"
    "UPDATE sessions SET modified=9223372036854775807 WHERE key='old';"
    "INSERT INTO entries(module,thread,id,time,author,body) VALUES"
    "(1,'pi','mess',0,'',''),(2,'pi-child','floor',0,'',''),(1,'standalone','mess',0,'','');");
  RFSession rows[24];
  RFRequest reqs[6];
  size_t ns, nr;
  assert(rf_store_sessions_all(&db, rows, 24, &ns) == SQLITE_OK && ns == 16);
  assert(rf_store_requests_all(&db, reqs, 6, &nr) == SQLITE_OK && nr == 4);
  RFSessionModel refresh = {0}, build = {0};
  uint64_t hash = UINT64_C(14695981039346656037);
  const char *searches[] = {NULL, "", "NEEDLE", "shared", "second", "hidden prompt", "context", "gone"};
  for (int scope = RF_SCOPE_MANAGED; scope <= RF_SCOPE_ALL; ++scope)
    for (int sort = RF_SORT_NEWEST; sort <= RF_SORT_OLDEST; ++sort)
      for (int unread = 0; unread <= 1; ++unread)
        for (size_t i = 0; i < sizeof searches / sizeof *searches; ++i) {
          RFSessionQuery q = {scope, sort, unread, searches[i]};
          assert(rf_session_refresh(&db, &q, &refresh) == SQLITE_OK);
          assert(rf_session_build(rows, ns, reqs, nr, &q, &build) == SQLITE_OK);
          assert(fingerprint_model(0, &refresh) == fingerprint_model(0, &build));
          hash = fingerprint_model(hash, &refresh);
        }
  /* Even the hidden-prompt search retains worker-z's unread bit on request-a. */
  assert(hash == UINT64_C(0x8ed82971389e1de3));
  rf_session_clear(&build);
  RFSessionQuery all = {.scope = RF_SCOPE_ALL};
  assert(rf_session_refresh(&db, &all, &refresh) == SQLITE_OK);
  /* Full-row callers need not supply modified order. Agent/run metadata
   * from a previously winning root survives a newer root with empty fields. */
  RFSession unordered[2] = {0};
  strcpy(unordered[0].key, "old-root");
  strcpy(unordered[0].m_request, "request-a");
  strcpy(unordered[0].m_agent, "old agent");
  strcpy(unordered[0].m_run, "old run");
  strcpy(unordered[1].key, "new-root");
  strcpy(unordered[1].m_request, "request-a");
  unordered[0].is_root = unordered[1].is_root = 1;
  unordered[1].modified = 2;
  assert(rf_session_build(unordered, 2, NULL, 0, &all, &build) == SQLITE_OK);
  assert(build.count == 1 && !strcmp(build.units[0].session_key, "new-root"));
  assert(!strcmp(build.units[0].agent, "old agent") && !strcmp(build.units[0].run_id, "old run"));
  memset(unordered[0].key, 'x', sizeof unordered[0].key);
  assert(rf_session_build(unordered, 2, NULL, 0, &all, &build) == SQLITE_CORRUPT);
  assert(build.count == 1);
  rf_session_clear(&build);
  uint64_t before = fingerprint_model(0, &refresh);
  sql(&db, "UPDATE sessions SET title=char(65,0,66) WHERE key='pi';");
  assert(rf_session_refresh(&db, &all, &refresh) == SQLITE_CORRUPT);
  assert(fingerprint_model(0, &refresh) == before);
  sql(&db, "UPDATE sessions SET title=printf('%0513d',0) WHERE key='pi';");
  assert(rf_session_refresh(&db, &all, &refresh) == SQLITE_CORRUPT);
  sql(&db, "UPDATE sessions SET title='Pi title' WHERE key='pi';"
           "UPDATE requests SET goal=printf('%0513d',0) WHERE id='request-only';");
  assert(rf_session_refresh(&db, &all, &refresh) == SQLITE_CORRUPT);
  sql(&db, "UPDATE requests SET goal='Only goal' WHERE id='request-only';"
           "UPDATE sessions SET cwd=char(65,0,66) WHERE key='pi';");
  assert(rf_session_refresh(&db, &all, &refresh) == SQLITE_OK);
  all.search = "foo";
  assert(rf_session_refresh(&db, &all, &refresh) == SQLITE_CORRUPT);
  all.search = NULL;
  sql(&db, "ALTER TABLE requests RENAME TO hidden_requests;");
  assert(rf_session_refresh(&db, &all, &refresh) == SQLITE_ERROR);
  assert(fingerprint_model(0, &refresh) == before);
  rf_session_clear(&refresh);
  rf_store_close(&db);
}

typedef struct { RFStore *writer; int committed; } SnapshotWrite;

static int write_after_count(unsigned event, void *data, void *stmt, void *value)
{
  (void)event;
  (void)value;
  SnapshotWrite *write = data;
  const char *statement = sqlite3_sql(stmt);
  if (!write->committed && statement && strstr(statement, "count(*) FROM sessions")) {
    sql(write->writer, "BEGIN;"
        "UPDATE sessions SET title='New session' WHERE key='root';"
        "UPDATE requests SET status='done' WHERE id='request-a'; COMMIT;");
    write->committed = 1;
  }
  return 0;
}

static void catalog_snapshot(void)
{
  char path[] = "build/catalog-snapshot-XXXXXX";
  int fd = mkstemp(path);
  assert(fd >= 0 && close(fd) == 0);
  RFStore db, writer;
  assert(rf_store_open(&db, path) == SQLITE_OK && rf_store_open(&writer, path) == SQLITE_OK);
  sql(&db, "INSERT INTO sessions(key,title,modified,m_request,is_root) VALUES('root','Old session',1,'request-a',1);"
           "INSERT INTO requests(id,status) VALUES('request-a','running');");
  SnapshotWrite write = {&writer, 0};
  assert(!sqlite3_trace_v2(db.db, SQLITE_TRACE_ROW, write_after_count, &write));
  RFSessionModel model = {0};
  RFSessionQuery q = base_query();
  assert(rf_session_refresh(&db, &q, &model) == SQLITE_OK && write.committed && model.count == 1);
  assert(!strcmp(model.units[0].title, "Old session") && !strcmp(model.units[0].status, "running"));
  assert(rf_session_refresh(&db, &q, &model) == SQLITE_OK && model.count == 1);
  assert(!strcmp(model.units[0].title, "New session") && !strcmp(model.units[0].status, "done"));
  rf_session_clear(&model);
  rf_store_close(&writer);
  rf_store_close(&db);
  assert(!unlink(path));
}

/* List-relevant subset of e57ca4e:source/tests/bench_floor.h, scaled up by
 * extending the two numbered series, with the same rich root/child/Pi trio. */
static void seed_catalog(RFStore *db, int goals)
{
  char *statement = sqlite3_mprintf(
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d-1) "
    "INSERT INTO requests(id,status,received,run,goal,root,priority) "
    "SELECT printf('request-bench-%%04d',i),'completed','2024-01-01T00:00:00Z',"
    "printf('bench-run-%%04d',i),printf('Synthetic goal %%04d: Review field samples',i),'survey','normal' FROM n;"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d-1) "
    "INSERT INTO sessions(key,title,modified,unread,prompt,m_request,is_root) "
    "SELECT printf('bench-root-%%04d',i),printf('Goal session %%04d',i),1704067200+i,i%%3=0,"
    "'Compare sample notes and notify the synthetic team.',printf('request-bench-%%04d',i),1 FROM n;"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d-1) "
    "INSERT INTO sessions(key,title,modified,unread,answer) "
    "SELECT printf('bench-pi-%%04d',i),printf('Synthetic Pi session %%04d',i),1704067200+i,i%%2,"
    "'Bench notes: checked station logs.' FROM n;"
    "INSERT INTO requests(id,status,received,run,goal,root,priority) VALUES"
    "('request-bench-rich','completed','2024-01-02T00:00:00Z','bench-rich-run',"
    "'Basalt observatory field survey','survey','normal');"
    "INSERT INTO sessions(key,title,modified,m_request,m_kind,m_agent,is_root,depth) VALUES"
    "('bench-rich-root','Basalt observatory field survey',1704153600,'request-bench-rich','lead','survey',1,0),"
    "('bench-rich-worker','Sample review worker',1704153500,'request-bench-rich','worker','review',0,1),"
    "('bench-pi-session','Synthetic Pi field journal',1704153600,'','','',0,0);"
    "INSERT INTO entries(module,thread,id,time,author,body) VALUES"
    "(2,'bench-rich-root','bench-final-report',0,'',''),(2,'bench-pi-session','bench-pi-note',0,'','');",
    goals, goals, goals);
  assert(statement);
  sql(db, statement);
  sqlite3_free(statement);
}

typedef struct { int steps, sorts, unused, request_payload; } CatalogCost;

static int catalog_trace(unsigned event, void *data, void *stmt, void *value)
{
  (void)event;
  (void)value;
  CatalogCost *cost = data;
  cost->steps += sqlite3_stmt_status(stmt, SQLITE_STMTSTATUS_VM_STEP, 0);
  cost->sorts += sqlite3_stmt_status(stmt, SQLITE_STMTSTATUS_SORT, 0);
  return 0;
}

static int catalog_reads(void *data, int code, const char *table, const char *col,
                         const char *db, const char *trigger)
{
  (void)db;
  (void)trigger;
  CatalogCost *cost = data;
  if (code != SQLITE_READ || !col || !table) return SQLITE_OK;
  if (!strcmp(table, "sessions") && (!strcmp(col, "j_priority") || !strcmp(col, "j_cancel") ||
      !strcmp(col, "d_last") || !strcmp(col, "m_parent") || !strcmp(col, "cwd") || !strcmp(col, "goal")))
    ++cost->unused;
  if (!strcmp(table, "requests")) {
    if (!strcmp(col, "priority")) ++cost->unused;
    if (*col && strcmp(col, "id") && strcmp(col, "run")) ++cost->request_payload;
  }
  return SQLITE_OK;
}

static void catalog_cost(int goals, int profile)
{
  RFStore db;
  assert(rf_store_open(&db, ":memory:") == SQLITE_OK);
  seed_catalog(&db, goals);
  RFSessionModel model = {0};
  for (int scope = RF_SCOPE_MANAGED; scope <= RF_SCOPE_PI; ++scope) {
    CatalogCost cost = {0};
    assert(!sqlite3_trace_v2(db.db, SQLITE_TRACE_PROFILE, catalog_trace, &cost));
    assert(!sqlite3_set_authorizer(db.db, catalog_reads, &cost));
    RFSessionQuery q = {scope, RF_SORT_NEWEST, 0, NULL};
    assert(rf_session_refresh(&db, &q, &model) == SQLITE_OK && model.count == (size_t)goals);
    assert(model.children_count == (size_t)(scope == RF_SCOPE_MANAGED));
    assert(!sqlite3_trace_v2(db.db, 0, NULL, NULL));
    assert(!sqlite3_set_authorizer(db.db, NULL, NULL));
    if (profile) printf("%d %s: %d VM steps, %d SQL sorts, %d unused column reads, %d request payload reads\n", goals,
                        scope == RF_SCOPE_MANAGED ? "Goals" : "Pi", cost.steps, cost.sorts, cost.unused,
                        cost.request_payload);
    else {
      assert(cost.unused == 0 && cost.sorts == 0);
      assert(scope != RF_SCOPE_PI || !cost.request_payload);
      /* About 86 VM steps per pair at baseline; allow planner headroom. */
      assert(cost.steps < (scope == RF_SCOPE_PI ? 70 : 75) * goals + 150);
    }
  }
  if (profile) {
    size_t ns, nr, max = 2 * (size_t)goals + 1;
    RFSession *rows = malloc(max * sizeof *rows);
    RFRequest *reqs = malloc((size_t)goals * sizeof *reqs);
    assert(rows && reqs);
    assert(rf_store_sessions_all(&db, rows, max, &ns) == SQLITE_OK && ns == max);
    assert(rf_store_requests_all(&db, reqs, goals, &nr) == SQLITE_OK && nr == (size_t)goals);
    const int iterations = goals < 1000 ? 180 : 30;
    for (int pass = 0; pass < 3; ++pass) {
      double elapsed[2][2] = {{0}};
      for (int build = 0; build < 2; ++build)
        for (int i = 0; i < iterations; ++i)
          for (int scope = RF_SCOPE_MANAGED; scope <= RF_SCOPE_PI; ++scope) {
            RFSessionQuery q = {scope, RF_SORT_NEWEST, 0, NULL};
            struct timespec start, end;
            assert(!clock_gettime(CLOCK_MONOTONIC, &start));
            int rc = build ? rf_session_build(rows, ns, reqs, nr, &q, &model)
                           : rf_session_refresh(&db, &q, &model);
            assert(!clock_gettime(CLOCK_MONOTONIC, &end));
            assert(rc == SQLITE_OK && model.count == (size_t)goals);
            elapsed[build][scope] += (end.tv_sec-start.tv_sec)*1000.0 + (end.tv_nsec-start.tv_nsec)/1e6;
          }
      printf("%d goals / %zu sessions pass %d mean ms (Goals, Pi): refresh %.3f %.3f; build %.3f %.3f\n",
             goals, ns, pass+1, elapsed[0][0]/iterations, elapsed[0][1]/iterations,
             elapsed[1][0]/iterations, elapsed[1][1]/iterations);
    }
    free(rows);
    free(reqs);
  }
  rf_session_clear(&model);
  rf_store_close(&db);
}

static void progress_visibility(void)
{
  static const struct { const char *status; int active; } cases[] = {
    {"queued",1}, {"starting",1}, {"running",1}, {"waiting",1}, {"cancelling",1},
    {"blocked",0}, {"interrupted",0}, {"cancelled",0}, {"completed",0}, {"failed",0}
  };
  RFSession rows[4];
  RFSessionModel model={0};
  set_session(&rows[0],"root","Primary goal",10,"run-a",1,"planner","running",0,NULL,NULL);
  set_session(&rows[1],"first","First child",11,"run-a",0,"worker","completed",0,NULL,NULL);
  set_session(&rows[2],"last","Last child",12,"run-a",0,"worker","completed",0,NULL,NULL);
  set_session(&rows[3],"pi","Standalone",13,NULL,1,NULL,NULL,1,NULL,NULL);
  for (size_t i=0;i<sizeof cases/sizeof cases[0];++i) {
    strcpy(rows[0].j_status,cases[i].status); /* Job status supersedes the agent state. */
    for (int unread=0;unread<=1;++unread) {
      rows[0].unread=unread;
      int visible=cases[i].active || unread;
      RFSessionQuery q={.scope=RF_SCOPE_MENU};
      assert(!rf_session_build(rows,4,NULL,0,&q,&model));
      assert(model.badges[RF_SCOPE_PROGRESS]==visible && model.badges[RF_SCOPE_PI]==1);
      q.scope=RF_SCOPE_MANAGED;
      assert(!rf_session_build(rows,4,NULL,0,&q,&model) && model.count==1);
      assert(!strcmp(model.units[0].read_key,"root") && model.units[0].unread==unread);
      q.scope=RF_SCOPE_PI;
      assert(!rf_session_build(rows,4,NULL,0,&q,&model) && model.count==1 && !*model.units[0].read_key);
      q.scope=RF_SCOPE_PROGRESS;
      assert(!rf_session_build(rows,4,NULL,0,&q,&model));
      assert(model.count==(size_t)visible && (!visible || model.units[0].managed));
      q.unread=1;
      assert(!rf_session_build(rows,4,NULL,0,&q,&model) && model.count==(size_t)unread);
    }
  }
  /* A late unread child admits the group, including earlier read siblings.
   * Search must not discard the unread evidence when only the root matches. */
  rows[0].unread=0;
  rows[2].unread=1;
  RFSessionQuery q={.scope=RF_SCOPE_PROGRESS};
  assert(!rf_session_build(rows,4,NULL,0,&q,&model));
  assert(model.count==1 && model.units[0].unread && model.children_count==2);
  q.search="Primary";
  assert(!rf_session_build(rows,4,NULL,0,&q,&model) && model.count==1 && model.units[0].unread);
  q.scope=RF_SCOPE_MANAGED;
  assert(!rf_session_build(rows,4,NULL,0,&q,&model) && model.count==1 && model.units[0].unread);
  rows[1].unread=1;
  q=(RFSessionQuery){.scope=RF_SCOPE_MENU};
  assert(!rf_session_build(rows,4,NULL,0,&q,&model) && model.badges[RF_SCOPE_PROGRESS]==1);
  rows[1].unread=rows[2].unread=0;
  assert(!rf_session_build(rows,4,NULL,0,&q,&model) && !model.badges[RF_SCOPE_PROGRESS]);
  rows[2].unread=1;
  assert(!rf_session_build(rows,4,NULL,0,&q,&model) && model.badges[RF_SCOPE_PROGRESS]==1);
  rf_session_clear(&model);
}

int main(int argc, char **argv)
{
  if (argc == 2 && !strcmp(argv[1], "--profile-catalog")) {
    catalog_cost(384, 1);
    catalog_cost(3072, 1);
    return 0;
  }
  progress_visibility();
  catalog_parity();
  catalog_snapshot();
  catalog_cost(384, 0);
  catalog_cost(3072, 0);
  set_session(&sessions[0], "k1", "Kiln rebuild", 100, "request-a", 1,
              "managed", "running", 1, "/var/kiln", NULL);
  set_session(&sessions[1], "k2", "Child check", 90, "request-a", 0,
              "managed", "queued", 0, NULL, NULL);
  set_session(&sessions[2], "k3", "Other work", 95, "request-a", 0,
              "managed", "queued", 1, NULL, NULL);
  set_session(&sessions[3], "k4", "Ad-hoc prompt", 80, NULL, 1, NULL, NULL,
              0, NULL, "hello");
  set_request(&requests[0], "request-a", "running",
              "2026-12-20T00:00:00Z", "Rebuild the kiln", 0);

  RFSessionModel model = {0};
  RFSessionQuery q = {.scope=RF_SCOPE_MENU};
  sessions[3].unread=1;
  assert(rf_session_build(sessions,4,requests,1,&q,&model)==SQLITE_OK);
  assert(!model.units && !model.children && model.badges[RF_SCOPE_MANAGED]==1 &&
         model.badges[RF_SCOPE_PI]==1 && model.badges[RF_SCOPE_PROGRESS]==1 && !model.badges[RF_SCOPE_ALL]);
  sessions[3].unread=0;
  q.scope=RF_SCOPE_PROGRESS;
  assert(rf_session_build(sessions,4,requests,1,&q,&model)==SQLITE_OK);
  assert(model.count==1 && model.children_count==2 && model.units[0].managed);
  strcpy(requests[0].status,"completed");
  assert(rf_session_build(sessions,4,requests,1,&q,&model)==SQLITE_OK && model.count==1);
  assert(rf_session_build(NULL,0,requests,1,&q,&model)==SQLITE_OK && !model.count);
  strcpy(requests[0].status,"queued");
  assert(rf_session_build(NULL,0,requests,1,&q,&model)==SQLITE_OK && model.count==1);
  assert(model.units[0].can_cancel);
  requests[0].cancel=1;
  assert(!rf_session_build(NULL,0,requests,1,&q,&model) && !model.units[0].can_cancel);
  assert(!strcmp(model.units[0].status,"cancelling"));
  requests[0].cancel=0;
  /* The root can arrive after an unread subagent. Keep a receipt target
   * without treating a child as a navigable root or command authority. */
  assert(!rf_session_build(sessions+1,2,requests,1,&q,&model) && model.count==1);
  assert(!model.units[0].has_session && model.units[0].unread && !strcmp(model.units[0].read_key,"k3"));
  strcpy(requests[0].status,"running");
  q=base_query();
  assert(rf_session_build(sessions, 4, requests, 1, &q, &model) == SQLITE_OK);
  assert(model.count == 1);
  assert(!strcmp(model.units[0].key, "request-a"));
  assert(!strcmp(model.units[0].title, "Rebuild the kiln"));
  assert(!strcmp(model.units[0].status, "running"));
  assert(model.units[0].managed && model.units[0].unread);
  assert(model.units[0].has_session && model.units[0].has_request);

  /* The Agents picker reads contiguous children, never extra inbox rows. */
  assert(model.children_count == 2);
  assert(model.children[0].unit == 0 && model.children[1].unit == 0);
  assert(!strcmp(model.children[0].key, "k2") && !strcmp(model.children[1].key, "k3"));
  assert(!strcmp(model.children[1].title, sessions[2].title));
  /* The caller may release both input arrays immediately after building. */
  char first = sessions[2].title[0];
  sessions[2].title[0] = requests[0].goal[0] = '\0';
  assert(model.children[1].title[0] == first && !strcmp(model.units[0].title, "Rebuild the kiln"));
  sessions[2].title[0] = first;
  requests[0].goal[0] = 'R';

  RFSession reversed[] = { sessions[2], sessions[0] };
  reversed[1].unread = 0;
  q.unread = 1;
  assert(rf_session_build(reversed, 2, NULL, 0, &q, &model) == SQLITE_OK);
  assert(model.count == 1 && model.children_count == 1);
  q.unread = 0;
  assert(rf_session_build(reversed, 2, NULL, 0, &q, &model) == SQLITE_OK);
  assert(model.count == 1 && model.children_count == 1 && !strcmp(model.children[0].key, "k3"));
  /* Scope pi drops managed units and shows the ad-hoc session. */
  q.scope = RF_SCOPE_PI;
  assert(rf_session_build(sessions, 4, requests, 1, &q, &model) == SQLITE_OK);
  assert(model.count == 1 && !strcmp(model.units[0].key, "k4"));
  assert(!strcmp(model.units[0].title, "Ad-hoc prompt"));

  /* Search matches child titles and the goal. */
  q = base_query();
  q.search = "other";
  assert(rf_session_build(sessions, 4, requests, 1, &q, &model) == SQLITE_OK);
  assert(model.count == 1);
  q.search = "kiln";
  assert(rf_session_build(sessions, 4, requests, 1, &q, &model) == SQLITE_OK);
  assert(model.count == 1);
  q.search = "zzz";
  assert(rf_session_build(sessions, 4, requests, 1, &q, &model) == SQLITE_OK);
  assert(model.count == 0);

  /* Unread filter keeps only the unit with unread sessions. */
  set_session(&sessions[4], "k5", "Settled run", 110, "request-b", 1,
              "managed", "settled", 0, NULL, NULL);
  set_request(&requests[1], "request-b", "settled",
              "2026-12-21T00:00:00Z", "Settled job", 0);
  q = base_query();
  q.unread = 1;
  assert(rf_session_build(sessions, 5, requests, 2, &q, &model) == SQLITE_OK);
  assert(model.count == 1 && !strcmp(model.units[0].key, "request-a"));
  assert(!strcmp(model.units[0].session_key, "k1"));

  /* Later edits must not move an older goal ahead of a newer one. */
  sessions[0].modified = 999;
  q = base_query();
  assert(rf_session_build(sessions, 5, requests, 2, &q, &model) == SQLITE_OK);
  assert(model.count == 2 && !strcmp(model.units[0].key, "request-b"));
  q.sort = RF_SORT_OLDEST;
  assert(rf_session_build(sessions, 5, requests, 2, &q, &model) == SQLITE_OK);
  assert(!strcmp(model.units[0].key, "request-a"));

  /* First activity orders Pi sessions, even within a second. Sessions with
   * neither first activity nor modification time stay last. */
  RFSession pi[3] = {sessions[3], sessions[3], sessions[3]};
  pi[0].modified = 0;
  strcpy(pi[0].key, "a");
  strcpy(pi[1].key, "b");
  strcpy(pi[2].key, "c");
  strcpy(pi[1].d_first, "2026-12-20T00:00:00.900Z");
  strcpy(pi[2].d_first, "2026-12-20T00:00:00.100Z");
  q.scope = RF_SCOPE_PI;
  assert(rf_session_build(pi, 3, NULL, 0, &q, &model) == SQLITE_OK);
  assert(model.count == 3 && !strcmp(model.units[0].key, "c") && !strcmp(model.units[2].key, "a"));
  q = base_query();
  q.scope = RF_SCOPE_PI;
  assert(rf_session_build(pi, 3, NULL, 0, &q, &model) == SQLITE_OK);
  assert(model.count == 3 && !strcmp(model.units[0].key, "b") && !strcmp(model.units[2].key, "a"));

  /* Standalone Pi projections often have only modified seconds. Neither
   * direction should degrade to key order when all digests are absent. */
  pi[1].d_first[0] = pi[2].d_first[0] = 0;
  pi[0].modified = 200;
  pi[1].modified = 300;
  pi[2].modified = 100;
  assert(rf_session_build(pi, 3, NULL, 0, &q, &model) == SQLITE_OK);
  assert(model.count == 3 && !strcmp(model.units[0].key, "b") && !strcmp(model.units[2].key, "c"));
  q.sort = RF_SORT_OLDEST;
  assert(rf_session_build(pi, 3, NULL, 0, &q, &model) == SQLITE_OK);
  assert(model.count == 3 && !strcmp(model.units[0].key, "c") && !strcmp(model.units[2].key, "b"));

  /* Collection membership must not change existing command gates. */
  strcpy(requests[0].status,"blocked");
  assert(rf_session_cancellable(&requests[0]) && rf_session_wrapup(&requests[0]));
  strcpy(requests[0].status,"running");
  assert(rf_session_cancellable(&requests[0]));
  requests[0].cancel = 1;
  assert(!rf_session_cancellable(&requests[0]) && !rf_session_wrapup(&requests[0]));
  requests[0].cancel = 0;
  (void)snprintf(requests[0].status, sizeof requests[0].status, "cancelling");
  assert(!rf_session_cancellable(&requests[0]) && !rf_session_wrapup(&requests[0]));
  (void)snprintf(requests[0].status, sizeof requests[0].status, "running");
  assert(rf_session_wrapup(&requests[0]) && rf_session_cancellable(&requests[0]));

  /* Sort stress: a full page must sort completely and lose no unit. */
  {
    static RFSession many[320];
    RFSessionModel big = {0};
    char key[64], title[32];
    for (int i = 0; i < 320; ++i) {
      (void)snprintf(key, sizeof key, "k%02d", i);
      (void)snprintf(title, sizeof title, "t%02d", i);
      set_session(&many[i], key, title, 5000 - i, "", 1, "", "", 0, "", "");
      snprintf(many[i].d_first, sizeof many[i].d_first, "2026-12-20T00:00:00.%03dZ", i);
    }
    RFSessionQuery q2 = { .scope = RF_SCOPE_PI, .sort = RF_SORT_NEWEST };
    assert(rf_session_build(many, 320, requests, 0, &q2, &big) == SQLITE_OK);
    assert(big.count == 320);
    for (int i = 1; i < 320; ++i) {
      assert(big.units[i].created_ms < big.units[i - 1].created_ms);
      for (int j = 0; j < i; ++j)
        assert(strcmp(big.units[i].key, big.units[j].key));
    }
    rf_session_clear(&big);
  }

  /* Exercise the same SQLite snapshot and reverse sort used on refresh. */
  RFStore db;
  assert(rf_store_open(&db, ":memory:") == SQLITE_OK && rf_store_begin(&db) == SQLITE_OK);
  for (int i = 0; i < 6000; ++i) {
    RFSession s;
    char key[32];
    snprintf(key, sizeof key, "session-%05d", i);
    set_session(&s, key, "large", 6000 - i, "", 1, "", "", 0, "", "");
    snprintf(s.d_first, sizeof s.d_first, "2026-12-20T00:00:%02d.%03dZ", i / 1000, i % 1000);
    assert(rf_store_session(&db, &s) == SQLITE_OK);
  }
  assert(rf_store_commit(&db) == SQLITE_OK);
  clock_t start = clock();
  RFSessionQuery all = {.scope = RF_SCOPE_PI, .sort = RF_SORT_OLDEST};
  assert(rf_session_refresh(&db, &all, &model) == SQLITE_OK && model.count == 6000);
  printf("6000-session refresh: %.1f ms CPU\n", (clock() - start) * 1000.0 / CLOCKS_PER_SEC);
  for (size_t i = 0; i < model.count; ++i)
    assert(model.units[i].created_ms == model.units[0].created_ms + (int64_t)i);
  rf_store_close(&db);
  rf_session_clear(&model);
  puts("session-model: grouping, scope, search, unread, sort and gates passed");
  return 0;
}