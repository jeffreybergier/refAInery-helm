#include "store.h"
#include "session_catalog.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define BIND_TEXT(stmt, index, text) \
  sqlite3_bind_text((stmt), (index), (text), -1, SQLITE_STATIC)

/* The button and the inbox use the same latest event, not the scroll anchor.
 * Legacy seen_event was automatic and is not proof of an explicit receipt. */
#define NEEDS_RECEIPT "((threads.unread=1 OR (threads.unread=-1 AND NOT e.from_me)) " \
  "AND e.id<>threads.receipt_event AND e.id<>threads.synced_event)"
#define MESSAGE_SERVICES "provider IN ('imessage','sms')"
#define THREAD_UNREAD "coalesce((SELECT " NEEDS_RECEIPT \
  " FROM entries e WHERE e.module=threads.module AND e.thread=threads.id " \
  "ORDER BY e.time DESC,e.id DESC LIMIT 1),unread=1)"
#define THREAD_COLUMNS \
  "SELECT time,id,title,provider,kind," THREAD_UNREAD ",coalesce((" \
  "SELECT CASE WHEN m.redacted THEN '[Message redacted]' " \
  "WHEN e.body='' THEN coalesce(m.media_kind,'') ELSE " \
  "substr(CASE WHEN e.from_me THEN 'You: ' ELSE '' END || e.body,1,120) END " \
  "FROM entries e LEFT JOIN entry_meta m ON m.module=e.module AND m.thread=e.thread AND m.id=e.id " \
  "WHERE e.module=threads.module AND e.thread=threads.id ORDER BY e.time DESC,e.id DESC LIMIT 1" \
  "),''),coalesce((SELECT max(o.state) FROM outbox o WHERE o.module=threads.module " \
  "AND o.thread=threads.id AND o.state<>3 AND o.created>=strftime('%s','now')-86400),3) " \
  "FROM threads WHERE module=?1"
#define ENTRY_COLUMNS \
  "SELECT e.time,e.id,e.author,e.body,m.edited,m.redacted,m.thread_root,"
#define ENTRY_FIELDS \
  "m.media_kind,m.media_name,m.media_available,m.parts,m.reply_to,e.from_me," \
  "e.card,e.context,e.occurred_ms,e.failed"
#define ENTRY_COLUMNS2 ENTRY_FIELDS " FROM entries e"
#define ENTRY_META \
  " LEFT JOIN entry_meta m ON m.module=e.module AND m.thread=e.thread AND m.id=e.id"
#define ENTRY_SCOPE " WHERE e.module=?1 AND e.thread=?2"
/* Same owner, profile and slot as the MESS document lookup. The unique key
 * keeps one row per message; NULL state means there is no document. */
#define MESS_DOC_COLUMNS ",d.state,substr(d.markdown,1,3072)"
#define MESS_DOC_JOIN " LEFT JOIN documents d ON d.module=1 AND d.owner=e.thread AND d.id=e.id" \
  " AND d.box='' AND d.slot=-1 AND d.profile='rf-md-1'"
#define MESS_ORDER " ORDER BY e.time DESC,e.id DESC"

#include "photo_store.h"
#include "photo_format.h"

static const char *const schema =
  "BEGIN;"
  "CREATE TABLE IF NOT EXISTS threads("
  "module INTEGER NOT NULL,id TEXT NOT NULL,time INTEGER NOT NULL,"
  "title TEXT NOT NULL,PRIMARY KEY(module,id));"
  "CREATE INDEX IF NOT EXISTS threads_page ON threads(module,time DESC,id DESC);"
  "CREATE TABLE IF NOT EXISTS entries("
  "module INTEGER NOT NULL,thread TEXT NOT NULL,id TEXT NOT NULL,"
  "time INTEGER NOT NULL,author TEXT NOT NULL,body TEXT NOT NULL,"
  "PRIMARY KEY(module,thread,id));"
  "CREATE INDEX IF NOT EXISTS entries_page "
  "ON entries(module,thread,time DESC,id DESC);"
  "CREATE INDEX IF NOT EXISTS floor_newest ON entries(thread,time ASC,id DESC) WHERE module=2;"
  "CREATE TABLE IF NOT EXISTS cursors("
  "module INTEGER PRIMARY KEY,cursor TEXT NOT NULL);"
  "CREATE TABLE IF NOT EXISTS outbox("
  "operation TEXT PRIMARY KEY,module INTEGER NOT NULL,thread TEXT NOT NULL,"
  "body TEXT NOT NULL,created INTEGER NOT NULL,state INTEGER NOT NULL);"
  "CREATE INDEX IF NOT EXISTS outbox_page "
  "ON outbox(module,thread,created DESC,operation DESC);"
  "CREATE INDEX IF NOT EXISTS outbox_active ON outbox(state) WHERE state<>3;"
  "CREATE TABLE IF NOT EXISTS entry_meta("
  "module INTEGER NOT NULL,thread TEXT NOT NULL,id TEXT NOT NULL,"
  "edited INTEGER NOT NULL DEFAULT 0,redacted INTEGER NOT NULL DEFAULT 0,"
  "thread_root TEXT NOT NULL DEFAULT '',media_kind TEXT NOT NULL DEFAULT '',"
  "media_name TEXT NOT NULL DEFAULT '',media_available INTEGER NOT NULL DEFAULT 0,"
  "parts TEXT NOT NULL DEFAULT '',reply_to TEXT NOT NULL DEFAULT '',"
  "PRIMARY KEY(module,thread,id));"
  "CREATE TABLE IF NOT EXISTS sessions("
  "key TEXT PRIMARY KEY,title TEXT NOT NULL,modified INTEGER NOT NULL,"
  "unread INTEGER NOT NULL DEFAULT 0,cwd TEXT NOT NULL DEFAULT '',"
  "goal TEXT NOT NULL DEFAULT '',prompt TEXT NOT NULL DEFAULT '',"
  "answer TEXT NOT NULL DEFAULT '',m_status TEXT NOT NULL DEFAULT '',"
  "m_kind TEXT NOT NULL DEFAULT '',m_agent TEXT NOT NULL DEFAULT '',"
  "m_run TEXT NOT NULL DEFAULT '',m_request TEXT NOT NULL DEFAULT '',"
  "is_root INTEGER NOT NULL DEFAULT 0,depth INTEGER NOT NULL DEFAULT 0,"
  "j_status TEXT NOT NULL DEFAULT '',j_root TEXT NOT NULL DEFAULT '',"
  "j_priority TEXT NOT NULL DEFAULT '',j_cancel INTEGER NOT NULL DEFAULT 0,"
  "j_received TEXT NOT NULL DEFAULT '',d_first TEXT NOT NULL DEFAULT '',"
  "d_last TEXT NOT NULL DEFAULT '');"
  "CREATE INDEX IF NOT EXISTS sessions_mod ON sessions(modified DESC,key);"
  "CREATE INDEX IF NOT EXISTS sessions_group ON sessions(m_request,m_run,is_root);"
  "CREATE TABLE IF NOT EXISTS requests("
  "id TEXT PRIMARY KEY,status TEXT NOT NULL DEFAULT '',"
  "j_cancel INTEGER NOT NULL DEFAULT 0,received TEXT NOT NULL DEFAULT '',"
  "run TEXT NOT NULL DEFAULT '',goal TEXT NOT NULL DEFAULT '',"
  "root TEXT NOT NULL DEFAULT '',priority TEXT NOT NULL DEFAULT '');"
  "CREATE TABLE IF NOT EXISTS reactions("
  "module INTEGER NOT NULL,thread TEXT NOT NULL,entry TEXT NOT NULL,"
  "id TEXT NOT NULL,sender TEXT NOT NULL DEFAULT '',"
  "rkey TEXT NOT NULL DEFAULT '',PRIMARY KEY(module,thread,entry,id));"
  "CREATE TABLE IF NOT EXISTS thread_replies("
  "module INTEGER NOT NULL,thread TEXT NOT NULL,root TEXT NOT NULL,"
  "id TEXT NOT NULL,time INTEGER NOT NULL,author TEXT NOT NULL,"
  "body TEXT NOT NULL,PRIMARY KEY(module,thread,root,id));"
  "CREATE INDEX IF NOT EXISTS thread_replies_page "
  "ON thread_replies(module,thread,root,time DESC,id DESC);"
  "CREATE TABLE IF NOT EXISTS noc_packs("
  "room TEXT NOT NULL,pack TEXT NOT NULL,kind TEXT NOT NULL DEFAULT '',"
  "name TEXT NOT NULL DEFAULT '',imported INTEGER NOT NULL DEFAULT 0,"
  "PRIMARY KEY(room,pack));"
  "CREATE TABLE IF NOT EXISTS noc_pack_assets("
  "room TEXT NOT NULL,pack TEXT NOT NULL,asset TEXT NOT NULL,"
  "name TEXT NOT NULL DEFAULT '',PRIMARY KEY(room,pack,asset));"
  "CREATE TABLE IF NOT EXISTS reading(module INTEGER,thread TEXT,event TEXT NOT NULL,"
  "inset INTEGER NOT NULL,PRIMARY KEY(module,thread));"
  "CREATE TABLE IF NOT EXISTS prefs("
  "key TEXT PRIMARY KEY,value TEXT NOT NULL);"
  "CREATE TABLE IF NOT EXISTS mail_drafts("
  " account TEXT,folder TEXT,message TEXT,forward INTEGER,recipient TEXT,subject TEXT,body TEXT,"
  " PRIMARY KEY(account,folder,message,forward));"
  "CREATE TABLE IF NOT EXISTS drafts("
  "module INTEGER NOT NULL,thread TEXT NOT NULL,body TEXT NOT NULL,"
  "PRIMARY KEY(module,thread));"
  "COMMIT;";

static int exec(RFStore *store, const char *sql)
{
  return sqlite3_exec(store->db, sql, NULL, NULL, NULL);
}

static int migrate(RFStore *store);
static int migrate_floor(RFStore *store);

void (*rf_store_trace)(const char *stage) = NULL;

#include "document_store.h"
#include "bunk_store.h"

static int store_connect(RFStore *store,const char *path,int flags)
{
  return sqlite3_open_v2(path,&store->db,SQLITE_OPEN_READWRITE|SQLITE_OPEN_NOMUTEX|flags,NULL);
}

int rf_store_connect(RFStore *store,const char *path)
{
  int rc=store_connect(store,path,0);
  if (rc==SQLITE_OK) rc=sqlite3_busy_timeout(store->db,RF_STORE_BUSY_MS);
  if (rc!=SQLITE_OK) rf_store_close(store);
  return rc;
}

static int open_store(RFStore *store, const char *path, int wait)
{
  store->db = NULL;
  if (rf_store_trace) rf_store_trace("open");
  int rc=store_connect(store,path,SQLITE_OPEN_CREATE);
  if (rf_store_trace) rf_store_trace("opened");
  if (rc == SQLITE_OK && wait) rc = sqlite3_busy_timeout(store->db, RF_STORE_BUSY_MS);
  if (rc == SQLITE_OK) rc = exec(store, "PRAGMA journal_mode=WAL;");
  if (rf_store_trace) rf_store_trace("wal");
  if (rc == SQLITE_OK) rc = exec(store, schema);
  if (rc == SQLITE_OK) rc = exec(store, photo_schema);
  if (rf_store_trace) rf_store_trace("schema");
  if (rc == SQLITE_OK) rc = migrate(store);
  if (rc == SQLITE_OK) rc = exec(store, document_schema);
  if (rc == SQLITE_OK) rc = migrate_floor(store);
  if (rc == SQLITE_OK) rc = exec(store, bunk_schema);
  if (rf_store_trace) rf_store_trace("migrated");
  if (rc == SQLITE_OK && !wait) rc = sqlite3_busy_timeout(store->db, RF_STORE_BUSY_MS);
  if (rc != SQLITE_OK) rf_store_close(store);
  return rc;
}

int rf_store_open(RFStore *store, const char *path) { return open_store(store,path,1); }
int rf_store_open_nowait(RFStore *store, const char *path) { return open_store(store,path,0); }

static int add_column(RFStore *store, const char *table, const char *column,
                      const char *decl)
{
  char probe[96];
  (void)snprintf(probe, sizeof probe, "PRAGMA table_info(%s)", table);
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db, probe, -1, &stmt, NULL);
  if (rc != SQLITE_OK) return rc;
  while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    const char *name = (const char *)sqlite3_column_text(stmt, 1);
    if (name && !strcmp(name, column)) break;
  }
  sqlite3_finalize(stmt);
  if (rc == SQLITE_ROW) return SQLITE_OK;
  if (rc != SQLITE_DONE) return rc;
  char sql[256];
  (void)snprintf(sql, sizeof sql, "ALTER TABLE %s ADD COLUMN %s %s",
                 table, column, decl);
  return exec(store, sql);
}

