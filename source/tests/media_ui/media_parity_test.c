/* One scenario, linked to the native disk/player seam and to the actual WASM
 * C/JS bridge. Neither test decoder models OS policy or decodes a file. */
#include "media_session.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#else
#include "media_host.h"
#include "media_storage.h"
#endif

static RFMediaSessionView view(RFMediaSession *session)
{
  RFMediaSessionView current;
  rf_media_session_view(session,&current);
  return current;
}

static void settle(RFMediaSession *s,RFMediaPlayback expected)
{
  for (int i=0;i<100 && view(s).state!=expected;i++) {
#ifdef __EMSCRIPTEN__
    emscripten_sleep(1);
#else
    rf_media_host_pump(0);
#endif
  }
  if (view(s).state!=expected)
    fprintf(stderr,"Expected state %d, got %d (error %d)\n",expected,view(s).state,view(s).error);
  assert(view(s).state==expected);
}

static void command(RFMediaSession *s,RFMediaCommandKind kind)
{
  assert(rf_media_session_command(s,&(RFMediaCommand){.kind=kind})==RF_MEDIA_OK);
}

static RFMediaObservation observations[8];
static size_t seen;
static RFMediaResult observe(void *context,const RFMediaObservation *event)
{
  assert(context==&seen && seen<sizeof observations/sizeof *observations);
  observations[seen++]=*event;
  return RF_MEDIA_OK;
}

static RFMediaEntry entry(const char *id,const char *mime,int64_t duration)
{
  RFMediaEntry e={.label.item={"rec",""},.copy={.representation={"rec","fixture"},
    .revision="revision",.bytes=4},.duration_ms=duration,.bookmark_ms=120000,.viewing_basis="3:7"};
  strcpy(e.label.item.id,id);
  e.copy.item=e.label.item;
  strcpy(e.copy.mime,mime);
  return e;
}

// @relation(RF-SWT-MEDIA-HELM-000, scope=range_start, role=Test)
static void session_parity(const RFMediaEntry *entries)
{
  RFMediaSession *s=NULL;
  assert(rf_media_session_open(&s,observe,&seen)==RF_MEDIA_OK);
  assert(rf_media_session_start(s,entries,1,0,1)==RF_MEDIA_OK);
  assert(view(s).state==RF_MEDIA_LOADING && !seen);
  settle(s,RF_MEDIA_PLAYING);
  assert(view(s).position_ms==120000 && seen==1);
  RFMediaObservation first=observations[0];
  assert(first.kind==RF_MEDIA_OBS_PLAYED && first.sequence==1 && first.play_id);
  assert(!strcmp(first.item.id,"long") && !strcmp(first.basis,"3:7"));

  command(s,RF_MEDIA_PAUSE);
  assert(view(s).state==RF_MEDIA_PLAYING); /* acknowledgement is deferred */
  settle(s,RF_MEDIA_SESSION_PAUSED);
  assert(seen==2 && observations[1].kind==RF_MEDIA_OBS_PAUSE);
  assert(observations[1].play_id==first.play_id && observations[1].sequence==2);
  command(s,RF_MEDIA_PLAY);
  settle(s,RF_MEDIA_PLAYING);
  assert(seen==2); /* no duplicate Played after resuming */
  command(s,RF_MEDIA_STOP);
  assert(view(s).state==RF_MEDIA_IDLE && !view(s).entry);
  assert(seen==3 && observations[2].kind==RF_MEDIA_OBS_STOP);

  /* A short item advances by queue index, not by time. The next revision is
   * not published; both adapters must fail closed, with no Played event. */
  assert(rf_media_session_start(s,entries+1,2,0,1)==RF_MEDIA_OK);
  settle(s,RF_MEDIA_PLAYING);
  assert(view(s).position_ms==0 && view(s).can_next && seen==4);
  assert(!strcmp(observations[3].item.id,"short") && observations[3].play_id!=first.play_id);
  command(s,RF_MEDIA_NEXT);
  settle(s,RF_MEDIA_SESSION_FAILED);
  RFMediaSessionView failed=view(s);
  assert(failed.index==1 && failed.count==2 && failed.error==RF_MEDIA_MISSING);
  assert(!strcmp(failed.entry->copy.revision,"unpublished") && seen==5);
  assert(observations[4].kind==RF_MEDIA_OBS_LEAVE && observations[4].play_id==observations[3].play_id);
  command(s,RF_MEDIA_PLAY);
  settle(s,RF_MEDIA_SESSION_FAILED);
  assert(view(s).error==RF_MEDIA_MISSING && seen==5);
  rf_media_session_close(s);
  puts("PASS: shared resume, confirmed transport, observation and queue admission");
}
// @relation(RF-SWT-MEDIA-HELM-000, scope=range_end)

int main(void)
{
  RFMediaEntry entries[]={entry("long","audio/wav",600000),entry("short","video/mp4",2000),
                          entry("short","video/mp4",2000)};
  strcpy(entries[2].copy.revision,"unpublished");
#ifndef __EMSCRIPTEN__
  RFMediaDisk *disk=NULL;
  assert(getenv("XDG_STATE_HOME"));
  assert(rf_media_disk_open(&disk,"parity-fixture")==RF_MEDIA_OK);
  for (size_t i=0;i<2;i++) {
    assert(rf_media_disk_write(disk,&entries[i].copy,0,"test",4)==RF_MEDIA_OK);
    assert(rf_media_disk_commit(disk,&entries[i].copy)==RF_MEDIA_OK);
  }
  assert(rf_media_host_mount("parity-fixture")==RF_MEDIA_OK);
#endif
  session_parity(entries);
#ifndef __EMSCRIPTEN__
  rf_media_disk_close(disk);
#endif
}
