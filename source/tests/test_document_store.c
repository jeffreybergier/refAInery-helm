#include "noc_outbox.h"
#include "parts.h"
#include <assert.h>
#include <cJSON.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define REV "52665a24ccecc0a03e32116a981dee6523a089148f576101fd31207f8a5a3cb4"
#define DOC "\"profile\":\"rf-md-1\",\"state\":\"ready\",\"revision\":\"" REV "\",\"bytes\":11,\"assets\":[]"
#define FIRST "{" DOC ",\"offset\":0,\"nextOffset\":3,\"markdown\":\"**A\"}"
#define LAST "{" DOC ",\"offset\":3,\"nextOffset\":null,\"markdown\":\" reply**\"}"
#define HISTORY "{\"messages\":[{\"id\":\"e\",\"sender\":\"S\",\"text\":\"literal\",\"document\":" FIRST "}]}"
static RFStore db;
#define KEY "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define REF "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
#define ITEM "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc"
#define CAP_REV "1ff17a8b12c5e205b9ee4df9a7ae0fc92f14e34c5f3c37af48088ce00aaa4c4a"
static int large,denied,conflict;
#define SPLIT_REV "a92a051d0c18d1782c9aae9169eff5751d746cc15168c8b9f59487f9d5f8aa7f"
static char *split;
static size_t expected;

/* transfer.json split-and-resume. Start with a descriptor only, then break
 * before the first scalar whose UTF-8 encoding crosses a page boundary. */
static int transfer(const char *path,RFResponse *r)
{
  size_t n=strlen(split);
  char *data=malloc(150000);
  assert(data);
  const char *p=strstr(path,"&offset=");
  if (!p) {
    assert(!expected);
    snprintf(data,150000,"{\"messages\":[{\"id\":\"split\",\"sender\":\"s\",\"document\":{"
      "\"profile\":\"rf-md-1\",\"state\":\"ready\",\"assets\":[],\"revision\":\"" SPLIT_REV "\",\"bytes\":%zu}}]}",n);
  } else {
    assert(strstr(path,"event=split") && strstr(path,"revision=" SPLIT_REV) && strtoul(p+8,NULL,10)==expected);
    size_t end=expected+65536;
    if (end>n) end=n;
    while (((unsigned char)split[end]&192)==128) --end;
    assert(expected || (end==65534 && !strncmp(split+end,"日",3)));
    char saved=split[end],next[32]="null";
    if (end<n) snprintf(next,sizeof next,"%zu",end);
    split[end]=0;
    cJSON *page=cJSON_CreateString(split+expected);
    split[end]=saved;
    char *part=cJSON_PrintUnformatted(page);
    assert(part);
    snprintf(data,150000,"{\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\",\"assets\":[],"
      "\"revision\":\"" SPLIT_REV "\",\"bytes\":%zu,\"offset\":%zu,\"nextOffset\":%s,\"markdown\":%s}}",n,expected,next,part);
    cJSON_free(part);
    cJSON_Delete(page);
    expected=end;
  }
  *r=(RFResponse){200,data,strlen(data)};
  return 1;
}
static const char *head=HISTORY,*tail="{\"document\":" LAST "}";
int rf_noc_request(const RFNoc *n,const char *path,const char *body,RFResponse *r)
{
  (void)n;
  if (strstr(path,"/mail/attachment?")) {
    assert(!body && !strcmp(path,"/api/mess/mail/attachment?account=a&mailbox=other&id=e&part=p%2F1"));
    *r=(RFResponse){denied ? 403 : 200,strdup("Hello"),5};
    return 1;
  }
  assert(!body && sqlite3_get_autocommit(db.db) && strstr(path,"format=doc-v1"));
  if (strstr(path,"/mail/thread"))
    assert(!strcmp(path,"/api/mess/mail/thread?account=a&id=group&format=doc-v1"));
  if (denied) { r->status=403; return 1; }
  if (split) return transfer(path,r);
  if (large) {
    int start=(large-1)*65536;
    char next[32]="null";
    if (large>1) {
      const char *offset=strstr(path,"&offset=");
      assert(offset && atoi(offset+8)==start && strstr(path,"revision=" CAP_REV));
    }
    if (large<32) snprintf(next,sizeof next,"%d",start+65536);
    char *page=malloc(67000);
    assert(page);
    int n=snprintf(page,67000,"%s{\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\","
      "\"revision\":\"" CAP_REV "\",\"bytes\":2097152,\"assets\":[],\"offset\":%d,\"nextOffset\":%s,\"markdown\":\"",
      large==1 ? "{\"messages\":[" : "",start,next);
    memset(page+n,'x',65536);
    strcpy(page+n+65536,large==1 ? "\"},\"id\":\"big\",\"sender\":\"s\"}]}" : "\"}}");
    *r=(RFResponse){200,page,strlen(page)};
    ++large;
    return 1;
  }
  const char *value=head;
  if (strstr(path,"kind=thread"))
    value="{\"items\":[{\"id\":\"e\",\"sender\":\"S\",\"text\":\"literal\",\"document\":" FIRST "}]}";
  if (strstr(path,"kind=reactions")) value="{\"items\":[]}";
  if (strstr(path,"revision=")) {
    assert(strstr(path,"revision=" REV "&offset=3"));
    assert(strstr(path,"&line=23&card=1&piece=1") || strstr(path,"/event?id=t&event=e") || strstr(path,"/content?account=a&mailbox=f&id=e"));
    if (conflict) { --conflict; r->status=409; return 1; }
    value=tail;
  }
  if (!value) return 0;
  *r=(RFResponse){200,strdup(value),strlen(value)};
  return 1;
}
int rf_noc_request_kind(const RFNoc *n,const char *p,const char *k,const char *b,RFResponse *r)
{
  (void)n; (void)p; (void)k; (void)b; (void)r;
  abort();
}
void rf_noc_response_free(RFResponse *r) { free(r->data); }

