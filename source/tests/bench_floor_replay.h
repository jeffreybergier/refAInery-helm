/* Matched renderer control: pre-merge the event stream for both builds.
 * This measures layout and scrolling, NOT synchronization or group SQL. */
enum { BENCH_MESSAGES=24933, BENCH_PARTICIPANTS=89 };
static int bench_floor_replay(RFStore *store)
{
  static const struct { int ms, agent, tier, kind, size, failed; } events[]={
#include "../../build/floor-replay.inc"
  };
  static const char *const kinds[]={"goal","spawn","report","answer","steering","call","result","usage","activity","thinking"};
  _Static_assert(SDL_arraysize(events)==BENCH_MESSAGES,"incomplete replay");
  sqlite3 *db=store->db;
  sqlite3_stmt *q=NULL;
  int ok=sqlite3_exec(db,"BEGIN; DELETE FROM documents WHERE owner='" BENCH_ROOT "';"
    "DELETE FROM entries WHERE thread='" BENCH_ROOT "' AND id!='" BENCH_MESSAGE "';"
    "WITH RECURSIVE n(i) AS (VALUES(3) UNION ALL SELECT i+1 FROM n WHERE i<89) "
    "INSERT OR REPLACE INTO sessions(key,title,modified,m_request,m_kind,m_agent,is_root,depth) "
    "SELECT printf('bench-agent-%03d',i),printf('Survey area %03d',i),1704153500-i,'" BENCH_GOAL "','worker',printf('agent-%03d',i),0,1 FROM n;",
    NULL,NULL,NULL)==SQLITE_OK && sqlite3_prepare_v2(db,
    "INSERT OR REPLACE INTO entries(module,thread,id,time,author,body,card,occurred_ms,failed) "
    "VALUES(2,'" BENCH_ROOT "',printf('bench-message-%03d',?1),?1,printf('Agent %03d',?2),"
    "printf('Station %03d: %s %d ',?1,?3,?4)||substr(replace(hex(zeroblob(?5)),'000000','sample '),1,?5),?3,1704067200000+?6,?7)",
    -1,&q,NULL)==SQLITE_OK;
  for (int i=0;ok && i<BENCH_MESSAGES-1;i++) {
    int bytes=events[i].tier<3 ? events[i].size : 18;
    ok=sqlite3_bind_int(q,1,i+1)==SQLITE_OK && sqlite3_bind_int(q,2,events[i].agent)==SQLITE_OK &&
      sqlite3_bind_text(q,3,kinds[events[i].kind],-1,SQLITE_STATIC)==SQLITE_OK &&
      sqlite3_bind_int(q,4,events[i].size)==SQLITE_OK && sqlite3_bind_int(q,5,bytes)==SQLITE_OK &&
      sqlite3_bind_int(q,6,events[i].ms)==SQLITE_OK && sqlite3_bind_int(q,7,events[i].failed)==SQLITE_OK &&
      sqlite3_step(q)==SQLITE_DONE && sqlite3_reset(q)==SQLITE_OK;
  }
  sqlite3_finalize(q);
  /* The synthetic Station text is an indicator, never legacy thinking. */
  if (ok) ok=sqlite3_exec(db,"UPDATE entries SET source_part=card||':0' WHERE module=2 AND thread='" BENCH_ROOT "';"
    "INSERT INTO documents SELECT 2,thread,id,'',0,'rf-md-1','desc:2',1,'',"
    "length(body),body,'[]','','' FROM entries WHERE thread='" BENCH_ROOT "' AND id LIKE 'bench-message-%';COMMIT;",
    NULL,NULL,NULL)==SQLITE_OK;
  if (!ok) sqlite3_exec(db,"ROLLBACK",NULL,NULL,NULL);
  return ok;
}
