// @relation(RF-SW-HELM-034, scope=line, role=Implementation)
/* Encode once per actual POST, never for status checks. Keep the Base64
 * copy out of SQLite and avoid another 11 MiB copy through a JSON tree. */
static char *photo_wire(RFStore *db,const char *op,const char *room)
{
  sqlite3_stmt *q=NULL;
  char *wire=NULL;
  if (sqlite3_prepare_v2(db->db,"SELECT original FROM photo_items p JOIN photo_bytes b USING(key) "
      "WHERE p.operation=?1 AND p.room=?2 AND p.size=length(original)",-1,&q,NULL)==SQLITE_OK &&
      sqlite3_bind_text(q,1,op,-1,SQLITE_STATIC)==SQLITE_OK && sqlite3_bind_text(q,2,room,-1,SQLITE_STATIC)==SQLITE_OK &&
      sqlite3_step(q)==SQLITE_ROW) {
    int n=sqlite3_column_bytes(q,0);
    const unsigned char *p=sqlite3_column_blob(q,0);
    cJSON *head=cJSON_CreateObject();
    char *prefix=head && cJSON_AddStringToObject(head,"id",room) && cJSON_AddStringToObject(head,"operationId",op)
      ? cJSON_PrintUnformatted(head) : NULL;
    cJSON_Delete(head);
    if (prefix && p && n>0 && n<=RF_PHOTO_LIMIT) {
      size_t cap=strlen(prefix)+16+4*((n+2)/3);
      wire=cJSON_malloc(cap);
      if (wire) {
        static const char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        prefix[strlen(prefix)-1]=0;
        char *w=wire+snprintf(wire,cap,"%s,\"image\":\"",prefix);
        for (int i=0;i<n;i+=3) {
          unsigned v=p[i]<<16 | (i+1<n ? p[i+1]<<8 : 0) | (i+2<n ? p[i+2] : 0);
          *w++=alphabet[v>>18]; *w++=alphabet[(v>>12)&63];
          *w++=i+1<n ? alphabet[(v>>6)&63] : '='; *w++=i+2<n ? alphabet[v&63] : '=';
        }
        strcpy(w,"\"}");
      }
    }
    cJSON_free(prefix);
  }
  sqlite3_finalize(q);
  return wire;
}

static void photo_expire(RFStore *db)
{
  /* Include definitive failures: these can remain visible for discard but
   * must not pin private bytes forever. */
  if (rf_store_begin(db)!=SQLITE_OK) return;
  if (sqlite3_exec(db->db,
      "UPDATE outbox SET state=4 WHERE state IN(0,1,2) AND created<=strftime('%s','now')-604800 "
      "AND operation IN (SELECT operation FROM photo_items WHERE operation IS NOT NULL);"
      "DELETE FROM photo_bytes WHERE key IN (SELECT p.key FROM photo_items p JOIN outbox o USING(operation) "
      "WHERE o.created<=strftime('%s','now')-604800)",NULL,NULL,NULL)==SQLITE_OK && rf_store_commit(db)==SQLITE_OK) return;
  (void)rf_store_rollback(db);
}
