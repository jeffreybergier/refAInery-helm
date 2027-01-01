/* A round-robin conversation, not a pre-merged stream. Each delegate owns
 * its own transcript, so opening All Agents exercises the production merge. */
enum { BENCH_GOALS=1024, BENCH_PI_SESSIONS=1024, BENCH_SECTIONS=40,
       BENCH_PARTICIPANTS=97, LARGE_ROUNDS=272, LARGE_PI_ROWS=2048,
       BENCH_MESSAGES=BENCH_PARTICIPANTS*LARGE_ROUNDS+1 };

static int bench_floor_large(RFStore *store)
{
  char *sql=sqlite3_mprintf(
    "BEGIN;"
    "UPDATE sessions SET m_parent='" BENCH_ROOT "' WHERE key='" BENCH_CHILD "';"
    "WITH RECURSIVE n(i) AS (VALUES(2) UNION ALL SELECT i+1 FROM n WHERE i<%d-1) "
    "INSERT INTO sessions(key,title,modified,m_request,m_kind,m_agent,m_parent,is_root,depth) "
    "SELECT printf('worker-%%03d',i),printf('Field survey worker %%03d',i),1704153500-i,"
    "'" BENCH_GOAL "','worker',printf('worker-%%03d',i),'" BENCH_ROOT "',0,1 FROM n;"
    "INSERT INTO noc_transcripts(id,cursor,older,tier) SELECT key,'fixture',0,2 FROM sessions "
    "WHERE m_request='" BENCH_GOAL "' AND is_root=0;"
    "WITH RECURSIVE n(i) AS (VALUES(0) UNION ALL SELECT i+1 FROM n WHERE i<%d-2),"
    "events(i,agent) AS (SELECT i,i%%%d FROM n) "
    "INSERT INTO entries(module,thread,id,time,author,body,card,occurred_ms) "
    "SELECT 2,CASE agent WHEN 0 THEN '" BENCH_ROOT "' WHEN 1 THEN '" BENCH_CHILD "' "
    "ELSE printf('worker-%%03d',agent) END,printf('bench-message-%%03d',i+1),1704067200+i,"
    "printf('Observer %%03d',agent),printf('**Station %%03d:** sample `B-%%04d` from *ridge %%02d*.',i+1,7*i,agent),"
    "'answer',1704067200000+1000*i FROM events;"
    "INSERT INTO entries(module,thread,id,time,author,body,card) VALUES"
    "(2,'" BENCH_ROOT "','" BENCH_MESSAGE "',1704153599,'Survey agent','','answer');"
    "WITH RECURSIVE n(i) AS (VALUES(1) UNION ALL SELECT i+1 FROM n WHERE i<%d) "
    "INSERT INTO entries(module,thread,id,time,author,body,card,occurred_ms) "
    "SELECT 2,'" BENCH_PI "',printf('pi-note-%%04d',i),1704067200+i,'Observer',"
    "printf('**Journal %%04d** — compare `sensor-%%04d` against the *evening* reading.',i,3*i),"
    "CASE WHEN i%%4=0 THEN 'prompt' ELSE 'answer' END,1704067200000+1000*i FROM n;"
    "INSERT INTO documents SELECT 2,thread,id,'',0,'rf-md-1','desc:2',1,'',"
    "length(CAST(body AS BLOB)),body,'[]','','' FROM entries WHERE module=2 AND "
    "(id LIKE 'bench-message-%%' OR thread='" BENCH_PI "');COMMIT;",
    BENCH_PARTICIPANTS,BENCH_MESSAGES,BENCH_PARTICIPANTS,LARGE_PI_ROWS);
  int ok=sql && sqlite3_exec(store->db,sql,NULL,NULL,NULL)==SQLITE_OK;
  sqlite3_free(sql);
  return ok;
}