/* Older sessions carry the pre-parity columns; add the new ones in place. */
static int migrate(RFStore *store)
{
  static const char *const thread_cols[][2] = {
    { "provider", "TEXT NOT NULL DEFAULT ''" },
    { "kind", "TEXT NOT NULL DEFAULT ''" },
    { "unread", "INTEGER NOT NULL DEFAULT 0" },
    { "receipt_event", "TEXT NOT NULL DEFAULT ''" },
    { "synced_event", "TEXT NOT NULL DEFAULT ''" },
    { "pack_scope", "TEXT NOT NULL DEFAULT ''" },
    { "artwork_mode", "INTEGER NOT NULL DEFAULT 0" },
  };
  static const char *const entry_cols[][2] = {
    { "card", "TEXT NOT NULL DEFAULT ''" }, { "context", "TEXT NOT NULL DEFAULT ''" },
    { "occurred_ms", "INTEGER NOT NULL DEFAULT 0" }, { "failed", "INTEGER NOT NULL DEFAULT 0" },
    { "actor", "TEXT NOT NULL DEFAULT ''" }, { "agent_ref", "TEXT NOT NULL DEFAULT ''" },
    { "source_part", "TEXT NOT NULL DEFAULT ''" },
    { "edited", "INTEGER NOT NULL DEFAULT 0" },
    { "redacted", "INTEGER NOT NULL DEFAULT 0" },
    { "thread_root", "TEXT NOT NULL DEFAULT ''" },
    { "media_kind", "TEXT NOT NULL DEFAULT ''" },
    { "media_name", "TEXT NOT NULL DEFAULT ''" },
    { "media_available", "INTEGER NOT NULL DEFAULT 0" },
  };
  int rc = add_column(store, "entries", "from_me", "INTEGER NOT NULL DEFAULT 0");
  if (rc == SQLITE_OK) rc = add_column(store, "sessions", "m_parent", "TEXT NOT NULL DEFAULT ''");
  if (rc == SQLITE_OK) rc = add_column(store, "sessions", "m_spawned", "INTEGER NOT NULL DEFAULT 0");
  if (rc == SQLITE_OK) rc = add_column(store, "sessions", "m_done", "INTEGER NOT NULL DEFAULT 0");
  if (rc == SQLITE_OK) rc = add_column(store, "thread_replies", "from_me", "INTEGER NOT NULL DEFAULT 0");
  static const char *const meta_cols[][2] = {
    { "parts", "TEXT NOT NULL DEFAULT ''" },
    { "reply_to", "TEXT NOT NULL DEFAULT ''" },
  };
  for (size_t i = 0; rc == SQLITE_OK && i < sizeof thread_cols / sizeof thread_cols[0]; ++i)
    rc = add_column(store, "threads", thread_cols[i][0], thread_cols[i][1]);
  for (size_t i = 0; rc == SQLITE_OK && i < sizeof entry_cols / sizeof entry_cols[0]; ++i)
    rc = add_column(store, "entries", entry_cols[i][0], entry_cols[i][1]);
  for (size_t i = 0; rc == SQLITE_OK && i < sizeof meta_cols / sizeof meta_cols[0]; ++i)
    rc = add_column(store, "entry_meta", meta_cols[i][0], meta_cols[i][1]);
  if (rc==SQLITE_OK) rc=exec(store,"CREATE INDEX IF NOT EXISTS floor_event_time ON entries("
    "thread,(occurred_ms=0 AND time>=0),occurred_ms,time,id,card,agent_ref,actor) WHERE module=2;");
  if (rc == SQLITE_OK) rc = add_column(store, "noc_packs", "status", "TEXT NOT NULL DEFAULT ''");
  if (rc == SQLITE_OK) rc = add_column(store, "drafts", "sticker", "TEXT NOT NULL DEFAULT ''");
  if (rc == SQLITE_OK) rc = add_column(store, "drafts", "bindings", "TEXT NOT NULL DEFAULT ''");
  if (rc == SQLITE_OK) rc = add_column(store, "outbox", "echo", "TEXT");
  /* Rich sends carry the wire JSON artwork array alongside the exact text. */
  if (rc == SQLITE_OK)
    rc = add_column(store, "outbox", "artwork", "TEXT NOT NULL DEFAULT ''");
  /* The provider-filtered conversation window gets its own index; the
   * provider column only exists after the migration above. */
  if (rc == SQLITE_OK)
    rc = exec(store, "CREATE INDEX IF NOT EXISTS threads_service "
                     "ON threads(module,provider,time DESC,id DESC);");
  /* One ordered index across both services, even on deep pages. */
  if (rc == SQLITE_OK)
    rc = exec(store, "CREATE INDEX IF NOT EXISTS threads_messages "
                     "ON threads(module,time DESC,id DESC) WHERE " MESSAGE_SERVICES);
  return rc;
}

/* These triggers cover FLOOR entries and metadata, document ownership and
 * tier, grouped membership/session model, and request/outbox capabilities.
 * They run in the writer's transaction even for raw SQL. UPDATE checks both
 * owners. Before a cross-module REPLACE, also check the possible victim:
 * SQLite does not fire its implicit DELETE trigger with recursive_triggers
 * off. All scoped keys include module except rowid and outbox.operation.
 * An ignored collision may conservatively invalidate, but a rollback cannot. */
#define FLOOR_STAMP "UPDATE floor_generation SET generation=generation+1 WHERE singleton=1"
#define FLOOR_NAME(table,tag) "floor_change_" #table "_" #tag
#define FLOOR_CHANGE(table,tag,event,guard) \
  { FLOOR_NAME(table,tag), "DROP TRIGGER IF EXISTS main." FLOOR_NAME(table,tag), \
    "CREATE TRIGGER " FLOOR_NAME(table,tag) " " event " ON " #table \
    " " guard " BEGIN " FLOOR_STAMP "; END" },
#define FLOOR_CHANGES(table,on_insert,on_update,on_delete) \
  FLOOR_CHANGE(table,i,"AFTER INSERT",on_insert) FLOOR_CHANGE(table,u,"AFTER UPDATE",on_update) \
  FLOOR_CHANGE(table,d,"AFTER DELETE",on_delete)
#define FLOOR_ROWID(table) "EXISTS(SELECT 1 FROM " #table " WHERE rowid=new.rowid AND module=2)"
#define FLOOR_ROWID_UPDATE(table) "(old.rowid IS NOT new.rowid AND " FLOOR_ROWID(table) ")"
#define FLOOR_CROSS_REPLACE(table,on_insert,on_update) \
  FLOOR_CHANGE(table,ri,"BEFORE INSERT","WHEN new.module IS NOT 2 AND (" on_insert ")") \
  FLOOR_CHANGE(table,ru,"BEFORE UPDATE","WHEN old.module IS NOT 2 AND new.module IS NOT 2 AND (" on_update ")")
#define FLOOR_SCOPED(table) FLOOR_CHANGES(table,"WHEN new.module=2", \
  "WHEN old.module=2 OR new.module=2","WHEN old.module=2")
#define FLOOR_MODULE(table) FLOOR_SCOPED(table) FLOOR_CROSS_REPLACE(table,FLOOR_ROWID(table),FLOOR_ROWID_UPDATE(table))
#define FLOOR_OUTBOX_KEY "EXISTS(SELECT 1 FROM outbox WHERE operation=new.operation AND module=2)"

static int migrate_floor(RFStore *store)
{
  static const struct { const char *name,*drop,*create; } triggers[]={
    FLOOR_MODULE(entries) FLOOR_MODULE(entry_meta) FLOOR_MODULE(documents)
    FLOOR_MODULE(chat_flags) FLOOR_MODULE(chat_heads)
    FLOOR_MODULE(threads) FLOOR_MODULE(thread_replies) FLOOR_MODULE(noc_targets)
    FLOOR_CHANGES(sessions,"","","") FLOOR_CHANGES(requests,"","","")
    FLOOR_CHANGES(floor_view,"","","")
    FLOOR_CHANGES(floor_lines,"WHEN new.section=9","WHEN old.section=9 OR new.section=9","WHEN old.section=9")
    FLOOR_CHANGES(floor_live,"","WHEN old.steer!=new.steer OR old.wrap!=new.wrap OR old.run!=new.run","")
    FLOOR_SCOPED(outbox)
    FLOOR_CROSS_REPLACE(outbox,FLOOR_ROWID(outbox) " OR " FLOOR_OUTBOX_KEY,
      FLOOR_ROWID_UPDATE(outbox) " OR (old.operation IS NOT new.operation AND " FLOOR_OUTBOX_KEY ")")
    /* Cursor/older progress alone does not change transcript authority. */
    FLOOR_CHANGES(noc_transcripts,"","WHEN old.tier IS NOT new.tier OR old.id IS NOT new.id "
      "OR old.rowid IS NOT new.rowid","")
  };
  int rc=rf_store_begin(store);
  if (rc!=SQLITE_OK) return rc;
  rc=exec(store,"CREATE TABLE IF NOT EXISTS chat_heads(module INTEGER,thread TEXT,revision INTEGER,token TEXT,PRIMARY KEY(module,thread));"
    "CREATE TABLE IF NOT EXISTS chat_flags(module INTEGER,thread TEXT,event TEXT,scope TEXT,reader TEXT,name TEXT,grouped INTEGER,"
    "PRIMARY KEY(module,thread,event,scope,reader));"
    "CREATE TRIGGER IF NOT EXISTS chat_forget AFTER DELETE ON threads WHEN old.module=1 BEGIN "
    "DELETE FROM chat_heads WHERE module=1 AND thread=old.id;DELETE FROM chat_flags WHERE module=1 AND thread=old.id; END;"
    "CREATE TABLE IF NOT EXISTS mail_counts(a TEXT,f TEXT,unread INTEGER,PRIMARY KEY(a,f));"
    "CREATE TABLE IF NOT EXISTS noc_targets(module INTEGER,id TEXT,provider TEXT,account TEXT,"
    "enabled INTEGER,PRIMARY KEY(module,id));"
    "CREATE TABLE IF NOT EXISTS noc_transcripts(id TEXT PRIMARY KEY,cursor TEXT NOT NULL,"
    "older INTEGER NOT NULL,tier INTEGER NOT NULL DEFAULT 1);"
    "CREATE TABLE IF NOT EXISTS floor_view(id TEXT PRIMARY KEY,tip INTEGER,hide_errors INTEGER,usage INTEGER,reply INTEGER,prompt INTEGER);"
    "CREATE TABLE IF NOT EXISTS floor_live(id TEXT PRIMARY KEY,run TEXT,steer INTEGER,wrap INTEGER,checked INTEGER);"
    "CREATE TABLE IF NOT EXISTS noc_statistics(session TEXT PRIMARY KEY,body TEXT NOT NULL);"
    "CREATE TABLE IF NOT EXISTS floor_lines(owner TEXT,section INTEGER,n INTEGER,title TEXT,detail TEXT,"
    "action INTEGER,value INTEGER,target TEXT,PRIMARY KEY(owner,section,n));"
    "CREATE INDEX IF NOT EXISTS floor_delegates ON floor_lines(owner,target) WHERE section=9;"
    "CREATE INDEX IF NOT EXISTS floor_children ON sessions(m_request,m_run,coalesce(m_parent,''),key) WHERE is_root=0;"
    "CREATE TRIGGER IF NOT EXISTS floor_card_remove AFTER DELETE ON entries WHEN old.module=2 AND old.card IN ('usage','spawn') BEGIN "
    "DELETE FROM floor_lines WHERE owner=old.thread||':'||old.id; END;"
    "CREATE TRIGGER IF NOT EXISTS floor_remove AFTER DELETE ON noc_transcripts BEGIN "
    "DELETE FROM floor_view WHERE id=old.id; DELETE FROM floor_lines WHERE owner=old.id; END;"
    "CREATE TABLE IF NOT EXISTS floor_generation(singleton INTEGER PRIMARY KEY CHECK(singleton=1),"
    "generation INTEGER NOT NULL);"
    "INSERT OR IGNORE INTO floor_generation VALUES(1,0);");
  /* Previous transcript projections and cursors were always tier 1. */
  if (rc==SQLITE_OK) rc=add_column(store,"noc_transcripts","tier","INTEGER NOT NULL DEFAULT 1");
  if (rc==SQLITE_OK) rc=add_column(store,"sessions","deadline","INTEGER NOT NULL DEFAULT 0");
  if (rc==SQLITE_OK) rc=add_column(store,"sessions","keep","INTEGER");
  sqlite3_stmt *q=NULL;
  if (rc==SQLITE_OK) rc=sqlite3_prepare_v2(store->db,"SELECT sql FROM main.sqlite_master "
    "WHERE type='trigger' AND name=?1",-1,&q,NULL);
  int repaired=0;
  for (size_t i=0;rc==SQLITE_OK && i<sizeof triggers/sizeof *triggers;i++) {
    rc=BIND_TEXT(q,1,triggers[i].name);
    if (rc!=SQLITE_OK) break;
    int step=sqlite3_step(q);
    const char *sql=step==SQLITE_ROW ? (const char *)sqlite3_column_text(q,0) : NULL;
    int same=sql && !strcmp(sql,triggers[i].create);
    rc=sqlite3_reset(q);
    if (rc!=SQLITE_OK || same) continue;
    rc=exec(store,triggers[i].drop);
    if (rc==SQLITE_OK) rc=exec(store,triggers[i].create);
    repaired=1;
  }
  sqlite3_finalize(q);
  /* A missing or older trigger could have missed committed mutations. Never
   * let another open reader keep a stamp certified by the old trigger set. */
  if (rc==SQLITE_OK && repaired) rc=exec(store,FLOOR_STAMP);
  if (rc==SQLITE_OK) rc=rf_store_commit(store);
  if (rc!=SQLITE_OK) (void)rf_store_rollback(store);
  return rc;
}

#undef FLOOR_OUTBOX_KEY
#undef FLOOR_MODULE
#undef FLOOR_SCOPED
#undef FLOOR_CROSS_REPLACE
#undef FLOOR_ROWID_UPDATE
#undef FLOOR_ROWID
#undef FLOOR_CHANGES
#undef FLOOR_CHANGE
#undef FLOOR_NAME
#undef FLOOR_STAMP

void rf_store_close(RFStore *store)
{
  if (store->db) (void)sqlite3_close(store->db);
  store->db = NULL;
}

enum { VERSION_GLOBAL=1, VERSION_FLOOR };

