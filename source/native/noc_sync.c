#include "noc_sync.h"
#include "noc_assets.h"

#include "parts.h"

#include <cJSON.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const cJSON *get(const cJSON *node, const char *key)
{
  return cJSON_GetObjectItemCaseSensitive(node, key);
}

static const char *str(const cJSON *node, const char *key)
{
  return cJSON_GetStringValue(get(node, key));
}
static const char *str_or(const cJSON *node, const char *key)
{
  const char *v = str(node, key);
  return v ? v : "";
}

static int64_t number(const cJSON *node, const char *key)
{
  double value = cJSON_GetNumberValue(get(node, key));
  return isfinite(value) && value >= 0 && value < 9e15 ? (int64_t)value : 0;
}

static int sql(RFStore *db, const char *query)
{
  return sqlite3_exec(db->db, query, NULL, NULL, NULL) == SQLITE_OK;
}

static int by_id(RFStore *db, const char *query, const char *id)
{
  sqlite3_stmt *stmt = NULL;
  int ok = sqlite3_prepare_v2(db->db, query, -1, &stmt, NULL) == SQLITE_OK &&
    sqlite3_bind_text(stmt, 1, id, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
    sqlite3_step(stmt) == SQLITE_DONE;
  sqlite3_finalize(stmt);
  return ok;
}

static int save_target(RFStore *db, RFModule module, const char *id,
                       const char *provider, const char *account, int enabled)
{
  sqlite3_stmt *q = NULL;
  int ok = sqlite3_prepare_v2(db->db, "INSERT INTO noc_targets VALUES(?1,?2,?3,?4,?5) "
    "ON CONFLICT(module,id) DO UPDATE SET provider=excluded.provider,account=excluded.account,"
    "enabled=excluded.enabled WHERE provider!=excluded.provider OR account!=excluded.account "
    "OR enabled!=excluded.enabled", -1, &q, NULL) == SQLITE_OK &&
    sqlite3_bind_int(q, 1, module) == SQLITE_OK &&
    sqlite3_bind_text(q, 2, id, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
    sqlite3_bind_text(q, 3, provider ? provider : "", -1, SQLITE_TRANSIENT) == SQLITE_OK &&
    sqlite3_bind_text(q, 4, account ? account : "", -1, SQLITE_TRANSIENT) == SQLITE_OK &&
    sqlite3_bind_int(q, 5, enabled) == SQLITE_OK && sqlite3_step(q) == SQLITE_DONE;
  sqlite3_finalize(q);
  return ok;
}

static int finish(RFStore *db, int ok)
{
  if (ok && rf_store_commit(db) == SQLITE_OK) return 1;
  (void)rf_store_rollback(db);
  return 0;
}

static int64_t epoch(double value)
{
  if (value > 1e11) value /= 1000.0;
  return (int64_t)value;
}

static int key_ok(const char *key)
{
  return key && strlen(key) == 64 && strspn(key, "0123456789abcdef") == 64;
}

static int utf8_copy(char *out, size_t capacity, const char *text)
{
  if (!text) return 0;
  size_t n = strlen(text);
  if (n >= capacity) {
    n = capacity - 1;
    while (n && ((unsigned char)text[n] & 0xc0) == 0x80) --n;
  }
  memcpy(out, text, n);
  out[n] = 0;
  return 1;
}

static int encode(char *out, size_t capacity, const char *text)
{
  static const char hex[] = "0123456789ABCDEF";
  for (; *text; ++text) {
    unsigned char c = (unsigned char)*text;
    if (strchr("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.~", c)) {
      if (capacity <= 1) return 0;
      *out++ = (char)c;
      --capacity;
    } else {
      if (capacity <= 3) return 0;
      *out++ = '%'; *out++ = hex[c >> 4]; *out++ = hex[c & 15];
      capacity -= 3;
    }
  }
  *out = 0;
  return 1;
}

static int health(long status)
{
  if (status == 401 || status == 403) return RF_UNAUTHORIZED;
  return status ? RF_STALE : RF_OFFLINE;
}

static cJSON *json_status(const RFNoc *noc,const char *path,int *failure,long *status);
#include "document_wire.h"
#include "bunk_sync.h"

static cJSON *json_status(const RFNoc *noc,const char *path,int *failure,long *status)
{
  RFResponse r = {0};
  cJSON *value = NULL;
  if (rf_noc_request(noc, path, NULL, &r) && r.status == 200 && r.data &&
      !memchr(r.data, 0, r.length) && (!strstr(path,"format=doc-v1") || document_json(r.data,r.length))) value = cJSON_ParseWithOpts(r.data, NULL, 1);
  if (status) *status=r.status;
  if (failure && !value) *failure = health(r.status);
  rf_noc_response_free(&r);
  return value;
}

static cJSON *json_poll(const RFNoc *noc,const char *path,int *failure)
{
  return json_status(noc,path,failure,NULL);
}

static cJSON *json_get(const RFNoc *noc, const char *path)
{
  return json_poll(noc, path, NULL);
}

/* Only roots are eligible. The agents array also describes worker-only roles. */
int rf_noc_roots(const RFNoc *noc, RFStore *db)
{
  cJSON *doc=json_get(noc,"/api/roots"), *item, *agent;
  if (!doc) return 0;
  const cJSON *ids=get(doc,"roots"), *agents=get(doc,"agents");
  const char *def=str(doc,"defaultRoot");
  int n=cJSON_GetArraySize(ids), found=0;
  if (!cJSON_IsArray(ids) || n>RF_ROOT_LIMIT || rf_store_begin(db)!=SQLITE_OK) {
    cJSON_Delete(doc); return 0;
  }
  sqlite3_stmt *q=NULL;
  int ok=sql(db,"DELETE FROM noc_roots") && sqlite3_prepare_v2(db->db,
    "INSERT INTO noc_roots(id,name,preferred) VALUES(?1,?2,?3)",-1,&q,NULL)==SQLITE_OK;
  cJSON_ArrayForEach(item,ids) {
    const char *id=cJSON_GetStringValue(item), *name=NULL;
    if (!ok || !id || !*id || strlen(id)>128) { ok=0; break; }
    cJSON_ArrayForEach(agent,agents) {
      if (!strcmp(id,str_or(agent,"id"))) { name=str(agent,"name"); break; }
    }
    int preferred=def && !strcmp(def,id);
    found+=preferred;
    ok=sqlite3_reset(q)==SQLITE_OK && sqlite3_bind_text(q,1,id,-1,SQLITE_TRANSIENT)==SQLITE_OK &&
      sqlite3_bind_text(q,2,name && *name ? name : id,-1,SQLITE_TRANSIENT)==SQLITE_OK &&
      sqlite3_bind_int(q,3,preferred)==SQLITE_OK && sqlite3_step(q)==SQLITE_DONE;
  }
  sqlite3_finalize(q); q=NULL;
  char *data=agents ? cJSON_PrintUnformatted(agents) : NULL;
  ok=ok && (!agents || data) && sqlite3_prepare_v2(db->db,"INSERT OR REPLACE INTO noc_goal_catalog VALUES(1,?1)",-1,&q,NULL)==SQLITE_OK &&
    sqlite3_bind_text(q,1,data ? data : "[]",-1,SQLITE_TRANSIENT)==SQLITE_OK && sqlite3_step(q)==SQLITE_DONE;
  sqlite3_finalize(q); cJSON_free(data); cJSON_Delete(doc);
  if (ok && (!n || found) && rf_store_commit(db)==SQLITE_OK) return 1;
  (void)rf_store_rollback(db); return 0;
}

#include "goal_catalog.h"

static const char *floor_agent_label(const cJSON *agent)
{
  const char *label=str(agent,"rosterStatus");
  return rf_floor_agent_status(label && *label ? label : str(agent,"status"));
}

static void fill_session(RFSession *s, const cJSON *session)
{
  memset(s, 0, sizeof *s);
  const cJSON *managed = get(session, "managed");
  const cJSON *job = get(session, "job");
  const cJSON *digest = get(session, "digest");
  (void)utf8_copy(s->key, sizeof s->key, str(session, "key"));
  (void)utf8_copy(s->title, sizeof s->title, str(session, "title"));
  (void)utf8_copy(s->cwd, sizeof s->cwd, str(session, "cwd"));
  (void)utf8_copy(s->goal, sizeof s->goal, str(session, "goal"));
  (void)utf8_copy(s->prompt, sizeof s->prompt, str(session, "promptPreview"));
  (void)utf8_copy(s->answer, sizeof s->answer, str(session, "answerPreview"));
  s->modified = epoch(number(session, "modified"));
  s->unread = cJSON_IsTrue(get(session, "unread"));
  if (managed) {
    (void)utf8_copy(s->m_status, sizeof s->m_status, floor_agent_label(managed));
    (void)utf8_copy(s->m_kind, sizeof s->m_kind, str(managed, "kind"));
    (void)utf8_copy(s->m_agent, sizeof s->m_agent, str(managed, "agentId"));
    (void)utf8_copy(s->m_parent, sizeof s->m_parent, str(managed, "parentKey"));
    (void)utf8_copy(s->m_run, sizeof s->m_run, str(managed, "runId"));
    (void)utf8_copy(s->m_request, sizeof s->m_request, str(managed, "requestId"));
    s->depth = (int)number(managed, "depth");
    const cJSON *root = get(managed, "isRoot");
    s->is_root = root ? cJSON_IsTrue(root)
                      : s->m_agent[0] && !strcmp(s->m_agent, "agent-001");
  }
  if (job) {
    (void)utf8_copy(s->j_status, sizeof s->j_status, str(job, "status"));
    (void)utf8_copy(s->j_root, sizeof s->j_root, str(job, "rootAgent"));
    (void)utf8_copy(s->j_priority, sizeof s->j_priority, str(job, "priority"));
    (void)utf8_copy(s->j_received, sizeof s->j_received, str(job, "receivedAt"));
    s->cancel = cJSON_IsTrue(get(job, "cancelRequested"));
  }
  if (digest) {
    (void)utf8_copy(s->d_first, sizeof s->d_first, str(digest, "firstActivity"));
    (void)utf8_copy(s->d_last, sizeof s->d_last, str(digest, "lastActivity"));
  }
}

static int save_requests(RFStore *db, const cJSON *requests)
{
  /* An omitted queue means unchanged; a supplied array replaces it. */
  if (!requests) return 1;
  if (!cJSON_IsArray(requests) || !sql(db, "DELETE FROM requests")) return 0;
  const cJSON *item;
  cJSON_ArrayForEach(item, requests) {
    const char *id = str(item, "id");
    RFRequest r;
    memset(&r, 0, sizeof r);
    if (!id || !*id) return 0;
    (void)snprintf(r.id, sizeof r.id, "%s", id);
    (void)snprintf(r.status, sizeof r.status, "%s", str_or(item, "status"));
    (void)snprintf(r.received, sizeof r.received, "%s", str_or(item, "receivedAt"));
    (void)snprintf(r.run, sizeof r.run, "%s", str_or(item, "runId"));
    (void)utf8_copy(r.goal, sizeof r.goal, str(item, "goal") ? str(item, "goal") : str_or(item, "title"));
    (void)utf8_copy(r.root, sizeof r.root, str(item, "root") ? str(item, "root") : str_or(item, "rootAgent"));
    (void)snprintf(r.priority, sizeof r.priority, "%s", str_or(item, "priority"));
    r.cancel = cJSON_IsTrue(get(item, "cancelRequested"));
    if (rf_store_request(db, &r) != SQLITE_OK) return 0;
  }
  return 1;
}

// @relation(RF-SW-HELM-008, scope=line, role=Implementation)
/* Keep the original precision: two messages can arrive in one display second.
 * An active walk keeps its continuation and revisits the head on completion. */
static int schedule_history(RFStore *db, RFModule module, const char *id, int64_t stamp)
{
  sqlite3_stmt *q = NULL;
  int ok = sqlite3_prepare_v2(db->db,
    "INSERT INTO noc_history_jobs(module,id,stamp) VALUES(?1,?2,?3) "
    "ON CONFLICT(module,id) DO UPDATE SET stamp=excluded.stamp,"
    "dirty=(page!=''),due=0 WHERE stamp!=excluded.stamp", -1, &q, NULL) == SQLITE_OK &&
    sqlite3_bind_int(q, 1, module) == SQLITE_OK &&
    sqlite3_bind_text(q, 2, id, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
    sqlite3_bind_int64(q, 3, stamp) == SQLITE_OK && sqlite3_step(q) == SQLITE_DONE;
  sqlite3_finalize(q);
  return ok;
}

// @relation(RF-SW-HELM-025, scope=range_start, role=Implementation)
static int save_retention(RFStore *db,const char *key,const cJSON *session)
{
  const cJSON *keep=get(session,"keepForever");
  if (!keep) return by_id(db,"UPDATE sessions SET deadline=0,keep=NULL WHERE key=?1 AND keep IS NOT NULL",key);
  if (!cJSON_IsBool(keep)) return 0;
  sqlite3_stmt *q=NULL;
  int ok=sqlite3_prepare_v2(db->db,"UPDATE sessions SET deadline=?2,keep=?3 "
    "WHERE key=?1 AND (deadline!=?2 OR keep IS NOT ?3)",
    -1,&q,NULL)==SQLITE_OK && sqlite3_bind_text(q,1,key,-1,SQLITE_TRANSIENT)==SQLITE_OK &&
    sqlite3_bind_int64(q,2,number(session,"deleteAt")/1000)==SQLITE_OK &&
    sqlite3_bind_int(q,3,!!cJSON_IsTrue(keep))==SQLITE_OK && sqlite3_step(q)==SQLITE_DONE;
  sqlite3_finalize(q);
  return ok;
}
// @relation(RF-SW-HELM-025, scope=range_end)

// @relation(RF-SW-HELM-026, scope=range_start, role=Implementation)
/* Keep the old membership until the replacement is complete. In particular,
 * dropping all sessions to load a snapshot must not discard surviving drafts. */
static int floor_retire(RFStore *db)
{
  return sql(db,
    "DELETE FROM floor_gone WHERE id IN (SELECT key FROM sessions);"
    "DELETE FROM chat_heads WHERE module=2 AND thread IN (SELECT id FROM floor_gone);"
    "DELETE FROM chat_flags WHERE module=2 AND thread IN (SELECT id FROM floor_gone);"
    "DELETE FROM noc_statistics WHERE session IN (SELECT id FROM floor_gone);"
    "DELETE FROM floor_view WHERE id IN (SELECT id FROM floor_gone);"
    "DELETE FROM floor_preferences WHERE id IN (SELECT id FROM floor_gone);"
    "DELETE FROM floor_live WHERE NOT EXISTS(SELECT 1 FROM requests WHERE id=floor_live.id);"
    "DELETE FROM floor_lines WHERE section=2 AND NOT EXISTS(SELECT 1 FROM requests WHERE id=floor_lines.owner);"
    "DELETE FROM floor_lines WHERE owner IN (SELECT id FROM floor_gone UNION SELECT job FROM floor_gone) "
      "OR (substr(owner,65,1)=':' AND substr(owner,1,64) IN (SELECT id FROM floor_gone));"
    "DELETE FROM reading WHERE module=2 AND thread IN (SELECT id FROM floor_gone);"
    "DELETE FROM documents WHERE module=2 AND owner IN (SELECT id FROM floor_gone);"
    "DELETE FROM drafts WHERE module=2 AND thread IN (SELECT id FROM floor_gone UNION SELECT 'steer:'||id FROM floor_gone);"
    "CREATE TEMP TABLE IF NOT EXISTS floor_discard(op TEXT PRIMARY KEY);"
    "INSERT INTO floor_discard SELECT o.operation FROM outbox o LEFT JOIN noc_intents n USING(operation) "
      "WHERE o.module=2 AND (o.thread IN (SELECT id FROM floor_gone) OR (o.thread='' AND o.state=3 AND "
      "CASE WHEN json_valid(n.receipt) THEN json_extract(n.receipt,'$.requestId') END NOT IN "
      "(SELECT id FROM requests UNION SELECT m_request FROM sessions WHERE m_request IS NOT NULL)));"
    "DELETE FROM noc_compose_actions WHERE operation IN (SELECT op FROM floor_discard);"
    "DELETE FROM noc_intents WHERE operation IN (SELECT op FROM floor_discard);"
    "DELETE FROM outbox WHERE operation IN (SELECT op FROM floor_discard);"
    "DELETE FROM floor_discard; DELETE FROM floor_gone;");
}
// @relation(RF-SW-HELM-026, scope=range_end)

static int floor_run(RFStore *,const char *,const cJSON *);
static int floor_frame(RFStore *db, const cJSON *value, int snapshot)
{
  const cJSON *rows = get(value, snapshot ? "sessions" : "upserts");
  const cJSON *removed = get(value, "removals");
  const char *cursor = str(value, "cursor");
  if (cJSON_IsTrue(get(value,"more")) || cJSON_IsTrue(get(value,"filtered")) ||
      cJSON_IsTrue(get(value,"partial")) || cJSON_IsFalse(get(value,"complete")) ||
      !cJSON_IsArray(rows) || (snapshot ? !cJSON_IsArray(get(value,"requests")) : !cJSON_IsArray(removed)) ||
      !cursor || !*cursor || strlen(cursor) >= RF_CURSOR_SIZE ||
      rf_store_begin(db) != SQLITE_OK) return 0;
  int reconcile=snapshot || cJSON_GetArraySize(removed)>0 || get(value,"requests")!=NULL;
  int ok=!reconcile || sql(db,"CREATE TEMP TABLE IF NOT EXISTS floor_gone(id TEXT PRIMARY KEY,job TEXT)");
  if (ok && snapshot) ok=sql(db,"INSERT INTO floor_gone SELECT key,m_request FROM sessions;"
    "INSERT OR IGNORE INTO floor_gone(id) SELECT session FROM noc_statistics;"
    "INSERT OR IGNORE INTO floor_gone(id) SELECT id FROM floor_view;"
    "INSERT OR IGNORE INTO floor_gone(id) SELECT id FROM floor_preferences;"
    "INSERT OR IGNORE INTO floor_gone(id) SELECT id FROM threads WHERE module=2;"
    "INSERT OR IGNORE INTO floor_gone(id) SELECT thread FROM outbox WHERE module=2 AND thread!='';"
    "INSERT OR IGNORE INTO floor_gone(id) SELECT thread FROM reading WHERE module=2;"
    "INSERT OR IGNORE INTO floor_gone(id) SELECT DISTINCT owner FROM documents WHERE module=2;"
    "DELETE FROM threads WHERE module=2");
  if (ok && snapshot) ok = sql(db, "DELETE FROM sessions");
  ok = ok && save_requests(db, get(value, "requests"));
  const cJSON *row;
  cJSON_ArrayForEach(row, rows) {
    const cJSON *session = get(row, "session");
    const char *key = str(session, "key");
    char title[RF_TITLE_SIZE];
    if (!ok || !key_ok(key) || !utf8_copy(title, sizeof title, str(session, "title"))) {
      ok = 0; break;
    }
    RFSession full;
    fill_session(&full, session);
    ok = rf_store_thread(db, RF_FLOOR, key, epoch(number(session, "modified")), title) == SQLITE_OK &&
      rf_store_session(db, &full) == SQLITE_OK && save_retention(db,key,session) && floor_run(db,key,session) &&
      schedule_history(db, RF_FLOOR, key, number(session, "modified"));
    /* Confirmation and read changes can advance a feed revision without an append. */
    if (ok && !snapshot) ok=by_id(db,"UPDATE noc_history_jobs SET dirty=(page!=''),due=0 WHERE module=2 AND id=?1",key);
  }
  if (!snapshot) cJSON_ArrayForEach(row, removed) {
    const char *key = cJSON_GetStringValue(row);
    if (!ok || !key_ok(key)) { ok = 0; break; }
    ok = by_id(db,"INSERT OR IGNORE INTO floor_gone VALUES(?1,(SELECT m_request FROM sessions WHERE key=?1))",key) &&
      by_id(db, "DELETE FROM threads WHERE module=2 AND id=?1", key) &&
      by_id(db, "DELETE FROM sessions WHERE key=?1", key) &&
      by_id(db, "DELETE FROM entries WHERE module=2 AND thread=?1", key) &&
      by_id(db, "DELETE FROM noc_targets WHERE module=2 AND id=?1", key) &&
      by_id(db, "DELETE FROM noc_transcripts WHERE id=?1", key) &&
      by_id(db, "DELETE FROM noc_history_jobs WHERE module=2 AND id=?1", key);
  }
  /* Only a full replacement needs an orphan sweep. Deltas use indexed deletes. */
  if (snapshot) ok = ok && sql(db, "DELETE FROM entries WHERE module=2 AND NOT EXISTS "
                "(SELECT 1 FROM threads WHERE module=2 AND id=entries.thread)") &&
    sql(db, "DELETE FROM noc_targets WHERE module=2 AND NOT EXISTS "
            "(SELECT 1 FROM threads WHERE module=2 AND id=noc_targets.id)") &&
    sql(db, "DELETE FROM noc_transcripts WHERE NOT EXISTS "
            "(SELECT 1 FROM threads WHERE module=2 AND id=noc_transcripts.id)") &&
    sql(db, "DELETE FROM noc_history_jobs WHERE module=2 AND NOT EXISTS "
            "(SELECT 1 FROM threads WHERE module=2 AND id=noc_history_jobs.id)");
  if (ok && reconcile) ok=floor_retire(db);
  ok = ok && rf_store_cursor_set(db, RF_FLOOR, cursor) == SQLITE_OK;
  return finish(db, ok);
}

static int floor_poll(const RFNoc *noc, RFStore *db, int *failure)
{
  char cursor[RF_CURSOR_SIZE], encoded[3 * RF_CURSOR_SIZE], path[sizeof encoded + 32];
  if (rf_store_cursor_get(db, RF_FLOOR, cursor) != SQLITE_OK ||
      !encode(encoded, sizeof encoded, cursor)) return 0;
  // NOC closes this one-shot response after the snapshot or replay. A
  // deadline is a failure, not the boundary of a successful poll.
  snprintf(path, sizeof path, "/api/sync?once=1%s%s", *cursor ? "&cursor=" : "", encoded);
  RFResponse r = {0};
  int ok = rf_noc_request(noc, path, NULL, &r) && r.status == 200;
  int reset = 0;
  for (char *frame = r.data, *end; ok && frame && (end = strstr(frame, "\n\n")); frame = end + 2) {
    *end = 0;
    const char *data = strstr(frame, "\ndata: ");
    if (!data) continue;
    if (!strncmp(frame, "event: reset\n", 13)) { reset = 1; continue; }
    int snapshot = !strncmp(frame, "event: snapshot\n", 16);
    if (!snapshot && strncmp(frame, "event: change\n", 14)) continue;
    cJSON *value = cJSON_ParseWithOpts(data + 7, NULL, 1);
    ok = (snapshot || !reset) && floor_frame(db, value, snapshot);
    cJSON_Delete(value);
    if (ok && snapshot) reset = 0;
  }
  if (failure && !ok) *failure = health(r.status);
  rf_noc_response_free(&r);
  return ok && !reset;
}

int rf_noc_floor(const RFNoc *noc, RFStore *db)
{
  return floor_poll(noc, db, NULL);
}

/* Only reconcile removals after a complete, non-stale catalog. Keep ids,
 * not JSON pages, and avoid temporary table writes on unchanged polls. */
typedef struct { char *id; int image; } RoomGrant;
typedef struct { RoomGrant *ids; size_t n, capacity; } RoomSet;

static int remember(RoomSet *rooms, const char *id,int image)
{
  if (rooms->n == rooms->capacity) {
    size_t capacity = rooms->capacity ? rooms->capacity * 2 : 128;
    if (capacity > 8192) return 0; /* API: 64 pages of 100 rooms */
    RoomGrant *ids = realloc(rooms->ids, capacity * sizeof *ids);
    if (!ids) return 0;
    rooms->ids = ids;
    rooms->capacity = capacity;
  }
  char *copy = malloc(strlen(id) + 1);
  if (!copy) return 0;
  rooms->ids[rooms->n++] = (RoomGrant){strcpy(copy,id),image};
  return 1;
}

static void release_rooms(RoomSet *rooms)
{
  for (size_t i = 0; i < rooms->n; ++i) free(rooms->ids[i].id);
  free(rooms->ids);
}

static int room_compare(const void *left, const void *right)
{
  return strcmp(((const RoomGrant *)left)->id,((const RoomGrant *)right)->id);
}

static int reconcile_rooms(RFStore *db, RoomSet *rooms)
{
  if (rooms->n) qsort(rooms->ids, rooms->n, sizeof *rooms->ids, room_compare);
  RoomSet gone = {0};
  sqlite3_stmt *q = NULL;
  int rc = sqlite3_prepare_v2(db->db, "SELECT id FROM threads WHERE module=1 ORDER BY id",
                              -1, &q, NULL);
  size_t i = 0;
  if (rc == SQLITE_OK) while ((rc = sqlite3_step(q)) == SQLITE_ROW) {
    const char *id = (const char *)sqlite3_column_text(q, 0);
    if (!id) break;
    while (i < rooms->n && strcmp(rooms->ids[i].id, id) < 0) ++i;
    if ((i == rooms->n || strcmp(rooms->ids[i].id, id)) && !remember(&gone, id,0)) break;
  }
  sqlite3_finalize(q);
  int ok = rc == SQLITE_DONE;
  for (i = 0; ok && i < gone.n; ++i) {
    const char *id = gone.ids[i].id;
    ok = by_id(db, "DELETE FROM photo_grants WHERE room=?1",id) &&
      by_id(db, "DELETE FROM entries WHERE module=1 AND thread=?1", id) &&
      by_id(db, "DELETE FROM entry_meta WHERE module=1 AND thread=?1", id) &&
      by_id(db, "DELETE FROM reactions WHERE module=1 AND thread=?1", id) &&
      by_id(db, "DELETE FROM thread_replies WHERE module=1 AND thread=?1", id) &&
      by_id(db, "DELETE FROM noc_history_jobs WHERE module=1 AND id=?1", id) &&
      by_id(db, "DELETE FROM noc_targets WHERE module=1 AND id=?1", id) &&
      by_id(db, "DELETE FROM noc_assets WHERE room=?1", id) &&
      by_id(db, "DELETE FROM noc_packs WHERE room=?1", id) &&
      by_id(db, "DELETE FROM noc_pack_assets WHERE room=?1", id) &&
      by_id(db, "DELETE FROM threads WHERE module=1 AND id=?1", id);
  }
  release_rooms(&gone);
  // @relation(RF-SW-HELM-027, scope=line, role=Implementation)
  /* Publish grants only after the final authoritative page. */
  sqlite3_stmt *grant=NULL,*revoke=NULL;
  ok=ok && sqlite3_prepare_v2(db->db,"INSERT INTO photo_grants SELECT id,provider,account FROM noc_targets "
    "WHERE module=1 AND id=?1 AND provider<>'' AND account<>'' ON CONFLICT(room) DO UPDATE SET "
    "provider=excluded.provider,account=excluded.account WHERE provider<>excluded.provider OR account<>excluded.account",
    -1,&grant,NULL)==SQLITE_OK && sqlite3_prepare_v2(db->db,"DELETE FROM photo_grants WHERE room=?1",-1,&revoke,NULL)==SQLITE_OK;
  for (i=0;ok && i<rooms->n;i++) {
    sqlite3_stmt *s=rooms->ids[i].image ? grant : revoke;
    ok=(!i || strcmp(rooms->ids[i-1].id,rooms->ids[i].id)) && sqlite3_reset(s)==SQLITE_OK &&
      sqlite3_bind_text(s,1,rooms->ids[i].id,-1,SQLITE_STATIC)==SQLITE_OK && sqlite3_step(s)==SQLITE_DONE;
  }
  sqlite3_finalize(grant); sqlite3_finalize(revoke);
  return ok && sql(db,
    "DELETE FROM noc_assets WHERE room GLOB 'line-*' AND room NOT IN (SELECT pack_scope FROM threads WHERE module=1);"
    "DELETE FROM noc_packs WHERE room GLOB 'line-*' AND room NOT IN (SELECT pack_scope FROM threads WHERE module=1);"
    "DELETE FROM noc_pack_assets WHERE room GLOB 'line-*' AND room NOT IN (SELECT pack_scope FROM threads WHERE module=1);");
}

// @relation(RF-SW-HELM-013, scope=line, role=Implementation)
static int stage_pack_scope(RFStore *db, const char *room, const cJSON *row)
{
  const char *scope = str_or(row, "packScope");
  if (*scope && !rf_pack_scope_valid(scope)) return 0;
  if (*scope) {
    char old[RF_ID_SIZE];
    rf_store_pack_scope(db, room, old);
    if (!*old && (!by_id(db,"DELETE FROM noc_assets WHERE room=?1 AND substr(event,1,5)='pack:'",room) ||
        !by_id(db,"DELETE FROM noc_assets WHERE room=?1 AND kind IN (3,4)",room) ||
        !by_id(db,"DELETE FROM noc_packs WHERE room=?1",room) ||
        !by_id(db,"DELETE FROM noc_pack_assets WHERE room=?1",room))) return 0;
  }
  const char *mode=str_or(row,"artworkMode");
  int delivery=!cJSON_IsTrue(get(row,"sendArtwork")) ? -1 :
    !strcmp(mode,"image") ? 1 : !*mode || !strcmp(mode,"line") ? 0 : -1;
  return rf_store_pack_scope_set(db, room, scope, delivery)==SQLITE_OK &&
    (delivery<0 || rf_asset_schedule(db, *scope ? scope : room, "", -2, RF_CATALOG));
}

// @relation(RF-SW-HELM-008, scope=line, role=Implementation)
#include "chat_receipts.h"
static int mess_pages(const RFNoc *noc, RFStore *db, RoomSet *rooms, int *failure)
{
  char cursor[3 * RF_ID_SIZE] = "";
  int authoritative = 1;
  int64_t version = 0;
  for (int page = 0; page < 64; ++page) {
    char path[sizeof cursor + 40];
    snprintf(path, sizeof path, "/api/mess/conversations%s%s", *cursor ? "?after=" : "", cursor);
    cJSON *value = json_poll(noc, path, failure);
    const cJSON *rows = get(value, "conversations"), *row;
    if (!page) version = number(value, "updatedAt");
    if (cJSON_IsTrue(get(value, "stale")) || version != number(value, "updatedAt"))
      authoritative = 0;
    const cJSON *continuation = get(value, "next");
    int ok = cJSON_IsArray(rows) && (!continuation || cJSON_IsNull(continuation) ||
      cJSON_IsString(continuation)) && rf_store_begin(db) == SQLITE_OK;
    if (ok) {
      cJSON_ArrayForEach(row, rows) {
        char title[RF_TITLE_SIZE];
        const char *id = str(row, "id");
        if (!id || !*id || strlen(id) >= RF_ID_SIZE || !remember(rooms,id,cJSON_IsTrue(get(row,"sendImage"))) ||
            !utf8_copy(title, sizeof title, str(row, "title")) ||
            rf_store_thread(db, RF_MESS, id, epoch(number(row, "timestamp")), title) != SQLITE_OK ||
            (authoritative && !mess_receipts(db,id,row)) ||
            !schedule_history(db, RF_MESS, id, number(row, "historyRevision") ?
                              number(row, "historyRevision") : number(row, "timestamp")) ||
            !save_target(db, RF_MESS, id, str(row, "provider"), str(row, "account"),
                         cJSON_IsTrue(get(row, "sendText")) && str(row, "provider") && str(row, "account")) ||
            !stage_pack_scope(db, id, row) ||
            rf_store_thread_meta(db, RF_MESS, id,
                                 !strcmp(str_or(row, "service"), "sms") ? "sms" : str_or(row, "provider"),
                                 str_or(row, "kind"),
                                 cJSON_IsBool(get(row, "unread")) ? cJSON_IsTrue(get(row, "unread")) :
                                 RF_UNREAD_LOCAL) != SQLITE_OK) {
          ok = 0; break;
        }
      }
      if (ok && authoritative && !*str_or(value, "next")) ok = reconcile_rooms(db, rooms);
      ok = finish(db, ok);
    }
    const char *next = str(value, "next");
    char previous[sizeof cursor];
    memcpy(previous, cursor, strlen(cursor) + 1);
    ok = ok && encode(cursor, sizeof cursor, next ? next : "") &&
      (!*cursor || strcmp(cursor, previous));
    cJSON_Delete(value);
    if (!ok || !*cursor) return ok && (authoritative || !failure);
  }
  return 0;
}

/* @relation(RF-SW-HELM-006, scope=line, role=Implementation) */
static const char *mail_sender(const cJSON *message)
{
  const cJSON *from = get(message, "from");
  if (cJSON_IsArray(from)) from = cJSON_GetArrayItem(from, 0);
  return cJSON_IsString(from) ? from->valuestring : str_or(from, "email");
}

/* Keep cached and on-demand envelope projections interchangeable. */
static void mail_subtitle(char out[RF_TITLE_SIZE],const cJSON *row)
{
  sqlite3_snprintf(RF_TITLE_SIZE,out,"%s%.10s  %!.120s",cJSON_IsTrue(get(row,"seen")) ? "" : "Unread  ",
    str_or(row,"date"),mail_sender(row));
}

#include "mail_sync.h"
#include "mail_action.h"
#include "rec_sync.h"

/* Keep explicit reads for cold starts, remote accounts and archive misses. */
int rf_noc_mail(const RFNoc *noc, RFStore *db, const RFMailQuery *q)
{
  if (q->kind==MAIL_LIST && q->key[0]=='@' && key_ok(q->key+1))
    return mail_fetch(db,noc,q->key+1,NULL,NULL)>0 ? 2 : 0;
  char account[3*RF_ID_SIZE], folder[3*RF_ID_SIZE], key[3*RF_ID_SIZE];
  if (!encode(account,sizeof account,q->account) || !encode(folder,sizeof folder,q->folder) ||
      !encode(key,sizeof key,q->key)) return 0;
  const char *field;
  char *path;
  switch (q->kind) {
    case MAIL_ACCOUNTS:
      field = "accounts"; path = sqlite3_mprintf("/api/mess/mail/accounts"); break;
    case MAIL_FOLDERS:
      field = "mailboxes"; path = sqlite3_mprintf("/api/mess/mail/mailboxes?account=%s",account); break;
    case MAIL_LIST:
      field = "messages";
      path = sqlite3_mprintf("/api/mess/mail/list?account=%s&mailbox=%s%s%s",account,folder,*key ? "&page=" : "",key); break;
    case MAIL_READ:
      // @relation(RF-SW-HELM-006, RF-SW-MAIL-DOC-001, scope=line, role=Implementation)
      if (q->thread) return rf_noc_mail_thread(noc,db,q->account,q->key) ? 2 : 0;
      field = NULL;
      path = sqlite3_mprintf("/api/mess/mail/read?account=%s&mailbox=%s&id=%s&format=doc-v1",account,folder,key); break;
    default: return 0;
  }
  if (!field) {
    int ok=mail_read(noc,db,path,q,q->account,NULL);
    sqlite3_free(path);
    return ok ? 2 : 0;
  }
  cJSON *doc=path ? json_get(noc,path) : NULL;
  sqlite3_free(path);
  const cJSON *rows = get(doc,field);
  if (!cJSON_IsArray(rows) ||
      number(doc,"errorCount") || cJSON_GetArraySize(rows) > 4096 ||
      rf_store_begin(db) != SQLITE_OK) { cJSON_Delete(doc); return 0; }
  sqlite3_stmt *s = NULL;
  int ok = sql(db,"CREATE TABLE IF NOT EXISTS helm_mail_page(id TEXT,title TEXT,subtitle TEXT);DELETE FROM helm_mail_page") &&
    sqlite3_prepare_v2(db->db,"INSERT INTO helm_mail_page VALUES(?,?,?)",-1,&s,NULL) == SQLITE_OK;
  const cJSON *row;
  cJSON_ArrayForEach(row,rows) {
    const char *id = str(row,q->kind == MAIL_ACCOUNTS ? "name" : "id");
    const char *title = str_or(row,q->kind == MAIL_LIST ? "subject" : "name");
    if (q->kind==MAIL_ACCOUNTS && *str_or(row,"displayName")) title=str_or(row,"displayName");
    char subtitle[RF_TITLE_SIZE];
    if (q->kind == MAIL_LIST) mail_subtitle(subtitle,row);
    else if (q->kind==MAIL_ACCOUNTS) utf8_copy(subtitle,sizeof subtitle,cJSON_IsTrue(get(row,"local")) ? "local" : "remote");
    else utf8_copy(subtitle,sizeof subtitle,str_or(row,"role"));
    if (!ok || !id || !*id || strlen(id) >= RF_ID_SIZE) { ok = 0; break; }
    ok = sqlite3_bind_text(s,1,id,-1,SQLITE_TRANSIENT) == SQLITE_OK &&
      sqlite3_bind_text(s,2,*title ? title : "(No subject)",-1,SQLITE_TRANSIENT) == SQLITE_OK &&
      sqlite3_bind_text(s,3,subtitle,-1,SQLITE_TRANSIENT) == SQLITE_OK &&
      sqlite3_step(s) == SQLITE_DONE && sqlite3_reset(s) == SQLITE_OK;
  }
  const char *next = str_or(doc,"nextPage");
  if (ok && q->kind == MAIL_LIST && *next) {
    sqlite3_clear_bindings(s);
    ok = strlen(next) < RF_ID_SIZE && sqlite3_bind_text(s,1,next,-1,SQLITE_TRANSIENT) == SQLITE_OK && sqlite3_step(s) == SQLITE_DONE;
  }
  sqlite3_finalize(s);
  cJSON_Delete(doc);
  return finish(db,ok);
}

int rf_noc_mess(const RFNoc *noc, RFStore *db)
{
  RoomSet rooms = {0};
  int ok = mess_pages(noc, db, &rooms, NULL);
  release_rooms(&rooms);
  return ok;
}

static int transcript_get(RFStore *db, const char *id, char *cursor, long long *offset, int *tier)
{
  sqlite3_stmt *q = NULL;
  int ok = sqlite3_prepare_v2(db->db, "SELECT cursor,older,tier FROM noc_transcripts WHERE id=?1",
                              -1, &q, NULL) == SQLITE_OK &&
           sqlite3_bind_text(q, 1, id, -1, SQLITE_TRANSIENT) == SQLITE_OK;
  if (ok) {
    int result = sqlite3_step(q);
    ok = result == SQLITE_DONE;
    if (result == SQLITE_ROW) {
      const char *saved = (const char *)sqlite3_column_text(q, 0);
      *tier = sqlite3_column_int(q, 2);
      ok = saved && strlen(saved) < RF_CURSOR_SIZE && *tier >= 1 && *tier <= 4;
      if (ok) { memcpy(cursor, saved, strlen(saved) + 1); *offset = sqlite3_column_int64(q, 1); }
    }
  }
  sqlite3_finalize(q);
  return ok;
}

int rf_noc_tier(RFStore *db, const char *key)
{
  /* Tier is presentation authority; cursor validity belongs to backfill.
   * Cursor-only writes deliberately do not advance the FLOOR generation. */
  sqlite3_stmt *q = NULL;
  int tier = 2;
  if (sqlite3_prepare_v2(db->db, "SELECT tier FROM noc_transcripts WHERE id=?1", -1, &q, NULL) == SQLITE_OK &&
      sqlite3_bind_text(q, 1, key, -1, SQLITE_TRANSIENT) == SQLITE_OK && sqlite3_step(q) == SQLITE_ROW &&
      sqlite3_column_type(q, 0) == SQLITE_INTEGER) {
    sqlite3_int64 saved = sqlite3_column_int64(q, 0);
    if (saved >= 1 && saved <= 4) tier = (int)saved;
  }
  sqlite3_finalize(q);
  return tier;
}

static int transcript_set(RFStore *db, const char *id, const char *cursor, long long offset, int tier)
{
  sqlite3_stmt *q = NULL;
  int ok = cursor && *cursor && strlen(cursor) < RF_CURSOR_SIZE &&
    sqlite3_prepare_v2(db->db, "INSERT INTO noc_transcripts(id,cursor,older,tier) VALUES(?1,?2,?3,?4) "
      "ON CONFLICT(id) DO UPDATE SET cursor=excluded.cursor,older=excluded.older,tier=excluded.tier "
      "WHERE cursor!=excluded.cursor OR older!=excluded.older OR tier!=excluded.tier", -1, &q, NULL) == SQLITE_OK &&
    sqlite3_bind_text(q, 1, id, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
    sqlite3_bind_text(q, 2, cursor, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
    sqlite3_bind_int64(q, 3, offset) == SQLITE_OK && sqlite3_bind_int(q, 4, tier) == SQLITE_OK &&
    sqlite3_step(q) == SQLITE_DONE;
  sqlite3_finalize(q);
  return ok;
}

/* MESS reactions, fetched on the worker and staged with the history page.
 * Every bound is fixed so neither the worker loop nor the committed
 * projection can grow without limit; the render loop reads reactions back
 * from SQLite only and never fetches or parses them itself. */
#define REACTION_CAP 96       /* reaction rows staged per history page */
#define REACTION_MSG_CAP 32   /* messages per page probed for reactions */
#define REACTION_ITEM_CAP 16  /* reactions kept per message */
#define REACTION_PAGE_CAP 3   /* relation pages followed per message */

typedef struct {
  char entry[RF_ID_SIZE];
  char id[RF_ID_SIZE];
  char sender[RF_TITLE_SIZE];
  char key[RF_SMALL_SIZE];
} RFPending;

/* Fetch the reactions for one message event into pending. Returns 1 when at
 * least one relations page was retrieved, so an empty result legitimately
 * clears stale rows; returns 0 on a transport/parse failure and the caller
 * then leaves that message's committed reactions untouched. Worker thread. */
static int fetch_message_reactions(const RFNoc *noc, const char *thread,
                                   const char *event, RFPending *pending,
                                   size_t *pending_n, size_t cap)
{
  char target[3 * RF_ID_SIZE], enc[3 * RF_ID_SIZE];
  char cursor[RF_CURSOR_SIZE] = "", encoded[3 * RF_CURSOR_SIZE];
  size_t added = 0;
  int fetched = 0;
  if (!encode(target, sizeof target, thread) || !encode(enc, sizeof enc, event))
    return 0;
  for (int page = 0; page < REACTION_PAGE_CAP && added < REACTION_ITEM_CAP &&
       *pending_n < cap; ++page) {
    char path[4096];
    if (!encode(encoded, sizeof encoded, cursor)) return fetched;
    int n = snprintf(path, sizeof path,
                     "/api/mess/relations?id=%s&event=%s&kind=reactions&format=doc-v1",
                     target, enc);
    if (n < 0 || (size_t)n >= sizeof path) return fetched;
    if (*cursor) {
      n += (int)snprintf(path + n, sizeof path - (size_t)n, "&from=%s", encoded);
      if (n < 0 || (size_t)n >= sizeof path) return fetched;
    }
    cJSON *value = json_get(noc, path);
    const cJSON *items = get(value, "items");
    if (!cJSON_IsArray(items)) { cJSON_Delete(value); break; }
    fetched = 1;
    const cJSON *item;
    cJSON_ArrayForEach(item, items) {
      if (added >= REACTION_ITEM_CAP || *pending_n >= cap) break;
      const char *rid = str(item, "id"), *key = str(item, "key");
      if (!rid || !*rid || !key || !*key) continue;
      RFPending *slot = &pending[*pending_n];
      if (!utf8_copy(slot->entry, sizeof slot->entry, event) ||
          !utf8_copy(slot->id, sizeof slot->id, rid) ||
          !utf8_copy(slot->key, sizeof slot->key, key)) continue;
      (void)utf8_copy(slot->sender, sizeof slot->sender, str(item, "sender"));
      ++*pending_n; ++added;
    }
    const char *next = str(value, "next");
    /* Copy the cursor while the JSON tree is still alive: reading it after
     * cJSON_Delete is a use-after-free. */
    int more = next && *next && strcmp(next, cursor) &&
      strlen(next) < sizeof cursor;
    if (more) memcpy(cursor, next, strlen(next) + 1);
    cJSON_Delete(value);
    if (!more) break;
  }
  return fetched;
}

/* MESS thread replies, fetched on the worker and staged with the history
 * page under the same fixed budgets as the reactions above, so neither the
 * worker loop nor the committed projection can grow without limit; the
 * render loop reads replies back from SQLite only and never fetches or
 * parses them itself. */
#define THREAD_CAP 96        /* reply rows staged per history page */
#define THREAD_MSG_CAP 32    /* roots per page probed for thread replies */
#define THREAD_ITEM_CAP 16   /* replies kept per root */
#define THREAD_PAGE_CAP 3    /* relation pages followed per root */

#include "history_documents.h"
#include "floor_projection.h"
#include "floor_usage.h"

typedef struct {
  char root[RF_ID_SIZE];
  cJSON *item;
} RFReplyPending;

static void release_replies(RFReplyPending *rows, size_t n)
{
  for (size_t i = 0; i < n; ++i) cJSON_Delete(rows[i].item);
  free(rows);
}

/* Fetch the thread replies under one root event into pending. Returns 1
 * when at least one relations page was retrieved, so an empty result
 * legitimately clears stale rows; returns 0 on a transport/parse failure
 * and the caller then leaves that root's committed replies untouched.
 * Worker thread. */
static int fetch_thread_replies(const RFNoc *noc, const char *thread,
                                const char *root, RFReplyPending *pending,
                                size_t *pending_n, size_t cap, size_t *remaining,long *status)
{
  char target[3 * RF_ID_SIZE], enc[3 * RF_ID_SIZE];
  char cursor[RF_CURSOR_SIZE] = "", encoded[3 * RF_CURSOR_SIZE];
  size_t added = 0;
  int fetched = 0;
  if (!encode(target, sizeof target, thread) || !encode(enc, sizeof enc, root))
    return 0;
  for (int page = 0; page < THREAD_PAGE_CAP && added < THREAD_ITEM_CAP &&
       *pending_n < cap; ++page) {
    char path[4096];
    if (!encode(encoded, sizeof encoded, cursor)) return fetched;
    int n = snprintf(path, sizeof path,
                     "/api/mess/relations?id=%s&event=%s&kind=thread&format=doc-v1",
                     target, enc);
    if (n < 0 || (size_t)n >= sizeof path) return fetched;
    if (*cursor) {
      n += (int)snprintf(path + n, sizeof path - (size_t)n, "&from=%s", encoded);
      if (n < 0 || (size_t)n >= sizeof path) return fetched;
    }
    cJSON *value = json_get(noc, path);
    const cJSON *items = get(value, "items");
    if (!cJSON_IsArray(items) || cJSON_IsTrue(get(value,"stale"))) { cJSON_Delete(value); return 0; }
    fetched = 1;
    const cJSON *item;
    cJSON_ArrayForEach(item, items) {
      if (added >= THREAD_ITEM_CAP || *pending_n >= cap) break;
      RFReplyPending *slot=&pending[*pending_n];
      if (!str(item,"sender") || !history_documents(noc,RF_MESS,thread,item,0,0,remaining,status,"") ||
          !utf8_copy(slot->root,sizeof slot->root,root) || !(slot->item=cJSON_Duplicate(item,1))) {
        cJSON_Delete(value);
        return 0;
      }
      ++*pending_n; ++added;
    }
    const char *next = str(value, "next");
    /* Copy the cursor before cJSON_Delete frees the tree the pointer
     * refers to. */
    int more = next && *next && strcmp(next, cursor) &&
      strlen(next) < sizeof cursor;
    if (more) memcpy(cursor, next, strlen(next) + 1);
    cJSON_Delete(value);
    if (!more) break;
  }
  return fetched;
}

typedef struct {
  sqlite3_int64 row, now;
  int refresh, more;
  char page[RF_CURSOR_SIZE], head[RF_ID_SIZE], newest[RF_ID_SIZE];
  const char *next;
} HistoryJob;

/* A completed job remains as a watermark. Move continuations to the tail
 * within the same second so a large transcript cannot monopolize the worker. */
static int checkpoint(RFStore *db, const HistoryJob *job, int failed)
{
  sqlite3_stmt *q = NULL;
  const char *query = failed ? "UPDATE noc_history_jobs SET due=?2+30 WHERE rowid=?1" :
    "UPDATE noc_history_jobs SET rowid=(SELECT max(rowid)+1 FROM noc_history_jobs),"
    "due=CASE WHEN ?3!='' OR dirty THEN ?2 ELSE -1 END,"
    "dirty=CASE WHEN ?3='' THEN 0 ELSE dirty END,page=?3,newest=?4,"
    "head=CASE WHEN ?3='' THEN ?4 ELSE head END WHERE rowid=?1";
  int ok = sqlite3_prepare_v2(db->db, query, -1, &q, NULL) == SQLITE_OK &&
    sqlite3_bind_int64(q, 1, job->row) == SQLITE_OK &&
    sqlite3_bind_int64(q, 2, job->now) == SQLITE_OK &&
    (failed || (sqlite3_bind_text(q, 3, job->next, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
                sqlite3_bind_text(q, 4, job->newest, -1, SQLITE_TRANSIENT) == SQLITE_OK)) &&
    sqlite3_step(q) == SQLITE_DONE && sqlite3_changes(db->db) == 1;
  sqlite3_finalize(q);
  return ok;
}

/* Check inside the write transaction: a selection or a stale response is not
 * authority to recreate a thread removed by a newer list commit. */
static int floor_present(RFStore *db,const char *id)
{
  sqlite3_stmt *q=NULL;
  int ok=sqlite3_prepare_v2(db->db,"SELECT 1 FROM sessions WHERE key=?1 UNION ALL "
    "SELECT 1 FROM threads WHERE module=2 AND id=?1 UNION ALL "
    "SELECT 1 WHERE NOT EXISTS(SELECT 1 FROM cursors WHERE module=2) LIMIT 1",-1,&q,NULL)==SQLITE_OK &&
    sqlite3_bind_text(q,1,id,-1,SQLITE_TRANSIENT)==SQLITE_OK && sqlite3_step(q)==SQLITE_ROW;
  sqlite3_finalize(q);
  return ok;
}

static int save_history(RFStore *db, const RFNoc *noc, RFModule module,
                        const char *thread, const cJSON *document,
                        int replace, long long older, HistoryJob *job, int tier,long *status,
                        RFFloorAccess view,const char *filters)
{
  const cJSON *rows = get(document, module == RF_FLOOR ? "entries" : "messages");
  /* Never stage another branch's cards or document continuations under a pin. */
  if (!cJSON_IsArray(rows) || (view.tip && number(document,"tip")!=view.tip)) return 0;
  if (module==RF_MESS) {
    const cJSON *message;
    cJSON_ArrayForEach(message,rows) {
      const char *id=str_or(message,"id");
      if (*id && strlen(id)<RF_ID_SIZE && cJSON_IsTrue(get(message,"redacted")) &&
          !tombstone(db,thread,id) && (rf_store_begin(db)!=SQLITE_OK ||
          !finish(db,forget_event(db,thread,id,1)))) return 0;
    }
  }
  size_t remaining_bytes=32u*1024u*1024u;
  int64_t prior=0;
  unsigned card=0;
  const cJSON *record;
  cJSON_ArrayForEach(record,rows) {
    int64_t line=number(record,"line");
    card=line==prior ? card+1 : 0;
    prior=line;
    if (!history_documents(noc,module,thread,record,tier,card,&remaining_bytes,status,filters)) return 0;
  }
  /* Fetch MESS reactions on the worker before opening the staging
   * transaction, mirroring how parts and reply targets are prepared ahead of
   * the commit. A failed relations fetch leaves that message's committed
   * reactions untouched instead of failing the whole history page. */
  RFPending *pending = NULL;
  size_t pending_n = 0;
  const char *fetched_ids[REACTION_MSG_CAP];
  size_t fetched_n = 0;
  /* Background pages must not fan out into two HTTP probes per event. */
  if (!job && module == RF_MESS) {
    pending = calloc(REACTION_CAP, sizeof *pending);
    if (!pending) return 0;
    const cJSON *msg;
    int probed = 0;
    cJSON_ArrayForEach(msg, rows) {
      if (probed >= REACTION_MSG_CAP || pending_n >= REACTION_CAP) break;
      const char *id = str(msg, "id");
      if (!id || id[0] != '$') continue;
      ++probed;
      if (fetch_message_reactions(noc, thread, id, pending, &pending_n,
                                  REACTION_CAP) && fetched_n < REACTION_MSG_CAP)
        fetched_ids[fetched_n++] = id;
    }
  }
  /* Thread replies: probe the roots this page references — a message's
   * threadRoot when present, else the message itself — on the worker before
   * the staging transaction, mirroring the reactions budget. Duplicate
   * roots are fetched once; a failed relations fetch leaves each root's
   * committed replies untouched instead of failing the whole history page. */
  RFReplyPending *replies = NULL;
  size_t replies_n = 0;
  const char *fetched_roots[THREAD_MSG_CAP];
  size_t fetched_roots_n = 0;
  if (!job && module == RF_MESS) {
    replies = calloc(THREAD_CAP, sizeof *replies);
    if (!replies) { free(pending); return 0; }
    const char *roots[THREAD_MSG_CAP];
    size_t root_n = 0;
    const cJSON *msg;
    cJSON_ArrayForEach(msg, rows) {
      if (root_n >= THREAD_MSG_CAP || replies_n >= THREAD_CAP) break;
      const char *id = str(msg, "id");
      if (!id || id[0] != '$') continue;
      const char *root = str(msg, "threadRoot");
      if (!root || !*root) root = id;
      int seen = 0;
      for (size_t i = 0; i < root_n; ++i)
        if (!strcmp(roots[i], root)) { seen = 1; break; }
      if (!seen) roots[root_n++] = root;
    }
    size_t remaining = 8u * 1024u * 1024u;
    for (size_t i = 0; i < root_n; ++i) {
      if (replies_n >= THREAD_CAP) break;
      size_t before=replies_n;
      size_t budget=remaining;
      for (int attempt=0;attempt<2;++attempt) {
        long reply_status=0;
        if (fetch_thread_replies(noc,thread,roots[i],replies,&replies_n,
                                 THREAD_CAP,&remaining,&reply_status)) {
          fetched_roots[fetched_roots_n++]=roots[i];
          break;
        }
        while (replies_n>before) cJSON_Delete(replies[--replies_n].item);
        if (reply_status!=409) break;
        /* A changed piece invalidates the root's entire staged sequence. */
        remaining=budget;
      }
    }
  }
  if (rf_store_begin(db) != SQLITE_OK) { free(pending); release_replies(replies, replies_n); return 0; }
  int ok = (module!=RF_FLOOR || floor_present(db,thread)) &&
    (!replace || by_id(db, "DELETE FROM entries WHERE module=2 AND thread=?1", thread));
  if (module == RF_FLOOR) ok = ok && floor_detail(db,thread,document,view);
  const cJSON *item;
  int64_t last_line = 0;
  const int64_t now = time(NULL);
  unsigned ordinal = 0;
  cJSON_ArrayForEach(item, rows) {
    char floor_id[32], author[RF_TITLE_SIZE];
    const char *id = str(item, "id"), *name = str(item, "sender");
    const char *body = str(item, "text");
    int64_t time = number(item, "timestamp");
    if (module == RF_FLOOR) {
      time = number(item, "line");
      ordinal = time == last_line ? ordinal + 1 : 0;
      last_line = time;
      snprintf(floor_id, sizeof floor_id, "%lld:%06u", (long long)time, ordinal);
      id = time > 0 ? floor_id : NULL;
      name = str(item, "title");
      /* Never flatten independent Markdown contexts into one parser input. */
      body = str_or(item,"context");
    } else if (cJSON_IsTrue(get(item,"redacted"))) body="";
    else if (id && tombstone(db,thread,id)) continue;
    ok = ok && id && utf8_copy(author, sizeof author, name) &&
      rf_store_entry(db, module, thread, id, time, author,
                     body ? body : "[Non-text message]") == SQLITE_OK;
    if (ok) ok=publish_history(db,module,thread,id,item,tier);
    if (module==RF_MESS && cJSON_IsTrue(get(item,"redacted"))) continue;
    if (ok && module == RF_FLOOR) {
      char kind[24] = "", context[RF_TITLE_SIZE] = "";
      (void)utf8_copy(kind, sizeof kind, str(item, "kind"));
      (void)utf8_copy(context, sizeof context, str(item, "context"));
      const char *ref=str_or(item,!strcmp(kind,"report") ? "returnedBy" : "delegationId");
      const char *actor=str_or(item,"actor"),*part=str_or(item,"partKey");
      ok = strlen(actor)<12 && strlen(ref)<RF_SMALL_SIZE && strlen(part)<48 &&
           mail_sql(db,"UPDATE entries SET actor=%Q,agent_ref=%Q,source_part=%Q WHERE module=2 AND thread=%Q AND id=%Q "
             "AND (actor!=%Q OR agent_ref!=%Q OR source_part!=%Q)",actor,ref,part,thread,id,actor,ref,part) &&
           floor_card_info(db,thread,id,item) &&
           rf_store_floor_card(db, thread, id, kind, context, rf_iso_ms(str(item, "timestamp")),
                               cJSON_IsTrue(get(item, "failed"))) == SQLITE_OK;
    }
    if (!ok) break;
    if (module == RF_MESS && ok) {
      ok = rf_store_owner(db, thread, NULL, id, cJSON_IsTrue(get(item, "fromMe"))) == SQLITE_OK;
      if (!ok) break;
      const cJSON *media = get(item, "media");
      const cJSON *parts = get(item, "parts");
      int edited = cJSON_IsTrue(get(item, "edited"));
      int redacted = cJSON_IsTrue(get(item, "redacted"));
      const char *thread_root = str(item, "threadRoot");
      const char *reply_to = str(item, "replyTo");
      /* Always overwrite obsolete parts and media, including plain edits. */
      {
        char kind[RF_SMALL_SIZE] = "", name[RF_TITLE_SIZE] = "";
        (void)utf8_copy(kind, sizeof kind, media ? str(media, "kind") : NULL);
        (void)utf8_copy(name, sizeof name, media ? str(media, "name") : NULL);
        /* Encode parts once here so the render loop never parses JSON. */
        char flat[RF_TEXT_SIZE];
        RFPartsOut parts_out;
        /* Keep artwork indices even when text exceeds the flat preview.
         * Full text lives in documents; an empty text slot still counts. */
        for (int compact=0;compact<=1;++compact) {
          rf_parts_init(&parts_out,flat,sizeof flat);
          const cJSON *part;
          cJSON_ArrayForEach(part,parts) {
            const char *emoji=str(part,"emoji");
            int rc=emoji ? rf_parts_add_emoji(&parts_out,emoji,cJSON_IsTrue(get(part,"available"))) :
              rf_parts_add_text(&parts_out,compact ? "" : str_or(get(part,"document"),"markdown"));
            if (rc) break;
          }
          if (!part) break;
          flat[0]=0; /* Never paint a partial sequence. */
        }
        ok = rf_store_entry_meta(db, module, thread, id, edited, redacted,
                                 thread_root ? thread_root : "", kind, name,
                                 media && cJSON_IsTrue(get(media, "available")),
                                 flat, reply_to ? reply_to : "") == SQLITE_OK;
        if (ok && !redacted && id[0] == '$' && strlen(id) < 512) {
          if (cJSON_IsTrue(get(media, "available"))) {
            if (!strcmp(kind, "sticker")) ok = rf_asset_schedule(db, thread, id, -1, RF_VISUAL);
            else if (!strcmp(kind, "image")) ok = rf_asset_schedule_photo(db, thread, id, time, now);
          }
          int index = 0;
          const cJSON *part;
          cJSON_ArrayForEach(part, parts) {
            if (!ok || index >= 64) break;
            if (str(part, "emoji") && cJSON_IsTrue(get(part, "available")))
              ok = rf_asset_schedule(db, thread, id, index, RF_VISUAL);
            ++index;
          }
        }
      }
    }
  }
  /* Stage the reactions fetched above in the same commit as the history rows,
   * clearing each message's previous reactions first so removals propagate. */
  if (module == RF_MESS) {
    for (size_t i = 0; ok && i < fetched_n; ++i)
      ok = rf_store_reactions_clear(db, RF_MESS, thread, fetched_ids[i]) == SQLITE_OK;
    for (size_t i = 0; ok && i < pending_n; ++i)
      ok = rf_store_reaction(db, RF_MESS, thread, pending[i].entry, pending[i].id,
                             pending[i].sender, pending[i].key) == SQLITE_OK;
  }
  /* Stage the thread replies fetched above in the same commit as the
   * history rows, clearing each fetched root's replies first so removals
   * propagate. */
  if (module == RF_MESS) {
    for (size_t i = 0; ok && i < fetched_roots_n; ++i)
      ok = rf_store_thread_replies_clear(db, RF_MESS, thread, fetched_roots[i]) == SQLITE_OK;
    for (size_t i = 0; ok && i < replies_n; ++i)
      ok = save_reply(db,thread,replies[i].root,replies[i].item);
  }
  if (module == RF_FLOOR) {
    ok = ok && floor_receipts(db,thread,document,view.tip) &&
      transcript_set(db, thread, str(document, "cursor"), older, tier);
    if (ok && replace && !job && older)
      ok = by_id(db, "UPDATE noc_history_jobs SET due=0,page='pending' WHERE module=2 AND id=?1", thread);
  }
  if (job && ok && job->refresh)
    ok=mail_sql(db,"DELETE FROM noc_doc_refresh WHERE module=%d AND id=%Q;"
      "UPDATE noc_history_jobs SET head='' WHERE rowid=%lld",module,thread,(long long)job->row);
  if (job && ok) ok = checkpoint(db, job, 0);
  int result = finish(db, ok);
  free(pending);
  release_replies(replies, replies_n);
  return result;
}

// @relation(RF-SW-HELM-010, scope=line, role=Implementation)
int rf_noc_statistics(const RFNoc *noc, RFStore *db, const char *key)
{
  char target[3 * RF_ID_SIZE], path[4096];
  if (!key_ok(key) || !encode(target, sizeof target, key) || !floor_present(db,key)) return 0;
  int n = snprintf(path, sizeof path, "/api/pi-sessions/%s/statistics", target);
  if (n < 0 || (size_t)n >= sizeof path) return 0;
  cJSON *value = json_get(noc, path);
  if (!value) return 0;
  char *body = cJSON_PrintUnformatted(value);
  if (!body || rf_store_begin(db)!=SQLITE_OK) { cJSON_free(body); cJSON_Delete(value); return 0; }
  int lines=floor_present(db,key) && floor_breakdown(db,key,value,0) && floor_breakdown(db,key,get(value,"rollup"),1);
  cJSON_Delete(value);
  sqlite3_stmt *q = NULL;
  int ok = sqlite3_prepare_v2(db->db,
    "INSERT INTO noc_statistics VALUES(?1,?2) ON CONFLICT(session) "
    "DO UPDATE SET body=excluded.body", -1, &q, NULL) == SQLITE_OK &&
    sqlite3_bind_text(q, 1, key, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
    sqlite3_bind_text(q, 2, body, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
    sqlite3_step(q) == SQLITE_DONE;
  sqlite3_finalize(q);
  cJSON_free(body);
  return finish(db,ok && lines);
}

static cJSON *statistics_data(RFStore *db, const char *key)
{
  sqlite3_stmt *q = NULL;
  cJSON *data = NULL;
  int ok = sqlite3_prepare_v2(db->db,
    "SELECT body FROM noc_statistics WHERE session=?1", -1, &q, NULL) == SQLITE_OK &&
    sqlite3_bind_text(q, 1, key, -1, SQLITE_TRANSIENT) == SQLITE_OK;
  if (ok && sqlite3_step(q) == SQLITE_ROW) {
    const char *body = (const char *)sqlite3_column_text(q, 0);
    if (body) data = cJSON_Parse(body);
  }
  sqlite3_finalize(q);
  return data;
}

/* A receipt is never queued for automatic replay. Only a matching response
 * acknowledges this exact event; a newer message stays unread. */
int rf_noc_mess_read(const RFNoc *noc, RFStore *db, const char *room, const char *event)
{
  cJSON *body = cJSON_CreateObject();
  char *wire = body && cJSON_AddStringToObject(body,"id",room) &&
    cJSON_AddStringToObject(body,"event",event) ? cJSON_PrintUnformatted(body) : NULL;
  cJSON_Delete(body);
  if (!wire) return 0;
  RFResponse r = {0};
  int ok = rf_noc_request_kind(noc,"/api/mess/read","mess-read",wire,&r);
  cJSON_free(wire);
  cJSON *ack = ok && r.status == 200 && r.data && !memchr(r.data,0,r.length) ?
    cJSON_ParseWithOpts(r.data,NULL,1) : NULL;
  ok = ack && !strcmp(str_or(ack,"id"),room) && !strcmp(str_or(ack,"event"),event) &&
    rf_store_mess_seen(db,room,event) == SQLITE_OK;
  cJSON_Delete(ack);
  rf_noc_response_free(&r);
  return ok;
}

int rf_noc_action(const RFNoc *noc, const char *kind, const char *path,
                  const char *json)
{
  RFResponse r = { 0 };
  char command[80];
  if (!json && (!strcmp(kind,"cancel") || !strcmp(kind,"wrap-up"))) {
    unsigned char bytes[16];
    sqlite3_randomness(sizeof bytes,bytes);
    strcpy(command,"{\"operationId\":\"helm-");
    for (size_t i=0;i<sizeof bytes;i++) snprintf(command+strlen(command),3,"%02x",bytes[i]);
    strcat(command,"\"}");
    json=command;
  }
  if (!rf_noc_request_kind(noc, path, kind, json ? json : "", &r)) {
    rf_noc_response_free(&r);
    return RF_ACTION_FAILED;
  }
  int outcome;
  if (r.status >= 200 && r.status < 300) outcome = RF_ACTION_ACCEPTED;
  else if (r.status == 502 || r.status == 504) outcome = RF_ACTION_UNKNOWN;
  else outcome = RF_ACTION_REJECTED;
  rf_noc_response_free(&r);
  return outcome;
}

/* ---- LINE pack catalog / assets / import (compose rich) ----
 * The picker reads packs and assets from committed SQLite state only; these
 * functions fetch and stage that state on the worker thread, mirroring how
 * history and reactions are prepared ahead of the commit. Pack and asset ids
 * are validated against the same charsets the NOC send contract enforces
 * (parts.h) before anything is bound, so a malformed catalog can never reach
 * the store or the flat artwork codec. */

static int save_packs(RFStore *db, const char *room, const cJSON *document)
{
  const cJSON *rows = get(document, "packs");
  if (!cJSON_IsArray(rows)) return 0;
  if (rf_store_begin(db) != SQLITE_OK) return 0;
  int ok = (rf_pack_scope_valid(room) && cJSON_IsFalse(get(document, "available"))) ||
    rf_store_packs_clear(db, room) == SQLITE_OK;
  const cJSON *item;
  cJSON_ArrayForEach(item, rows) {
    const char *id = str(item, "id"), *kind = str(item, "kind"),
               *name = str(item, "name");
    if (!ok || !id || !rf_art_pack_ok(id, (unsigned)strlen(id)) || !kind ||
        !name) { ok = 0; break; }
    RFPack pack;
    memset(&pack, 0, sizeof pack);
    (void)snprintf(pack.id, sizeof pack.id, "%s", id);
    (void)snprintf(pack.kind, sizeof pack.kind, "%s", kind);
    (void)snprintf(pack.name, sizeof pack.name, "%s", name);
    pack.imported = cJSON_IsTrue(get(item, "imported"));
    (void)snprintf(pack.status, sizeof pack.status, "%s", str_or(item,"status"));
    if (rf_store_pack(db, room, &pack) != SQLITE_OK ||
        (pack.imported && !rf_asset_schedule(db, room, id, -3, RF_PACK))) { ok = 0; break; }
  }
  return finish(db, ok);
}

int rf_noc_packs(const RFNoc *noc, RFStore *db, const char *room)
{
  char target[3 * RF_ID_SIZE], path[4096];
  if (!room || !*room || !encode(target, sizeof target, room)) return 0;
  int n = snprintf(path, sizeof path, "/api/mess/line-packs?id=%s", target);
  if (n < 0 || (size_t)n >= sizeof path) return 0;
  cJSON *value = json_get(noc, path);
  int ok = value && save_packs(db, room, value);
  cJSON_Delete(value);
  return ok;
}

static int save_pack_assets(RFStore *db, const char *room, const char *pack,
                            const cJSON *document)
{
  const cJSON *rows = get(document, "assets");
  if (!cJSON_IsArray(rows)) return 0;
  if (rf_store_begin(db) != SQLITE_OK) return 0;
  /* Only imported manifests grant background download and permanent pinning.
   * Picker previews otherwise use the ordinary on-demand visual cache. */
  sqlite3_stmt *q = NULL;
  int ok = sqlite3_prepare_v2(db->db, "SELECT imported FROM noc_packs WHERE room=?1 AND pack=?2",
                              -1, &q, NULL) == SQLITE_OK &&
    sqlite3_bind_text(q, 1, room, -1, SQLITE_STATIC) == SQLITE_OK &&
    sqlite3_bind_text(q, 2, pack, -1, SQLITE_STATIC) == SQLITE_OK;
  int rc = ok ? sqlite3_step(q) : SQLITE_ERROR;
  int owned = rc == SQLITE_ROW && sqlite3_column_int(q, 0);
  sqlite3_finalize(q);
  ok = (rc == SQLITE_ROW || rc == SQLITE_DONE) && rf_store_pack_assets_clear(db, room, pack) == SQLITE_OK;
  const cJSON *item;
  cJSON_ArrayForEach(item, rows) {
    const char *id = str(item, "id"), *name = str(item, "name");
    if (!ok || !id || !rf_art_asset_ok(id, (unsigned)strlen(id)) || !name) {
      ok = 0; break;
    }
    RFPackAsset asset;
    memset(&asset, 0, sizeof asset);
    (void)snprintf(asset.id, sizeof asset.id, "%s", id);
    (void)snprintf(asset.name, sizeof asset.name, "%s", name);
    char event[RF_PACK_MEDIA_EVENT_SIZE];
    if (rf_store_pack_asset(db, room, pack, &asset) != SQLITE_OK ||
        rf_pack_media_event_of(event, sizeof event, pack, id) ||
        (owned && !rf_asset_schedule(db, room, event, 0, RF_OWNED))) { ok = 0; break; }
  }
  return finish(db, ok);
}

int rf_noc_pack_assets(const RFNoc *noc, RFStore *db, const char *room,
                       const char *pack)
{
  char target[3 * RF_ID_SIZE], encoded[3 * RF_ID_SIZE], path[4096];
  if (!room || !*room || !pack || !rf_art_pack_ok(pack, (unsigned)strlen(pack)) ||
      !encode(target, sizeof target, room) ||
      !encode(encoded, sizeof encoded, pack))
    return 0;
  int n = snprintf(path, sizeof path, "/api/mess/line-packs?id=%s&pack=%s",
                   target, encoded);
  if (n < 0 || (size_t)n >= sizeof path) return 0;
  cJSON *value = json_get(noc, path);
  int ok = value && save_pack_assets(db, room, pack, value);
  cJSON_Delete(value);
  return ok;
}

int rf_noc_import_pack(const RFNoc *noc, RFStore *db, const char *room,
                       const char *pack)
{
  if (!room || !*room || !pack || !rf_art_pack_ok(pack, (unsigned)strlen(pack)))
    return RF_ACTION_FAILED;
  /* The NOC import route requires exactly two JSON keys and the mess-packs
   * request header; build the body with cJSON so a room id needing escapes
   * stays valid JSON, then POST through the gated transport (same Origin and
   * Content-Type headers the send route uses). */
  cJSON *body = cJSON_CreateObject();
  if (!body) return RF_ACTION_FAILED;
  cJSON_AddStringToObject(body, "id", room);
  cJSON_AddStringToObject(body, "pack", pack);
  char *wire = cJSON_PrintUnformatted(body);
  cJSON_Delete(body);
  if (!wire) return RF_ACTION_FAILED;
  RFResponse r = { 0 };
  int outcome;
  if (!rf_noc_request_kind(noc, "/api/mess/line-packs", "mess-packs", wire, &r)) {
    rf_noc_response_free(&r);
    free(wire);
    return RF_ACTION_FAILED;
  }
  free(wire);
  if (r.status >= 200 && r.status < 300) outcome = RF_ACTION_ACCEPTED;
  else if (r.status == 502 || r.status == 504) outcome = RF_ACTION_UNKNOWN;
  else outcome = RF_ACTION_REJECTED;
  rf_noc_response_free(&r);
  /* A completed import changes the catalog's imported flags; refresh so the
   * picker reflects the new state from committed data. */
  if (outcome == RF_ACTION_ACCEPTED) (void)rf_noc_packs(noc, db, room);
  return outcome;
}

static double metric_value(const cJSON *usage, const char *name)
{
  if (!usage) return -1.0;
  const cJSON *metrics = get(usage, "metrics");
  const cJSON *field = metrics ? get(metrics, name) : NULL;
  if (!field) return -1.0;
  const cJSON *value = get(field, "value");
  return value && cJSON_IsNumber(value) && value->valuedouble >= 0 && value->valuedouble < 9e15 ? value->valuedouble : -1.0;
}

static int metric_recorded(const cJSON *usage, const char *name)
{
  if (!usage) return 0;
  const cJSON *metrics = get(usage, "metrics");
  const cJSON *field = metrics ? get(metrics, name) : NULL;
  return field ? (int)number(field, "recorded") : 0;
}

#include "noc_dashboard.h"

static void put_metric(char *line, size_t size, const char *label,
                       const cJSON *usage, const char *name)
{
  double value = metric_value(usage, name);
  if (value < 0) (void)snprintf(line, size, "%s: not recorded", label);
  else if (metric_recorded(usage, name) < (int)number(usage, "records"))
    (void)snprintf(line, size, "%s: %.0f of %lld records", label, value,
                   (long long)number(usage, "records"));
  else (void)snprintf(line, size, "%s: %.0f", label, value);
}

// @relation(RF-SW-HELM-010, scope=line, role=Implementation)
int rf_noc_statistics_render(RFStore *db, const char *key, char lines[][128],
                             size_t max)
{
  size_t out = 0;
  cJSON *data = statistics_data(db, key);
  if (!data) return 0;
  const cJSON *usage = get(data, "usage");
  if (max > out)
    (void)snprintf(lines[out++], 128, "Span: %lld ms recorded",
                   (long long)number(data, "spanMs"));
  if (max > out)
    (void)snprintf(lines[out++], 128, "Records: %lld",
                   (long long)number(usage, "records"));
  const char *labels[] = { "Input", "Output", "Cache read", "Cache write" };
  const char *names[] = { "input", "output", "cacheRead", "cacheWrite" };
  for (int i = 0; i < 4 && out < max; ++i) {
    put_metric(lines[out], 128, labels[i], usage, names[i]);
    ++out;
  }
  if (max > out) {
    double cost = metric_value(usage, "cost");
    if (cost < 0) (void)snprintf(lines[out], 128, "Cost: not recorded");
    else (void)snprintf(lines[out], 128, "Cost: $%.2f", cost);
    ++out;
  }
  if (max > out)
    (void)snprintf(lines[out++], 128, "First: %s", str_or(data, "firstActivity"));
  if (max > out)
    (void)snprintf(lines[out++], 128, "Last: %s", str_or(data, "lastActivity"));
  size_t models = 0;
  cJSON *model = NULL;
  cJSON_ArrayForEach(model, get(data, "byModel")) {
    if (models >= 2 || out >= max) break;
    (void)snprintf(lines[out++], 128, "Model %s/%s: %.0f tokens",
                   str_or(model, "provider"), str_or(model, "model"),
                   metric_value(get(model, "usage"), "totalTokens"));
    ++models;
  }
  size_t tools = 0;
  cJSON *tool = NULL;
  cJSON_ArrayForEach(tool, get(data, "byTool")) {
    if (tools >= 3 || out >= max) break;
    (void)snprintf(lines[out++], 128, "Tool %s: %lld calls",
                   str_or(tool, "name"), (long long)number(tool, "calls"));
    ++tools;
  }
  size_t agents = 0;
  cJSON *agent = NULL;
  cJSON_ArrayForEach(agent, get(get(data, "rollup"), "agents")) {
    if (agents >= 3 || out >= max) break;
    (void)snprintf(lines[out++], 128, "Agent %s: %.0f tokens",
                   str_or(agent, "id"),
                   metric_value(get(agent, "usage"), "totalTokens"));
    ++agents;
  }
  if (max > out && number(data, "missing") > 0)
    (void)snprintf(lines[out++], 128, "Missing subagent transcripts: %lld",
                   (long long)number(data, "missing"));
  cJSON_Delete(data);
  return (int)out;
}

static int history_view(const RFNoc *noc, RFStore *db, RFModule module, const char *id,
                        HistoryJob *job, int pages, int requested_tier, int *failure,const RFFloorAccess *change)
{
  if (module!=RF_MESS && module!=RF_FLOOR) return 0;
  char target[3 * RF_ID_SIZE], cursor[RF_CURSOR_SIZE] = "";
  long long offset = 0;
  int tier = 2;
  if ((module == RF_FLOOR && (!key_ok(id) || !transcript_get(db, id, cursor, &offset, &tier))) ||
      !encode(target, sizeof target, id)) return 0;
  RFFloorAccess view={0};
  char filters[64]="";
  if (module==RF_FLOOR) {
    view=rf_floor_access(db,id);
    if (change) {
      view.tip=change->tip;
      view.hide_errors=change->hide_errors;
      view.usage=change->usage;
    }
    if (view.tip) snprintf(filters,sizeof filters,"&tip=%d",view.tip);
    if (view.hide_errors) strcat(filters,"&errors=0");
    else if (*view.agent) strcat(filters,"&errors=1");
    if (view.usage) strcat(filters,"&usage=1");
  }
  /* Cursors and offsets belong to a specific projection. Keep the previous
   * projection readable until the new head commits with its tier. */
  if (requested_tier) {
    tier = requested_tier;
    cursor[0] = 0;
    offset = 0;
  }
  int restart=1;
  if (job && job->refresh) {
    cursor[0]=job->page[0]=job->head[0]=job->newest[0]=0;
    offset=0;
  } else if (job && module == RF_MESS) memcpy(cursor, job->page, sizeof cursor);
  for (int page = 0; page < pages; ++page) {
    char path[4096], encoded[3 * RF_CURSOR_SIZE];
    if (!encode(encoded, sizeof encoded, cursor)) return 0;
    int delta = module == RF_FLOOR && *cursor && !offset;
    int n;
    if (module == RF_FLOOR && delta)
      n = snprintf(path, sizeof path, "/api/pi-sessions/%s?format=doc-v1&tier=%d&order=desc%s&after=%s", target, tier, filters, encoded);
    else if (module == RF_FLOOR)
      n = snprintf(path, sizeof path, "/api/pi-sessions/%s?format=doc-v1&tier=%d&order=desc%s&offset=%lld", target, tier, filters, offset);
    else
      n = snprintf(path, sizeof path, "/api/mess/history?id=%s&format=doc-v1%s%s", target, *cursor ? "&from=" : "", encoded);
    if (n < 0 || (size_t)n >= sizeof path) return 0;
    long status=0;
    cJSON *value = json_status(noc,path,failure,&status);
    if (cJSON_IsTrue(get(value, "stale"))) { cJSON_Delete(value); return 0; }
    const char *next = str(value, module == RF_FLOOR ? "cursor" : "next");
    long long older = number(value, "nextOffset");
    int more = 0, ok = 0;
    if (module == RF_FLOOR && next && strlen(next) < sizeof cursor) {
      if (offset && strcmp(next, cursor)) {
        // The transcript changed while paging. Rebase from its newest page.
        cJSON_Delete(value);
        cursor[0] = 0; offset = 0;
        if (pages == 1) ++pages; /* allow the rebase, not another older page */
        continue;
      }
      int replace = !offset && (!delta || cJSON_IsTrue(get(value, "reset")));
      int more_delta = cJSON_IsTrue(get(value, "deltaMore"));
      more = older || more_delta;
      if (job) job->next = more ? "pending" : "";
      ok = (!older || older > offset) && (!more_delta || strcmp(next, cursor)) &&
        save_history(db, noc, module, id, value, replace, older, job, tier,&status,view,filters);
    } else if (module == RF_MESS) {
      if (job) {
        const cJSON *item;
        job->next = next ? next : "";
        if (!*cursor) job->newest[0] = 0;
        /* Matrix returns each backwards page in chronological order. */
        int first_nonempty_page = !*job->newest;
        cJSON_ArrayForEach(item, get(value, "messages")) {
          const char *event = str_or(item, "id");
          if (first_nonempty_page) snprintf(job->newest, sizeof job->newest, "%s", event);
          if (*job->head && !strcmp(event, job->head)) job->next = "";
        }
      }
      ok = (!next || !*next || (strlen(next) < sizeof cursor && strcmp(next, cursor))) &&
        save_history(db, noc, module, id, value, 0, 0, job, 0,&status,view,filters);
      more = next && *next;
    }
    if (!ok && status==409 && restart) {
      cJSON_Delete(value);
      restart=0;
      --page;
      continue;
    }
    if (!ok && (status==401 || status==403) && rf_store_begin(db)==SQLITE_OK)
      (void)finish(db,mail_sql(db,"DELETE FROM entries WHERE module=%d AND thread=%Q;"
        "DELETE FROM documents WHERE module=%d AND owner=%Q;"
        "DELETE FROM thread_replies WHERE module=%d AND thread=%Q;"
        "DELETE FROM entry_meta WHERE module=%d AND thread=%Q;"
        "DELETE FROM noc_assets WHERE room=%Q",module,id,module,id,module,id,module,id,id));
    /* next belongs to value; only signal a committed continuation, not
     * the server cursor beyond an already cached watermark. */
    if (ok && job) job->more = *job->next != 0;
    if (ok && next) memcpy(cursor, next, strlen(next) + 1);
    offset = older;
    cJSON_Delete(value);
    if (!ok || !more || job) return ok;
  }
  return 1;
}

static int history(const RFNoc *noc, RFStore *db, RFModule module, const char *id,
                   HistoryJob *job, int pages, int requested_tier, int *failure)
{ return history_view(noc,db,module,id,job,pages,requested_tier,failure,NULL); }

int rf_floor_present(const RFNoc *noc,RFStore *db,const char *key,int tier,int errors)
{
  if (!key_ok(key) || tier<1 || tier>4 || !rf_floor_save_preferences(db,key,0,-1,-1)) return 0;
  RFFloorAccess view={.hide_errors=!errors};
  return history_view(noc,db,RF_FLOOR,key,NULL,1,tier,NULL,&view);
}

int rf_floor_view(const RFNoc *noc,RFStore *db,const char *key,int tip,int hide,int usage)
{
  RFFloorAccess view={.tip=tip,.hide_errors=!!hide,.usage=!!usage};
  return key_ok(key) && tip>=0 && tip<=999999999 &&
    history_view(noc,db,RF_FLOOR,key,NULL,1,rf_noc_tier(db,key),NULL,&view);
}

int rf_noc_history(const RFNoc *noc, RFStore *db, RFModule module, const char *id)
{
  return history(noc, db, module, id, NULL, 8, 0, NULL);
}

int rf_noc_chat_older(RFStore *db,const char *key)
{
  char cursor[RF_CURSOR_SIZE];
  long long older=0;
  int tier=0;
  return transcript_get(db,key,cursor,&older,&tier) && tier==2 && older>0;
}

int rf_noc_change_tier(const RFNoc *noc, RFStore *db, const char *key, int tier)
{
  return tier >= 1 && tier <= 4 && history(noc, db, RF_FLOOR, key, NULL, 1, tier, NULL);
}

int rf_noc_refresh_head(const RFNoc *noc, RFStore *db, RFModule module, const char *id)
{
  return history(noc, db, module, id, NULL, 1, 0, NULL);
}

int rf_noc_poll(const RFNoc *noc, RFStore *db, RFModule module, const char *detail)
{
  if (module!=RF_FLOOR && module!=RF_MESS) return RF_STALE;
  int failure = RF_STALE, ok;
  if (*detail) ok = history(noc, db, module, detail, NULL, 1, 0, &failure);
  else if (module == RF_FLOOR) ok = floor_poll(noc, db, &failure);
  else {
    RoomSet rooms = {0};
    ok = mess_pages(noc, db, &rooms, &failure);
    release_rooms(&rooms);
  }
  return ok ? RF_CURRENT : failure;
}

// @relation(RF-SW-HELM-018, scope=range_start, role=Implementation)
/* An explicit link is not proof of access. Revalidate the source index and
 * fetch the exact event, even when an old copy remains in the local store. */
static cJSON *linked_event(const RFNoc *noc,RFStore *db,const char *room,const char *event)
{
  char a[3*RF_ID_SIZE], b[3*RF_ID_SIZE];
  if (!encode(a,sizeof a,room) || !encode(b,sizeof b,event)) return NULL;
  char *path=sqlite3_mprintf("/api/mess/event?id=%s&event=%s&format=doc-v1",a,b);
  long status=0;
  cJSON *row=path ? json_status(noc,path,NULL,&status) : NULL;
  sqlite3_free(path);
  int removed=!strcmp(str_or(row,"id"),event) && cJSON_IsTrue(get(row,"redacted"));
  if ((removed || status==401 || status==403 || status==404) && rf_store_begin(db)==SQLITE_OK)
    (void)finish(db,forget_event(db,room,event,removed));
  if (strcmp(str_or(row,"id"),event) || removed || tombstone(db,room,event) || cJSON_IsTrue(get(row,"stale"))) {
    cJSON_Delete(row);
    return NULL;
  }
  return row;
}

/* -1 yields to the worker between pages, 0 unavailable, 1 committed. */
int rf_noc_resolve(const RFNoc *noc, RFStore *db, const RFRoute *r, int continuation)
{
  const char *key=r->id[0];
  if (r->kind>=LINK_JOB && r->kind<=LINK_CARD) {
    if (!continuation && rf_noc_poll(noc,db,RF_FLOOR,"")!=RF_CURRENT) return 0;
    if (r->kind!=LINK_CARD) return 1;
    int tier=r->id[1][0]-'0', actual=0, failure=0;
    char cursor[RF_CURSOR_SIZE];
    long long older=0;
    if (!key_ok(key) || tier<1 || tier>4) return 0;
    if (!continuation && *rf_floor_access(db,key).agent) {
      int errors=r->params[RF_PARAM_ERRORS] ? r->params[RF_PARAM_ERRORS]==2 : rf_floor_preferences(db,key).errors;
      if (!rf_floor_present(noc,db,key,tier,errors)) return 0;
    } else if (!history(noc,db,RF_FLOOR,key,NULL,1,continuation ? 0 : tier,&failure)) return 0;
    if (!transcript_get(db,key,cursor,&older,&actual) || tier!=actual) return 0;
    if (rf_store_position(db,RF_FLOOR,key,"",r->id[2],0)>=0) return 1;
    return older ? -1 : 0;
  }
  if (r->kind<LINK_ROOM || r->kind>LINK_REPLY || rf_noc_poll(noc,db,RF_MESS,"")!=RF_CURRENT) return 0;
  RFThread room={0};
  if (!rf_store_room(db,key,&room)) return 0;
  if (r->kind==LINK_ROOM) return 1;
  cJSON *event=linked_event(noc,db,key,r->id[1]);
  if (!event) return 0;
  cJSON *doc=cJSON_CreateObject(), *messages=doc ? cJSON_AddArrayToObject(doc,"messages") : NULL;
  int ok=messages && cJSON_AddItemToArray(messages,event);
  if (!ok) cJSON_Delete(event);
  else ok=save_history(db,noc,RF_MESS,key,doc,0,0,NULL,0,NULL,(RFFloorAccess){0},"");
  cJSON_Delete(doc);
  if (ok && r->kind==LINK_REPLY) {
    cJSON *reply=linked_event(noc,db,key,r->id[2]);
    size_t left=8u*1024u*1024u;
    ok=reply && !strcmp(str_or(reply,"threadRoot"),r->id[1]) &&
      history_documents(noc,RF_MESS,key,reply,0,0,&left,NULL,"") && rf_store_begin(db)==SQLITE_OK &&
      finish(db,save_reply(db,key,r->id[1],reply));
    cJSON_Delete(reply);
  }
  return ok;
}

// @relation(RF-SW-HELM-018, scope=range_end)

/* Wake only the current branch's linked transcripts. Do not restart failed
 * jobs in backoff or use another run's participant as a fetch target. */
int rf_noc_schedule_group(RFStore *db,const char *root)
{
  return rf_group_schedule(db,root)==SQLITE_OK;
}

int rf_noc_backfill(const RFNoc *noc, RFStore *db, int64_t now, RFHistoryChange *change)
{
  *change = (RFHistoryChange){0};
  HistoryJob job = { .now = now };
  sqlite3_stmt *q = NULL;
  char id[RF_ID_SIZE];
  if (sqlite3_prepare_v2(db->db,
      "SELECT rowid,module,id,page,head,newest,EXISTS(SELECT 1 FROM noc_doc_refresh r "
      "WHERE r.module=j.module AND r.id=j.id) FROM noc_history_jobs j "
      "WHERE due>=0 AND due<=?1 ORDER BY due,rowid LIMIT 1", -1, &q, NULL) != SQLITE_OK ||
      sqlite3_bind_int64(q, 1, now) != SQLITE_OK || sqlite3_step(q) != SQLITE_ROW) {
    sqlite3_finalize(q);
    return 0;
  }
  job.row = sqlite3_column_int64(q, 0);
  job.refresh=sqlite3_column_int(q,6);
  RFModule module = (RFModule)sqlite3_column_int(q, 1);
  int valid = utf8_copy(id, sizeof id, (const char *)sqlite3_column_text(q, 2)) &&
    utf8_copy(job.page, sizeof job.page, (const char *)sqlite3_column_text(q, 3)) &&
    utf8_copy(job.head, sizeof job.head, (const char *)sqlite3_column_text(q, 4)) &&
    utf8_copy(job.newest, sizeof job.newest, (const char *)sqlite3_column_text(q, 5));
  sqlite3_finalize(q);
  /* Each agent owns its projection. Backfill must not copy another pane's filters. */
  if (!valid || !history(noc,db,module,id,&job,1,0,NULL))
    (void)checkpoint(db,&job,1);
  else {
    change->module = module;
    change->more = job.more;
    snprintf(change->id, sizeof change->id, "%s", id);
  }
  return 1;
}
