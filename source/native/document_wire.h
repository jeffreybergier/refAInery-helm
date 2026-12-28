/* Included by noc_sync.c. Worker-only. Complete and verify each value before
 * opening the page transaction. A failed attempt has no durable staging. */
#include "document_digest.h"
#define DOC_MAIL 4
#define DOC_LIMIT 2097152
#define DOC_PAGE 65536

// @relation(RF-SW-DOC-001, scope=line, role=Implementation)
static RFDocState wire_state(const cJSON *doc)
{
  static const char *const names[]={"","ready","pending","unavailable","oversized","attachment-only"};
  if (cJSON_IsObject(doc) && !strcmp(str_or(doc,"profile"),"rf-md-1"))
    for (int i=1;i<=RF_DOC_ATTACHMENT_ONLY;++i)
      if (!strcmp(str_or(doc,"state"),names[i])) return (RFDocState)i;
  return RF_DOC_STALE;
}

/* cJSON treats U+0000 as a string terminator. Reject it on the wire, but
 * allow escaped backslashes followed by the literal characters u0000. */
static int document_json(const char *data,size_t size)
{
  if (size>1048576) return 0;
  for (size_t i=0;i<size;++i)
    if (data[i]=='\\' && ++i+5<=size && !memcmp(data+i,"u0000",5)) return 0;
  return 1;
}

static int scalar_text(const char *text)
{
  const unsigned char *p=(const unsigned char *)text;
  while (*p) {
    unsigned c=*p++;
    if (c<128) { if (c=='\r') return 0; continue; }
    if (c<194 || c>244 || (c==224 && *p<160) || (c==237 && *p>=160) ||
        (c==240 && *p<144) || (c==244 && *p>=144)) return 0;
    for (int i=c<224 ? 1 : c<240 ? 2 : 3;i;--i)
      if ((*p++&192)!=128) return 0;
  }
  return 1;
}

static int wire_digest(cJSON *doc)
{
  cJSON *tuple=cJSON_CreateArray();
  int ok=tuple && cJSON_AddItemReferenceToArray(tuple,cJSON_GetObjectItemCaseSensitive(doc,"profile")) &&
    cJSON_AddItemReferenceToArray(tuple,cJSON_GetObjectItemCaseSensitive(doc,"markdown")) &&
    cJSON_AddItemReferenceToArray(tuple,cJSON_GetObjectItemCaseSensitive(doc,"assets"));
  char *bytes=ok ? cJSON_PrintUnformatted(tuple) : NULL;
  ok=bytes && digest_matches(bytes,str(doc,"revision"));
  cJSON_free(bytes);
  cJSON_Delete(tuple);
  return ok;
}

static int valid_assets(const cJSON *assets,int rec)
{
  const cJSON *item;
  const char *prior="";
  if (!cJSON_IsArray(assets) || (!rec && assets->child)) return 0;
  cJSON_ArrayForEach(item,assets) {
    const char *id=cJSON_GetStringValue(item);
    if (!key_ok(id) || strcmp(id,prior)<=0) return 0;
    prior=id;
  }
  return 1;
}

static int wire_fields(const cJSON *doc,int count)
{
  const cJSON *node;
  cJSON_ArrayForEach(node,doc) {
    if (--count<0 || !node->string || get(doc,node->string)!=node) return 0;
  }
  return !count;
}