static RFStoreVersion store_version(RFStore *store,int kind)
{
  RFStoreVersion v={0};
  sqlite3_stmt *q=NULL;
  int floor=kind==VERSION_FLOOR;
  const char *sql=floor ? "SELECT generation FROM main.floor_generation WHERE singleton=1" :
    "PRAGMA main.data_version";
  if (sqlite3_get_autocommit(store->db) && sqlite3_prepare_v2(store->db,sql,-1,&q,NULL)==SQLITE_OK &&
      sqlite3_step(q)==SQLITE_ROW && sqlite3_column_type(q,0)==SQLITE_INTEGER) {
    v.revision=sqlite3_column_int64(q,0);
    v.local=floor ? 0 : sqlite3_total_changes(store->db);
    v.kind=kind;
  }
  return sqlite3_finalize(q)==SQLITE_OK ? v : (RFStoreVersion){0};
}

RFStoreVersion rf_store_version(RFStore *store) { return store_version(store,VERSION_GLOBAL); }
RFStoreVersion rf_store_floor_version(RFStore *store) { return store_version(store,VERSION_FLOOR); }

int rf_store_same_version(RFStoreVersion a, RFStoreVersion b)
{
  return a.kind && a.kind==b.kind && a.revision==b.revision && a.local==b.local;
}

int rf_store_begin(RFStore *store) { return exec(store, "BEGIN IMMEDIATE"); }
int rf_store_commit(RFStore *store) { return exec(store, "COMMIT"); }
int rf_store_rollback(RFStore *store) { return exec(store, "ROLLBACK"); }

static int finish(sqlite3_stmt *stmt, int rc)
{
  int final = sqlite3_finalize(stmt);
  return rc == SQLITE_OK || rc == SQLITE_DONE ? final : rc;
}

static int write_and_finish(sqlite3_stmt *stmt, int rc)
{
  if (rc == SQLITE_OK) rc = sqlite3_step(stmt);
  return finish(stmt, rc);
}

static int valid(const char *text, size_t cap)
{
  if (!text) return 0;
  for (size_t i = 0; i < cap; ++i) {
    if (!text[i]) return 1;
  }
  return 0;
}

int rf_store_thread(RFStore *store, RFModule module, const char *id,
                    int64_t time, const char *title)
{
  if (module==RF_BUNK || !valid(id, RF_ID_SIZE) || !*id || !valid(title, RF_TITLE_SIZE))
    return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "INSERT INTO threads(module,id,time,title) VALUES(?1,?2,?3,?4) "
    "ON CONFLICT(module,id) DO UPDATE SET time=excluded.time,"
    "title=excluded.title WHERE time!=excluded.time OR title!=excluded.title", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, id);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(stmt, 3, time);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 4, title);
  return write_and_finish(stmt, rc);
}

int64_t rf_iso_ms(const char *s)
{
  int y, mo, d, hh, mm, ss;
  if (!s || sscanf(s, "%4d-%2d-%2dT%2d:%2d:%2d", &y, &mo, &d, &hh, &mm, &ss) != 6 ||
      mo < 1 || mo > 12 || d < 1 || d > 31 || hh < 0 || hh > 23 || mm < 0 || mm > 59 || ss < 0 || ss > 60) return 0;
  int yy = y - (mo <= 2);
  int64_t era = (yy >= 0 ? yy : yy - 399) / 400;
  int yoe = yy - (int)(era * 400);
  int doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  int64_t days = era * 146097 + doe - 719468;
  int64_t ms = (days * 86400 + hh * 3600 + mm * 60 + ss) * 1000;
  const char *fraction = strchr(s, '.');
  if (fraction) {
    ++fraction;
    for (int scale = 100; scale && *fraction >= '0' && *fraction <= '9'; scale /= 10)
      ms += (*fraction++ - '0') * scale;
  }
  return ms;
}

int rf_store_floor_card(RFStore *store, const char *thread, const char *id,
                        const char *kind, const char *context, int64_t ms, int failed)
{
  sqlite3_stmt *q = NULL;
  int rc = sqlite3_prepare_v2(store->db, "UPDATE entries SET card=?3,context=?4,occurred_ms=?5,failed=?6 "
    "WHERE module=2 AND thread=?1 AND id=?2 AND (card!=?3 OR context!=?4 OR occurred_ms!=?5 OR failed!=?6)", -1, &q, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(q, 1, thread);
  if (rc == SQLITE_OK) rc = BIND_TEXT(q, 2, id);
  if (rc == SQLITE_OK) rc = BIND_TEXT(q, 3, kind);
  if (rc == SQLITE_OK) rc = BIND_TEXT(q, 4, context);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(q, 5, ms);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(q, 6, failed);
  return write_and_finish(q, rc);
}

int rf_store_owner(RFStore *store, const char *thread, const char *root, const char *id, int mine)
{
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db, root ?
    "UPDATE thread_replies SET from_me=?1 WHERE module=1 AND thread=?2 AND id=?3 AND root=?4 AND from_me!=?1" :
    "UPDATE entries SET from_me=?1 WHERE module=1 AND thread=?2 AND id=?3 AND from_me!=?1", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, mine);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 3, id);
  if (rc == SQLITE_OK && root) rc = BIND_TEXT(stmt, 4, root);
  if (rc == SQLITE_OK) rc = sqlite3_step(stmt);
  return finish(stmt, rc);
}

int rf_store_entry(RFStore *store, RFModule module, const char *thread,
                   const char *id, int64_t time, const char *author,
                   const char *text)
{
  if (module==RF_BUNK || !valid(thread, RF_ID_SIZE) || !*thread || !valid(id, RF_ID_SIZE) ||
      !*id || !valid(author, RF_TITLE_SIZE) || !text)
    return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "INSERT INTO entries(module,thread,id,time,author,body) "
    "VALUES(?1,?2,?3,?4,?5,?6) "
    "ON CONFLICT(module,thread,id) DO UPDATE SET time=excluded.time,"
    "author=excluded.author,body=excluded.body WHERE time!=excluded.time "
    "OR author!=excluded.author OR body!=excluded.body", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 3, id);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(stmt, 4, time);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 5, author);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 6, text);
  return write_and_finish(stmt, rc);
}

/* Both lookups use the same keys and ordering as the timeline window. */
static sqlite3_stmt *entry_lookup(RFStore *store, RFModule module, const char *thread,
                                  const char *root, const char *id, int position)
{
  const char *query = position == 2 ?
    "SELECT (SELECT count(*) FROM entries r WHERE r.module=?1 AND r.thread=?2 AND (r.time>e.time OR (r.time=e.time AND r.id<e.id))) FROM entries e WHERE module=?1 AND thread=?2 AND id=?3" :
    *root ? (position ?
    "SELECT (SELECT count(*) FROM thread_replies r WHERE r.module=?1 AND r.thread=?2 AND r.root=?4 AND (r.time,r.id)<(e.time,e.id)) FROM thread_replies e WHERE module=?1 AND thread=?2 AND id=?3 AND root=?4" :
    "SELECT body FROM thread_replies WHERE module=?1 AND thread=?2 AND id=?3 AND root=?4") : (position ?
    "SELECT (SELECT count(*) FROM entries r WHERE r.module=?1 AND r.thread=?2 AND (r.time,r.id)<(e.time,e.id)) FROM entries e WHERE module=?1 AND thread=?2 AND id=?3" :
    "SELECT e.body FROM entries e LEFT JOIN entry_meta m USING(module,thread,id) WHERE e.module=?1 AND e.thread=?2 AND e.id=?3 AND NOT coalesce(m.redacted,0)");
  sqlite3_stmt *q = NULL;
  if (sqlite3_prepare_v2(store->db, query, -1, &q, NULL) != SQLITE_OK ||
      sqlite3_bind_int(q, 1, module) != SQLITE_OK || BIND_TEXT(q, 2, thread) != SQLITE_OK ||
      BIND_TEXT(q, 3, id) != SQLITE_OK || (*root && BIND_TEXT(q, 4, root) != SQLITE_OK) ||
      sqlite3_step(q) != SQLITE_ROW) {
    sqlite3_finalize(q);
    return NULL;
  }
  return q;
}

static char *store_body(RFStore *store,RFModule module,const char *thread,
                        const char *root,const char *id,int reader)
{
  sqlite3_stmt *q = entry_lookup(store, module, thread, root, id, 0);
  if (!q) return NULL;
  sqlite3_stmt *doc=doc_lookup(store,module,thread,id,module==RF_FLOOR ? 0 : -1,0);
  /* An authorized structured FLOOR slot has no text. Distinguish it
   * from a missing or redacted entry before handing a modal its token. */
  int image=reader && module==RF_FLOOR && doc && sqlite3_column_type(doc,1)==SQLITE_NULL;
  const unsigned char *body=doc ? sqlite3_column_text(doc,1) : sqlite3_column_text(q,0);
  char *copy=image ? sqlite3_mprintf("%s","") : body ? sqlite3_mprintf("%s",body) : NULL;
  sqlite3_finalize(doc);
  sqlite3_finalize(q);
  return copy;
}

char *rf_store_body(RFStore *store,RFModule module,const char *thread,const char *root,const char *id)
{
  return store_body(store,module,thread,root,id,0);
}

char *rf_store_reader_body(RFStore *store,RFModule module,const char *thread,const char *root,const char *id)
{
  return store_body(store,module,thread,root,id,1);
}

long rf_store_position(RFStore *store, RFModule module, const char *thread,
                       const char *root, const char *id, int newest)
{
  sqlite3_stmt *q = entry_lookup(store, module, thread, root, id, newest ? 2 : 1);
  if (!q) return -1;
  long index = (long)sqlite3_column_int64(q, 0);
  sqlite3_finalize(q);
  return index;
}

static int entry_preview(sqlite3_stmt *stmt, RFEntry *row)
{
  const unsigned char *src = sqlite3_column_text(stmt, 3);
  if (!src) return SQLITE_CORRUPT;
  size_t n = (size_t)sqlite3_column_bytes(stmt, 3);
  if (n >= sizeof row->text) {
    n = sizeof row->text - 1;
    while (n && (src[n] & 0xc0) == 0x80) --n;
  }
  memcpy(row->text, src, n);
  row->text[n] = 0;
  row->doc_state=RF_DOC_STALE;
  doc_copy(row->preview,sizeof row->preview,row->text);
  return SQLITE_OK;
}

static int copy_column(sqlite3_stmt *stmt, int column, char *out, size_t cap)
{
  const unsigned char *src = sqlite3_column_text(stmt, column);
  int n = sqlite3_column_bytes(stmt, column);
  if (!src || n < 0 || (size_t)n >= cap || memchr(src, '\0', (size_t)n))
    return SQLITE_CORRUPT;
  memcpy(out, src, (size_t)n + 1);
  return SQLITE_OK;
}

static int key(sqlite3_stmt *stmt, RFKey *out, char *id)
{
  out->time = sqlite3_column_int64(stmt, 0);
  int rc = copy_column(stmt, 1, out->id, sizeof out->id);
  if (rc == SQLITE_OK) memcpy(id, out->id, strlen(out->id) + 1);
  return rc;
}

static int window(RFStore *store, const char *sql, RFModule module,
                  const char *thread, long offset, size_t limit,
                  sqlite3_stmt **stmt)
{
  if (limit == 0 || limit > RF_PAGE_MAX || offset < 0) return SQLITE_RANGE;
  int rc = sqlite3_prepare_v2(store->db, sql, -1, stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(*stmt, 1, module);
  if (rc == SQLITE_OK && thread) rc = BIND_TEXT(*stmt, 2, thread);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(*stmt, 3, offset);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(*stmt, 4, (int)limit);
  return rc;
}

static int count_rows(RFStore *store, const char *sql, RFModule module,
                      const char *thread, long *count)
{
  *count = 0;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db, sql, -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK && thread) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = sqlite3_step(stmt);
  if (rc == SQLITE_ROW) *count = (long)sqlite3_column_int64(stmt, 0);
  return finish(stmt, rc == SQLITE_ROW ? SQLITE_OK : rc);
}

static int copy_opt_column(sqlite3_stmt *stmt, int column, char *out, size_t cap)
{
  const unsigned char *src = sqlite3_column_text(stmt, column);
  if (!src) { out[0] = '\0'; return SQLITE_OK; }
  return copy_column(stmt, column, out, cap);
}

int rf_store_session(RFStore *store, const RFSession *s)
{
  if (!valid(s->key, sizeof s->key) || !s->key[0] ||
      !valid(s->title, sizeof s->title)) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "INSERT INTO sessions(key,title,modified,unread,cwd,goal,prompt,answer,"
    "m_status,m_kind,m_agent,m_run,m_request,is_root,depth,j_status,j_root,"
    "j_priority,j_cancel,j_received,d_first,d_last,m_parent,m_spawned,m_done) "
    "VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,?15,?16,?17,?18,"
    "?19,?20,?21,?22,?23,?24,?25) ON CONFLICT(key) DO UPDATE SET title=excluded.title,"
    "modified=excluded.modified,unread=excluded.unread,cwd=excluded.cwd,"
    "goal=excluded.goal,prompt=excluded.prompt,answer=excluded.answer,"
    "m_status=excluded.m_status,m_kind=excluded.m_kind,m_agent=excluded.m_agent,"
    "m_run=excluded.m_run,m_request=excluded.m_request,is_root=excluded.is_root,"
    "depth=excluded.depth,j_status=excluded.j_status,j_root=excluded.j_root,"
    "j_priority=excluded.j_priority,j_cancel=excluded.j_cancel,"
    "j_received=excluded.j_received,d_first=excluded.d_first,"
    "d_last=excluded.d_last,m_parent=excluded.m_parent,m_spawned=excluded.m_spawned,m_done=excluded.m_done WHERE "
    "(modified,title,unread,cwd,goal,prompt,answer,m_status,m_kind,m_agent,m_run,m_request,is_root,depth,"
    "j_status,j_root,j_priority,j_cancel,j_received,d_first,d_last,m_parent,m_spawned,m_done) != "
    "(?3,?2,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,?15,?16,?17,?18,?19,?20,?21,?22,?23,?24,?25)", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 1, s->key);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, s->title);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(stmt, 3, s->modified);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 4, s->unread);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 5, s->cwd);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 6, s->goal);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 7, s->prompt);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 8, s->answer);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 9, s->m_status);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 10, s->m_kind);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 11, s->m_agent);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 12, s->m_run);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 13, s->m_request);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 14, s->is_root);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 15, s->depth);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 16, s->j_status);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 17, s->j_root);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 18, s->j_priority);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 19, s->cancel);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 20, s->j_received);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 21, s->d_first);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 22, s->d_last);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 23, s->m_parent);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 24, s->m_spawned);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 25, s->m_done);
  return write_and_finish(stmt, rc);
}

