#include "noc_outbox.h"
#include "goal.h"
#include "noc_assets.h"
#include "podcast.h"

#include "parts.h"
#include <cJSON.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

/* Decode the persisted wire selection once when loading the bounded outbox.
 * Keep the exact request intact even if its preview cannot be reconstructed. */
void rf_noc_project_art(RFSend *send)
{
  send->art_n = 0;
  if (!send->artwork[0]) return;
  cJSON *array = cJSON_Parse(send->artwork), *item;
  int count = cJSON_IsArray(array) ? cJSON_GetArraySize(array) : 0;
  size_t n = 0, len = strlen(send->text);
  if (count <= 0 || (size_t)count > sizeof send->art / sizeof send->art[0]) goto done;
  cJSON_ArrayForEach(item, array) {
    const char *pack = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "pack"));
    const char *asset = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(item, "asset"));
    const cJSON *at = cJSON_GetObjectItemCaseSensitive(item, "at");
    if (!pack || !asset || !rf_art_pack_ok(pack, strlen(pack)) ||
        !rf_art_asset_ok(asset, strlen(asset))) goto done;
    RFSendArt *art = &send->art[n];
    art->sticker = !at || !strncmp(pack, "sticker-", 8); /* standalone image or sticker */
    art->byte = 0;
    if (art->sticker) {
      if (count != 1 || len || at) goto done;
    } else if (!cJSON_IsNumber(at) || at->valueint < 0 || at->valuedouble != at->valueint ||
               !rf_utf16_position(send->text, len, (size_t)at->valueint, &art->byte) ||
               (n && art->byte < send->art[n-1].byte)) goto done;
    snprintf(art->pack, sizeof art->pack, "%s", pack);
    snprintf(art->asset, sizeof art->asset, "%s", asset);
    ++n;
  }
  send->art_n = n;
done:
  cJSON_Delete(array);
}

