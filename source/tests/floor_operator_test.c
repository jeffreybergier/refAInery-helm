#include "noc_sync.h"
#include "noc_outbox.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define KEY "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define JOB "request-example"
static RFStore db;
static const char *detail;
static int pinned, offline;
int rf_noc_request(const RFNoc *n,const char *path,const char *body,RFResponse *r)
{
  (void)n;
  assert(!body && sqlite3_get_autocommit(db.db));
  if (offline) return 0;
  const char *json=detail;
  if (!strcmp(path,"/api/request-state/" JOB))
    json="{\"id\":\"" JOB "\",\"runId\":\"run\",\"status\":\"running\",\"canSteer\":true,\"canWrapUp\":true,\"timeBoundStage\":\"grace\",\"steering\":[{\"kind\":\"steer\",\"targets\":[{\"id\":\"agent-002\",\"state\":\"delivered\"}]}]}";
  else if (!strcmp(path,"/api/pi-sessions/" KEY "/statistics/responses?offset=50"))
    json="{\"responses\":[{\"line\":51,\"model\":\"test-model\",\"usage\":{\"tokens\":{\"input\":11},\"cost\":{\"total\":0.02}}}],\"nextOffset\":null}";
  else if (!strcmp(path,"/api/pi-sessions/" KEY "/statistics"))
    json="{\"usage\":{\"records\":2,\"providerCostRecords\":1},\"baseline\":{\"value\":1.4},\"byModel\":[{\"model\":\"example\"}]}";
  else {
    assert(strstr(path,"/api/pi-sessions/" KEY "?"));
    if (pinned) assert(strstr(path,"tip=23") && strstr(path,"errors=0") && strstr(path,"usage=1"));
  }
  r->data=strdup(json); r->length=strlen(json); r->status=200; return 1;
}
int rf_noc_request_kind(const RFNoc *n,const char *p,const char *k,const char *b,RFResponse *r)
{ (void)k; return rf_noc_request(n,p,b,r); }
void rf_noc_response_free(RFResponse *r) { free(r->data); }
static void sql(const char *s) { assert(sqlite3_exec(db.db,s,NULL,NULL,NULL)==SQLITE_OK); }
static int contains(const char *text)
{
  sqlite3_stmt *s=NULL;
  assert(sqlite3_prepare_v2(db.db,"SELECT 1 FROM floor_lines WHERE instr(title||detail,?1)>0",-1,&s,NULL)==SQLITE_OK);
  sqlite3_bind_text(s,1,text,-1,SQLITE_STATIC);
  int found=sqlite3_step(s)==SQLITE_ROW; sqlite3_finalize(s); return found;
}
int main(void)
{
  RFNoc n={0};
  assert(rf_store_open(&db,":memory:")==SQLITE_OK && rf_noc_outbox_init(&db));
  sql("INSERT INTO sessions(key,title,modified) VALUES('" KEY "','Pi',1)");
  detail="{\"entries\":[],\"cursor\":\"a\",\"followup\":\"idle\",\"seenLine\":7,\"seenKind\":\"steering\","
    "\"readToken\":\"0123456789012345678901234567890123456789012\",\"confirmations\":[{\"line\":7,\"requestId\":\"request-test\","
    "\"operationId\":\"op1\",\"targets\":[{\"id\":\"agent-1\",\"title\":\"Developer\"}]}]}";
  assert(rf_noc_history(&n,&db,RF_FLOOR,KEY));
  RFEntry e={.id="7:000000",.card="steering",.key.time=7}; RFChatFlag f;
  rf_chat_flags(&db,RF_FLOOR,KEY,"",&e,1,&f);
  assert(f.seen && f.count==1 && !strcmp(f.names[0],"Developer"));
  char token[44]; assert(rf_chat_read_token(&db,KEY,token));
  assert(rf_noc_can_queue(&db,RF_FLOOR,KEY));
  /* An explicit rejection can be retried; a lost prompt ACK never can. */
  assert(rf_noc_queue_floor_action(&db,RF_NOC_PROMPT,KEY,NULL,NULL,"test prompt"));
  RFSend pending;
  size_t count;
  assert(!rf_store_outbox(&db,RF_FLOOR,KEY,&pending,1,&count) && count==1);
  sql("UPDATE outbox SET state=2");
  assert(!rf_noc_failed_send(&db,RF_FLOOR,KEY,pending.operation,0));
  assert(!rf_noc_failed_send(&db,RF_FLOOR,KEY,pending.operation,1));
  sql("UPDATE outbox SET state=4");
  assert(rf_noc_failed_send(&db,RF_FLOOR,KEY,pending.operation,0));
  assert(!rf_store_outbox(&db,RF_FLOOR,KEY,&pending,1,&count) && count==1 && pending.status==RF_QUEUED);
  sql("UPDATE outbox SET state=4");
  detail="{\"entries\":[],\"cursor\":\"b\",\"followup\":\"running\",\"delegations\":["
    "{\"id\":\"agent-002\",\"status\":\"running\",\"rosterStatus\":\"queued\"},"
    "{\"id\":\"agent-003\",\"status\":\"skipped\"},{\"id\":\"agent-004\",\"status\":\"complete\"},"
    "{\"id\":\"agent-005\",\"status\":\"staged\"},{\"id\":\"agent-006\",\"status\":\"ready\"}]}";
  assert(rf_noc_history(&n,&db,RF_FLOOR,KEY) && !rf_noc_can_queue(&db,RF_FLOOR,KEY));
  assert(contains("agent-002 · queued") && contains("agent-003 · cancelled") && contains("agent-004 · completed"));
  assert(contains("agent-005 · queued") && contains("agent-006 · queued"));
  assert(!rf_noc_failed_send(&db,RF_FLOOR,KEY,pending.operation,0));
  assert(rf_noc_failed_send(&db,RF_FLOOR,KEY,pending.operation,1));
  assert(!rf_store_outbox(&db,RF_FLOOR,KEY,&pending,1,&count) && !count);
  sql("CREATE TEMP TABLE no_orphans(n INTEGER CHECK(n=0));"
      "INSERT INTO no_orphans SELECT count(*) FROM noc_compose_actions");
  sql("UPDATE sessions SET m_request='" JOB "',m_run='run',m_status='running',m_agent='agent-002';"
      "INSERT INTO requests(id,status,run) VALUES('" JOB "','running','run')");
  detail="{\"entries\":[],\"cursor\":\"c\",\"canReply\":false,\"tips\":[{\"line\":23}],\"outcome\":{\"title\":\"example outcome\"}}";
  assert(rf_noc_history(&n,&db,RF_FLOOR,KEY) && rf_floor_live(&n,&db,KEY));
  RFFloorAccess a=rf_floor_access(&db,KEY);
  assert(a.steer && !a.wrap && !a.cancel && !strcmp(a.request,JOB));
  sql("UPDATE sessions SET m_status='queued'");
  a=rf_floor_access(&db,KEY);
  assert(a.steer && !strcmp(a.status,"queued"));
  assert(contains("delivered") && contains("grace") && contains("example outcome"));
  assert(!rf_noc_queue_floor_action(&db,RF_NOC_STEER,KEY,JOB,"agent-001","wrong target"));
  assert(!rf_noc_queue_floor_action(&db,RF_NOC_REPLY,KEY,JOB,"agent-002","steer"));
  assert(!rf_noc_queue_floor_action(&db,RF_NOC_PROMPT,KEY,JOB,"agent-002","steer"));
  char draft[64];
  assert(!rf_store_draft_set(&db,RF_FLOOR,KEY,"steer"));
  assert(!rf_store_draft_set(&db,RF_FLOOR,"steer:" KEY,"steer"));
  assert(rf_noc_queue_floor_action(&db,RF_NOC_STEER,KEY,JOB,"agent-002","steer"));
  assert(!rf_store_draft_get(&db,RF_FLOOR,KEY,draft,sizeof draft) && !strcmp(draft,"steer"));
  assert(!rf_store_draft_get(&db,RF_FLOOR,"steer:" KEY,draft,sizeof draft) && !*draft);
  /* Two identical sends. Only the confirmed operation leaves the local tail,
   * including when confirmation arrives after the transcript card. */
  assert(rf_noc_queue_floor_action(&db,RF_NOC_STEER,KEY,JOB,"agent-002","steer"));
  sql("UPDATE outbox SET state=3");
  RFSend sends[2];
  assert(!rf_store_outbox(&db,RF_FLOOR,KEY,sends,2,&count) && count==2);
  detail="{\"entries\":[{\"line\":13,\"kind\":\"steering\",\"actor\":\"user\",\"title\":\"Operator steering\",\"body\":[]},"
    "{\"line\":14,\"kind\":\"answer\",\"title\":\"Acknowledged\",\"body\":[]}],\"cursor\":\"d\"}";
  assert(rf_noc_history(&n,&db,RF_FLOOR,KEY));
  assert(!rf_store_outbox(&db,RF_FLOOR,KEY,sends,2,&count) && count==2);
  char receipt[512];
  snprintf(receipt,sizeof receipt,"{\"entries\":[],\"cursor\":\"e\",\"outcome\":{\"title\":\"example outcome\"},"
    "\"confirmations\":[{\"line\":13,\"requestId\":\"" JOB "\",\"operationId\":\"%s\",\"targets\":[{\"id\":\"agent-002\"}]},"
    "{\"line\":14,\"requestId\":\"" JOB "\",\"operationId\":\"%s\",\"targets\":[{\"id\":\"agent-002\"}]}]}",sends[0].operation,sends[1].operation);
  detail=receipt;
  assert(rf_noc_history(&n,&db,RF_FLOOR,KEY));
  RFSend remaining[2];
  assert(!rf_store_outbox(&db,RF_FLOOR,KEY,remaining,2,&count) && count==1 && !strcmp(remaining[0].operation,sends[1].operation));
  sql("UPDATE sessions SET is_root=1,m_status='completed'");
  a=rf_floor_access(&db,KEY); assert(!a.steer && a.wrap && a.cancel);
  sql("UPDATE sessions SET m_status='running',m_run='different'");
  a=rf_floor_access(&db,KEY); assert(!a.steer && !a.wrap && !a.cancel);
  sql("UPDATE sessions SET m_run='run'");
  pinned=1;
  detail="{\"entries\":[],\"cursor\":\"other\",\"tip\":24}";
  assert(!rf_floor_view(&n,&db,KEY,23,1,1));
  assert(!rf_floor_access(&db,KEY).tip && contains("example outcome"));
  detail="{\"entries\":[],\"cursor\":\"pinned\",\"tip\":23,\"canReply\":true}";
  assert(rf_floor_view(&n,&db,KEY,23,1,1));
  assert(rf_noc_history(&n,&db,RF_FLOOR,KEY));
  a=rf_floor_access(&db,KEY); assert(a.tip==23 && a.hide_errors && a.usage && !a.steer && !a.wrap && !a.cancel);
  offline=1; assert(!rf_floor_view(&n,&db,KEY,0,0,0) && rf_floor_access(&db,KEY).tip==23);
  offline=0; pinned=0;
  assert(rf_floor_view(&n,&db,KEY,0,0,0));
  offline=1;
  assert(!rf_floor_live(&n,&db,KEY) && !rf_floor_access(&db,KEY).steer);
  offline=0;
  detail="{\"entries\":[{\"kind\":\"usage\",\"line\":31,\"body\":[],\"title\":\"Model usage\",\"usage\":{\"tokens\":{\"reasoning\":13}},\"cacheMiss\":{\"missedTokens\":10}}],"
    "\"cursor\":\"d\",\"outcome\":{\"title\":\"Failure\",\"reason\":\"An important message that has to be long enough to exercise the small screen presentation and continue onto more rows.\"}}";
  assert(rf_floor_view(&n,&db,KEY,0,0,1));
  assert(contains("reasoning: 13") && contains("missedTokens"));
  RFFloorPanel panel={.section=FLOOR_INFO};
  rf_floor_lines(&db,KEY,&panel);
  assert(panel.count>=2 && strstr(panel.rows[panel.count-1].detail,"rows."));
  assert(rf_noc_statistics(&n,&db,KEY) && contains("example") && contains("OpenRouter"));
  assert(rf_floor_responses(&n,&db,KEY,50) && contains("test-model"));
  rf_store_close(&db); puts("FLOOR operator checks passed");
}