int rf_store_session_drop(RFStore *store, const char *key)
{
  if (!valid(key, RF_ID_SIZE) || !*key) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db, "DELETE FROM sessions WHERE key=?1",
                              -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 1, key);
  return write_and_finish(stmt, rc);
}

/* Share the timeline index with both the catalog and Agents picker. Using
 * entries_page here would cold-read one additional leaf per agent. */
#define SESSION_HAS_ENTRIES "EXISTS(SELECT 1 FROM entries INDEXED BY floor_event_time WHERE module=2 AND thread=sessions.key)"
#define SESSION_COLUMNS "SELECT key,title,modified,unread,cwd,goal,prompt,answer,"
#define SESSION_COLUMNS2 "m_status,m_kind,m_agent,m_run,m_request,is_root,depth,"
#define SESSION_COLUMNS3 "j_status,j_root,j_priority,j_cancel,j_received,d_first,d_last,m_parent," \
  SESSION_HAS_ENTRIES ",m_spawned,m_done FROM sessions"

static int read_session(sqlite3_stmt *stmt, RFSession *row)
{
  int rc = copy_column(stmt, 0, row->key, sizeof row->key);
  if (rc == SQLITE_OK) rc = copy_column(stmt, 1, row->title, sizeof row->title);
  if (rc == SQLITE_OK) row->modified = sqlite3_column_int64(stmt, 2);
  if (rc == SQLITE_OK) row->unread = sqlite3_column_int(stmt, 3);
  if (rc == SQLITE_OK) rc = copy_column(stmt, 4, row->cwd, sizeof row->cwd);
  if (rc == SQLITE_OK) rc = copy_column(stmt, 5, row->goal, sizeof row->goal);
  if (rc == SQLITE_OK) rc = copy_column(stmt, 6, row->prompt, sizeof row->prompt);
  if (rc == SQLITE_OK) rc = copy_column(stmt, 7, row->answer, sizeof row->answer);
  if (rc == SQLITE_OK) rc = copy_column(stmt, 8, row->m_status, sizeof row->m_status);
  if (rc == SQLITE_OK) rc = copy_column(stmt, 9, row->m_kind, sizeof row->m_kind);
  if (rc == SQLITE_OK) rc = copy_column(stmt, 10, row->m_agent, sizeof row->m_agent);
  if (rc == SQLITE_OK) rc = copy_column(stmt, 11, row->m_run, sizeof row->m_run);
  if (rc == SQLITE_OK) rc = copy_column(stmt, 12, row->m_request, sizeof row->m_request);
  if (rc == SQLITE_OK) row->is_root = sqlite3_column_int(stmt, 13);
  if (rc == SQLITE_OK) row->depth = sqlite3_column_int(stmt, 14);
  if (rc == SQLITE_OK) rc = copy_column(stmt, 15, row->j_status, sizeof row->j_status);
  if (rc == SQLITE_OK) rc = copy_column(stmt, 16, row->j_root, sizeof row->j_root);
  if (rc == SQLITE_OK) rc = copy_column(stmt, 17, row->j_priority, sizeof row->j_priority);
  if (rc == SQLITE_OK) row->cancel = sqlite3_column_int(stmt, 18);
  if (rc == SQLITE_OK) rc = copy_column(stmt, 19, row->j_received, sizeof row->j_received);
  if (rc == SQLITE_OK) rc = copy_column(stmt, 20, row->d_first, sizeof row->d_first);
  if (rc == SQLITE_OK) rc = copy_column(stmt, 21, row->d_last, sizeof row->d_last);
  if (rc == SQLITE_OK) rc = copy_column(stmt, 22, row->m_parent, sizeof row->m_parent);
  if (rc == SQLITE_OK) row->has_entries = sqlite3_column_int(stmt, 23);
  if (rc == SQLITE_OK) row->m_spawned = sqlite3_column_int(stmt, 24);
  if (rc == SQLITE_OK) row->m_done = sqlite3_column_int(stmt, 25);
  return rc;
}

/* Select one run, not a second copy of the whole inbox. Pi is a singleton.
 * Order parents before their descendants, even when a child was updated last. */
int rf_store_roster(RFStore *store, const char *thread, RFSession **rows, size_t *count)
{
  *rows = NULL;
  *count = 0;
  sqlite3_stmt *q = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "WITH RECURSIVE members AS (SELECT * FROM sessions WHERE key=?1 OR "
    "(m_request,m_run) IN (SELECT m_request,m_run FROM sessions WHERE key=?1 AND (m_request!='' OR m_run!=''))),"
    "tree(k,path) AS (SELECT key,m_agent FROM members WHERE is_root=1 UNION ALL "
    "SELECT m.key,t.path||'/'||m.m_agent FROM members m JOIN tree t ON t.k=m.m_parent WHERE m.is_root=0) "
    SESSION_COLUMNS SESSION_COLUMNS2 SESSION_COLUMNS3
    " WHERE key IN (SELECT key FROM members) ORDER BY is_root DESC,coalesce((SELECT path FROM tree WHERE k=key),m_agent),key",
    -1,&q,NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(q,1,thread);
  size_t capacity = 0;
  while (rc==SQLITE_OK && (rc=sqlite3_step(q))==SQLITE_ROW) {
    if (*count==capacity) {
      capacity = capacity ? capacity*2 : 4;
      if (capacity > SIZE_MAX/sizeof **rows) { rc=SQLITE_TOOBIG; break; }
      RFSession *grown = realloc(*rows,capacity*sizeof **rows);
      if (!grown) { rc=SQLITE_NOMEM; break; }
      *rows = grown;
    }
    rc = read_session(q,*rows+*count);
    if (rc==SQLITE_OK) ++*count;
  }
  return finish(q,rc);
}

int rf_store_sessions_all(RFStore *store, RFSession *rows, size_t limit,
                          size_t *count)
{
  sqlite3_stmt *stmt = NULL;
  *count = 0;
  if (limit == 0) return SQLITE_RANGE;
  int rc = sqlite3_prepare_v2(store->db,
    SESSION_COLUMNS SESSION_COLUMNS2 SESSION_COLUMNS3
    " ORDER BY modified DESC,key LIMIT ?1", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, (int)limit);
  while (rc == SQLITE_OK && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    if (*count >= limit) { rc = SQLITE_RANGE; break; }
    rc = read_session(stmt, &rows[*count]);
    if (rc == SQLITE_OK) ++*count;
  }
  return finish(stmt, rc);
}

int rf_store_request(RFStore *store, const RFRequest *r)
{
  if (!valid(r->id, sizeof r->id) || !r->id[0]) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "INSERT INTO requests(id,status,j_cancel,received,run,goal,root,priority) "
    "VALUES(?1,?2,?3,?4,?5,?6,?7,?8) ON CONFLICT(id) DO UPDATE SET "
    "status=excluded.status,j_cancel=excluded.j_cancel,received=excluded.received,"
    "run=excluded.run,goal=excluded.goal,root=excluded.root,"
    "priority=excluded.priority", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 1, r->id);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, r->status);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 3, r->cancel);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 4, r->received);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 5, r->run);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 6, r->goal);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 7, r->root);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 8, r->priority);
  return write_and_finish(stmt, rc);
}

int rf_store_request_state(RFStore *store, const char *id, const char *session, RFRequest *state)
{
  sqlite3_stmt *q = NULL;
  *state = (RFRequest){0};
  int rc = sqlite3_prepare_v2(store->db,
    "SELECT r.status,r.j_cancel OR coalesce(s.j_cancel,0) FROM requests r "
    "LEFT JOIN sessions s ON s.key=?2 WHERE r.id=?1", -1, &q, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(q, 1, id);
  if (rc == SQLITE_OK) rc = BIND_TEXT(q, 2, session);
  if (rc == SQLITE_OK) rc = sqlite3_step(q);
  if (rc == SQLITE_ROW) {
    rc = copy_column(q, 0, state->status, sizeof state->status);
    state->cancel = sqlite3_column_int(q, 1);
  }
  return finish(q, rc);
}

int rf_store_requests_all(RFStore *store, RFRequest *rows, size_t limit,
                          size_t *count)
{
  sqlite3_stmt *stmt = NULL;
  *count = 0;
  if (limit == 0) return SQLITE_RANGE;
  int rc = sqlite3_prepare_v2(store->db,
    "SELECT id,status,j_cancel,received,run,goal,root,priority FROM requests "
    "ORDER BY id LIMIT ?1", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, (int)limit);
  while (rc == SQLITE_OK && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    if (*count >= limit) { rc = SQLITE_RANGE; break; }
    RFRequest *row = &rows[*count];
    rc = copy_column(stmt, 0, row->id, sizeof row->id);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 1, row->status, sizeof row->status);
    if (rc == SQLITE_OK) row->cancel = sqlite3_column_int(stmt, 2);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 3, row->received, sizeof row->received);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 4, row->run, sizeof row->run);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 5, row->goal, sizeof row->goal);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 6, row->root, sizeof row->root);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 7, row->priority, sizeof row->priority);
    if (rc == SQLITE_OK) ++*count;
  }
  return finish(stmt, rc);
}

/* Only the catalog's variable-length text goes into this arena. Empty
 * strings cost no space, and pointers stay valid as new chunks are added. */
struct RFCatalogChunk {
  struct RFCatalogChunk *next;
  size_t used;
  char text[16384];
};

void rf_store_session_catalog_clear(RFSessionCatalog *catalog)
{
  while (catalog->arena) {
    struct RFCatalogChunk *chunk = catalog->arena;
    catalog->arena = chunk->next;
    free(chunk);
  }
  free(catalog->sessions);
  free(catalog->requests);
  *catalog = (RFSessionCatalog){0};
}

static int catalog_text(sqlite3_stmt *stmt, int column, size_t cap,
                        RFSessionCatalog *catalog, const char **out)
{
  const unsigned char *src = sqlite3_column_text(stmt, column);
  if (!src) return sqlite3_errcode(sqlite3_db_handle(stmt)) == SQLITE_NOMEM
                    ? SQLITE_NOMEM : SQLITE_CORRUPT;
  size_t n = (size_t)sqlite3_column_bytes(stmt, column);
  if (!n) { *out = ""; return SQLITE_OK; }
  struct RFCatalogChunk *chunk = catalog->arena;
  if (n >= cap || n >= sizeof chunk->text || memchr(src, 0, n)) return SQLITE_CORRUPT;
  if (!chunk || n + 1 > sizeof chunk->text - chunk->used) {
    chunk = malloc(sizeof *chunk);
    if (!chunk) return SQLITE_NOMEM;
    chunk->next = catalog->arena;
    chunk->used = 0;
    catalog->arena = chunk;
  }
  *out = memcpy(chunk->text + chunk->used, src, n + 1);
  chunk->used += n + 1;
  return SQLITE_OK;
}

#define CATALOG_TEXT(type, field, col) do { \
  int text_rc = catalog_text(stmt, col, sizeof ((type *)0)->field, catalog, &row->field); \
  if (text_rc != SQLITE_OK) return text_rc; \
} while (0)

static int catalog_session(sqlite3_stmt *stmt, RFSessionCatalog *catalog,
                           RFCatalogSession *row, int searching)
{
  CATALOG_TEXT(RFSession, key, 0);
  CATALOG_TEXT(RFSession, title, 1);
  row->modified = sqlite3_column_int64(stmt, 2);
  row->unread = sqlite3_column_int(stmt, 3);
  CATALOG_TEXT(RFSession, prompt, 4);
  CATALOG_TEXT(RFSession, answer, 5);
  CATALOG_TEXT(RFSession, m_status, 6);
  CATALOG_TEXT(RFSession, m_kind, 7);
  CATALOG_TEXT(RFSession, m_agent, 8);
  CATALOG_TEXT(RFSession, m_run, 9);
  CATALOG_TEXT(RFSession, m_request, 10);
  row->is_root = sqlite3_column_int(stmt, 11);
  row->depth = sqlite3_column_int(stmt, 12);
  CATALOG_TEXT(RFSession, j_status, 13);
  CATALOG_TEXT(RFSession, j_root, 14);
  CATALOG_TEXT(RFSession, j_received, 15);
  CATALOG_TEXT(RFSession, d_first, 16);
  row->has_entries = sqlite3_column_int(stmt, 17);
  row->deadline = sqlite3_column_int64(stmt, 18);
  row->cwd = row->goal = "";
  if (searching) {
    CATALOG_TEXT(RFSession, cwd, 19);
    CATALOG_TEXT(RFSession, goal, 20);
  }
  return SQLITE_OK;
}

static int catalog_request(sqlite3_stmt *stmt, RFSessionCatalog *catalog,
                           RFCatalogRequest *row, int details)
{
  CATALOG_TEXT(RFRequest, id, 0);
  CATALOG_TEXT(RFRequest, run, 1);
  row->status = row->received = row->goal = row->root = "";
  if (details) {
    CATALOG_TEXT(RFRequest, status, 2);
    CATALOG_TEXT(RFRequest, received, 3);
    CATALOG_TEXT(RFRequest, goal, 4);
    CATALOG_TEXT(RFRequest, root, 5);
  }
  return SQLITE_OK;
}
#undef CATALOG_TEXT