static void expect(RFDocState state,const char *body)
{
  RFEntry row;
  int found=0;
  assert(rf_store_entry_get(&db,RF_MESS,"t","e",&found,&row)==SQLITE_OK && found);
  assert(row.doc_state==state && !strcmp(row.text,body));
  if (state==RF_DOC_READY) assert(!strcmp(row.preview,"literal"));
}

// @relation(RF-SW-TEST-DOC-001, RF-SW-TEST-DOC-005, RF-SW-TEST-DOC-006, RF-SW-TEST-DOC-007, RF-SW-TEST-DOC-008, RF-SW-TEST-DOC-009, scope=range_start, role=Test)
int main(void)
{
  RFNoc n={0};
  assert(!rf_store_open(&db,":memory:") && rf_noc_outbox_init(&db));
  assert(!rf_store_entry(&db,RF_MESS,"t","e",1,"S","*stale*"));
  assert(!rf_store_draft_set(&db,RF_MESS,"t","draft"));
  expect(RF_DOC_STALE,"*stale*");
  const char *good=tail;
  tail=NULL;
  assert(!rf_noc_history(&n,&db,RF_MESS,"t"));
  expect(RF_DOC_STALE,"*stale*");
  tail=good;
  conflict=1;
  assert(rf_noc_history(&n,&db,RF_MESS,"t"));
  expect(RF_DOC_READY,"**A reply**");
  const char *faults[]={"{\"document\":" FIRST "}",
    "{\"document\":{" DOC ",\"offset\":3,\"nextOffset\":null,\"markdown\":\" reply*!\"}}",
    "{\"document\":{" DOC ",\"offset\":4,\"nextOffset\":null,\"markdown\":\"reply**\"}}",
    "{\"document\":{" DOC ",\"offset\":3,\"nextOffset\":null,\"markdown\":\" reply**\\u0000\"}}"};
  for (size_t i=0;i<sizeof faults/sizeof *faults;++i) {
    tail=faults[i];
    assert(!rf_noc_history(&n,&db,RF_MESS,"t"));
    expect(RF_DOC_READY,"**A reply**");
  }
  head="{\"messages\":[{\"id\":\"e\",\"sender\":\"S\",\"document\":{" DOC ",\"offset\":0,\"nextOffset\":null,"
       "\"markdown\":\"**A reply**\"},\"text\":\"literal\"}]}";
  assert(rf_noc_history(&n,&db,RF_MESS,"t"));
  head="{\"messages\":[{\"id\":\"e\",\"sender\":\"S\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\","
       "\"revision\":\"" REV "\",\"assets\":[],\"bytes\":2097153}}]}";
  assert(!rf_noc_history(&n,&db,RF_MESS,"t"));
  expect(RF_DOC_READY,"**A reply**");
  head="{\"messages\":[{\"id\":\"e\",\"sender\":\"S\",\"text\":\"not canonical\"}]}";
  assert(!rf_noc_history(&n,&db,RF_MESS,"t"));
  expect(RF_DOC_READY,"**A reply**");
  tail=good;
  head="{\"messages\":[{\"id\":\"$root\",\"sender\":\"S\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"pending\"}}]}";
  conflict=1;
  assert(rf_noc_history(&n,&db,RF_MESS,"t"));
  char *reply=rf_store_body(&db,RF_MESS,"t","$root","e");
  assert(reply && !strcmp(reply,"**A reply**"));
  sqlite3_free(reply);
  // @relation(RF-SW-TEST-MAIL-DOC-001, scope=range_start, role=Test)
  head="{\"id\":\"e\",\"subject\":\"Title\",\"document\":" FIRST "}";
  RFMailQuery q={.kind=MAIL_READ,.account="a",.folder="f",.key="e"};
  assert(rf_noc_mail(&n,&db,&q)==2);
  sqlite3_stmt *s=rf_mail_cached(&db,&q);
  assert(s && sqlite3_step(s)==SQLITE_ROW && sqlite3_column_int(s,3)==RF_DOC_READY);
  assert(!strcmp((const char *)sqlite3_column_text(s,1),"**A reply**"));
  sqlite3_finalize(s);
  q.account[0]='b';
  s=rf_mail_cached(&db,&q);
  assert(s && sqlite3_step(s)==SQLITE_DONE);
  sqlite3_finalize(s);
  q.account[0]='a';
  head="{\"id\":\"e\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"pending\"}}";
  assert(rf_noc_mail(&n,&db,&q)==2);
  s=rf_mail_cached(&db,&q);
  assert(s && sqlite3_step(s)==SQLITE_ROW && sqlite3_column_int(s,3)==RF_DOC_STALE);
  assert(!strcmp((const char *)sqlite3_column_text(s,1),"**A reply**"));
  sqlite3_finalize(s);
  denied=1;
  assert(!rf_noc_mail(&n,&db,&q));
  denied=0;
  s=rf_mail_cached(&db,&q);
  assert(s && sqlite3_step(s)==SQLITE_DONE);
  sqlite3_finalize(s);

  head="{\"messages\":[{\"mailbox\":\"f\",\"id\":\"e\",\"document\":" FIRST "},"
       "{\"mailbox\":\"other\",\"id\":\"e\",\"attachments\":[{\"id\":\"p/1\",\"name\":\"log\",\"size\":26214400,\"tooLarge\":true},"
       "{\"id\":\"p/2\",\"name\":\"over\",\"size\":26214401}],"
       "\"document\":{\"profile\":\"rf-md-1\",\"state\":\"attachment-only\"}}]}";
  RFMailQuery thread={.kind=MAIL_READ,.account="a",.folder="f",.key="group",.thread=1};
  assert(rf_noc_mail(&n,&db,&thread)==2);
  RFMailJob job={.op=MAIL_ATTACHMENT,.target={.account="a",.folder="other",.key="e"},.part="p/1"};
  RFMailDocument d={0};
  rf_mail_parts(&db,&job.target,&d);
  assert(d.parts_known && d.part_count==2 && !d.parts[0].oversized && d.parts[1].oversized);
  assert(!strcmp(d.parts[0].id,"p/1") && !strcmp(d.parts[0].name,"log"));
  free(d.parts);
  rf_noc_mail_action(&n,&db,&job);
  assert(job.length==5 && !memcmp(job.data,"Hello",5)); free(job.data); job.data=NULL;
  denied=1;
  rf_noc_mail_action(&n,&db,&job);
  assert(!job.data && job.error && strstr(job.error,"denied"));
  denied=0;
  s=rf_mail_cached(&db,&thread);
  assert(s && sqlite3_step(s)==SQLITE_ROW && sqlite3_column_int(s,4)==2);
  assert(!strcmp((const char *)sqlite3_column_text(s,1),"**A reply**"));
  sqlite3_finalize(s);
  thread.thread=2;
  s=rf_mail_cached(&db,&thread);
  assert(s && sqlite3_step(s)==SQLITE_ROW && sqlite3_column_int(s,3)==RF_DOC_ATTACHMENT_ONLY);
  sqlite3_finalize(s);
  thread.account[0]='b';
  s=rf_mail_cached(&db,&thread);
  assert(s && sqlite3_step(s)==SQLITE_DONE);
  sqlite3_finalize(s);
  thread.account[0]='a';
  head=NULL;
  assert(!rf_noc_mail(&n,&db,&thread));
  s=rf_mail_cached(&db,&thread);
  assert(s && sqlite3_step(s)==SQLITE_ROW);
  sqlite3_finalize(s);
  s=rf_mail_cached(&db,&q);
  assert(s && sqlite3_step(s)==SQLITE_ROW && !strcmp((const char *)sqlite3_column_text(s,1),"**A reply**"));
  sqlite3_finalize(s);
  strcpy(q.folder,"other");
  s=rf_mail_cached(&db,&q);
  assert(s && sqlite3_step(s)==SQLITE_ROW && sqlite3_column_int(s,3)==RF_DOC_ATTACHMENT_ONLY);
  sqlite3_finalize(s);

  /* A newly published ref must not expose the old body through a thread. */
  assert(!sqlite3_exec(db.db,"INSERT INTO mail_pages VALUES('new','a','other',0,0,1,0);"
    "INSERT INTO mail_items VALUES('new','e','','','changed',1,0)",NULL,NULL,NULL));
  s=rf_mail_cached(&db,&thread);
  assert(s && sqlite3_step(s)==SQLITE_ROW && sqlite3_column_int(s,3)==RF_DOC_UNAVAILABLE);
  sqlite3_finalize(s);
  denied=1;
  assert(!rf_noc_mail(&n,&db,&thread));
  denied=0;
  s=rf_mail_cached(&db,&thread);
  assert(s && sqlite3_step(s)==SQLITE_DONE);
  sqlite3_finalize(s);

  // @relation(RF-SW-TEST-MAIL-DOC-001, scope=range_end)
  const char suffix[]="\n\n### Anchor\n\n| A | B |\n|---|---|\n| 茶 | 500 |\n\n```\n*literal*\n```\n\n[Link](https://example.invalid/continued)\n";
  split=malloc(65538+2300*(sizeof suffix-1));
  assert(split);
  memset(split,'a',65534);
  memcpy(split+65534,"日",3);
  for (int i=0;i<2300;++i) memcpy(split+65537+i*(sizeof suffix-1),suffix,sizeof suffix);
  assert(rf_noc_history(&n,&db,RF_MESS,"t") && expected==strlen(split));
  char *text=rf_store_body(&db,RF_MESS,"t","","split");
  assert(text && !strcmp(text,split));
  sqlite3_free(text);
  free(split);
  split=NULL;
  large=1;
  assert(rf_noc_history(&n,&db,RF_MESS,"t") && large==33);
  large=0;
  char *full=rf_store_body(&db,RF_MESS,"t","","big");
  assert(full && strlen(full)==2097152 && strspn(full,"x")==2097152);
  sqlite3_free(full);

  head="{\"cursor\":\"abc\",\"entries\":[{\"line\":23,\"title\":\"First\",\"body\":[]},"
       "{\"line\":23,\"title\":\"Next\",\"body\":[{\"format\":\"image\",\"alt\":\"[Image]\"},"
       "{\"format\":\"document\",\"document\":" FIRST "}]}]}";
  assert(rf_noc_change_tier(&n,&db,KEY,4));
  RFDocState state;
  char *piece=NULL;
  assert(rf_doc_piece(&db,RF_FLOOR,KEY,"23:000001",0,&state,&piece) && !piece);
  assert(rf_doc_piece(&db,RF_FLOOR,KEY,"23:000001",1,&state,&piece) && !strcmp(piece,"**A reply**"));
  sqlite3_free(piece);
  assert(!sqlite3_exec(db.db,"UPDATE noc_transcripts SET tier=2",NULL,NULL,NULL));
  assert(!rf_doc_piece(&db,RF_FLOOR,KEY,"23:000001",1,&state,&piece));
  head="{\"cursor\":\"next\",\"entries\":[]}";
  assert(rf_noc_change_tier(&n,&db,KEY,2));
  assert(!rf_doc_piece(&db,RF_FLOOR,KEY,"23:000001",1,&state,&piece));

  head="{\"messages\":[{\"id\":\"e\",\"sender\":\"S\",\"text\":\"literal\",\"document\":" FIRST ","
       "\"parts\":[{\"document\":" FIRST "},{\"emoji\":\"a\",\"available\":true},"
       "{\"emoji\":\"a\",\"available\":false}]}]}";
  assert(rf_noc_history(&n,&db,RF_MESS,"t"));
  assert(rf_doc_piece(&db,RF_MESS,"t","e",1,&state,&piece) && !piece);
  assert(rf_doc_piece(&db,RF_MESS,"t","e",2,&state,&piece) && state==RF_DOC_UNAVAILABLE);
  sqlite3_free(piece);
  /* A long text slot must not erase or shift a later artwork slot. */
  char long_part[4001],batch[5000],slots[32];
  memset(long_part,'x',4000); long_part[4000]=0;
  snprintf(batch,sizeof batch,"{\"messages\":[{\"id\":\"e\",\"sender\":\"S\",\"document\":" FIRST ","
    "\"parts\":[{\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\",\"revision\":"
    "\"df91728af97d411760dc1c6b2d5df32e7d013c4bfbd9ec6da4b9e71098aee300\",\"bytes\":4000,"
    "\"assets\":[],\"offset\":0,\"nextOffset\":null,\"markdown\":\"%s\"}},"
    "{\"emoji\":\"tea\",\"available\":true}]}]}",long_part);
  head=batch;
  assert(rf_noc_history(&n,&db,RF_MESS,"t"));
  RFEntry entry;
  int found=0;
  assert(!rf_store_entry_get(&db,RF_MESS,"t","e",&found,&entry) && found);
  RFPartsOut out;
  rf_parts_init(&out,slots,sizeof slots);
  assert(!rf_parts_add_text(&out,"") && !rf_parts_add_emoji(&out,"tea",1));
  assert(!strcmp(entry.parts,slots));
  assert(rf_doc_piece(&db,RF_MESS,"t","e",0,&state,&piece) && !strcmp(piece,long_part));
  sqlite3_free(piece);
  head="{\"messages\":[{\"id\":\"e\",\"sender\":\"S\",\"redacted\":true,\"text\":\"do not retain\"}]}";
  assert(rf_noc_history(&n,&db,RF_MESS,"t"));
  assert(!rf_store_body(&db,RF_MESS,"t","","e") && !rf_doc_piece(&db,RF_MESS,"t","e",0,&state,&piece));
  head=HISTORY;
  assert(rf_noc_history(&n,&db,RF_MESS,"t"));
  assert(!rf_store_body(&db,RF_MESS,"t","","e"));

  /* wire.json: bind the illustration both to the committed article and to
   * the currently visible ref, not simply to a familiar-looking token. */
  head="{\"snapshot\":true,\"reset\":false,\"more\":false,\"cursor\":\"aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee:1\",\"rows\":[{\"type\":\"source\",\"id\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"title\":\"News\",\"folders\":[],\"active\":true},{\"type\":\"item\",\"id\":\"cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc\",\"ref\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\",\"read\":true,\"title\":\"*Literal title*\",\"source\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\",\"revision\":\"a14a8096778b8cd32e04f7543973547a0340b7e6fd6b31f351d0022a0333a968\",\"bytes\":83,\"assets\":[\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"]}}]}";
  assert(rf_rec_step(&n,&db,1,"")==1);
  assert(!rf_rec_asset(&db,ITEM,REF,KEY));
  head="{\"bodies\":[{\"ref\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"ready\",\"revision\":\"a14a8096778b8cd32e04f7543973547a0340b7e6fd6b31f351d0022a0333a968\",\"bytes\":83,\"offset\":0,\"nextOffset\":null,\"markdown\":\"# Tea\\n\\n![Cup](rec:aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa)\",\"assets\":[\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"]}}]}";
  assert(rf_rec_step(&n,&db,0,ITEM)==1 && rf_rec_asset(&db,ITEM,REF,KEY));
  assert(!rf_rec_asset(&db,ITEM,KEY,KEY) && !rf_rec_asset(&db,ITEM,REF,ITEM));
  assert(!sqlite3_exec(db.db,"UPDATE rec_items SET ref='" KEY "' WHERE id='" ITEM "'",NULL,NULL,NULL));
  assert(!rf_rec_asset(&db,ITEM,REF,KEY));
  head="{\"snapshot\":false,\"reset\":false,\"more\":false,\"cursor\":\"aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee:2\",\"rows\":[{\"type\":\"item\",\"id\":\"cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc\",\"ref\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"read\":true,\"title\":\"*Literal title*\",\"source\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\",\"document\":{\"profile\":\"rf-md-1\",\"state\":\"oversized\"}}]}";
  assert(rf_rec_step(&n,&db,1,"")==1 && rf_rec_doc_state(&db,ITEM,KEY)==RF_DOC_OVERSIZED);
  assert(!sqlite3_exec(db.db,"INSERT INTO rec_bodies VALUES('" KEY "','legacy',6)",NULL,NULL,NULL));
  assert(rf_rec_doc_state(&db,ITEM,KEY)==RF_DOC_OVERSIZED);
  /* A superseded legacy ref must not poison a batch of current refs. */
  assert(!sqlite3_exec(db.db,
    "INSERT INTO rec_items VALUES(0,'" REF "','" KEY "',123,'Old','','','','full','" REF "',1);"
    "INSERT OR REPLACE INTO rec_bodies VALUES('" REF "','old *literal*',13)",NULL,NULL,NULL));
  assert(rf_rec_doc_state(&db,REF,REF)==RF_DOC_STALE);
  head=NULL;
  assert(rf_rec_step(&n,&db,0,"")==0);
  char draft[RF_TEXT_SIZE];
  assert(!rf_store_draft_get(&db,RF_MESS,"t",draft,sizeof draft) && !strcmp(draft,"draft"));
  rf_store_close(&db);
  puts("document-store-test ok");
}
// @relation(RF-SW-TEST-DOC-001, RF-SW-TEST-DOC-005, RF-SW-TEST-DOC-006, RF-SW-TEST-DOC-007, RF-SW-TEST-DOC-008, RF-SW-TEST-DOC-009, scope=range_end)
