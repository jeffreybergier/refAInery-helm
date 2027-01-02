/* Optional chat snapshots. Called inside the worker's catalog/detail transaction.
 * The UI never parses wire data or contacts the provider. */
static int mail_sql(RFStore *,const char *,...);

static int mess_receipts(RFStore *db,const char *room,const cJSON *row)
{
  const cJSON *items=get(row,"receipts"), *item;
  const char *seen=str(row,"readEvent");
  long long revision=number(row,"receiptRevision");
  if (!items) return !seen || rf_store_mess_marker(db,room,seen)==SQLITE_OK;
  if (!cJSON_IsArray(items) || revision<=0 || (seen && (*seen!='$' || strlen(seen)>=RF_ID_SIZE))) return 1;
  /* A malformed snapshot is not evidence of removal. */
  cJSON_ArrayForEach(item,items) {
    const char *user=str_or(item,"reader"), *name=str_or(item,"name"), *event=str_or(item,"event"), *scope=str(item,"scope");
    if (*user!='@' || strlen(user)>255 || strlen(name)>=RF_TITLE_SIZE || *event!='$' || strlen(event)>=RF_ID_SIZE ||
        !scope || strlen(scope)>=RF_ID_SIZE || (*scope && *scope!='$' && strcmp(scope,"main"))) return 1;
  }
  if (!mail_sql(db,"INSERT INTO chat_heads VALUES(1,%Q,%lld,'') ON CONFLICT(module,thread) DO UPDATE "
    "SET revision=excluded.revision WHERE revision<excluded.revision",room,revision)) return 0;
  if (!sqlite3_changes(db->db)) return 1;
  if (seen && rf_store_mess_marker(db,room,seen)!=SQLITE_OK) return 0;
  if (!mail_sql(db,"DELETE FROM chat_flags WHERE module=1 AND thread=%Q",room)) return 0;
  cJSON_ArrayForEach(item,items) {
    const char *user=str(item,"reader"), *name=str_or(item,"name");
    if (!mail_sql(db,"INSERT OR IGNORE INTO chat_flags VALUES(1,%Q,%Q,%Q,%Q,%Q,%d)",room,str(item,"event"),
        str(item,"scope"),user,*name ? name : user,!!cJSON_IsTrue(get(row,"receiptGroup")))) return 0;
  }
  return 1;
}

static int floor_receipts(RFStore *db,const char *key,const cJSON *doc,int pinned)
{
  const cJSON *ops=get(doc,"confirmations"), *op, *target;
  const char *token=str_or(doc,"readToken"), *kind=str_or(doc,"seenKind");
  long long line=number(doc,"seenLine");
  if (strlen(token)>43 || (ops && !cJSON_IsArray(ops))) return 1;
  /* Reconcile rather than delete/reinsert on every poll: flag changes invalidate
   * the FLOOR view, but duplicate or empty pages must not disturb a reader. */
  if (!mail_sql(db,"INSERT INTO chat_heads VALUES(2,%Q,0,%Q) ON CONFLICT(module,thread) DO UPDATE SET token=excluded.token "
      "WHERE token<>excluded.token;CREATE TEMP TABLE IF NOT EXISTS new_flags AS SELECT * FROM chat_flags WHERE 0;"
      "DELETE FROM new_flags",key,token)) return 0;
  if (line>0 && *kind && strlen(kind)<24 && !mail_sql(db,
      "INSERT INTO new_flags VALUES(2,%Q,'%lld:%q','','','',0)",key,line,kind)) return 0;
  cJSON_ArrayForEach(op,ops) {
    long long anchor=number(op,"line");
    if (anchor<=0 || !*str_or(op,"requestId") || !*str_or(op,"operationId") || !cJSON_IsArray(get(op,"targets"))) continue;
    cJSON_ArrayForEach(target,get(op,"targets")) {
      const char *id=str_or(target,"id"), *name=str_or(target,"title");
      if (!*id || strlen(id)>=RF_TITLE_SIZE || strlen(name)>=RF_TITLE_SIZE) continue;
      /* The accepted local send is a placeholder, not a second message.
       * Bind only the addressed operation to its actual projected card. */
      if (!pinned && !mail_sql(db,
          "WITH card AS (SELECT id FROM entries WHERE module=2 AND thread=%Q AND time=%lld "
          "AND card='steering' AND actor='user') UPDATE outbox SET echo=(SELECT id FROM card) "
          "WHERE operation=%Q AND module=2 AND thread=%Q AND state=%d AND (SELECT count(*) FROM card)=1 "
          "AND echo IS NULL AND EXISTS(SELECT 1 FROM sessions WHERE key=%Q AND m_request=%Q AND m_agent=%Q) "
          "AND EXISTS(SELECT 1 FROM noc_compose_actions a WHERE a.operation=outbox.operation AND a.kind='steer')",
          key,anchor,str(op,"operationId"),key,RF_ACCEPTED,key,str(op,"requestId"),id)) return 0;
      if (!mail_sql(db,"INSERT INTO new_flags VALUES(2,%Q,'%lld:steering','',%Q,%Q,%d)",key,anchor,id,
          *name ? name : id,!!cJSON_IsTrue(get(op,"multiple")))) return 0;
    }
  }
  return mail_sql(db,"DELETE FROM chat_flags AS f WHERE module=2 AND thread=%Q AND NOT EXISTS "
    "(SELECT 1 FROM new_flags n WHERE n.event=f.event AND n.reader=f.reader AND n.name=f.name AND n.grouped=f.grouped);"
    "INSERT OR IGNORE INTO chat_flags SELECT * FROM new_flags;DELETE FROM new_flags",key);
}
