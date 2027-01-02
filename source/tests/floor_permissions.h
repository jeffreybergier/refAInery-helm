/* Transport/crash tests reuse one synthetic key across successive modes.
 * Never grant the three mutually exclusive permissions simultaneously. */
static int fixture_permission(RFStore *db,const char *key,const char *job,const char *agent,RFNocCompose kind)
{
  int steer=kind==RF_NOC_STEER;
  char *s=sqlite3_mprintf("INSERT OR REPLACE INTO floor_view VALUES(%Q,0,0,0,%d,%d);"
    "INSERT OR IGNORE INTO sessions(key,title,modified) VALUES(%Q,'Fixture',1);"
    "UPDATE sessions SET is_root=%d,m_request=%Q,m_run='test',m_status='running',m_agent=%Q WHERE key=%Q;"
    "DELETE FROM requests WHERE id=%Q; DELETE FROM floor_live WHERE id=%Q;"
    "INSERT INTO requests(id,status,run) SELECT %Q,'running','test' WHERE %d;"
    "INSERT INTO floor_live SELECT %Q,'test',1,1,strftime('%%s','now') WHERE %d;",
    key,kind==RF_NOC_REPLY,kind==RF_NOC_PROMPT,key,kind==RF_NOC_REPLY,kind==RF_NOC_PROMPT ? "" : job,agent,key,job,job,job,steer,job,steer);
  int ok=s && sqlite3_exec(db->db,s,NULL,NULL,NULL)==SQLITE_OK;
  sqlite3_free(s); return ok;
}
