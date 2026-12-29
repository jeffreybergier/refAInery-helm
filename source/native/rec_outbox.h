/* Included by noc_outbox.c. REC intentions share the FIFO and immutable
 * payload/receipt machinery; only their optimistic projections differ. */
// @relation(RF-SW-REC-009, scope=range_start, role=Implementation)
static int rec_key(const char *key)
{
  return key && strlen(key)==64 && strspn(key,"0123456789abcdef")==64;
}

static int rec_overlay(RFStore *db,const RFSend *send)
{
  int bulk=send->text[1]!=0;
  char saved[RF_CURSOR_SIZE];
  if (bulk && (rf_store_cursor_get(db,RF_REC,saved)!=SQLITE_OK || strcmp(saved,send->text))) return 0;
  /* A feed scope has the same canonical items in either collection. Folder
   * IDs are collection-qualified; walk each collection independently. */
  const char *query=bulk ?
    "WITH RECURSIVE news(id) AS (SELECT ?3 UNION SELECT f.id FROM rec_folders f JOIN news n ON f.parent=n.id WHERE f.stage=0),"
    "pod(id) AS (SELECT ?3 UNION SELECT f.id FROM rec_show_folders f JOIN pod p ON f.parent=p.id WHERE f.stage=0),"
    "sources(id) AS (SELECT id FROM rec_sources WHERE stage=0 AND active=1 AND (id=?3 OR id IN "
    "(SELECT source FROM rec_folders WHERE stage=0 AND id IN news)) UNION "
    "SELECT id FROM rec_shows WHERE stage=0 AND active=1 AND (id=?3 OR id IN "
    "(SELECT source FROM rec_show_folders WHERE stage=0 AND id IN pod))) "
    "INSERT INTO rec_pending SELECT id,?1,?2,NULL FROM rec_items WHERE stage=0 AND source IN sources" :
    "INSERT INTO rec_pending SELECT id,?1,?2,NULL FROM rec_visible WHERE id=?3";
  sqlite3_stmt *s=NULL;
  int ok=sqlite3_prepare_v2(db->db,query,-1,&s,NULL)==SQLITE_OK &&
    sqlite3_bind_text(s,1,send->operation,-1,SQLITE_STATIC)==SQLITE_OK &&
    sqlite3_bind_int(s,2,bulk || send->text[0]=='1')==SQLITE_OK &&
    sqlite3_bind_text(s,3,send->thread,-1,SQLITE_STATIC)==SQLITE_OK &&
    sqlite3_step(s)==SQLITE_DONE && sqlite3_changes(db->db)>0;
  sqlite3_finalize(s); return ok;
}
// @relation(RF-SW-REC-009, scope=range_end)

// @relation(RF-SW-REC-POD-004, scope=range_start, role=Implementation)
typedef enum { POD_NONE, POD_CHECKPOINT, POD_COMPLETE, POD_ENQUEUE, POD_REMOVE, POD_MOVE } PodcastAction;
static PodcastAction podcast_action(const char *action)
{
  static const char *const actions[]={"","checkpoint","complete","enqueue","remove","move"};
  if (action) for (size_t i=1;i<sizeof actions/sizeof *actions;++i)
    if (!strcmp(action,actions[i])) return (PodcastAction)i;
  return POD_NONE;
}

typedef struct {
  PodcastAction action;
  int64_t position,version,duration;
  const char *before;
} PodcastIntent;