int rf_noc_outbox_upgrade(RFStore *db)
{
  int rc = rf_assets_upgrade(db);
  if (rc != SQLITE_OK) return rc;
  rc = rf_rec_init(db);
  if (rc != SQLITE_OK) return rc;
  rc = sqlite3_exec(db->db,
    "CREATE TABLE IF NOT EXISTS noc_goal_catalog(singleton INTEGER PRIMARY KEY,agents TEXT NOT NULL);"
    "CREATE TABLE IF NOT EXISTS noc_goal_settings(singleton INTEGER PRIMARY KEY,settings TEXT NOT NULL);"
    "CREATE TABLE IF NOT EXISTS noc_roots(id TEXT PRIMARY KEY,name TEXT NOT NULL,preferred INTEGER NOT NULL);"
    "CREATE TABLE IF NOT EXISTS noc_intents(operation TEXT PRIMARY KEY,provider TEXT NOT NULL,"
    "account TEXT NOT NULL,payload TEXT,receipt TEXT,checked INTEGER NOT NULL DEFAULT 0);"
    "CREATE TABLE IF NOT EXISTS noc_history_jobs("
    "module INTEGER NOT NULL,id TEXT NOT NULL,stamp INTEGER NOT NULL,"
    "page TEXT NOT NULL DEFAULT '',due INTEGER NOT NULL DEFAULT 0,dirty INTEGER NOT NULL DEFAULT 0,"
    "head TEXT NOT NULL DEFAULT '',newest TEXT NOT NULL DEFAULT '',UNIQUE(module,id));"
    "CREATE INDEX IF NOT EXISTS noc_history_due ON noc_history_jobs(due) WHERE due>=0;"
    /* A pre-backfill FLOOR cursor may resume directly into deltas. */
    "INSERT INTO noc_history_jobs(module,id,stamp) SELECT module,id,time FROM threads "
    "WHERE module=2 AND NOT EXISTS(SELECT 1 FROM noc_history_jobs WHERE module=2);"
    "CREATE TABLE IF NOT EXISTS noc_compose_actions(operation TEXT PRIMARY KEY "
    "REFERENCES noc_intents(operation) ON DELETE CASCADE,"
    "kind TEXT NOT NULL CHECK(kind IN ('steer','prompt')),path TEXT NOT NULL);",
    NULL, NULL, NULL);
  if (rc != SQLITE_OK) return rc;
  /* Older caches only stored previews. Replay the original history once,
   * retaining the current projection until its replacement head commits. */
  rc = rf_store_begin(db);
  if (rc != SQLITE_OK) return rc;
  rc = sqlite3_exec(db->db,
    "CREATE TABLE IF NOT EXISTS noc_full_body_migration(done INTEGER PRIMARY KEY);"
    "UPDATE noc_transcripts SET cursor='',older=0 WHERE NOT EXISTS(SELECT 1 FROM noc_full_body_migration) "
    "AND id IN (SELECT id FROM noc_history_jobs WHERE module=2);"
    "UPDATE noc_history_jobs SET page='',head='',newest='',due=0,dirty=0 "
    "WHERE NOT EXISTS(SELECT 1 FROM noc_full_body_migration);"
    "INSERT OR IGNORE INTO noc_full_body_migration VALUES(1);"
    /* Refresh cached FLOOR cards once to collect typed authorship and wall times. */
    "UPDATE noc_transcripts SET cursor='',older=0 WHERE NOT EXISTS(SELECT 1 FROM noc_full_body_migration WHERE done=2) "
    "AND id IN (SELECT id FROM noc_history_jobs WHERE module=2);"
    "UPDATE noc_history_jobs SET page='',head='',newest='',due=0,dirty=0 WHERE module=2 AND "
    "NOT EXISTS(SELECT 1 FROM noc_full_body_migration WHERE done=2);"
    "INSERT OR IGNORE INTO noc_full_body_migration VALUES(2);"
    /* A one-time document replay is separate from feed cursors and the
     * existing job checkpoint. Retire its marker only on a committed head. */
    "CREATE TABLE IF NOT EXISTS noc_doc_refresh(module INTEGER,id TEXT,PRIMARY KEY(module,id));"
    "INSERT OR IGNORE INTO noc_doc_refresh SELECT module,id FROM noc_history_jobs "
    "WHERE NOT EXISTS(SELECT 1 FROM noc_full_body_migration WHERE done=3);"
    "UPDATE noc_history_jobs SET due=0 WHERE NOT EXISTS(SELECT 1 FROM noc_full_body_migration WHERE done=3);"
    "INSERT OR IGNORE INTO noc_full_body_migration VALUES(3);"
    /* Re-read LINE history once: older MESS versions classified the user's
     * own bridged messages as incoming, including pages behind the head. */
    "INSERT OR IGNORE INTO noc_doc_refresh SELECT j.module,j.id FROM noc_history_jobs j "
    "JOIN noc_targets t ON t.module=j.module AND t.id=j.id WHERE j.module=1 AND t.provider='line' "
    "AND NOT EXISTS(SELECT 1 FROM noc_full_body_migration WHERE done=4);"
    "UPDATE noc_history_jobs SET due=0 WHERE module=1 AND id IN "
    "(SELECT id FROM noc_targets WHERE module=1 AND provider='line') "
    "AND NOT EXISTS(SELECT 1 FROM noc_full_body_migration WHERE done=4);"
    "INSERT OR IGNORE INTO noc_full_body_migration VALUES(4);"
    "CREATE TRIGGER IF NOT EXISTS doc_job_drop AFTER DELETE ON noc_history_jobs BEGIN "
    "DELETE FROM noc_doc_refresh WHERE module=old.module AND id=old.id; END;"
    "CREATE TRIGGER IF NOT EXISTS doc_owner_change AFTER UPDATE OF provider,account ON noc_targets "
    "WHEN old.module=1 AND (old.account IS NOT new.account OR old.provider IS NOT new.provider) BEGIN "
    "DELETE FROM documents WHERE module=1 AND owner=old.id;"
    "DELETE FROM entries WHERE module=1 AND thread=old.id;"
    "DELETE FROM entry_meta WHERE module=1 AND thread=old.id;"
    "DELETE FROM thread_replies WHERE module=1 AND thread=old.id;"
    "DELETE FROM reactions WHERE module=1 AND thread=old.id;"
    "DELETE FROM noc_assets WHERE room=old.id;"
    "DELETE FROM noc_packs WHERE room=old.id;"
    "DELETE FROM noc_pack_assets WHERE room=old.id;"
    "UPDATE noc_history_jobs SET due=0,page='',head='',newest='' WHERE module=1 AND id=old.id; END;", NULL, NULL, NULL);
  if (rc == SQLITE_OK) rc = rf_store_commit(db);
  if (rc != SQLITE_OK && !sqlite3_get_autocommit(db->db)) (void)rf_store_rollback(db);
  return rc;
}

int rf_noc_outbox_init(RFStore *db)
{
  return rf_noc_outbox_upgrade(db) == SQLITE_OK;
}

