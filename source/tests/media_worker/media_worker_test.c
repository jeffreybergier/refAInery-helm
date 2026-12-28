#include "media_wire.h"
#include <assert.h>
#include <string.h>

// @relation(RF-SWT-MEDIA-HELM-010, scope=range_start, role=Test)
static void exact_ranges(void)
{
  RFMediaCopy copy = {.item={"rec","ytv_v"}, .representation={"rec","rcf_f"},
                      .revision="rv_first", .mime="video/mp4", .bytes=10};
  RFNocMediaResponse response = {.status=206,.length=3,.content_range="bytes 4-6/10",
      .etag="\"rv_first\"",.content_type="video/mp4",.content_length="3"};
  assert(rf_media_wire_range(&copy, 4, 3, &response) == RF_MEDIA_OK);
  response.length = 2;
  assert(rf_media_wire_range(&copy, 4, 3, &response) != RF_MEDIA_OK);
  response.length = 3;
  strcpy(response.etag, "\"rv_second\"");
  assert(rf_media_wire_range(&copy, 4, 3, &response) != RF_MEDIA_OK);
  strcpy(response.etag, "W/\"rv_first\"");
  assert(rf_media_wire_range(&copy, 4, 3, &response) != RF_MEDIA_OK);
  strcpy(response.etag, "\"rv_first\"");
  strcpy(response.content_range, "bytes 3-5/10");
  assert(rf_media_wire_range(&copy, 4, 3, &response) != RF_MEDIA_OK);
  response.status = 200;
  assert(rf_media_wire_range(&copy, 4, 3, &response) != RF_MEDIA_OK);
}
// @relation(RF-SWT-MEDIA-HELM-010, scope=range_end)

// @relation(RF-SWT-MEDIA-HELM-029, scope=range_start, role=Test)
static void frozen_view(void)
{
  RFMediaIntent i = {.id="5421e5a0-bfd1-40a6-9591-5305676f79b5", .frozen=1,
      .request={.action=RF_MEDIA_SEND_OBSERVATION,
          .observation={.item={"rec","ytv_item"},.kind=RF_MEDIA_OBS_COMPLETE,
                        .position_ms=600000,.duration_ms=600000}},
      .wire_play_id="7f700811-c93a-49fe-ae76-1d27f84e5bdf", .base_version=5, .history_epoch=2};
  char first[4097], retry[4097];
  assert(rf_media_wire_control(&i, first));
  strcpy(i.request.observation.basis, "8:3");
  assert(rf_media_wire_control(&i, retry));
  assert(!strcmp(first, retry));
  assert(strstr(first, "\"event\":\"complete\"") && strstr(first, "\"baseVersion\":5") &&
         strstr(first, "\"historyEpoch\":2") && strstr(first, i.wire_play_id));
  i.request.observation.kind = RF_MEDIA_OBS_SEEK;
  i.request.observation.position_ms = -1;
  assert(!rf_media_wire_control(&i, first));
}
// @relation(RF-SWT-MEDIA-HELM-029, scope=range_end)

int main(void)
{
  exact_ranges();
  frozen_view();
}