#define CATALOG_SESSIONS "SELECT key,title,modified,unread,prompt,answer,m_status,m_kind," \
  "m_agent,m_run,m_request,is_root,depth,j_status,j_root,j_received,d_first," \
  SESSION_HAS_ENTRIES ",deadline"
#define CATALOG_ORDER " FROM sessions ORDER BY modified DESC,key"

static int catalog_read(RFStore *store, int searching, int request_details, RFSessionCatalog *catalog)
{
  sqlite3_stmt *stmt = NULL;
  int rc = SQLITE_OK;
  if (catalog->ns) {
    rc = sqlite3_prepare_v2(store->db, searching ? CATALOG_SESSIONS ",cwd,goal" CATALOG_ORDER
                                               : CATALOG_SESSIONS CATALOG_ORDER, -1, &stmt, NULL);
    size_t i = 0;
    while (rc == SQLITE_OK && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
      if (i == catalog->ns) { rc = SQLITE_CORRUPT; break; }
      rc = catalog_session(stmt, catalog, &catalog->sessions[i++], searching);
    }
    if (rc == SQLITE_DONE && i != catalog->ns) rc = SQLITE_CORRUPT;
    rc = finish(stmt, rc);
  }
  if (rc == SQLITE_OK && catalog->nr) {
    rc = sqlite3_prepare_v2(store->db, request_details ?
      "SELECT id,run,status,received,goal,root FROM requests ORDER BY id" :
      "SELECT id,run FROM requests ORDER BY id", -1, &stmt, NULL);
    size_t i = 0;
    while (rc == SQLITE_OK && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
      if (i == catalog->nr) { rc = SQLITE_CORRUPT; break; }
      rc = catalog_request(stmt, catalog, &catalog->requests[i++], request_details);
    }
    if (rc == SQLITE_DONE && i != catalog->nr) rc = SQLITE_CORRUPT;
    rc = finish(stmt, rc);
  }
  return rc;
}
#undef CATALOG_ORDER
#undef CATALOG_SESSIONS
#undef SESSION_HAS_ENTRIES

int rf_store_session_catalog(RFStore *store, int searching, int request_details,
                             RFSessionCatalog *catalog)
{
  *catalog = (RFSessionCatalog){0};
  /* Keep the count statement open through both reads to hold one deferred
   * snapshot, including when called inside an existing transaction. */
  sqlite3_stmt *count = NULL;
  int rc = sqlite3_prepare_v2(store->db, "SELECT (SELECT count(*) FROM sessions),"
    "(SELECT count(*) FROM requests)", -1, &count, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_step(count);
  if (rc == SQLITE_ROW) {
    uint64_t ns = (uint64_t)sqlite3_column_int64(count, 0);
    uint64_t nr = (uint64_t)sqlite3_column_int64(count, 1);
    if (!rf_catalog_size_ok(ns, nr)) rc = SQLITE_TOOBIG;
    else {
      catalog->ns = (size_t)ns;
      catalog->nr = (size_t)nr;
      if (ns) catalog->sessions = malloc((size_t)ns * sizeof *catalog->sessions);
      if (nr) catalog->requests = malloc((size_t)nr * sizeof *catalog->requests);
      if ((ns && !catalog->sessions) || (nr && !catalog->requests)) rc = SQLITE_NOMEM;
      else rc = catalog_read(store, searching, request_details, catalog);
    }
  } else if (rc == SQLITE_DONE) rc = SQLITE_CORRUPT;
  rc = finish(count, rc);
  if (rc != SQLITE_OK) rf_store_session_catalog_clear(catalog);
  return rc;
}

int rf_store_entry_meta(RFStore *store, RFModule module, const char *thread,
                        const char *id, int edited, int redacted,
                        const char *thread_root, const char *media_kind,
                        const char *media_name, int media_available,
                        const char *parts, const char *reply_to)
{
  if (!valid(thread, RF_ID_SIZE) || !*thread || !valid(id, RF_ID_SIZE) ||
      !*id || !valid(thread_root, RF_ID_SIZE) ||
      !valid(media_kind, RF_SMALL_SIZE) || !valid(media_name, RF_TITLE_SIZE) ||
      !valid(parts, RF_TEXT_SIZE) || !valid(reply_to, RF_ID_SIZE))
    return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "INSERT INTO entry_meta(module,thread,id,edited,redacted,thread_root,"
    "media_kind,media_name,media_available,parts,reply_to) "
    "VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11) "
    "ON CONFLICT(module,thread,id) DO UPDATE SET edited=excluded.edited,"
    "redacted=excluded.redacted,thread_root=excluded.thread_root,"
    "media_kind=excluded.media_kind,media_name=excluded.media_name,"
    "media_available=excluded.media_available,parts=excluded.parts,"
    "reply_to=excluded.reply_to WHERE edited IS NOT excluded.edited OR "
    "redacted IS NOT excluded.redacted OR thread_root IS NOT excluded.thread_root OR "
    "media_kind IS NOT excluded.media_kind OR media_name IS NOT excluded.media_name OR "
    "media_available IS NOT excluded.media_available OR parts IS NOT excluded.parts OR "
    "reply_to IS NOT excluded.reply_to", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 3, id);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 4, edited);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 5, redacted);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 6, thread_root);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 7, media_kind);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 8, media_name);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 9, media_available);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 10, parts);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 11, reply_to);
  return write_and_finish(stmt, rc);
}

int rf_store_reaction(RFStore *store, RFModule module, const char *thread,
                      const char *entry, const char *id, const char *sender,
                      const char *key)
{
  if (!valid(thread, RF_ID_SIZE) || !*thread || !valid(entry, RF_ID_SIZE) ||
      !*entry || !valid(id, RF_ID_SIZE) || !*id ||
      !valid(sender, RF_TITLE_SIZE) || !valid(key, RF_SMALL_SIZE))
    return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "INSERT INTO reactions(module,thread,entry,id,sender,rkey) "
    "VALUES(?1,?2,?3,?4,?5,?6) ON CONFLICT(module,thread,entry,id) "
    "DO UPDATE SET sender=excluded.sender,rkey=excluded.rkey "
    "WHERE sender!=excluded.sender OR rkey!=excluded.rkey", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 3, entry);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 4, id);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 5, sender);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 6, key);
  return write_and_finish(stmt, rc);
}

int rf_store_reactions_clear(RFStore *store, RFModule module, const char *thread,
                             const char *entry)
{
  if (!valid(thread, RF_ID_SIZE) || !*thread || !valid(entry, RF_ID_SIZE) ||
      !*entry) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "DELETE FROM reactions WHERE module=?1 AND thread=?2 AND entry=?3",
    -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 3, entry);
  return write_and_finish(stmt, rc);
}

static int reaction_columns(sqlite3_stmt *stmt,RFReaction *row)
{
  int rc=copy_column(stmt,0,row->id,sizeof row->id);
  if (rc==SQLITE_OK) rc=copy_column(stmt,1,row->sender,sizeof row->sender);
  if (rc==SQLITE_OK) rc=copy_column(stmt,2,row->key,sizeof row->key);
  return rc;
}

int rf_store_reactions_at(RFStore *store, RFModule module, const char *thread,
                          const char *entry, RFReaction *rows, size_t limit,
                          size_t *count)
{
  sqlite3_stmt *stmt = NULL;
  *count = 0;
  if (limit == 0 || limit > RF_PAGE_MAX || !valid(thread, RF_ID_SIZE) ||
      !valid(entry, RF_ID_SIZE)) return SQLITE_RANGE;
  int rc = sqlite3_prepare_v2(store->db,
    "SELECT id,sender,rkey FROM reactions WHERE module=?1 AND thread=?2 "
    "AND entry=?3 ORDER BY id LIMIT ?4", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 3, entry);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 4, (int)limit);
  while (rc == SQLITE_OK && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    if (*count >= limit) { rc = SQLITE_RANGE; break; }
    rc = reaction_columns(stmt,&rows[*count]);
    if (rc == SQLITE_OK) ++*count;
  }
  return finish(stmt, rc);
}

static void reaction_label(char out[RF_REACTION_LABEL],const RFReaction *rows,int n)
{
  size_t used=0;
  for (int i=0;i<n;i++) {
    int seen=0,count=0;
    for (int j=0;j<n;j++) if (!strcmp(rows[j].key,rows[i].key)) {
      ++count;
      if (j<i) seen=1;
    }
    if (seen) continue;
    int wrote=count>1 ? snprintf(out+used,RF_REACTION_LABEL-used,"%s%s×%d",
                                 used ? " " : "",rows[i].key,count) :
      snprintf(out+used,RF_REACTION_LABEL-used,"%s%s",used ? " " : "",rows[i].key);
    if (wrote<0 || (size_t)wrote>=RF_REACTION_LABEL-used) break;
    used+=(size_t)wrote;
  }
}

/* First 16 reactions by id for each supplied message; don't scan unrelated
 * history or expect an OFFSET to match a second snapshot. Bind all keys. */
void rf_store_mess_reactions(RFStore *store,const char *thread,const RFEntry *rows,
                             size_t n,char (*labels)[RF_REACTION_LABEL])
{
  enum { REACTION_LIMIT=16 };
  if (!n || n>RF_PAGE_MAX) return;
  static const char prefix[]="WITH wanted(slot,entry) AS (VALUES ";
  static const char suffix[]=") SELECT r.id,r.sender,r.rkey,w.slot FROM wanted w "
    "JOIN reactions r ON r.rowid IN (SELECT rowid FROM reactions WHERE module=1 AND thread=? "
    "AND entry=w.entry ORDER BY id LIMIT ?) ORDER BY w.slot,r.id";
  char sql[sizeof prefix+sizeof suffix+RF_PAGE_MAX*6];
  memcpy(sql,prefix,sizeof prefix-1);
  size_t len=sizeof prefix-1;
  int eligible=0;
  for (size_t i=0;i<n;i++) {
    labels[i][0]=0;
    if (rows[i].redacted) continue;
    if (eligible++) sql[len++]=',';
    memcpy(sql+len,"(?,?)",5);
    len+=5;
  }
  if (!eligible) return;
  memcpy(sql+len,suffix,sizeof suffix);
  sqlite3_stmt *stmt=NULL;
  int rc=sqlite3_prepare_v2(store->db,sql,-1,&stmt,NULL);
  int param=1;
  for (size_t i=0;rc==SQLITE_OK && i<n;i++) if (!rows[i].redacted) {
    rc=sqlite3_bind_int(stmt,param++,(int)i);
    if (rc==SQLITE_OK) rc=BIND_TEXT(stmt,param++,rows[i].id);
  }
  if (rc==SQLITE_OK) rc=BIND_TEXT(stmt,param++,thread);
  if (rc==SQLITE_OK) rc=sqlite3_bind_int(stmt,param,REACTION_LIMIT);
  RFReaction reactions[REACTION_LIMIT];
  int slot=-1,count=0,bad=0;
  if (rc==SQLITE_OK) while ((rc=sqlite3_step(stmt))==SQLITE_ROW) {
    int next=sqlite3_column_int(stmt,3);
    if (next<0 || (size_t)next>=n) { rc=SQLITE_CORRUPT; break; }
    if (slot!=next) {
      if (slot>=0 && !bad) reaction_label(labels[slot],reactions,count);
      slot=next; count=bad=0;
    }
    if (!bad && count<REACTION_LIMIT && reaction_columns(stmt,&reactions[count])==SQLITE_OK) ++count;
    else bad=1;
  }
  if (rc==SQLITE_DONE && slot>=0 && !bad) reaction_label(labels[slot],reactions,count);
  if (finish(stmt,rc)!=SQLITE_OK)
    for (size_t i=0;i<n;i++) labels[i][0]=0;
}

int rf_store_reaction_count(RFStore *store, RFModule module, const char *thread,
                            const char *entry, long *count)
{
  *count = 0;
  if (!valid(thread, RF_ID_SIZE) || !*thread || !valid(entry, RF_ID_SIZE) ||
      !*entry) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "SELECT COUNT(*) FROM reactions WHERE module=?1 AND thread=?2 AND entry=?3",
    -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 3, entry);
  if (rc == SQLITE_OK) rc = sqlite3_step(stmt);
  if (rc == SQLITE_ROW) *count = (long)sqlite3_column_int64(stmt, 0);
  return finish(stmt, rc == SQLITE_ROW ? SQLITE_OK : rc);
}

/* ---- LINE pack catalog staging + bounded reads (see store.h) ---- */

int rf_pack_scope_valid(const char *scope)
{
  return scope && strlen(scope)==69 && !strncmp(scope,"line-",5) && strspn(scope+5,"0123456789abcdef")==64;
}

int rf_store_pack_scope_set(RFStore *store, const char *room, const char *scope, int mode)
{
  if (*scope && !rf_pack_scope_valid(scope)) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "UPDATE threads SET pack_scope=?2, artwork_mode=?3 WHERE module=1 AND id=?1 AND (pack_scope<>?2 OR artwork_mode<>?3)", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 1, room);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, scope);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 3, mode);
  return write_and_finish(stmt, rc);
}

int rf_store_pack_scope(RFStore *store, const char *room, char *scope)
{
  sqlite3_stmt *s = NULL;
  scope[0] = 0;
  int mode = -1;
  if (sqlite3_prepare_v2(store->db, "SELECT pack_scope,artwork_mode FROM threads WHERE module=1 AND id=?1",-1,&s,NULL)==SQLITE_OK &&
      BIND_TEXT(s,1,room)==SQLITE_OK && sqlite3_step(s)==SQLITE_ROW) {
    (void)copy_opt_column(s,0,scope,RF_ID_SIZE);
    mode = sqlite3_column_int(s,1);
  }
  sqlite3_finalize(s);
  return mode;
}

