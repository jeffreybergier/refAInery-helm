#include "media_wire.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

static const char first[]="{\"cursor\":null,\"next\":\"second\",\"rows\":["
  "{\"type\":\"status\",\"kind\":\"sync\",\"state\":\"current\",\"lastAttemptAt\":null,\"lastSuccessAt\":null,"
  "\"nextEligibleAt\":null,\"failure\":null,\"historyEpoch\":7,\"completeBytes\":0,\"incompleteBytes\":0},"
  "{\"type\":\"playlist\",\"id\":\"ytp_list\",\"kind\":\"playlist\",\"title\":null,\"artworkId\":null,"
  "\"entryCount\":1,\"downloadedCount\":0,\"syncState\":\"current\"}]}";
#define ENTRY(video) "{\"type\":\"entry\",\"id\":\"yte_entry\",\"playlistId\":\"ytp_list\",\"ordinal\":0,\"videoId\":" video ",\"availability\":\"unavailable\",\"title\":null}"
static const char second[]="{\"cursor\":\"second\",\"next\":null,\"rows\":[" ENTRY("null") "]}";
static const char dangling[]="{\"cursor\":\"second\",\"next\":null,\"rows\":[" ENTRY("\"ytv_missing\"") "]}";
static const char cycle[]="{\"cursor\":\"second\",\"next\":\"second\",\"rows\":[" ENTRY("null") "]}";
static const char unordered_first[]="{\"cursor\":null,\"next\":null,\"rows\":["
  "{\"type\":\"status\",\"kind\":\"sync\",\"state\":\"never\",\"lastAttemptAt\":null,\"lastSuccessAt\":null,"
  "\"nextEligibleAt\":null,\"failure\":null,\"historyEpoch\":0,\"completeBytes\":0,\"incompleteBytes\":0},"
  "{\"type\":\"playlist\",\"id\":\"ytp_z\",\"kind\":\"liked\",\"title\":null,\"artworkId\":null,"
  "\"entryCount\":0,\"downloadedCount\":0,\"syncState\":\"unconfirmed\"},"
  "{\"type\":\"playlist\",\"id\":\"ytp_a\",\"kind\":\"watch-later\",\"title\":null,\"artworkId\":null,"
  "\"entryCount\":0,\"downloadedCount\":0,\"syncState\":\"unconfirmed\"}]}";
static int staged, published, aborted, unordered, revoke, superseded;
static int cancelled(void *context) { (void)context; return superseded; }
static const char *page;
static RFMediaRow sync_row, playlist_row;

int rf_noc_request(const RFNoc *n,const char *path,const char *json,RFResponse *r)
{
  (void)n;
  assert(!json);
  if (revoke) { superseded=1; r->status=401; return 1; }
  const char *body=unordered ? unordered_first : first;
  if (strcmp(path,"/api/rec/catalog")) { assert(!strcmp(path,"/api/rec/catalog?cursor=second")); body=page; }
  if (!body) return 0;
  r->status=200; r->length=strlen(body); r->data=malloc(r->length+1);
  assert(r->data); memcpy(r->data,body,r->length+1);
  return 1;
}
void rf_noc_response_free(RFResponse *r) { free(r->data); }
RFMediaResult rf_media_store_snapshot_begin(RFMediaStore *s) { (void)s; staged=0; return RF_MEDIA_OK; }
RFMediaResult rf_media_store_snapshot_stage(RFMediaStore *s,const RFMediaChange *c,size_t n)
{
  (void)s;
  assert(n==1 && !c[0].remove && c[0].row);
  if (!staged) {
    assert(c[0].table==RF_MEDIA_SYNC);
    sync_row=*c[0].row;
  } else if (staged==1) {
    assert(c[0].table==RF_MEDIA_PLAYLISTS);
    playlist_row=*c[0].row;
  } else if (!unordered) assert(c[0].table==RF_MEDIA_OCCURRENCES && !strcmp(c[0].row->playlist.id,"ytp_list"));
  ++staged;
  return RF_MEDIA_OK;
}
RFMediaResult rf_media_store_snapshot_publish(RFMediaStore *s) { (void)s; assert(staged==3); ++published; return RF_MEDIA_OK; }
void rf_media_store_snapshot_abort(RFMediaStore *s) { (void)s; ++aborted; }

// @relation(RF-SWT-MEDIA-HELM-005, scope=range_start, role=Test)
int main(void)
{
  const char *bad[]={dangling,cycle,NULL};
  uint64_t epoch=0;
  for (size_t i=0;i<sizeof bad/sizeof *bad;++i) {
    page=bad[i];
    assert(rf_media_wire_catalog(NULL,NULL,NULL,NULL,&epoch)<0);
    assert(!published && !epoch && aborted==(int)i+1);
  }
  page=second;
  assert(rf_media_wire_catalog(NULL,NULL,NULL,NULL,&epoch)==RF_MEDIA_OK);
  assert(published==1 && epoch==7 && aborted==3);
  assert(!strcmp(sync_row.basis,"0:7") && sync_row.refresh==RF_MEDIA_REFRESH_CURRENT);
  assert(sync_row.next_eligible_ms==-1 && sync_row.sync_failure==0);
  assert(playlist_row.playlist_kind==RF_MEDIA_PLAYLIST_ORDINARY);
  assert(playlist_row.actions==RF_MEDIA_ACTION_BIT(RF_MEDIA_ACQUIRE_PLAYLIST));
  unordered=1;
  assert(rf_media_wire_catalog(NULL,NULL,NULL,NULL,&epoch)==RF_MEDIA_CORRUPT);
  assert(published==1 && epoch==7 && aborted==4);
  /* Backgrounding or changing a selection cannot discard a known revocation. */
  revoke=1;
  assert(rf_media_wire_catalog(NULL,NULL,cancelled,NULL,&epoch)==RF_MEDIA_DENIED);
  assert(published==1 && epoch==7 && aborted==5);
}
// @relation(RF-SWT-MEDIA-HELM-005, scope=range_end)