static sqlite3_stmt *target(RFStore *db, RFModule module, const char *thread)
{
  if (module==RF_BUNK) return NULL;
  sqlite3_stmt *q = NULL;
  if (sqlite3_prepare_v2(db->db, "SELECT provider,account FROM noc_targets "
      "WHERE module=?1 AND id=?2 AND enabled=1", -1, &q, NULL) == SQLITE_OK &&
      sqlite3_bind_int(q, 1, module) == SQLITE_OK &&
      sqlite3_bind_text(q, 2, thread, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
      sqlite3_step(q) == SQLITE_ROW) return q;
  sqlite3_finalize(q);
  return NULL;
}

int rf_noc_can_queue(RFStore *db, RFModule module, const char *thread)
{
  sqlite3_stmt *q = target(db, module, thread);
  int ok = q != NULL || (module == RF_FLOOR && !*thread);
  sqlite3_finalize(q);
  return ok;
}

#include "rec_outbox.h"
#include "floor_operator.h"

static int floor_target(RFStore *db,const char *session,const char *kind,const char *path)
{
  RFFloorAccess a=rf_floor_access(db,session);
  if (!kind) return a.reply;
  if (!strcmp(kind,"prompt")) return a.prompt;
  char expected[256];
  snprintf(expected,sizeof expected,"/api/requests/%s/agents/%s/steer",a.request,a.agent);
  return a.steer && path && !strcmp(path,expected);
}

int rf_noc_failed_send(RFStore *db, RFModule module, const char *thread,
                       const char *operation, int discard)
{
  if ((module!=RF_MESS && module!=RF_FLOOR) || !*thread || rf_store_begin(db)!=SQLITE_OK) return 0;
  sqlite3_stmt *q=NULL;
  int ok=sqlite3_prepare_v2(db->db,
    "SELECT a.kind,a.path,EXISTS(SELECT 1 FROM noc_targets t JOIN noc_intents n "
    "ON n.operation=o.operation AND n.account=t.account AND n.provider=t.provider "
    "WHERE t.module=o.module AND t.id=o.thread AND t.enabled=1) "
    "AND NOT EXISTS(SELECT 1 FROM photo_items WHERE operation=o.operation) "
    "FROM outbox o LEFT JOIN noc_compose_actions a USING(operation) "
    "WHERE o.operation=?1 AND o.module=?2 AND o.thread=?3 AND o.state=?4",-1,&q,NULL)==SQLITE_OK &&
    sqlite3_bind_text(q,1,operation,-1,SQLITE_TRANSIENT)==SQLITE_OK &&
    sqlite3_bind_int(q,2,module)==SQLITE_OK && sqlite3_bind_text(q,3,thread,-1,SQLITE_TRANSIENT)==SQLITE_OK &&
    sqlite3_bind_int(q,4,RF_FAILED)==SQLITE_OK && sqlite3_step(q)==SQLITE_ROW;
  int prompt=0;
  if (ok && !discard) {
    const char *kind=(const char *)sqlite3_column_text(q,0);
    const char *path=(const char *)sqlite3_column_text(q,1);
    prompt=module==RF_FLOOR && kind && !strcmp(kind,"prompt");
    ok=module==RF_FLOOR ? floor_target(db,thread,kind,path) : sqlite3_column_int(q,2);
  }
  sqlite3_finalize(q);
  /* The dispatcher must look up a MESS receipt before retrying. A standalone
   * prompt has no replay key: only an explicitly rejected prompt may go back
   * to queued. An uncertain prompt is never selected above. */
  if (ok && !discard && !prompt) ok=rf_store_send_state(db,operation,RF_FAILED,RF_UNKNOWN)==SQLITE_OK;
  else if (ok) {
    const char *sql=discard ? "DELETE FROM outbox WHERE operation=?1 AND state=?2" :
      "UPDATE outbox SET state=?3 WHERE operation=?1 AND state=?2";
    ok=sqlite3_prepare_v2(db->db,sql,-1,&q,NULL)==SQLITE_OK &&
      sqlite3_bind_text(q,1,operation,-1,SQLITE_TRANSIENT)==SQLITE_OK && sqlite3_bind_int(q,2,RF_FAILED)==SQLITE_OK &&
      (discard || sqlite3_bind_int(q,3,RF_QUEUED)==SQLITE_OK) && sqlite3_step(q)==SQLITE_DONE && sqlite3_changes(db->db)==1;
    sqlite3_finalize(q);
  }
  /* Not all SQLite connections enforce foreign keys. Remove the dependent
   * action explicitly before deleting the local intent. */
  const char *cleanup[]={"DELETE FROM noc_compose_actions WHERE operation=?1",
                         "DELETE FROM noc_intents WHERE operation=?1"};
  for (int i=0;ok && discard && i<2;i++) {
    ok=sqlite3_prepare_v2(db->db,cleanup[i],-1,&q,NULL)==SQLITE_OK &&
      sqlite3_bind_text(q,1,operation,-1,SQLITE_TRANSIENT)==SQLITE_OK && sqlite3_step(q)==SQLITE_DONE;
    sqlite3_finalize(q);
  }
  if (ok && rf_store_commit(db)==SQLITE_OK) return 1;
  (void)rf_store_rollback(db);
  return 0;
}

static cJSON *goal_settings(const RFRoots *r,int submitting)
{
  if (!r || r->selected<0 || r->selected>=r->count || r->count>RF_ROOT_LIMIT ||
      r->nroles>RF_ROLE_LIMIT || (unsigned)r->priority>=3 || (unsigned)r->bound>=4) return NULL;
  cJSON *goal=cJSON_CreateObject(), *levels=NULL;
  if (!goal || !cJSON_AddStringToObject(goal,"root",r->ids[r->selected]) ||
      !cJSON_AddStringToObject(goal,"priority",goal_priorities[r->priority]) ||
      !cJSON_AddStringToObject(goal,"timeBound",goal_bounds[r->bound])) goto fail;
  for (int i=0;i<r->nroles;++i) {
    const RFThinkingRole *role=&r->roles[i];
    if ((submitting && !goal_reachable(r,i)) || role->level==role->base) continue;
    if ((unsigned)role->level>=7 || !(role->supported & (1u<<role->level))) goto fail;
    if (!levels) levels=cJSON_AddObjectToObject(goal,"thinkingLevels");
    if (!levels || !cJSON_AddStringToObject(levels,role->id,goal_levels[role->level])) goto fail;
  }
  return goal;
fail:
  cJSON_Delete(goal); return NULL;
}

int rf_goal_save(RFStore *db,const RFRoots *r)
{
  cJSON *goal=goal_settings(r,0);
  char *wire=goal ? cJSON_PrintUnformatted(goal) : NULL;
  sqlite3_stmt *q=NULL;
  int ok=wire && sqlite3_prepare_v2(db->db,"INSERT OR REPLACE INTO noc_goal_settings VALUES(1,?1)",-1,&q,NULL)==SQLITE_OK &&
    sqlite3_bind_text(q,1,wire,-1,SQLITE_TRANSIENT)==SQLITE_OK && sqlite3_step(q)==SQLITE_DONE;
  sqlite3_finalize(q); cJSON_free(wire); cJSON_Delete(goal); return ok;
}

static int queue(RFStore *db, RFModule module, const char *thread, const char *text,
                 const char *kind, const char *path, const char *artwork, const char *draft,
                 const RFRoots *options,const PodcastIntent *podcast)
{
  if (!text) text = "";
  int rich = artwork && *artwork;
  if (strlen(text) > (options ? RF_GOAL_LIMIT : 3000) || strlen(thread) >= RF_ID_SIZE) return 0;
  if (module == RF_MESS) {
    if (rich) {
      /* The selection must be a valid, self-consistent artwork array for the
       * exact text: a sticker alone with empty text, or inline emoji whose
       * UTF-16 offsets land on character boundaries within it (wire cap 16).
       * Validation happens before anything is committed, so a rejected rich
       * send never becomes an outbox entry. */
      if (rf_artwork_validate(artwork, text, strlen(text)) != 0) return 0;
    } else if (!*text || !text[strspn(text, " \t\r\n")]) {
      return 0;   /* a plain send needs non-blank text */
    }
  } else if (rich || !*text || !text[strspn(text, " \t\r\n")]) {
    return 0;     /* FLOOR runs carry text only; artwork is a MESS concept */
  }
  RFSend send = { .module = module, .created = (int64_t)time(NULL) };
  rf_operation_id(send.operation,send.created);
  snprintf(send.thread, sizeof send.thread, "%s", thread);
  if (!options) snprintf(send.text, sizeof send.text, "%s", text);
  /* Persist the wire JSON array (ASCII-safe) beside the exact text; the render
   * loop never sees this, and dispatch replays the committed bytes. */
  if (rich && rf_artwork_json(send.artwork, sizeof send.artwork, artwork) != 0) return 0;
  if (rf_store_begin(db) != SQLITE_OK) return 0;
  sqlite3_stmt *t = target(db, module, thread), *q = NULL;
  int ok = (module==RF_FLOOR ? !*thread || floor_target(db,thread,kind,path) : t || module==RF_REC) &&
    (options ? rf_store_send_goal(db,&send,text) : rf_store_send(db,&send)) == SQLITE_OK &&
    sqlite3_prepare_v2(db->db, "INSERT INTO noc_intents(operation,provider,account) VALUES(?1,?2,?3)",
                      -1, &q, NULL) == SQLITE_OK &&
    sqlite3_bind_text(q, 1, send.operation, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
    sqlite3_bind_text(q, 2, t ? (const char *)sqlite3_column_text(t, 0) : "", -1, SQLITE_TRANSIENT) == SQLITE_OK &&
    sqlite3_bind_text(q, 3, t ? (const char *)sqlite3_column_text(t, 1) : "", -1, SQLITE_TRANSIENT) == SQLITE_OK &&
    sqlite3_step(q) == SQLITE_DONE;
  sqlite3_finalize(t);
  sqlite3_finalize(q);
  if (ok && options) {
    cJSON *goal=goal_settings(options,1);
    char *wire=goal && cJSON_AddStringToObject(goal,"operationId",send.operation) &&
      cJSON_AddStringToObject(goal,"goal",text)
      ? cJSON_PrintUnformatted(goal) : NULL;
    q=NULL;
    ok=wire && sqlite3_prepare_v2(db->db,"UPDATE noc_intents SET payload=?1 WHERE operation=?2 "
      "AND EXISTS(SELECT 1 FROM noc_roots WHERE id=?3)",-1,&q,NULL)==SQLITE_OK &&
      sqlite3_bind_text(q,1,wire,-1,SQLITE_TRANSIENT)==SQLITE_OK &&
      sqlite3_bind_text(q,2,send.operation,-1,SQLITE_TRANSIENT)==SQLITE_OK &&
      sqlite3_bind_text(q,3,options->ids[options->selected],-1,SQLITE_TRANSIENT)==SQLITE_OK &&
      sqlite3_step(q)==SQLITE_DONE && sqlite3_changes(db->db)==1 &&
      sqlite3_exec(db->db,"DELETE FROM noc_goal_settings",NULL,NULL,NULL)==SQLITE_OK;
    sqlite3_finalize(q); cJSON_free(wire); cJSON_Delete(goal);
  }
  if (ok && module==RF_REC) ok=podcast ? podcast_overlay(db,&send,podcast) : rec_overlay(db,&send);
  if (ok && kind) {
    q = NULL;
    ok = sqlite3_prepare_v2(db->db, "INSERT INTO noc_compose_actions VALUES(?1,?2,?3)",
                            -1, &q, NULL) == SQLITE_OK &&
      sqlite3_bind_text(q, 1, send.operation, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
      sqlite3_bind_text(q, 2, kind, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
      sqlite3_bind_text(q, 3, path, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
      sqlite3_step(q) == SQLITE_DONE;
    sqlite3_finalize(q);
  }
  /* A reload must not resurrect a draft already consumed by this operation.
   * A standalone sticker leaves the unrelated text draft intact. */
  if (ok && draft) {
    q = NULL;
    char instruction[80];
    const char *draft_key=thread;
    if (kind && !strcmp(kind,"steer")) {
      snprintf(instruction,sizeof instruction,"steer:%.64s",thread);
      draft_key=instruction;
    }
    const char *consume = rich && !*text && artwork[0] == 's' ?
      "UPDATE drafts SET sticker='' WHERE module=?1 AND thread=?2 AND sticker=?3" :
      "DELETE FROM drafts WHERE module=?1 AND thread=?2 AND body=?3";
    ok = sqlite3_prepare_v2(db->db, consume, -1, &q, NULL) == SQLITE_OK &&
      sqlite3_bind_int(q, 1, module) == SQLITE_OK &&
      sqlite3_bind_text(q, 2, draft_key, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
      sqlite3_bind_text(q, 3, rich && !*text && artwork[0] == 's' ? artwork : draft,
                        -1, SQLITE_TRANSIENT) == SQLITE_OK && sqlite3_step(q) == SQLITE_DONE;
    sqlite3_finalize(q);
  }
  if (ok && rf_store_commit(db) == SQLITE_OK) return 1;
  (void)rf_store_rollback(db);
  return 0;
}

int rf_rec_queue(RFStore *db,const char *id,int read,const char *scope_cursor)
{
  if (!rec_key(id) && (!scope_cursor || !id || (strcmp(id,"news-all") && strcmp(id,"podcast-all") &&
      strcmp(id,"podcast-progress")))) return 0;
  /* rec_overlay compares the displayed scope revision inside queue's write
   * transaction. Never silently widen a tap to include a just-arrived row. */
  char bulk[RF_CURSOR_SIZE+1];
  if (scope_cursor) {
    if (!rf_rec_cursor_valid(scope_cursor,0) || strlen(scope_cursor)>=RF_CURSOR_SIZE) return 0;
    snprintf(bulk,sizeof bulk,"%s%s",read ? "" : "!",scope_cursor);
  }
  return queue(db,RF_REC,id,scope_cursor ? bulk : read ? "1" : "0",NULL,NULL,NULL,NULL,NULL,NULL);
}

// @relation(RF-SW-REC-POD-004, scope=line, role=Implementation)
int rf_podcast_checkpoint(RFStore *db,const char *id,int64_t position_ms,int64_t duration_ms)
{
  if (!rec_key(id) || position_ms<0 || position_ms>=INT64_C(9000000000000000) ||
      duration_ms>=INT64_C(9000000000000000) || (duration_ms>0 && position_ms>duration_ms)) return 0;
  PodcastIntent intent={.action=POD_CHECKPOINT,.position=position_ms,
    .duration=duration_ms>0 ? duration_ms : 0,.before=""};
  return queue(db,RF_REC,id,"checkpoint",NULL,NULL,NULL,NULL,NULL,&intent);
}

int rf_podcast_queue(RFStore *db,const char *id,const char *action,int64_t position_ms,
                     int64_t queue_version,const char *before_id)
{
  PodcastAction kind=podcast_action(action);
  if (kind==POD_CHECKPOINT) return rf_podcast_checkpoint(db,id,position_ms,0);
  if (!kind || !rec_key(id) ||
      (kind>=POD_ENQUEUE && (queue_version<0 || queue_version>=INT64_C(9000000000000000))) ||
      (kind==POD_MOVE && (!before_id || (*before_id && (!rec_key(before_id) || !strcmp(id,before_id)))))) return 0;
  PodcastIntent intent={.action=kind,.version=queue_version,.before=kind==POD_MOVE ? before_id : ""};
  return queue(db,RF_REC,id,action,NULL,NULL,NULL,NULL,NULL,&intent);
}

int rf_noc_queue(RFStore *db, RFModule module, const char *thread, const char *text,
                 const char *artwork)
{
  return queue(db, module, thread, text, NULL, NULL, artwork, text, NULL, NULL);
}

int rf_noc_queue_draft(RFStore *db, RFModule module, const char *thread,
                       const char *text, const char *artwork, const char *draft)
{
  return queue(db, module, thread, text, NULL, NULL, artwork, draft, NULL, NULL);
}

int rf_noc_queue_goal(RFStore *db, const char *text, const RFRoots *options)
{
  return options && queue(db,RF_FLOOR,"",text,NULL,NULL,NULL,text,options, NULL);
}

int rf_noc_queue_floor_action(RFStore *db, RFNocCompose action, const char *session,
                             const char *request, const char *agent, const char *text)
{
  if (!session || strlen(session) != 64 || strspn(session, "0123456789abcdef") != 64) return 0;
  if (action == RF_NOC_REPLY) return rf_noc_queue(db, RF_FLOOR, session, text, NULL);
  char path[RF_ID_SIZE + 64];
  if (action == RF_NOC_PROMPT) {
    snprintf(path, sizeof path, "/api/pi-sessions/%s/prompt", session);
    return queue(db, RF_FLOOR, session, text, "prompt", path, NULL, text, NULL, NULL);
  }
  if (action != RF_NOC_STEER || !request || strncmp(request, "request-", 8) ||
      !request[8] || strlen(request) >= RF_OPERATION_SIZE ||
      request[strspn(request, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")] ||
      !agent || strncmp(agent, "agent-", 6) || strlen(agent) < 9 || strlen(agent) > 12 ||
      agent[6 + strspn(agent + 6, "0123456789")]) return 0;
  snprintf(path, sizeof path, "/api/requests/%s/agents/%s/steer", request, agent);
  return queue(db, RF_FLOOR, session, text, "steer", path, NULL, text, NULL, NULL);
}

static char *payload(sqlite3_stmt *q, RFModule module, int prompt)
{
  const char *saved = (const char *)sqlite3_column_text(q, 7);
  if (saved) {
    size_t n = strlen(saved) + 1;
    char *copy = cJSON_malloc(n);
    if (copy) memcpy(copy, saved, n);
    return copy;
  }
  const char *id = (const char *)sqlite3_column_text(q, 2);
  const char *text = (const char *)sqlite3_column_text(q, 3);
  /* Podcast rows must already have an immutable wire intention. */
  if (module==RF_REC && podcast_action(text)) return NULL;
  cJSON *value = cJSON_CreateObject();
  int ok = value && (prompt || cJSON_AddStringToObject(value, "operationId", (const char *)sqlite3_column_text(q, 0)));
  if (ok && module == RF_MESS) ok = cJSON_AddStringToObject(value, "id", id) &&
    cJSON_AddStringToObject(value, "text", text) &&
    cJSON_AddStringToObject(value, "provider", (const char *)sqlite3_column_text(q, 5)) &&
    cJSON_AddStringToObject(value, "account", (const char *)sqlite3_column_text(q, 6));
  /* Rich send: attach the persisted artwork array. The stored value is the exact
   * wire JSON (ASCII-safe ids), so a parse failure here means corruption and
   * must fail the send rather than silently change its type. */
  if (ok && module == RF_MESS) {
    const char *art = (const char *)sqlite3_column_text(q, 10);
    if (art && *art) {
      cJSON *arr = cJSON_Parse(art);
      if (arr == NULL || !cJSON_IsArray(arr) ||
          !cJSON_AddItemToObject(value, "artwork", arr)) {
        cJSON_Delete(arr);
        ok = 0;
      }
    }
  }
  if (ok && module == RF_REC) {
    int bulk=text[1]!=0;
    ok=cJSON_AddStringToObject(value,bulk ? "scope" : "id",id) &&
       cJSON_AddBoolToObject(value,"read",bulk ? *text!='!' : *text=='1') &&
       (!bulk || cJSON_AddStringToObject(value,"cursor",text+(*text=='!')));
  }
  if (ok && module == RF_FLOOR)
    ok = cJSON_AddStringToObject(value, prompt ? "prompt" : *id ? "message" : "goal", text) != NULL;
  char *out = ok ? cJSON_PrintUnformatted(value) : NULL;
  cJSON_Delete(value);
  return out;
}

static int record(RFStore *db, const char *op, const char *wire, const char *receipt,
                  RFModule module, RFSendState previous, RFSendState next, const char *event)
{
  if (rf_store_begin(db) != SQLITE_OK) return 0;
  sqlite3_stmt *q = NULL;
  int ok = sqlite3_prepare_v2(db->db, "UPDATE noc_intents SET payload=COALESCE(payload,?2),"
    "receipt=COALESCE(?3,receipt),checked=?4 WHERE operation=?1", -1, &q, NULL) == SQLITE_OK &&
    sqlite3_bind_text(q, 1, op, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
    sqlite3_bind_text(q, 2, wire, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
    sqlite3_bind_text(q, 3, receipt, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
    sqlite3_bind_int64(q, 4, (sqlite3_int64)time(NULL)) == SQLITE_OK && sqlite3_step(q) == SQLITE_DONE;
  sqlite3_finalize(q);
  ok = ok && rf_store_send_state(db, op, previous, next) == SQLITE_OK;
  if (ok && module==RF_REC && (next==RF_FAILED || next==RF_ACCEPTED)) ok=rec_record(db,op,next,event);
  if (ok && event && *event) {
    ok = sqlite3_prepare_v2(db->db, "UPDATE outbox SET echo=?1 WHERE operation=?2", -1, &q, NULL) == SQLITE_OK &&
      sqlite3_bind_text(q, 1, event, -1, SQLITE_TRANSIENT) == SQLITE_OK &&
      sqlite3_bind_text(q, 2, op, -1, SQLITE_TRANSIENT) == SQLITE_OK && sqlite3_step(q) == SQLITE_DONE;
    sqlite3_finalize(q);
  }
  if (ok && rf_store_commit(db) == SQLITE_OK) return 1;
  (void)rf_store_rollback(db);
  return 0;
}

int rf_noc_dispatch(const RFNoc *noc, RFStore *db)
{
  return rf_noc_dispatch_notify(noc, db, NULL, NULL, 1);
}

#include "photo_wire.h"

int rf_noc_dispatch_notify(const RFNoc *noc, RFStore *db, void (*notify)(void *), void *context, int floor_current)
{
  return rf_noc_dispatch_current(noc,db,notify,context,floor_current,0);
}

int rf_noc_dispatch_current(const RFNoc *noc,RFStore *db,void (*notify)(void *),void *context,int floor_current,int mess_current)
{
  photo_expire(db);
  int image=0,granted=0,known=0;
  sqlite3_stmt *q = NULL;
  char op[RF_OPERATION_SIZE], id[RF_ID_SIZE], path[RF_ID_SIZE + 64] = "", action[16]="";
  RFModule module = 0;
  RFSendState state = RF_QUEUED;
  int prompt = 0, steer = 0;
  char *wire = NULL;
  if (sqlite3_prepare_v2(db->db, "SELECT o.operation,module,thread,body,state,n.provider,n.account,payload,a.kind,a.path,o.artwork,"
      "p.key,g.room IS NOT NULL,n.receipt IS NOT NULL "
      "FROM outbox o JOIN noc_intents n USING(operation) LEFT JOIN noc_compose_actions a USING(operation) "
      "LEFT JOIN photo_items p ON p.operation=o.operation LEFT JOIN photo_grants g ON g.room=o.thread "
      "AND g.provider=n.provider AND g.account=n.account AND p.provider=n.provider AND p.account=n.account AND p.room=o.thread "
      "WHERE state IN(0,1,2) AND checked<?1 AND (a.kind IS NOT 'prompt' OR state!=2) "
      "AND ((o.module=3 AND NOT EXISTS (SELECT 1 FROM outbox prev WHERE prev.module=3 "
      "AND prev.state IN(0,1,2) AND prev.rowid<o.rowid)) OR (o.module=2 AND (o.thread='' OR ?2)) "
      "OR (o.module=1 AND p.key IS NOT NULL AND (?3 OR state<>0)) "
      "OR (o.module=1 AND p.key IS NULL AND a.kind IS NULL AND EXISTS "
      "(SELECT 1 FROM noc_targets t WHERE t.module=1 AND t.id=o.thread AND t.enabled=1 "
      "AND t.provider=n.provider AND t.account=n.account))) "
      "ORDER BY checked,created,o.rowid LIMIT 1", -1, &q, NULL) == SQLITE_OK &&
      sqlite3_bind_int64(q, 1, (sqlite3_int64)time(NULL) - 1) == SQLITE_OK &&
      sqlite3_bind_int(q, 2, floor_current) == SQLITE_OK && sqlite3_bind_int(q,3,mess_current)==SQLITE_OK && sqlite3_step(q) == SQLITE_ROW) {
    snprintf(op, sizeof op, "%s", sqlite3_column_text(q, 0));
    snprintf(id, sizeof id, "%s", sqlite3_column_text(q, 2));
    module = (RFModule)sqlite3_column_int(q, 1);
    state = (RFSendState)sqlite3_column_int(q, 4);
    const char *kind = (const char *)sqlite3_column_text(q, 8);
    if (kind) {
      prompt = !strcmp(kind, "prompt");
      steer = !strcmp(kind, "steer");
      snprintf(path, sizeof path, "%s", sqlite3_column_text(q, 9));
    }
    const char *text=(const char *)sqlite3_column_text(q,3);
    if (module==RF_REC && podcast_action(text)) snprintf(action,sizeof action,"%s",text);
    image=module==RF_MESS && sqlite3_column_type(q,11)!=SQLITE_NULL;
    granted=mess_current && sqlite3_column_int(q,12);
    known=sqlite3_column_int(q,13);
    if (!image && (!prompt || state == RF_QUEUED)) wire = payload(q, module, prompt);
  }
  sqlite3_finalize(q);
  /* A prompt has no server-side replay key. After a crash or lost ACK, never repeat it. */
  if (prompt && state == RF_SENDING) return record(db, op, NULL, NULL, module, state, RF_UNKNOWN, NULL);
  if (!wire && !image) return 0;
  // The immutable JSON (or original image) and sending state precede any POST.
  if (!record(db, op, wire, NULL, module, state, RF_SENDING, NULL)) { cJSON_free(wire); return 0; }
  if (notify && state == RF_QUEUED) notify(context);
  RFResponse r = {0};
  int send = 1, ok = 0;
  if ((module == RF_MESS || module==RF_REC) && state != RF_QUEUED) {
    snprintf(path, sizeof path, module==RF_REC ? "/api/rec/receipt?operationId=%s" : "/api/mess/send-status?operationId=%s", op);
    ok = rf_noc_request(noc, path, NULL, &r);
    send = ok && r.status == 404 && (!image || (mess_current && !known));
    if (send) { rf_noc_response_free(&r); path[0] = 0; }
  }
  int denied=image && send && !granted;
  if (image && send) {
    wire=granted ? photo_wire(db,op,id) : NULL;
    if (!wire) send=0;
    else strcpy(path,"/api/mess/send-image");
  }
  if (send) {
    if (!*path) {
      if (module==RF_REC) snprintf(path,sizeof path,"%s",*action ? "/api/rec/podcast" : "/api/rec/read");
      else if (module == RF_MESS) snprintf(path, sizeof path, "/api/mess/send");
      else if (*id) snprintf(path, sizeof path, "/api/pi-sessions/%s/reply", id);
      else snprintf(path, sizeof path, "/api/requests");
    }
    ok = module==RF_REC ? rf_noc_request_kind(noc,path,*action ? "rec-podcast" : "rec-read",wire,&r) :
      prompt || steer ? rf_noc_request_kind(noc, path, prompt ? "submit" : "steer", wire, &r)
                         : rf_noc_request(noc, path, wire, &r);
  }
  RFSendState next = denied ? RF_FAILED : RF_UNKNOWN;
  const char *receipt = NULL;
  cJSON *value = NULL;
  if (ok && r.data && !memchr(r.data, 0, r.length) &&
      r.status == (module == RF_FLOOR ? 202 : 200)) {
    value = cJSON_ParseWithOpts(r.data, NULL, 1);
    const char *status = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(value, "status"));
    if (module==RF_REC) {
      if (wire && rec_ack(value,op,id,wire,action)) { next=RF_ACCEPTED; receipt=r.data; }
    } else if (module == RF_MESS) {
      const char *operation = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(value, "operationId"));
      const char *room = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(value, "id"));
      if (operation && room && !strcmp(operation, op) && !strcmp(room, id) && status) {
        if (!strcmp(status, "matrix-accepted")) next = RF_ACCEPTED;
        else if (!strcmp(status, "failed")) next = RF_FAILED;
        if (next != RF_UNKNOWN || !strcmp(status, "unknown") || !strcmp(status, "pending")) receipt = r.data;
      }
    } else {
      const char *operation = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(value, "operationId"));
      int accepted = prompt ? cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(value, "accepted")) :
        steer ? operation && !strcmp(operation, op) &&
                cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(value, "steeringAccepted")) :
        *id ? cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(value, "replyAccepted")) :
        status && !strcmp(status, "queued");
      if (accepted) { next = RF_ACCEPTED; receipt = r.data; }
    }
  } else if (ok && send && (r.status == 400 || r.status == 401 || r.status == 403 || r.status == 409 ||
                           (image && (r.status==413 || r.status==422)) ||
                           (*action && (r.status==404 || r.status==422))))
    next = RF_FAILED;
  const char *event = module==RF_REC && next==RF_ACCEPTED ?
    cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(value,"cursor")) : module == RF_MESS && next == RF_ACCEPTED ?
    cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(value, "eventId")) : NULL;
  if (image && next==RF_ACCEPTED && (!event || !*event || strlen(event)>=RF_ID_SIZE)) {
    next=RF_UNKNOWN; event=NULL;
  }
  int committed = record(db, op, NULL, receipt, module, RF_SENDING, next, event);
  cJSON_Delete(value);
  rf_noc_response_free(&r);
  cJSON_free(wire);
  return committed;
}