int rf_store_sections(RFStore *store, const char *room, const char *kind, int cols,
                      int first, int units, RFPack *packs, RFSection *sections, int *total)
{
  sqlite3_stmt *s = NULL;
  int n=0, pos=0;
  int rc=sqlite3_prepare_v2(store->db,
    "SELECT pack,name,imported,status,(SELECT COUNT(*) FROM noc_pack_assets a "
    "WHERE a.room=p.room AND a.pack=p.pack) FROM noc_packs p "
    "WHERE room=?1 AND kind=?2 ORDER BY name,pack",-1,&s,NULL);
  if (rc==SQLITE_OK) rc=BIND_TEXT(s,1,room);
  if (rc==SQLITE_OK) rc=BIND_TEXT(s,2,kind);
  while (rc==SQLITE_OK && (rc=sqlite3_step(s))==SQLITE_ROW) {
    int ready=sqlite3_column_int(s,2), count=ready ? sqlite3_column_int(s,4) : 0;
    int end=pos+1+2*((count+cols-1)/cols);
    rc=SQLITE_OK;
    if (end>first && pos<first+units && n<RF_PAGE_MAX) {
      RFPack *p=&packs[n];
      sections[n++]=(RFSection){pos,count};
      p->imported=ready;
      snprintf(p->kind,sizeof p->kind,"%s",kind);
      rc=copy_column(s,0,p->id,sizeof p->id);
      if (rc==SQLITE_OK) rc=copy_column(s,1,p->name,sizeof p->name);
      if (rc==SQLITE_OK) rc=copy_column(s,3,p->status,sizeof p->status);
    }
    pos=end;
  }
  sqlite3_finalize(s);
  *total=rc==SQLITE_DONE ? pos : 0;
  return rc==SQLITE_DONE ? n : 0;
}

int rf_store_pack(RFStore *store, const char *room, const RFPack *pack)
{
  if (!valid(room, RF_ID_SIZE) || !*room || !pack ||
      !valid(pack->id, sizeof pack->id) || !*pack->id ||
      !valid(pack->kind, sizeof pack->kind) || !pack->kind[0] ||
      !valid(pack->name, sizeof pack->name) || !valid(pack->status, sizeof pack->status))
    return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "INSERT INTO noc_packs(room,pack,kind,name,imported,status) VALUES(?1,?2,?3,?4,?5,?6) "
    "ON CONFLICT(room,pack) DO UPDATE SET kind=excluded.kind,name=excluded.name,"
    "imported=excluded.imported,status=excluded.status WHERE kind!=excluded.kind OR name!=excluded.name "
    "OR imported!=excluded.imported OR status!=excluded.status", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 1, room);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, pack->id);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 3, pack->kind);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 4, pack->name);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 5, pack->imported);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 6, pack->status);
  return write_and_finish(stmt, rc);
}

int rf_store_packs_clear(RFStore *store, const char *room)
{
  if (!valid(room, RF_ID_SIZE) || !*room) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "DELETE FROM noc_packs WHERE room=?1", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 1, room);
  return write_and_finish(stmt, rc);
}

int rf_store_pack_count(RFStore *store, const char *room, long *count)
{
  *count = 0;
  if (!valid(room, RF_ID_SIZE) || !*room) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "SELECT COUNT(*) FROM noc_packs WHERE room=?1", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 1, room);
  if (rc == SQLITE_OK) rc = sqlite3_step(stmt);
  if (rc == SQLITE_ROW) *count = (long)sqlite3_column_int64(stmt, 0);
  return finish(stmt, rc == SQLITE_ROW ? SQLITE_OK : rc);
}

int rf_store_packs_at(RFStore *store, const char *room, long offset,
                      RFPack *rows, size_t limit, size_t *count)
{
  *count = 0;
  if (limit == 0 || limit > RF_PAGE_MAX || offset < 0 ||
      !valid(room, RF_ID_SIZE) || !*room) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "SELECT pack,kind,name,imported,status FROM noc_packs WHERE room=?1 "
    "ORDER BY name,pack LIMIT ?2 OFFSET ?3", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 1, room);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 2, (int)limit);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(stmt, 3, offset);
  while (rc == SQLITE_OK && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    if (*count >= limit) { rc = SQLITE_RANGE; break; }
    RFPack *row = &rows[*count];
    rc = copy_column(stmt, 0, row->id, sizeof row->id);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 1, row->kind, sizeof row->kind);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 2, row->name, sizeof row->name);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 4, row->status, sizeof row->status);
    if (rc == SQLITE_OK) { row->imported = sqlite3_column_int(stmt, 3); ++*count; }
  }
  return finish(stmt, rc);
}

int rf_store_pack_asset(RFStore *store, const char *room, const char *pack,
                        const RFPackAsset *asset)
{
  if (!valid(room, RF_ID_SIZE) || !*room ||
      !valid(pack, RF_PACK_ID_SIZE) || !*pack || !asset ||
      !valid(asset->id, sizeof asset->id) || !*asset->id ||
      !valid(asset->name, sizeof asset->name))
    return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "INSERT INTO noc_pack_assets(room,pack,asset,name) VALUES(?1,?2,?3,?4) "
    "ON CONFLICT(room,pack,asset) DO UPDATE SET name=excluded.name "
    "WHERE name!=excluded.name", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 1, room);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, pack);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 3, asset->id);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 4, asset->name);
  return write_and_finish(stmt, rc);
}

int rf_store_pack_assets_clear(RFStore *store, const char *room, const char *pack)
{
  if (!valid(room, RF_ID_SIZE) || !*room ||
      !valid(pack, RF_PACK_ID_SIZE) || !*pack) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "DELETE FROM noc_pack_assets WHERE room=?1 AND pack=?2", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 1, room);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, pack);
  return write_and_finish(stmt, rc);
}

int rf_store_pack_asset_count(RFStore *store, const char *room, const char *pack,
                              long *count)
{
  *count = 0;
  if (!valid(room, RF_ID_SIZE) || !*room ||
      !valid(pack, RF_PACK_ID_SIZE) || !*pack) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "SELECT COUNT(*) FROM noc_pack_assets WHERE room=?1 AND pack=?2",
    -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 1, room);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, pack);
  if (rc == SQLITE_OK) rc = sqlite3_step(stmt);
  if (rc == SQLITE_ROW) *count = (long)sqlite3_column_int64(stmt, 0);
  return finish(stmt, rc == SQLITE_ROW ? SQLITE_OK : rc);
}

int rf_store_pack_assets_at(RFStore *store, const char *room, const char *pack,
                            long offset, RFPackAsset *rows, size_t limit,
                            size_t *count)
{
  *count = 0;
  if (limit == 0 || limit > RF_PAGE_MAX || offset < 0 ||
      !valid(room, RF_ID_SIZE) || !*room ||
      !valid(pack, RF_PACK_ID_SIZE) || !*pack) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "SELECT asset,name FROM noc_pack_assets WHERE room=?1 AND pack=?2 "
    "ORDER BY name,asset LIMIT ?3 OFFSET ?4", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 1, room);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, pack);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 3, (int)limit);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(stmt, 4, offset);
  while (rc == SQLITE_OK && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    if (*count >= limit) { rc = SQLITE_RANGE; break; }
    RFPackAsset *row = &rows[*count];
    rc = copy_column(stmt, 0, row->id, sizeof row->id);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 1, row->name, sizeof row->name);
    if (rc == SQLITE_OK) ++*count;
  }
  return finish(stmt, rc);
}

/* Thread replies: additive to the reactions pattern, keyed per root. The
 * page index mirrors the entries window index, so counts and OFFSET/LIMIT
 * windows stay index-local reads on committed state. */
int rf_store_thread_reply(RFStore *store, RFModule module, const char *thread,
                          const char *root, const char *id, int64_t time,
                          const char *author, const char *body)
{
  if (!valid(thread, RF_ID_SIZE) || !*thread || !valid(root, RF_ID_SIZE) ||
      !*root || !valid(id, RF_ID_SIZE) || !*id ||
      !valid(author, RF_TITLE_SIZE) || !body)
    return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "INSERT INTO thread_replies(module,thread,root,id,time,author,body) "
    "VALUES(?1,?2,?3,?4,?5,?6,?7) ON CONFLICT(module,thread,root,id) "
    "DO UPDATE SET time=excluded.time,author=excluded.author,"
    "body=excluded.body WHERE time!=excluded.time OR "
    "author!=excluded.author OR body!=excluded.body", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 3, root);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 4, id);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(stmt, 5, time);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 6, author);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 7, body);
  return write_and_finish(stmt, rc);
}

int rf_store_thread_replies_clear(RFStore *store, RFModule module,
                                  const char *thread, const char *root)
{
  if (!valid(thread, RF_ID_SIZE) || !*thread || !valid(root, RF_ID_SIZE) ||
      !*root) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "DELETE FROM thread_replies WHERE module=?1 AND thread=?2 AND root=?3",
    -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 3, root);
  return write_and_finish(stmt, rc);
}

/* Bounded OFFSET/LIMIT window with the entries tie breakers (time DESC,
 * id DESC). Rows come back as RFEntry with key/author/text set and the
 * remaining fields zeroed, so the render loop reuses its entry projection. */
int rf_store_thread_replies_at(RFStore *store, RFModule module,
                               const char *thread, const char *root,
                               long offset, RFEntry *rows, size_t limit,
                               size_t *count)
{
  sqlite3_stmt *stmt = NULL;
  *count = 0;
  if (limit == 0 || limit > RF_PAGE_MAX || offset < 0 ||
      !valid(thread, RF_ID_SIZE) || !*thread || !valid(root, RF_ID_SIZE) ||
      !*root)
    return SQLITE_RANGE;
  #define REPLY_COLUMNS "SELECT e.time,e.id,e.author,e.body,e.from_me"
  #define REPLY_SCOPE ENTRY_SCOPE " AND e.root=?3"
  #define REPLY_PAGE REPLY_SCOPE MESS_ORDER " LIMIT ?5 OFFSET ?4"
  #define MESS_REPLY REPLY_COLUMNS MESS_DOC_COLUMNS " FROM thread_replies e" MESS_DOC_JOIN
  const char *query=REPLY_COLUMNS " FROM thread_replies e" REPLY_PAGE;
  if (module==RF_MESS)
    query=offset>=RF_PAGE_MAX ? MESS_REPLY REPLY_SCOPE
      " AND (e.time,e.id)<=(SELECT time,id FROM thread_replies WHERE module=?1 AND thread=?2 AND root=?3 "
      "ORDER BY time DESC,id DESC LIMIT 1 OFFSET ?4)" MESS_ORDER " LIMIT ?5" : MESS_REPLY REPLY_PAGE;
  #undef MESS_REPLY
  #undef REPLY_PAGE
  #undef REPLY_SCOPE
  #undef REPLY_COLUMNS
  int rc = sqlite3_prepare_v2(store->db, query, -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 3, root);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(stmt, 4, offset);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 5, (int)limit);
  while (rc == SQLITE_OK && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    if (*count >= limit) { rc = SQLITE_RANGE; break; }
    RFEntry *row = &rows[*count];
    memset(row, 0, sizeof *row);
    rc = key(stmt, &row->key, row->id);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 2, row->author, sizeof row->author);
    if (rc == SQLITE_OK) rc = entry_preview(stmt, row);
    if (rc == SQLITE_OK && module==RF_MESS) doc_preview_columns(stmt,5,row);
    else if (rc == SQLITE_OK) doc_preview(store,module,thread,row->id,row);
    if (rc == SQLITE_OK) row->from_me = sqlite3_column_int(stmt, 4);
    if (rc == SQLITE_OK) ++*count;
  }
  return finish(stmt, rc);
}

int rf_store_thread_reply_count(RFStore *store, RFModule module,
                                const char *thread, const char *root, long *count)
{
  *count = 0;
  if (!valid(thread, RF_ID_SIZE) || !*thread || !valid(root, RF_ID_SIZE) ||
      !*root) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "SELECT COUNT(*) FROM thread_replies WHERE module=?1 AND thread=?2 "
    "AND root=?3", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 3, root);
  if (rc == SQLITE_OK) rc = sqlite3_step(stmt);
  if (rc == SQLITE_ROW) *count = (long)sqlite3_column_int64(stmt, 0);
  return finish(stmt, rc == SQLITE_ROW ? SQLITE_OK : rc);
}

int rf_store_mess_target(RFStore *store, const char *thread, char event[RF_ID_SIZE])
{
  event[0] = 0;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "SELECT CASE WHEN " NEEDS_RECEIPT " THEN e.id ELSE '' END FROM threads "
    "JOIN entries e ON e.module=threads.module AND e.thread=threads.id "
    "WHERE threads.module=?1 AND threads.id=?2 ORDER BY e.time DESC,e.id DESC LIMIT 1",
    -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, RF_MESS);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = sqlite3_step(stmt);
  if (rc == SQLITE_ROW) rc = copy_column(stmt, 0, event, RF_ID_SIZE);
  return finish(stmt, rc);
}

static int save_receipt(RFStore *store, const char *thread, const char *event, int synced)
{
  if (!valid(thread, RF_ID_SIZE) || !*thread || !valid(event, RF_ID_SIZE) || !*event)
    return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    synced ? "UPDATE threads SET synced_event=?1,receipt_event='' WHERE module=?2 AND id=?3 AND (synced_event<>?1 OR receipt_event=?1)" :
             "UPDATE threads SET receipt_event=?1 WHERE module=?2 AND id=?3 AND receipt_event<>?1",
    -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 1, event);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 2, RF_MESS);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 3, thread);
  return write_and_finish(stmt, rc);
}

