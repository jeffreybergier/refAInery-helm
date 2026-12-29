#include <assert.h>
#include <limits.h>
#include "media_ui_model.h"

// @relation(RF-SWT-MEDIA-HELM-001, RF-SWT-MEDIA-HELM-006, scope=range_start, role=Test)
static void canonical_destinations(void)
{
  static const char *paths[]={"/rec", "/rec/news", "/rec/feeds/all", "/rec/items/article",
    "/rec/youtube", "/rec/youtube/playlists/rec/ytp_a", "/rec/media/rec/ytv_a",
    "/rec/downloads", "/rec/history", "/rec/now-playing"};
  for (size_t i=0;i<sizeof paths/sizeof *paths;i++) {
    RFRoute r;
    char url[RF_URL_SIZE];
    assert(rf_route_parse(paths[i],&r));
    assert(rf_route_format(&r,url) && !strcmp(url,paths[i]));
  }
  RFRoute r;
  assert(!rf_route_parse("/rec/media/rec/ytp_wrong",&r));
  assert(!rf_route_parse("/rec/youtube/playlists/other/ytp_a",&r));
  assert(!rf_route_parse("/rec/media/rec/ytv_",&r));
  assert(!rf_route_parse("/rec/media/rec/ytv_a/path",&r));
}
// @relation(RF-SWT-MEDIA-HELM-001, RF-SWT-MEDIA-HELM-006, scope=range_end)

// @relation(RF-SWT-MEDIA-HELM-007, RF-SWT-MEDIA-HELM-011, RF-SWT-MEDIA-HELM-012, RF-SWT-MEDIA-HELM-030, scope=range_start, role=Test)
static void exact_guarded_actions(void)
{
  RFMediaRequest request;
  RFMediaRow row={.key={"rec","ytv_a"},.entry.copy={.item={"rec","ytv_a"},
    .representation={"rec","rcf_a"},.revision="rv_local",.bytes=34},
    .rec_copy={.item={"rec","ytv_a"},.representation={"rec","rcf_a"},.revision="rv_remote",.bytes=48},
    .device_playable=1,.actions=~0u};
  assert(!rf_media_ui_request(&request,RF_ACCESS_UNCHECKED,RF_MEDIA_ITEMS,&row,RF_MEDIA_REC_REMOVE));
  assert(!rf_media_ui_request(&request,RF_ACCESS_REJECTED,RF_MEDIA_ITEMS,&row,RF_MEDIA_REC_REMOVE));
  assert(rf_media_ui_request(&request,RF_ACCESS_CONFIRMED,RF_MEDIA_ITEMS,&row,RF_MEDIA_REC_REMOVE));
  assert(!strcmp(request.copy.revision,"rv_remote"));
  assert(rf_media_ui_request(&request,RF_ACCESS_REJECTED,RF_MEDIA_ITEMS,&row,RF_MEDIA_DEVICE_REMOVE));
  assert(!strcmp(request.copy.revision,"rv_local"));
  row.device_playable=0;
  assert(!rf_media_ui_request(&request,RF_ACCESS_CONFIRMED,RF_MEDIA_ITEMS,&row,RF_MEDIA_DEVICE_REMOVE));
  row=(RFMediaRow){.key={"rec","rcj_a"},.state=RF_MEDIA_JOB_PAUSED,.actions=~0u};
  assert(!rf_media_ui_request(&request,RF_ACCESS_CONFIRMED,RF_MEDIA_REC_JOBS,&row,RF_MEDIA_REC_PAUSE));
  assert(!rf_media_ui_request(&request,RF_ACCESS_CONFIRMED,RF_MEDIA_REC_JOBS,&row,RF_MEDIA_DEVICE_RESUME));
  assert(rf_media_ui_request(&request,RF_ACCESS_CONFIRMED,RF_MEDIA_REC_JOBS,&row,RF_MEDIA_REC_RESUME));
  assert(!strcmp(request.key.id,"rcj_a"));
  row=(RFMediaRow){.key={"rec","rch_a"},.basis="0:12",.actions=~0u};
  assert(rf_media_ui_request(&request,RF_ACCESS_CONFIRMED,RF_MEDIA_HISTORY,&row,RF_MEDIA_HISTORY_REMOVE));
  assert(!strcmp(request.basis,"0:12") && !strcmp(request.key.id,"rch_a"));
  assert(rf_media_ui_request(&request,RF_ACCESS_CONFIRMED,RF_MEDIA_HISTORY,&row,RF_MEDIA_HISTORY_CLEAR));
  assert(!strcmp(request.basis,"0:12") && !request.key.id[0]);
  assert(!rf_media_ui_request(&request,RF_ACCESS_CONFIRMED,RF_MEDIA_HISTORY,NULL,RF_MEDIA_HISTORY_CLEAR));
  row=(RFMediaRow){.key={"rec","ytp_a"},.entry_count=2,.refresh=RF_MEDIA_REFRESH_INCOMPLETE,
    .actions=RF_MEDIA_ACTION_BIT(RF_MEDIA_ACQUIRE_PLAYLIST)};
  assert(rf_media_ui_request(&request,RF_ACCESS_CONFIRMED,RF_MEDIA_PLAYLISTS,&row,RF_MEDIA_ACQUIRE_PLAYLIST));
  row.actions=0; /* An unconfirmed list with the same status is not actionable. */
  assert(!rf_media_ui_request(&request,RF_ACCESS_CONFIRMED,RF_MEDIA_PLAYLISTS,&row,RF_MEDIA_ACQUIRE_PLAYLIST));
}
// @relation(RF-SWT-MEDIA-HELM-007, RF-SWT-MEDIA-HELM-011, RF-SWT-MEDIA-HELM-012, RF-SWT-MEDIA-HELM-030, scope=range_end)

