/* Committed FLOOR projections for HELMbench only. No worker or live profile. */
#define BENCH_GOAL "request-bench-rich"
#define BENCH_ROOT "bench-rich-root"
#define BENCH_CHILD "bench-rich-worker"
#define BENCH_PI "bench-pi-session"
#define BENCH_MESSAGE "bench-final-report"
#define BENCH_HEADING "Field report: basalt observatory"
#define BENCH_TAIL "End of synthetic field report 7Q4"
#ifdef RF_BENCH_LARGE
#include "bench_floor_large.h"
#else
#ifdef RF_BENCH_REPLAY
#include "bench_floor_replay.h"
#else
enum { BENCH_MESSAGES=160, BENCH_PARTICIPANTS=2 };
#endif
enum { BENCH_GOALS=384, BENCH_PI_SESSIONS=384, BENCH_SECTIONS=36 };
#endif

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
#ifndef RF_BENCH_LARGE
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
#endif
    "COMMIT;", BENCH_GOALS, BENCH_GOALS, BENCH_PI_SESSIONS, 160);
  int ok=sql && sqlite3_exec(store->db,sql,NULL,NULL,NULL)==SQLITE_OK;
  sqlite3_free(sql);
  if (!ok) return 0;
#ifdef RF_BENCH_LARGE
  if (!bench_floor_large(store)) return 0;
#elif defined(RF_BENCH_REPLAY)
  if (!bench_floor_replay(store)) return 0;
#endif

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