int rf_store_mess_seen(RFStore *store, const char *thread, const char *event)
{ return save_receipt(store,thread,event,0); }

int rf_store_mess_marker(RFStore *store, const char *thread, const char *event)
{ return save_receipt(store,thread,event,1); }

#include "chat_flags.h"

int rf_store_thread_meta(RFStore *store, RFModule module, const char *id,
                         const char *provider, const char *kind, int unread)
{
  if (!valid(id, RF_ID_SIZE) || !*id || !valid(provider, RF_SMALL_SIZE) ||
      !valid(kind, RF_SMALL_SIZE)) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "UPDATE threads SET provider=?1,kind=?2,unread=?3 WHERE module=?4 AND id=?5 "
    "AND (provider IS NOT ?1 OR kind IS NOT ?2 OR unread IS NOT ?3)",
    -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 1, provider);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, kind);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 3, unread);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 4, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 5, id);
  return write_and_finish(stmt, rc);
}

int rf_store_thread_count(RFStore *store, RFModule module, long *count)
{
  return count_rows(store, "SELECT COUNT(*) FROM threads WHERE module=?1",
                    module, NULL, count);
}

int rf_store_entry_count(RFStore *store, RFModule module, const char *thread,
                         long *count)
{
  return count_rows(store, "SELECT COUNT(*) FROM entries WHERE module=?1 AND thread=?2",
                    module, thread, count);
}

int rf_store_chat_counts(RFStore *store, RFChatCounts *counts)
{
  sqlite3_stmt *s=NULL;
  int rc=sqlite3_prepare_v2(store->db,
    "SELECT count(*),sum(provider='line'),sum(" MESSAGE_SERVICES ") "
    "FROM threads WHERE module=?1 AND " THREAD_UNREAD,-1,&s,NULL);
  if (rc==SQLITE_OK) rc=sqlite3_bind_int(s,1,RF_MESS);
  if (rc==SQLITE_OK) rc=sqlite3_step(s);
  if (rc==SQLITE_ROW) {
    *counts=(RFChatCounts){sqlite3_column_int(s,0),sqlite3_column_int(s,1),sqlite3_column_int(s,2)};
    rc=SQLITE_OK;
  }
  sqlite3_finalize(s);
  return rc;
}

int rf_store_thread_count_service(RFStore *store, RFModule module,
                                  const char *provider, long *count)
{
  if (!provider || !*provider)
    return rf_store_thread_count(store, module, count);
  if (!strcmp(provider, "messages"))
    return count_rows(store, "SELECT COUNT(*) FROM threads WHERE module=?1 AND " MESSAGE_SERVICES,
                      module, NULL, count);
  return count_rows(store,
                    "SELECT COUNT(*) FROM threads WHERE module=?1 AND provider=?2",
                    module, provider, count);
}

/* An empty event means follow the latest message, even after new arrivals. */
int rf_store_reading(RFStore *store, RFModule module, const char *thread, RFReading *reading, int save)
{
  sqlite3_stmt *q = NULL;
  if (!save) *reading = (RFReading){0};
  int rc = sqlite3_prepare_v2(store->db, save ?
    "INSERT INTO reading VALUES(?1,?2,?3,?4) ON CONFLICT(module,thread) DO UPDATE SET "
    "event=excluded.event,inset=excluded.inset WHERE event!=excluded.event OR inset!=excluded.inset" :
    "SELECT event,inset FROM reading WHERE module=?1 AND thread=?2", -1, &q, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(q, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(q, 2, thread);
  if (save && rc == SQLITE_OK) rc = BIND_TEXT(q, 3, reading->id);
  if (save && rc == SQLITE_OK) rc = sqlite3_bind_int(q, 4, reading->inset);
  if (rc == SQLITE_OK) rc = sqlite3_step(q);
  if (rc == SQLITE_ROW) {
    reading->inset = sqlite3_column_int(q, 1);
    rc = copy_column(q, 0, reading->id, sizeof reading->id);
  }
  return finish(q, rc);
}

int rf_store_pref_set(RFStore *store, const char *key, const char *value)
{
  if (!valid(key, RF_SMALL_SIZE) || !*key || !valid(value, RF_TITLE_SIZE))
    return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "INSERT INTO prefs(key,value) VALUES(?1,?2) "
    "ON CONFLICT(key) DO UPDATE SET value=excluded.value "
    "WHERE value!=excluded.value", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 1, key);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, value);
  return write_and_finish(stmt, rc);
}

int rf_store_pref_get(RFStore *store, const char *key, char *out, size_t cap)
{
  out[0] = '\0';
  if (!valid(key, RF_SMALL_SIZE) || !*key || cap == 0) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "SELECT value FROM prefs WHERE key=?1", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 1, key);
  if (rc == SQLITE_OK) rc = sqlite3_step(stmt);
  if (rc == SQLITE_ROW) rc = copy_column(stmt, 0, out, cap);
  return finish(stmt, rc);
}

/* Per-conversation compose drafts. Local client state only: the key is the
 * (module,thread) primary key, so set/get/clear are single index-local
 * reads or writes and never touch the projection tables. An empty thread
 * is a valid bucket (the new-goal composer); text is bounded by
 * the editor capacity for this draft type. */
int rf_store_draft_set(RFStore *store, RFModule module, const char *thread,
                       const char *text)
{
  return rf_store_compose_set(store, module, thread, text, "", "");
}

int rf_store_compose_set(RFStore *store, RFModule module, const char *thread,
                         const char *text, const char *sticker, const char *bindings)
{
  if (!valid(thread, RF_ID_SIZE) ||
      !valid(text, module==RF_FLOOR && !*thread ? RF_GOAL_LIMIT+1 : RF_TEXT_SIZE))
    return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "INSERT INTO drafts(module,thread,body,sticker,bindings) VALUES(?1,?2,?3,?4,?5) "
    "ON CONFLICT(module,thread) DO UPDATE SET body=?3,sticker=?4,bindings=?5 "
    "WHERE body!=?3 OR sticker!=?4 OR bindings!=?5", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 3, text);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 4, sticker);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 5, bindings);
  return write_and_finish(stmt, rc);
}

int rf_store_draft_get(RFStore *store, RFModule module, const char *thread,
                       char *out, size_t cap)
{
  return rf_store_compose_get(store, module, thread, out, cap, NULL, 0, NULL, 0);
}

int rf_store_compose_get(RFStore *store, RFModule module, const char *thread,
                         char *out, size_t cap, char *sticker, size_t sc, char *bindings, size_t bc)
{
  if (!cap || (sticker && !sc) || (bindings && !bc)) return SQLITE_RANGE;
  out[0] = '\0';
  if (sticker) sticker[0] = 0;
  if (bindings) bindings[0] = 0;
  if (!valid(thread, RF_ID_SIZE)) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "SELECT body,sticker,bindings FROM drafts WHERE module=?1 AND thread=?2", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = sqlite3_step(stmt);
  if (rc == SQLITE_ROW) {
    rc = copy_column(stmt, 0, out, cap);
    if (rc == SQLITE_OK && sticker) rc = copy_column(stmt, 1, sticker, sc);
    if (rc == SQLITE_OK && bindings) rc = copy_column(stmt, 2, bindings, bc);
  }
  return finish(stmt, rc);
}

int rf_store_draft_clear(RFStore *store, RFModule module, const char *thread)
{
  if (!valid(thread, RF_ID_SIZE)) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "DELETE FROM drafts WHERE module=?1 AND thread=?2", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  return write_and_finish(stmt, rc);
}

/* The correlated preview uses entries_page, not a history walk per row.
 * 120 Unicode scalars fit even at four bytes each. */
static int thread_preview(sqlite3_stmt *stmt, RFThread *row)
{
  row->unread = sqlite3_column_int(stmt, 5);
  row->outbox = (RFSendState)sqlite3_column_int(stmt, 7);
  int rc = copy_column(stmt, 6, row->preview, sizeof row->preview);
  if (rc == SQLITE_OK) {
    for (char *s = row->preview; *s; ++s) if (*s == '\n' || *s == '\r') *s = ' ';
  }
  return rc;
}

int rf_store_room(RFStore *store,const char *id,RFThread *room)
{
  sqlite3_stmt *s=NULL;
  int ok=sqlite3_prepare_v2(store->db,"SELECT title,provider,kind FROM threads WHERE module=1 AND id=?1",-1,&s,NULL)==SQLITE_OK &&
    BIND_TEXT(s,1,id)==SQLITE_OK && sqlite3_step(s)==SQLITE_ROW &&
    copy_column(s,0,room->title,sizeof room->title)==SQLITE_OK &&
    copy_column(s,1,room->provider,sizeof room->provider)==SQLITE_OK &&
    copy_column(s,2,room->kind,sizeof room->kind)==SQLITE_OK;
  sqlite3_finalize(s);
  return ok;
}

int rf_store_threads_at(RFStore *store, RFModule module, long offset,
                        RFThread *rows, size_t limit, size_t *count)
{
  sqlite3_stmt *stmt = NULL;
  *count = 0;
  int rc = window(store, THREAD_COLUMNS " ORDER BY time DESC,id DESC"
                  " LIMIT ?4 OFFSET ?3", module, NULL, offset, limit, &stmt);
  while (rc == SQLITE_OK && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    RFThread *row = &rows[*count];
    rc = key(stmt, &row->key, row->id);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 2, row->title, sizeof row->title);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 3, row->provider, sizeof row->provider);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 4, row->kind, sizeof row->kind);
    if (rc == SQLITE_OK) rc = thread_preview(stmt, row);
    if (rc == SQLITE_OK) ++*count;
  }
  return finish(stmt, rc);
}

int rf_store_threads_at_service(RFStore *store, RFModule module,
                                const char *provider, long offset,
                                RFThread *rows, size_t limit, size_t *count)
{
  if (!provider || !*provider)
    return rf_store_threads_at(store, module, offset, rows, limit, count);
  sqlite3_stmt *stmt = NULL;
  *count = 0;
  int messages = !strcmp(provider, "messages");
  const char *sql = messages ?
    THREAD_COLUMNS " AND " MESSAGE_SERVICES " ORDER BY time DESC,id DESC LIMIT ?4 OFFSET ?3" :
    THREAD_COLUMNS " AND provider=?2 ORDER BY time DESC,id DESC LIMIT ?4 OFFSET ?3";
  int rc = window(store, sql, module, messages ? NULL : provider, offset, limit, &stmt);
  while (rc == SQLITE_OK && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    RFThread *row = &rows[*count];
    rc = key(stmt, &row->key, row->id);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 2, row->title, sizeof row->title);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 3, row->provider, sizeof row->provider);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 4, row->kind, sizeof row->kind);
    if (rc == SQLITE_OK) rc = thread_preview(stmt, row);
    if (rc == SQLITE_OK) ++*count;
  }
  return finish(stmt, rc);
}

#include "floor_store.h"
#include "group_history.h"

static int card_columns(sqlite3_stmt *stmt, RFEntry *row)
{
  row->origin[0] = row->speaker[0] = row->actor[0] = row->agent_ref[0] = row->part[0] = 0;
  row->delegate[0] = row->delegate_key[0] = 0;
  row->from_me = sqlite3_column_int(stmt, 12);
  row->occurred_ms = sqlite3_column_int64(stmt, 15);
  row->failed = sqlite3_column_int(stmt, 16);
  int rc = copy_column(stmt, 13, row->card, sizeof row->card);
  if (rc == SQLITE_OK) rc = copy_column(stmt, 14, row->context, sizeof row->context);
  return rc;
}

int rf_store_entries_at(RFStore *store, RFModule module, const char *thread,
                        long offset, RFEntry *rows, size_t limit, size_t *count)
{
  return rf_store_entries_ordered(store, module, thread, offset, rows, limit, count, 0);
}