static int podcast_overlay(RFStore *db,const RFSend *send,const PodcastIntent *intent)
{
  int versioned=intent->action>=POD_ENQUEUE, move=intent->action==POD_MOVE;
  sqlite3_stmt *s=NULL;
  int ok=sqlite3_prepare_v2(db->db,"SELECT 1 FROM rec_podcasts p WHERE p.stage=0 AND p.id=?1 AND "
    "(NOT ?2 OR EXISTS(SELECT 1 FROM rec_pod_state WHERE stage=0 AND version=?3)) AND "
    "(NOT ?4 OR (p.ordinal>0 AND (?5='' OR EXISTS(SELECT 1 FROM rec_podcasts a WHERE a.stage=0 AND a.id=?5 AND a.ordinal>0))))",
    -1,&s,NULL)==SQLITE_OK && sqlite3_bind_text(s,1,send->thread,-1,SQLITE_STATIC)==SQLITE_OK &&
    sqlite3_bind_int(s,2,versioned)==SQLITE_OK && sqlite3_bind_int64(s,3,intent->version)==SQLITE_OK &&
    sqlite3_bind_int(s,4,move)==SQLITE_OK && sqlite3_bind_text(s,5,intent->before,-1,SQLITE_STATIC)==SQLITE_OK &&
    sqlite3_step(s)==SQLITE_ROW;
  sqlite3_finalize(s);
  if (!ok) return 0;

  cJSON *json=cJSON_CreateObject();
  char *wire=json && cJSON_AddStringToObject(json,"operationId",send->operation) &&
    cJSON_AddStringToObject(json,"id",send->thread) && cJSON_AddStringToObject(json,"action",send->text) &&
    (intent->action!=POD_CHECKPOINT || cJSON_AddNumberToObject(json,"positionMs",(double)intent->position)) &&
    (!intent->duration || cJSON_AddNumberToObject(json,"durationMs",(double)intent->duration)) &&
    (!versioned || cJSON_AddNumberToObject(json,"queueVersion",(double)intent->version)) &&
    (!move || cJSON_AddStringToObject(json,"beforeId",intent->before)) ? cJSON_PrintUnformatted(json) : NULL;
  s=NULL;
  ok=wire && sqlite3_prepare_v2(db->db,"UPDATE noc_intents SET payload=?1 WHERE operation=?2",-1,&s,NULL)==SQLITE_OK &&
    sqlite3_bind_text(s,1,wire,-1,SQLITE_STATIC)==SQLITE_OK && sqlite3_bind_text(s,2,send->operation,-1,SQLITE_STATIC)==SQLITE_OK &&
    sqlite3_step(s)==SQLITE_DONE && sqlite3_changes(db->db)==1;
  sqlite3_finalize(s); cJSON_free(wire); cJSON_Delete(json);
  if (!ok || intent->action==POD_CHECKPOINT) return ok; /* Resume stays confirmed. */

  char *query=sqlite3_mprintf("INSERT INTO rec_pod_pending VALUES(%Q,%Q,%Q,%Q,NULL)",
    send->operation,send->thread,send->text,intent->before);
  ok=query && sqlite3_exec(db->db,query,NULL,NULL,NULL)==SQLITE_OK;
  sqlite3_free(query);
  if (ok && intent->action==POD_COMPLETE) {
    query=sqlite3_mprintf("INSERT INTO rec_pending VALUES(%Q,%Q,1,NULL)",send->thread,send->operation);
    ok=query && sqlite3_exec(db->db,query,NULL,NULL,NULL)==SQLITE_OK;
    sqlite3_free(query);
  }
  return ok && rf_rec_podcast_order(db);
}

static int rec_record(RFStore *db,const char *op,RFSendState next,const char *cursor)
{
  char *query=next==RF_FAILED ? sqlite3_mprintf("DELETE FROM rec_pending WHERE op=%Q;DELETE FROM rec_pod_pending WHERE op=%Q",op,op) :
    sqlite3_mprintf("UPDATE rec_pending SET until=%Q WHERE op=%Q;UPDATE rec_pod_pending SET until=%Q WHERE op=%Q",cursor,op,cursor,op);
  int ok=query && sqlite3_exec(db->db,query,NULL,NULL,NULL)==SQLITE_OK;
  sqlite3_free(query);
  int order=sqlite3_changes(db->db)>0;
  /* Synchronization may already have published this commit or a newer one. */
  return ok && (next!=RF_ACCEPTED || rf_rec_retire(db)) && (!order || rf_rec_podcast_order(db));
}

static int rec_ack(const cJSON *value,const char *op,const char *id,const char *wire,const char *action)
{
  const char *operation=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(value,"operationId"));
  const char *target_id=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(value,"id"));
  const char *cursor=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(value,"cursor"));
  if (!operation || strcmp(operation,op) || !target_id || strcmp(target_id,id) || !rf_rec_cursor_valid(cursor,0) ||
      !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(value,"accepted"))) return 0;
  if (*action) {
    const char *actual=cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(value,"action"));
    const cJSON *version=cJSON_GetObjectItemCaseSensitive(value,"queueVersion");
    double n=cJSON_GetNumberValue(version);
    return actual && !strcmp(actual,action) && cJSON_IsNumber(version) && n>=0 && n<9e15 && n==(int64_t)n;
  }
  const cJSON *seen=cJSON_GetObjectItemCaseSensitive(value,"read");
  return cJSON_IsBool(seen) && !!cJSON_IsTrue(seen)==(strstr(wire,"\"read\":true")!=NULL);
}
// @relation(RF-SW-REC-POD-004, scope=range_end)
