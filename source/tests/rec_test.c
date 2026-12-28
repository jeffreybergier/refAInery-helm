#include "noc_outbox.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SRC "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define ITEM "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
#define REF "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc"
#define EPOCH "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee:"
#define ENTRY "{\"type\":\"item\",\"id\":\"" ITEM "\",\"source\":\"" SRC "\",\"ref\":\"" REF "\",\"title\":\"日本\",\"kind\":\"full\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\",\"bytes\":7,\"revision\":\"40a760a7f805ae55dcd81a13a75e0c46d01949cc83f92c3d11711031b69cbae1\",\"assets\":[]},\"received\":100,\"read\":false}"
static const char *reply;
static int posts;
static char receipt[512];
int rf_noc_request(const RFNoc *n,const char *path,const char *body,RFResponse *r)
{
  (void)n; assert(!body && !strncmp(path,"/api/rec/",9));
  if (strstr(path,"bodies?")) assert(strstr(path,"format=doc-v1"));
  const char *result=strstr(path,"receipt?") ? receipt : reply;
  *r=(RFResponse){200,strdup(result),strlen(result)};
  return 1;
}
int rf_noc_request_kind(const RFNoc *n,const char *path,const char *kind,const char *body,RFResponse *r)
{
  (void)n; (void)r; assert(!strcmp(kind,"rec-read") && !strcmp(path,"/api/rec/read"));
  assert(strstr(body,"\"read\":true"));
  snprintf(receipt,sizeof receipt,"%.*s,\"accepted\":true,\"cursor\":\"" EPOCH "3\"}",(int)strlen(body)-1,body);
  ++posts; return 0;
}
void rf_noc_response_free(RFResponse *r) { free(r->data); }
static int scalar(RFStore *db,const char *sql)
{
  sqlite3_stmt *s=NULL;
  assert(sqlite3_prepare_v2(db->db,sql,-1,&s,NULL)==SQLITE_OK && sqlite3_step(s)==SQLITE_ROW);
  int n=sqlite3_column_int(s,0); sqlite3_finalize(s); return n;
}
// @relation(RF-SWT-REC-005, scope=line, role=Test)
int main(void)
{
  RFStore db; RFNoc n={0}; char cursor[RF_CURSOR_SIZE];
  assert(rf_store_open(&db,":memory:")==SQLITE_OK && rf_noc_outbox_init(&db));
  reply="{\"snapshot\":true,\"reset\":false,\"more\":false,\"cursor\":\"" EPOCH "2\",\"rows\":[{\"type\":\"source\",\"id\":\"" SRC "\",\"active\":true,\"title\":\"News\",\"folders\":[]}," ENTRY "]}";
  assert(rf_rec_step(&n,&db,1,"")==1);
  assert(scalar(&db,"SELECT count(*) FROM rec_visible")==1);
  reply="{\"bodies\":[{\"ref\":\"" REF "\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\",\"revision\":\"40a760a7f805ae55dcd81a13a75e0c46d01949cc83f92c3d11711031b69cbae1\",\"bytes\":7,\"offset\":0,\"nextOffset\":null,\"markdown\":\"# Story\",\"assets\":[]}}]}";
  assert(rf_rec_step(&n,&db,0,ITEM)==1 && scalar(&db,"SELECT count(*) FROM rec_bodies")==1);
  assert(rf_rec_queue(&db,ITEM,1,0));
  assert(scalar(&db,"SELECT seen FROM rec_visible")==1);
  assert(rf_noc_dispatch(&n,&db) && posts==1);
  assert(scalar(&db,"SELECT state FROM outbox")==RF_UNKNOWN);
  assert(sqlite3_exec(db.db,"UPDATE noc_intents SET checked=0",NULL,NULL,NULL)==SQLITE_OK);
  assert(rf_noc_dispatch(&n,&db) && posts==1 && scalar(&db,"SELECT state FROM outbox")==RF_ACCEPTED);
  reply="{\"snapshot\":true,\"reset\":true,\"more\":true,\"cursor\":\"" EPOCH "1:4\",\"rows\":[" ENTRY "]}";
  assert(rf_rec_step(&n,&db,1,"")==2);
  assert(scalar(&db,"SELECT seen FROM rec_visible")==1);
  reply="{\"snapshot\":true,\"more\":false,\"reset\":false,\"cursor\":\"" EPOCH "4\",\"rows\":[{}]}";
  assert(rf_rec_step(&n,&db,1,"")<0);
  assert(rf_store_cursor_get(&db,RF_REC,cursor)==SQLITE_OK && !strcmp(cursor,EPOCH "2"));
  reply="{\"snapshot\":true,\"more\":false,\"reset\":false,\"cursor\":\"" EPOCH "4\",\"rows\":[{\"type\":\"source\",\"id\":\"" SRC "\",\"title\":\"News\",\"folders\":[],\"active\":true}]}";
  assert(rf_rec_step(&n,&db,1,"")==1);
  assert(scalar(&db,"SELECT seen FROM rec_visible")==0);
  /* A reset or a read-only change must not fetch the same ref again. */
  assert(rf_rec_step(&n,&db,0,ITEM)==0 && scalar(&db,"SELECT count(*) FROM rec_bodies")==1);
  assert(!rf_rec_queue(&db,SRC,1,EPOCH "2"));
  assert(rf_rec_queue(&db,SRC,1,EPOCH "4") && scalar(&db,"SELECT seen FROM rec_visible")==1);
  assert(rf_rec_queue(&db,ITEM,0,NULL) && scalar(&db,"SELECT seen FROM rec_visible")==0);
  rf_store_close(&db); puts("rec-test ok");
}