int rf_store_entries_ordered(RFStore *store, RFModule module, const char *thread,
                             long offset, RFEntry *rows, size_t limit, size_t *count, int newest)
{
  /* The viewport consumes each window backwards. Reverse lines only, not
   * the sequence of cards within a single transcript line. */
  sqlite3_stmt *stmt = NULL;
  *count = 0;
  /* Skip deep FLOOR offsets in the covering order index. Joining entry
   * metadata before OFFSET otherwise probes it for every skipped card. */
  #define FLOOR_PAGE(order) \
    "WITH page AS (SELECT rowid FROM entries e WHERE e.module=2 AND e.module=?1 AND e.thread=?2" \
    " ORDER BY " order " LIMIT ?4 OFFSET ?3) " \
    ENTRY_COLUMNS ENTRY_COLUMNS2 " JOIN page ON page.rowid=e.rowid" ENTRY_META " ORDER BY " order
  /* Seek to a deep MESS offset using only the covering index; join
   * documents and metadata after the seek, in the same result order. */
  #define MESS_COLUMNS ENTRY_COLUMNS ENTRY_FIELDS MESS_DOC_COLUMNS " FROM entries e"
  const char *query;
  if (module==RF_MESS && !newest)
    query=offset>=RF_PAGE_MAX ?
      MESS_COLUMNS ENTRY_META MESS_DOC_JOIN ENTRY_SCOPE
      " AND (e.time,e.id)<=(SELECT time,id FROM entries WHERE module=?1 AND thread=?2 "
      "ORDER BY time DESC,id DESC LIMIT 1 OFFSET ?3)" MESS_ORDER " LIMIT ?4" :
      MESS_COLUMNS ENTRY_META MESS_DOC_JOIN ENTRY_SCOPE MESS_ORDER " LIMIT ?4 OFFSET ?3";
  else if (offset>=RF_PAGE_MAX && (module==RF_FLOOR || newest))
    query=newest ? FLOOR_PAGE("e.time ASC,e.id DESC") : FLOOR_PAGE("e.time DESC,e.id DESC");
  else query=newest ? ENTRY_COLUMNS ENTRY_COLUMNS2 ENTRY_META ENTRY_SCOPE
    " AND e.module=2 ORDER BY e.time ASC,e.id DESC LIMIT ?4 OFFSET ?3" :
    ENTRY_COLUMNS ENTRY_COLUMNS2 ENTRY_META ENTRY_SCOPE " ORDER BY e.time DESC,e.id DESC LIMIT ?4 OFFSET ?3";
  #undef FLOOR_PAGE
  #undef MESS_COLUMNS
  int rc = window(store, query, module, thread, offset, limit, &stmt);
  while (rc == SQLITE_OK && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    RFEntry *row = &rows[*count];
    rc = key(stmt, &row->key, row->id);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 2, row->author, sizeof row->author);
    if (rc == SQLITE_OK) rc = entry_preview(stmt, row);
    if (rc == SQLITE_OK && module==RF_MESS && !newest) doc_preview_columns(stmt,17,row);
    else if (rc == SQLITE_OK && module!=RF_FLOOR) doc_preview(store,module,thread,row->id,row);
    if (rc == SQLITE_OK) row->edited = sqlite3_column_int(stmt, 4);
    if (rc == SQLITE_OK) row->redacted = sqlite3_column_int(stmt, 5);
    if (rc == SQLITE_OK) rc = copy_opt_column(stmt, 6, row->thread_root, sizeof row->thread_root);
    if (rc == SQLITE_OK) rc = copy_opt_column(stmt, 7, row->media_kind, sizeof row->media_kind);
    if (rc == SQLITE_OK) rc = copy_opt_column(stmt, 8, row->media_name, sizeof row->media_name);
    if (rc == SQLITE_OK) row->media_available = sqlite3_column_int(stmt, 9);
    if (rc == SQLITE_OK) rc = copy_opt_column(stmt, 10, row->parts, sizeof row->parts);
    if (rc == SQLITE_OK) rc = copy_opt_column(stmt, 11, row->reply_to, sizeof row->reply_to);
    if (rc == SQLITE_OK) rc = card_columns(stmt, row);
    if (rc == SQLITE_OK) ++*count;
  }
  rc=finish(stmt,rc);
  return rc==SQLITE_OK && module==RF_FLOOR ? floor_preview_page(store,thread,rows,*count) : rc;
}

int rf_store_cursor_get(RFStore *store, RFModule module, char *out)
{
  sqlite3_stmt *stmt = NULL;
  out[0] = '\0';
  int rc = sqlite3_prepare_v2(store->db,
    "SELECT cursor FROM cursors WHERE module=?1", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = sqlite3_step(stmt);
  if (rc == SQLITE_ROW) rc = copy_column(stmt, 0, out, RF_CURSOR_SIZE);
  return finish(stmt, rc);
}

int rf_store_cursor_set(RFStore *store, RFModule module, const char *cursor)
{
  if (!valid(cursor, RF_CURSOR_SIZE)) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "INSERT INTO cursors VALUES(?1,?2) "
    "ON CONFLICT(module) DO UPDATE SET cursor=excluded.cursor", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, cursor);
  return write_and_finish(stmt, rc);
}

static int store_send_body(RFStore *store, const RFSend *send, const char *body, size_t capacity)
{
  /* A send needs text, or a MESS artwork selection (a standalone sticker has
   * empty text); the two are never both blank. */
  if ((send->module!=RF_MESS && send->module!=RF_FLOOR && send->module!=RF_REC) ||
      !valid(send->operation, sizeof send->operation) || !send->operation[0] ||
      !valid(send->thread, sizeof send->thread) || (!send->thread[0] && send->module != RF_FLOOR) ||
      !valid(body, capacity) || (!body[0] && !send->artwork[0]))
    return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "INSERT INTO outbox(operation,module,thread,body,created,state,artwork) "
    "VALUES(?1,?2,?3,?4,?5,?6,?7) "
    "ON CONFLICT(operation) DO UPDATE SET operation=operation "
    "WHERE module=excluded.module AND thread=excluded.thread "
    "AND body=excluded.body AND created=excluded.created AND artwork=excluded.artwork",
    -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 1, send->operation);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 2, send->module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 3, send->thread);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 4, body);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(stmt, 5, send->created);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 6, RF_QUEUED);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 7, send->artwork);
  rc = write_and_finish(stmt, rc);
  if (rc == SQLITE_OK && sqlite3_changes(store->db) != 1) rc = SQLITE_CONSTRAINT;
  return rc;
}

void rf_operation_id(char operation[RF_OPERATION_SIZE],int64_t created)
{
  unsigned char uuid[16];
  sqlite3_randomness(sizeof uuid,uuid);
  uuid[6]=(uuid[6]&15)|0x40;
  uuid[8]=(uuid[8]&63)|0x80;
  int pos=snprintf(operation,RF_OPERATION_SIZE,"%013lld-",(long long)created*1000);
  for (size_t i=0;i<sizeof uuid;i++) {
    if (i==4 || i==6 || i==8 || i==10) operation[pos++]='-';
    pos+=snprintf(operation+pos,3,"%02x",uuid[i]);
  }
}

int rf_store_send(RFStore *store, const RFSend *send)
{
  return store_send_body(store,send,send->text,sizeof send->text);
}

int rf_store_send_goal(RFStore *store, const RFSend *send, const char *goal)
{
  if (send->module!=RF_FLOOR || send->thread[0] || send->artwork[0]) return SQLITE_RANGE;
  return store_send_body(store,send,goal,RF_GOAL_LIMIT+1);
}

int rf_store_send_state(RFStore *store, const char *operation,
                        RFSendState previous, RFSendState next)
{
  /* The retry edge FAILED -> UNKNOWN re-queues the same durable operation
   * (operationId and payload stay untouched) so the dispatcher runs the
   * SPEC status lookup before any re-dispatch; it never creates a second
   * operation. Everything else keeps the original dispatch graph. */
  if (!(((previous == RF_QUEUED || previous == RF_SENDING || previous == RF_UNKNOWN) && next == RF_SENDING) ||
        (previous == RF_SENDING && next == RF_UNKNOWN) ||
        ((previous == RF_SENDING || previous == RF_UNKNOWN) &&
         (next == RF_ACCEPTED || next == RF_FAILED)) ||
        (previous == RF_FAILED && next == RF_UNKNOWN))) return SQLITE_MISUSE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "UPDATE outbox SET state=?1 WHERE operation=?2 AND state=?3", -1,
    &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, next);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, operation);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 3, previous);
  rc = write_and_finish(stmt, rc);
  if (rc == SQLITE_OK && sqlite3_changes(store->db) != 1) rc = SQLITE_NOTFOUND;
  return rc;
}

/* The partial index excludes the accumulated RF_ACCEPTED receipts. */
int rf_store_outbox_counts(RFStore *store, int *queued, int *unknown, int *failed)
{
  sqlite3_stmt *q=NULL;
  int rc=sqlite3_prepare_v2(store->db,
    "SELECT state,count(*) FROM outbox WHERE state<>3 GROUP BY state",-1,&q,NULL);
  *queued=*unknown=*failed=0;
  if (rc!=SQLITE_OK) return rc;
  while ((rc=sqlite3_step(q))==SQLITE_ROW) {
    int count=sqlite3_column_int(q,1);
    switch (sqlite3_column_int(q,0)) {
      case RF_QUEUED: case RF_SENDING: *queued+=count; break;
      case RF_UNKNOWN: *unknown=count; break;
      case RF_FAILED: *failed=count; break;
    }
  }
  sqlite3_finalize(q);
  return rc==SQLITE_DONE ? SQLITE_OK : rc;
}

/* Resolve a disappeared pending row by operation, never by message text. */
int rf_store_mess_echo(RFStore *store,const char *thread,const char *operation,char echo[RF_ID_SIZE])
{
  sqlite3_stmt *q=NULL;
  int rc=sqlite3_prepare_v2(store->db,
    "SELECT echo FROM outbox WHERE operation=?1 AND module=1 AND thread=?2 AND state=3 AND echo IS NOT NULL",-1,&q,NULL);
  if (rc==SQLITE_OK) rc=BIND_TEXT(q,1,operation);
  if (rc==SQLITE_OK) rc=BIND_TEXT(q,2,thread);
  if (rc==SQLITE_OK) rc=sqlite3_step(q);
  int found=rc==SQLITE_ROW && copy_column(q,0,echo,RF_ID_SIZE)==SQLITE_OK && *echo;
  sqlite3_finalize(q);
  return found;
}

int rf_store_outbox(RFStore *store, RFModule module, const char *thread,
                    RFSend *rows, size_t limit, size_t *count)
{
  sqlite3_stmt *stmt = NULL;
  *count = 0;
  int rc = sqlite3_prepare_v2(store->db,
    "SELECT operation,body,created,state,artwork,EXISTS(SELECT 1 FROM photo_items p WHERE p.operation=outbox.operation) FROM outbox "
    "WHERE module=?1 AND thread=?2 AND (echo IS NULL OR NOT EXISTS "
    "(SELECT 1 FROM entries e WHERE e.module=?1 AND e.thread=?2 AND e.id=outbox.echo)) "
    /* Equal-second sends follow insertion order, not random operation IDs. */
    "ORDER BY created DESC,rowid DESC LIMIT ?3",
    -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK && limit == 0) rc = SQLITE_RANGE;
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 3, (int)limit);
  while (rc == SQLITE_OK && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    RFSend *row = &rows[*count];
    row->art_n = 0;
    row->photo = sqlite3_column_int(stmt,5);
    row->module = module;
    row->created = sqlite3_column_int64(stmt, 2);
    row->status = (RFSendState)sqlite3_column_int(stmt, 3);
    rc = copy_column(stmt, 0, row->operation, sizeof row->operation);
    /* Only this list preview is bounded. Delivery uses the full saved payload. */
    if (rc == SQLITE_OK && module==RF_FLOOR && !*thread &&
        sqlite3_column_bytes(stmt,1)>=(int)sizeof row->text) {
      const unsigned char *body=sqlite3_column_text(stmt,1);
      if (!body) { rc=SQLITE_NOMEM; break; }
      size_t n=sizeof row->text-1;
      while (n && (body[n]&0xc0)==0x80) --n;
      memcpy(row->text,body,n); row->text[n]=0;
    } else if (rc == SQLITE_OK) rc = copy_column(stmt, 1, row->text, sizeof row->text);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 4, row->artwork, sizeof row->artwork);
    if (rc == SQLITE_OK) {
      size_t len = strlen(thread);
      if (len >= sizeof row->thread) rc = SQLITE_RANGE;
      else memcpy(row->thread, thread, len + 1);
    }
    if (rc == SQLITE_OK) ++*count;
  }
  return finish(stmt, rc);
}

/* Bounded outbox projection for list markers: the most urgent unreconciled
 * state among recent rows for one thread. Accepted rows never surface a
 * marker; the window bound keeps the read index-local and O(window). */
int rf_store_thread_send_state(RFStore *store, RFModule module,
                               const char *thread, int64_t since,
                               int *urgent, RFSendState *state)
{
  *urgent = 0;
  if (!valid(thread, RF_ID_SIZE) || !*thread)
    return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "SELECT state FROM outbox WHERE module=?1 AND thread=?2 "
    "AND state<>3 AND created>=?3 ORDER BY state DESC LIMIT 1",
    -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(stmt, 3, since);
  if (rc == SQLITE_OK && sqlite3_step(stmt) == SQLITE_ROW) {
    *state = (RFSendState)sqlite3_column_int(stmt, 0);
    *urgent = 1;
  }
  return finish(stmt, rc);
}

/* Reply inspector: resolve a reply_to target. The lookup is the entries
 * primary key with the id added, so it stays a single index-local read on
 * committed state; the UI thread only ever does this on a tap. */
int rf_store_entry_get(RFStore *store, RFModule module, const char *thread,
                       const char *id, int *found, RFEntry *out)
{
  *found = 0;
  if (!valid(thread, RF_ID_SIZE) || !*thread || !valid(id, RF_ID_SIZE) ||
      !*id)
    return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    ENTRY_COLUMNS ENTRY_COLUMNS2 ENTRY_META ENTRY_SCOPE " AND e.id=?3",
    -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 3, id);
  while (rc == SQLITE_OK && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    RFEntry *row = out;
    rc = key(stmt, &row->key, row->id);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 2, row->author, sizeof row->author);
    if (rc == SQLITE_OK) rc = entry_preview(stmt, row);
    if (rc == SQLITE_OK) doc_preview(store,module,thread,row->id,row);
    if (rc == SQLITE_OK) row->edited = sqlite3_column_int(stmt, 4);
    if (rc == SQLITE_OK) row->redacted = sqlite3_column_int(stmt, 5);
    if (rc == SQLITE_OK) rc = copy_opt_column(stmt, 6, row->thread_root, sizeof row->thread_root);
    if (rc == SQLITE_OK) rc = copy_opt_column(stmt, 7, row->media_kind, sizeof row->media_kind);
    if (rc == SQLITE_OK) rc = copy_opt_column(stmt, 8, row->media_name, sizeof row->media_name);
    if (rc == SQLITE_OK) row->media_available = sqlite3_column_int(stmt, 9);
    if (rc == SQLITE_OK) rc = copy_opt_column(stmt, 10, row->parts, sizeof row->parts);
    if (rc == SQLITE_OK) rc = copy_opt_column(stmt, 11, row->reply_to, sizeof row->reply_to);
    if (rc == SQLITE_OK) rc = card_columns(stmt, row);
    if (rc == SQLITE_OK) *found = 1;
  }
  return finish(stmt, rc);
}