// @relation(RF-SWT-MEDIA-HELM-016, RF-SWT-MEDIA-HELM-021, scope=range_start, role=Test)
static void seek_and_duplicate_selection(void)
{
  RFMediaEntry entries[]={ {.occurrence={"rec","yte_a"},.label.item={"rec","ytv_a"}},
    {.occurrence={"rec","yte_b"},.label.item={"rec","ytv_a"}} };
  assert(rf_media_ui_start_index(entries,2,&entries[1].occurrence)==1);
  assert(rf_media_ui_start_index(entries,1,&entries[1].occurrence)==1); /* not found */
  assert(rf_media_ui_start_index(entries,2,NULL)==0);
  assert(rf_media_ui_seek(INT64_MAX,10,10)==INT64_MAX);
  assert(rf_media_ui_seek(INT64_MAX,5,10)==INT64_MAX/2);
  assert(rf_media_ui_seek(999,-1,10)==0);
  assert(rf_media_ui_seek(-1,5,10)==-1);
}
// @relation(RF-SWT-MEDIA-HELM-016, RF-SWT-MEDIA-HELM-021, scope=range_end)

static void playlist_states(void)
{
  RFMediaVideo v={.on_rec=1,.rec.state=RF_MEDIA_JOB_FAILED};
  assert(rf_video_state(&v)==VIDEO_MISSING);
  v.on_rec=0;
  assert(rf_video_state(&v)==VIDEO_FAILED);
  v.rec=(RFVideoJob){.state=RF_MEDIA_JOB_ACQUIRING,.done=5,.total=10};
  assert(rf_video_state(&v)==VIDEO_MISSING); /* no HELM request */
  v.device.state=RF_MEDIA_JOB_QUEUED;
  assert(rf_video_state(&v)==VIDEO_ACTIVE && rf_video_progress(&v)==.25);
  v.rec.total=0;
  assert(rf_video_progress(&v)<0);
  v.device=(RFVideoJob){.state=RF_MEDIA_JOB_TRANSFERRING,.done=10,.total=20};
  assert(rf_video_progress(&v)==.75);
  v.device.done=25;
  assert(rf_video_progress(&v)==1.);
  v.device.state=RF_MEDIA_JOB_FAILED;
  assert(rf_video_state(&v)==VIDEO_FAILED);
  v.playable=1;
  assert(rf_video_state(&v)==VIDEO_PLAYABLE);
}

int main(void)
{
  playlist_states();
  canonical_destinations();
  exact_guarded_actions();
  seek_and_duplicate_selection();
}