// @relation(RF-SW-DOC-007, scope=line, role=Implementation)
static int assemble(const RFNoc *noc,cJSON *doc,int module,const char *path,const char *ref,long *status)
{
  RFDocState state=wire_state(doc);
  if (state!=RF_DOC_READY)
    return state!=RF_DOC_STALE && (state!=RF_DOC_ATTACHMENT_ONLY || module==DOC_MAIL) && wire_fields(doc,2);
  const char *rev=str(doc,"revision");
  const cJSON *assets=get(doc,"assets");
  double total=cJSON_GetNumberValue(get(doc,"bytes"));
  if (!key_ok(rev) || !valid_assets(assets,module==RF_REC) ||
      !(total>=0 && total<=DOC_LIMIT && total==(int)total)) return 0;
  int bytes=(int)total, offset=0, ok=0;
  char *full=malloc((size_t)bytes+1);
  if (!full) return 0;
  cJSON *response=NULL;
  const cJSON *page=doc;
  if (!get(doc,"markdown") && !get(doc,"offset") && !get(doc,"nextOffset") && wire_fields(doc,5)) page=NULL;
  for (;;) {
    if (page) {
      const char *part=str(page,"markdown");
      const cJSON *next=get(page,"nextOffset");
      if (wire_state(page)!=RF_DOC_READY || !wire_fields(page,8) ||
          strcmp(str_or(page,"revision"),rev) || cJSON_GetNumberValue(get(page,"bytes"))!=bytes ||
          cJSON_GetNumberValue(get(page,"offset"))!=offset ||
          (page!=doc && !cJSON_Compare(assets,get(page,"assets"),1)) || !part || !scalar_text(part)) break;
      size_t n=strlen(part);
      if ((!n && bytes) || n>DOC_PAGE || n>(size_t)(bytes-offset)) break;
      memcpy(full+offset,part,n);
      offset+=(int)n;
      if (offset==bytes) { ok=cJSON_IsNull(next); break; }
      if (cJSON_GetNumberValue(next)!=offset) break;
    }
    cJSON_Delete(response);
    char *url=path ? sqlite3_mprintf("%s&revision=%s&offset=%d",path,rev,offset) : NULL;
    response=url ? json_status(noc,url,NULL,status) : NULL;
    sqlite3_free(url);
    const cJSON *row=response;
    if (module==RF_REC) {
      const cJSON *batch=get(response,"bodies");
      row=cJSON_GetArrayItem(batch,0);
      if (!cJSON_IsArray(batch) || cJSON_GetArraySize(batch)!=1 || strcmp(str_or(row,"ref"),ref)) break;
    }
    page=get(row,"document");
    if (!page || !wire_fields(row,module==RF_REC ? 2 : 1)) break;
  }
  cJSON_Delete(response);
  if (ok) {
    full[bytes]=0;
    cJSON_DeleteItemFromObjectCaseSensitive(doc,"markdown");
    ok=cJSON_AddStringToObject(doc,"markdown",full) && wire_digest(doc);
  }
  free(full);
  return ok;
}

/* The current projection and all its slots are replaced in one transaction.
 * Art slots have SQL NULL instead of prose and no declared capabilities. */
// @relation(RF-SW-DOC-006, scope=line, role=Implementation)
static int publish_doc(RFStore *db,int module,const char *owner,const char *id,const char *box,
                       int slot,const char *ref,const cJSON *doc,int available,const char *title,const char *subtitle)
{
  sqlite3_stmt *q=NULL;
  char *assets=doc && get(doc,"assets") ? cJSON_PrintUnformatted(get(doc,"assets")) : NULL;
  if (doc && get(doc,"assets") && !assets) return 0;
  const char *body=doc ? str_or(doc,"markdown") : available ? NULL : "";
  RFDocState state=doc ? wire_state(doc) : available ? RF_DOC_READY : RF_DOC_UNAVAILABLE;
  int ok=sqlite3_prepare_v2(db->db,
    "INSERT INTO documents VALUES(?1,?2,?3,?4,?5,'rf-md-1',?6,?7,?8,?9,?10,?11,?12,?13) "
    "ON CONFLICT(module,owner,id,box,slot,profile) DO UPDATE SET "
    "ref=?6,state=?7,revision=?8,bytes=?9,markdown=?10,assets=?11,title=?12,subtitle=?13 "
    "WHERE ref!=?6 OR state!=?7 OR revision!=?8 OR title!=?12 OR subtitle!=?13",
    -1,&q,NULL)==SQLITE_OK && sqlite3_bind_int(q,1,module)==SQLITE_OK &&
    sqlite3_bind_text(q,2,owner,-1,SQLITE_STATIC)==SQLITE_OK &&
    sqlite3_bind_text(q,3,id,-1,SQLITE_STATIC)==SQLITE_OK &&
    sqlite3_bind_text(q,4,box,-1,SQLITE_STATIC)==SQLITE_OK &&
    sqlite3_bind_int(q,5,slot)==SQLITE_OK && sqlite3_bind_text(q,6,ref,-1,SQLITE_STATIC)==SQLITE_OK &&
    sqlite3_bind_int(q,7,state)==SQLITE_OK &&
    sqlite3_bind_text(q,8,str_or(doc,"revision"),-1,SQLITE_STATIC)==SQLITE_OK &&
    sqlite3_bind_int(q,9,(int)number(doc,"bytes"))==SQLITE_OK &&
    sqlite3_bind_text(q,10,body,-1,SQLITE_STATIC)==SQLITE_OK &&
    sqlite3_bind_text(q,11,assets ? assets : "[]",-1,SQLITE_STATIC)==SQLITE_OK &&
    sqlite3_bind_text(q,12,title,-1,SQLITE_STATIC)==SQLITE_OK &&
    sqlite3_bind_text(q,13,subtitle,-1,SQLITE_STATIC)==SQLITE_OK && sqlite3_step(q)==SQLITE_DONE;
  sqlite3_finalize(q);
  cJSON_free(assets);
  return ok;
}
