#include "media_lane.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

#define BIT(a) RF_MEDIA_BIT(a)

static int same_key(const RFMediaKey *a,const RFMediaKey *b)
{
  return !strcmp(a->scope,b->scope) && !strcmp(a->id,b->id);
}

static int device(const RFMediaRecord *r)
{
  return r->value.request.action==RF_MEDIA_DEVICE_DOWNLOAD;
}

int rf_media_device_active(const RFMediaRecord *r)
{
  return device(r) && (r->value.transfer==RF_MEDIA_JOB_QUEUED || r->value.transfer==RF_MEDIA_JOB_TRANSFERRING);
}

// @relation(RF-SW-MEDIA-HELM-009, RF-SW-MEDIA-HELM-011, scope=range_start, role=Implementation)
static unsigned device_actions(const RFMediaIntent *i)
{
  switch (i->transfer) {
    case RF_MEDIA_JOB_COMPLETE: return BIT(DEVICE_REMOVE);
    case RF_MEDIA_JOB_PAUSED: return BIT(DEVICE_RESUME)|BIT(DEVICE_CANCEL);
    case RF_MEDIA_JOB_QUEUED: case RF_MEDIA_JOB_TRANSFERRING:
      return BIT(DEVICE_PAUSE)|BIT(DEVICE_CANCEL);
    case RF_MEDIA_JOB_FAILED:
      /* Before an acquisition ACK there is nothing to retry. Cancel this
       * intent; a fresh Download requires authentication and eligibility. */
      return BIT(DEVICE_CANCEL)|((i->source.bytes || !strcmp(i->receipt,"ack")) &&
        strcmp(i->receipt,"corrupt") && strcmp(i->receipt,"denied") ? BIT(DEVICE_RETRY) : 0);
    default: return 0;
  }
}

static RFMediaResult project(RFMediaLane *lane,const RFMediaIntent *i)
{
  RFMediaRow *row=calloc(1,sizeof *row);
  if (!row) return RF_MEDIA_NOMEM;
  const RFMediaKey *item=&i->request.key;
  RFMediaResult r=rf_media_store_get(lane->store,RF_MEDIA_ITEMS,item,row);
  if (r!=RF_MEDIA_OK && r!=RF_MEDIA_MISSING && r!=RF_MEDIA_EMPTY) { free(row); return r; }
  RFMediaEntry entry=row->entry;
  if (!entry.label.item.id[0]) {
    entry.label.item=*item;
    entry.duration_ms=entry.bookmark_ms=-1;
  }
  entry.copy=i->source;
  uint64_t accepted=strtoull(i->order,NULL,10);
  *row=(RFMediaRow){.entry=entry,.job=i->rec_job,.error=i->error,
    .state=i->transfer,.acquisition=i->acquisition,.done_bytes=i->offset,.total_bytes=i->source.bytes,
    .eta_seconds=-1,.total_known=i->source.bytes!=0,
    .activity_ms=accepted<=INT64_MAX ? (int64_t)accepted : -1};
  row->actions=device_actions(i)&~BIT(DEVICE_REMOVE); /* Remove belongs to the exact copy row. */
  strcpy(row->key.scope,"device"); strcpy(row->key.id,i->id);
  RFMediaChange change={.table=RF_MEDIA_DEVICE_JOBS,.key=row->key,.row=row};
  r=rf_media_store_apply(lane->store,&change,1,NULL);
  if (r==RF_MEDIA_OK && i->transfer==RF_MEDIA_JOB_COMPLETE) {
    row->key=*item; row->device_playable=1; row->actions=BIT(DEVICE_REMOVE);
    change.table=RF_MEDIA_DEVICE_COPIES; change.key=*item;
    r=rf_media_store_apply(lane->store,&change,1,NULL);
  }
  free(row);
  return r;
}

// @relation(RF-SW-MEDIA-HELM-009, RF-SW-MEDIA-HELM-011, scope=range_end)

static RFMediaResult remove_index(RFMediaLane *lane,const RFMediaCopy *copy)
{
  RFMediaRow *row=calloc(1,sizeof *row);
  if (!row) return RF_MEDIA_NOMEM;
  RFMediaResult r=rf_media_store_get(lane->store,RF_MEDIA_DEVICE_COPIES,&copy->item,row);
  if (r==RF_MEDIA_OK && rf_media_wire_copy_equal(copy,&row->entry.copy)) {
    RFMediaChange change={.table=RF_MEDIA_DEVICE_COPIES,.key=copy->item,.remove=1};
    r=rf_media_store_apply(lane->store,&change,1,NULL);
  } else if (r==RF_MEDIA_MISSING || r==RF_MEDIA_EMPTY) r=RF_MEDIA_OK;
  free(row);
  return r;
}

static RFMediaResult persist(RFMediaLane *lane,RFMediaRecord *r,const RFMediaIntent *next)
{
  RFMediaResult result=rf_media_record_save(lane,r,next);
  return result==RF_MEDIA_OK ? project(lane,next) : result;
}

static RFMediaResult mark_failed(RFMediaLane *lane,RFMediaRecord *rec,RFMediaResult reason)
{
  RFMediaIntent i=rec->value;
  rec->offset_verified=0;
  if (i.transfer==RF_MEDIA_JOB_COMPLETE && (reason==RF_MEDIA_CORRUPT || reason==RF_MEDIA_MISSING)) {
    /* Keep the exact descriptor for explicit cleanup, not for recovery or playback. */
    strcpy(i.receipt,"corrupt");
    i.offset=0;
  }
  i.error=reason;
  i.transfer=RF_MEDIA_JOB_FAILED;
  if (!i.source.bytes) i.acquisition=RF_MEDIA_JOB_FAILED;
  return persist(lane,rec,&i);
}

static RFMediaResult fail(RFMediaLane *lane,RFMediaRecord *rec,RFMediaResult reason)
{
  RFMediaResult r=mark_failed(lane,rec,reason);
  return r==RF_MEDIA_OK ? reason : r;
}

// @relation(RF-SW-MEDIA-HELM-012, RF-SW-MEDIA-HELM-013, scope=range_start, role=Implementation)
RFMediaResult rf_media_device_invalidate(RFMediaLane *lane,const RFMediaCopy *copy,RFMediaResult reason)
{
  for (RFMediaRecord *rec=lane->records;rec;rec=rec->next) {
    if (!device(rec) || rec->value.transfer!=RF_MEDIA_JOB_COMPLETE ||
        !rf_media_wire_copy_equal(copy,&rec->value.source)) continue;
    RFMediaResult r=remove_index(lane,copy);
    return r==RF_MEDIA_OK ? mark_failed(lane,rec,reason) : r;
  }
  return RF_MEDIA_OK; /* obsolete failure must not touch a replacement revision */
}

RFMediaResult rf_media_device_forget_job(RFMediaLane *lane,const RFMediaIntent *i)
{
  RFMediaChange change={.table=RF_MEDIA_DEVICE_JOBS,.key={.scope="device"},.remove=1};
  strcpy(change.key.id,i->id);
  return rf_media_store_apply(lane->store,&change,1,NULL);
}

static RFMediaResult cleanup_cancel(RFMediaLane *lane,RFMediaRecord *rec)
{
  RFMediaIntent i=rec->value;
  if (!strcmp(i.receipt,"clean")) return RF_MEDIA_OK;
  RFMediaResult r=RF_MEDIA_OK;
  if (i.source.bytes && !strcmp(i.receipt,"remove")) {
    r=remove_index(lane,&i.source);
    if (r==RF_MEDIA_OK) r=rf_media_disk_remove(lane->disk,&i.source);
  }
  if (i.source.bytes && r==RF_MEDIA_OK) r=rf_media_disk_discard(lane->disk,&i.source);
  if (r!=RF_MEDIA_OK) return r;
  strcpy(i.receipt,"clean");
  return rf_media_record_save(lane,rec,&i);
}
// @relation(RF-SW-MEDIA-HELM-012, RF-SW-MEDIA-HELM-013, scope=range_end)

// @relation(RF-SW-MEDIA-HELM-010, RF-SW-MEDIA-HELM-013, scope=range_start, role=Implementation)
static RFMediaResult restore(RFMediaLane *lane,RFMediaRecord *rec)
{
  RFMediaIntent i=rec->value;
  rec->offset_verified=0;
  if (i.transfer==RF_MEDIA_JOB_CANCELLED) return cleanup_cancel(lane,rec);
  if (!i.source.bytes || !strcmp(i.receipt,"corrupt")) return RF_MEDIA_OK;
  if (!rf_media_wire_copy(&i.source) || !same_key(&i.source.item,&i.request.key)) return RF_MEDIA_CORRUPT;
  RFMediaFileState state={0};
  RFMediaResult r=rf_media_disk_stat(lane->disk,&i.source,&state);
  if (state.bytes>i.source.bytes || (state.complete && state.bytes!=i.source.bytes)) r=RF_MEDIA_CORRUPT;
  if (r!=RF_MEDIA_MISSING && r!=RF_MEDIA_OK) {
    RFMediaResult removed=remove_index(lane,&i.source);
    /* One invalid copy is resolved when it is visibly failed and unindexed.
     * It does not make the remaining independently reverified copies unsafe. */
    return removed==RF_MEDIA_OK ? mark_failed(lane,rec,r) : removed;
  }
  if (!state.complete && i.transfer==RF_MEDIA_JOB_COMPLETE) {
    r=remove_index(lane,&i.source);
    if (r!=RF_MEDIA_OK) return r;
    return mark_failed(lane,rec,RF_MEDIA_MISSING);
  }
  if (!state.complete && state.bytes==i.source.bytes && rf_media_device_active(rec)) {
    r=rf_media_disk_commit(lane->disk,&i.source);
    if (r!=RF_MEDIA_OK) return mark_failed(lane,rec,r);
    state.complete=1;
  }
  if (state.complete) {
    i.transfer=RF_MEDIA_JOB_COMPLETE;
    i.error=RF_MEDIA_OK;
  }
  if (i.offset!=state.bytes || i.transfer!=rec->value.transfer || i.error!=rec->value.error) {
    i.offset=state.bytes;
    r=persist(lane,rec,&i);
    if (r!=RF_MEDIA_OK) return r;
  }
  rec->offset_verified=1;
  return RF_MEDIA_OK;
}

RFMediaResult rf_media_device_reconcile(RFMediaLane *lane)
{
  RFMediaResult last=RF_MEDIA_OK;
  /* Drop derived rows first; only this profile's reverified journal can restore them. */
  RFMediaRow *row=calloc(1,sizeof *row);
  if (!row) return RF_MEDIA_NOMEM;
  const RFMediaTable tables[]={RF_MEDIA_DEVICE_COPIES,RF_MEDIA_DEVICE_JOBS};
  for (size_t t=0;t<sizeof tables/sizeof *tables;++t) {
    RFMediaQuery q={.table=tables[t]};
    for (;;) {
      size_t n=0; RFMediaCursor cursor={0};
      last=rf_media_store_page(lane->store,&q,NULL,row,1,&n,&cursor);
      if (last!=RF_MEDIA_OK || !n) break;
      RFMediaChange change={.table=q.table,.key=row->key,.remove=1};
      last=rf_media_store_apply(lane->store,&change,1,NULL);
      if (last!=RF_MEDIA_OK) break;
    }
    if (last!=RF_MEDIA_OK) { free(row); return last; }
  }
  free(row);
  /* Terminal cleanup runs before any newer intent for the same exact copy. */
  for (RFMediaRecord *rec=lane->records;rec;rec=rec->next) {
    if (!device(rec)) continue;
    RFMediaResult r=restore(lane,rec);
    if (r!=RF_MEDIA_OK) last=r;
    else if (rec->value.transfer!=RF_MEDIA_JOB_CANCELLED &&
        (r=project(lane,&rec->value))!=RF_MEDIA_OK) last=r;
  }
  return last;
}
// @relation(RF-SW-MEDIA-HELM-010, RF-SW-MEDIA-HELM-013, scope=range_end)

static RFMediaResult lookup(RFMediaLane *lane,RFMediaTable table,const RFMediaKey *key,RFMediaRow *row)
{
  RFMediaResult r=rf_media_store_get(lane->store,table,key,row);
  return r==RF_MEDIA_EMPTY ? RF_MEDIA_MISSING : r;
}

static RFMediaResult compatible_job(RFMediaLane *lane,RFMediaIntent *i,RFMediaRow *row)
{
  RFMediaResult r=rf_media_store_item_job(lane->store,RF_MEDIA_REC_JOBS,&i->request.key,1,row);
  if (r!=RF_MEDIA_OK) return r;
  if (!rf_media_wire_key(&row->key,"rcj_")) return RF_MEDIA_CORRUPT;
  i->rec_job=row->key;
  i->acquisition=row->state;
  strcpy(i->receipt,"ack");
  return RF_MEDIA_OK;
}

// @relation(RF-SW-MEDIA-HELM-008, RF-SW-MEDIA-HELM-009, scope=range_start, role=Implementation)
RFMediaResult rf_media_device_admit(RFMediaLane *lane,RFMediaIntent *intent)
{
  const RFMediaKey *item=&intent->request.key;
  if (!rf_media_wire_key(item,"ytv_")) return RF_MEDIA_INVALID;
  if (lane->access!=RF_ACCESS_CONFIRMED) return RF_MEDIA_DENIED;
  /* Retry the exact failed provider job, never a different video's job or
   * an ordinary download command (REC retains failed jobs until retried). */
  if (intent->request.retry_rec[0]) {
    RFMediaRow row;
    RFMediaResult r=rf_media_store_item_job(lane->store,RF_MEDIA_REC_JOBS,item,0,&row);
    if (r!=RF_MEDIA_OK || !rf_media_wire_key(&row.key,"rcj_") ||
        strcmp(row.key.id,intent->request.retry_rec) || !(row.actions&BIT(REC_RETRY)) ||
        (row.state!=RF_MEDIA_JOB_FAILED && row.state!=RF_MEDIA_JOB_CANCELLED)) return RF_MEDIA_STALE;
    intent->rec_job=row.key;
  }
  RFMediaRecord *replace=NULL;
  for (RFMediaRecord *rec=lane->records;rec;rec=rec->next) {
    RFMediaIntent *i=&rec->value;
    if (!device(rec) || !same_key(&i->request.key,item)) continue;
    if (i->transfer==RF_MEDIA_JOB_CANCELLED) {
      RFMediaResult r=cleanup_cancel(lane,rec);
      if (r!=RF_MEDIA_OK) return r;
      continue;
    }
    if (intent->request.replace_device[0]) {
      if (i->transfer!=RF_MEDIA_JOB_FAILED || strcmp(i->id,intent->request.replace_device)) return RF_MEDIA_STALE;
      replace=rec;
      continue;
    }
    if (i->transfer==RF_MEDIA_JOB_FAILED) return RF_MEDIA_STALE; /* use Retry or Cancel explicitly */
    strcpy(intent->id,i->id);
    return RF_MEDIA_OK;
  }
  if (intent->request.replace_device[0] && !replace) return RF_MEDIA_STALE;
  RFMediaRow *row=calloc(1,sizeof *row);
  if (!row) return RF_MEDIA_NOMEM;
  RFMediaResult r=lookup(lane,RF_MEDIA_ITEMS,item,row);
  if (r==RF_MEDIA_OK) {
    intent->transfer=RF_MEDIA_JOB_QUEUED;
    if (rf_media_wire_copy(&row->rec_copy) && same_key(item,&row->rec_copy.item)) {
      intent->source=row->rec_copy; intent->acquisition=RF_MEDIA_JOB_COMPLETE;
      intent->rec_job=(RFMediaKey){0};
    } else if (intent->rec_job.id[0]) {
      intent->acquisition=RF_MEDIA_JOB_QUEUED;
    } else {
      int eligible=rf_media_can_attempt_acquisition(row->source);
      r=compatible_job(lane,intent,row);
      if (r==RF_MEDIA_MISSING) {
        intent->acquisition=RF_MEDIA_JOB_QUEUED;
        r=eligible ? RF_MEDIA_OK : RF_MEDIA_MISSING;
      }
    }
    if (r==RF_MEDIA_OK && replace) {
      RFMediaRequest cancel={.action=RF_MEDIA_DEVICE_CANCEL,.key.scope="device"};
      strcpy(cancel.key.id,replace->value.id);
      r=rf_media_device_control(lane,&cancel);
    }
    if (r==RF_MEDIA_OK) {
      intent->request.retry_rec[0]=intent->request.replace_device[0]=0;
      r=persist(lane,NULL,intent);
    }
  }
  free(row);
  return r;
}
// @relation(RF-SW-MEDIA-HELM-008, RF-SW-MEDIA-HELM-009, scope=range_end)

// @relation(RF-SW-MEDIA-HELM-011, RF-SW-MEDIA-HELM-012, scope=range_start, role=Implementation)
RFMediaResult rf_media_device_control(RFMediaLane *lane,const RFMediaRequest *request)
{
  int remove=request->action==RF_MEDIA_DEVICE_REMOVE;
  if (remove ? (!rf_media_wire_copy(&request->copy) || !rf_media_wire_key(&request->key,"ytv_") ||
        !same_key(&request->copy.item,&request->key)) :
      (strncmp(request->key.scope,"device",7) || strlen(request->key.id)!=36)) return RF_MEDIA_INVALID;
  for (RFMediaRecord *rec=lane->records;rec;rec=rec->next) {
    if (!device(rec)) continue;
    RFMediaIntent i=rec->value;
    if (remove ? !rf_media_wire_copy_equal(&request->copy,&i.source) : strcmp(request->key.id,i.id)) continue;
    if (i.transfer==RF_MEDIA_JOB_CANCELLED) {
      /* Explicitly retry a previously incomplete cleanup. */
      if (remove || request->action==RF_MEDIA_DEVICE_CANCEL) return cleanup_cancel(lane,rec);
      return RF_MEDIA_STALE;
    }
    if (!(device_actions(&i)&RF_MEDIA_ACTION_BIT(request->action))) return RF_MEDIA_STALE;
    switch (request->action) {
      case RF_MEDIA_DEVICE_REMOVE:
        strcpy(i.receipt,"remove");
        i.transfer=RF_MEDIA_JOB_CANCELLED;
        break;
      case RF_MEDIA_DEVICE_PAUSE:
        i.transfer=RF_MEDIA_JOB_PAUSED;
        break;
      case RF_MEDIA_DEVICE_CANCEL:
        if (!strcmp(i.receipt,"corrupt") || (i.source.bytes && i.offset==i.source.bytes))
          strcpy(i.receipt,"remove");
        i.transfer=RF_MEDIA_JOB_CANCELLED;
        break;
      case RF_MEDIA_DEVICE_RETRY:
      case RF_MEDIA_DEVICE_RESUME:
        rec->offset_verified=0;
        i.transfer=RF_MEDIA_JOB_QUEUED;
        break;
      default: return RF_MEDIA_INVALID;
    }
    i.error=RF_MEDIA_OK;
    if (i.transfer==RF_MEDIA_JOB_CANCELLED) i.offset=0;
    RFMediaResult r=persist(lane,rec,&i);
    if (r==RF_MEDIA_OK && i.transfer==RF_MEDIA_JOB_CANCELLED) r=cleanup_cancel(lane,rec);
    return r;
  }
  return RF_MEDIA_MISSING;
}
// @relation(RF-SW-MEDIA-HELM-011, RF-SW-MEDIA-HELM-012, scope=range_end)

// @relation(RF-SW-MEDIA-HELM-009, RF-SW-MEDIA-HELM-010, scope=range_start, role=Implementation)
static RFMediaResult publish_copy(RFMediaLane *lane,RFMediaRecord *rec)
{
  RFMediaIntent i=rec->value;
  RFMediaResult r=rf_media_disk_commit(lane->disk,&i.source);
  if (r!=RF_MEDIA_OK) return fail(lane,rec,r);
  i.transfer=RF_MEDIA_JOB_COMPLETE;
  rec->offset_verified=0;
  return persist(lane,rec,&i);
}

static RFMediaResult transfer(RFMediaLane *lane,RFMediaRecord *rec)
{
  RFMediaIntent i=rec->value;
  uint64_t start=i.offset, left=i.source.bytes-start;
  size_t length=left<RF_MEDIA_CHUNK_MAX ? (size_t)left : RF_MEDIA_CHUNK_MAX;
  if (!length) return RF_MEDIA_CORRUPT;
  char path[320], range[64], tag[132];
  snprintf(path,sizeof path,"/api/rec/file?id=%s&revision=%s",i.source.representation.id,i.source.revision);
  snprintf(range,sizeof range,"bytes=%" PRIu64 "-%" PRIu64,start,start+length-1);
  snprintf(tag,sizeof tag,"\"%s\"",i.source.revision);
  /* A short final range must still be able to receive a bounded HTTP error. */
  size_t capacity=length<4096 ? 4096 : length;
  unsigned char *bytes=malloc(capacity);
  if (!bytes) return RF_MEDIA_NOMEM;
  RFNocMediaResponse response={0};
  int delivered=rf_noc_media_get(&lane->noc,path,range,tag,bytes,capacity,&response,lane->cancelled,lane->context);
  RFMediaResult r=delivered ? rf_media_wire_range(&i.source,start,length,&response) : RF_MEDIA_OFFLINE;
  if (lane->cancelled(lane->context)) r=RF_MEDIA_BUSY;
  if (r==RF_MEDIA_OK) {
    rec->offset_verified=0; /* Recover if the disk advances but journaling fails. */
    r=rf_media_disk_write(lane->disk,&i.source,start,bytes,length);
  }
  free(bytes);
  if (r==RF_MEDIA_BUSY || r==RF_MEDIA_OFFLINE || r==RF_MEDIA_DENIED || r==RF_MEDIA_UNSUPPORTED) return r;
  if (r!=RF_MEDIA_OK) return fail(lane,rec,r);
  i.error=RF_MEDIA_OK; i.transfer=RF_MEDIA_JOB_TRANSFERRING; i.offset+=length;
  r=persist(lane,rec,&i);
  if (r==RF_MEDIA_OK) {
    rec->offset_verified=1;
    if (i.offset==i.source.bytes && !lane->cancelled(lane->context)) r=publish_copy(lane,rec);
  }
  return r;
}

RFMediaResult rf_media_device_step(RFMediaLane *lane,RFMediaRecord *rec,int *needs_catalog)
{
  if (lane->access!=RF_ACCESS_CONFIRMED) return RF_MEDIA_DENIED;
  if (lane->cancelled(lane->context)) return RF_MEDIA_BUSY;
  RFMediaIntent i=rec->value;
  RFMediaRow *row=calloc(1,sizeof *row);
  if (!row) return RF_MEDIA_NOMEM;
  RFMediaResult r=lookup(lane,RF_MEDIA_ITEMS,&i.request.key,row);
  RFMediaCopy ready=row->rec_copy;
  int has_ready=r==RF_MEDIA_OK && rf_media_wire_copy(&ready) && same_key(&ready.item,&i.request.key);
  if (!has_ready && r!=RF_MEDIA_OK && r!=RF_MEDIA_MISSING) { free(row); return r; }
  if (i.source.bytes) {
    free(row);
    if (!has_ready || !rf_media_wire_copy_equal(&ready,&i.source)) return fail(lane,rec,RF_MEDIA_STALE);
    /* Each write atomically advances the disk offset. Verify chunks only
     * on recovery/retry and at publication, not before every range. */
    if (!rec->offset_verified) {
      r=restore(lane,rec);
      if (r!=RF_MEDIA_OK || !rf_media_device_active(rec)) return r;
    }
    if (rec->value.offset==i.source.bytes) return publish_copy(lane,rec);
    return transfer(lane,rec);
  }
  if (has_ready && (!i.frozen || !strcmp(i.receipt,"ack"))) {
    free(row);
    i.source=ready; i.acquisition=RF_MEDIA_JOB_COMPLETE; i.transfer=RF_MEDIA_JOB_TRANSFERRING;
    return persist(lane,rec,&i);
  }
  if (!strcmp(i.receipt,"ack")) {
    r=i.rec_job.id[0] ? lookup(lane,RF_MEDIA_REC_JOBS,&i.rec_job,row) : RF_MEDIA_MISSING;
    if (r!=RF_MEDIA_OK && r!=RF_MEDIA_MISSING) { free(row); return r; }
    if (r==RF_MEDIA_MISSING) {
      r=compatible_job(lane,&i,row);
      free(row);
      if (r==RF_MEDIA_MISSING) return fail(lane,rec,r);
      return r==RF_MEDIA_OK ? persist(lane,rec,&i) : r;
    }
    if (r==RF_MEDIA_OK && (row->state==RF_MEDIA_JOB_FAILED || row->state==RF_MEDIA_JOB_CANCELLED ||
        row->state==RF_MEDIA_JOB_COMPLETE)) {
      r=row->error<0 ? row->error : row->state==RF_MEDIA_JOB_COMPLETE ? RF_MEDIA_MISSING : RF_MEDIA_STALE;
      i.acquisition=row->state==RF_MEDIA_JOB_COMPLETE ? RF_MEDIA_JOB_FAILED : row->state;
      i.transfer=RF_MEDIA_JOB_FAILED;
      i.error=r;
      free(row);
      /* A projected provider failure is not a NOC authorization failure. */
      return persist(lane,rec,&i);
    }
    if (r==RF_MEDIA_OK && i.acquisition!=row->state) {
      i.acquisition=row->state;
      r=persist(lane,rec,&i);
      if (r!=RF_MEDIA_OK) { free(row); return r; }
    }
    free(row);
    return RF_MEDIA_PENDING; /* catalog polling waits for publication, not just the job receipt */
  }
  free(row);
  if (!i.frozen) {
    i.frozen=1;
    r=rf_media_record_save(lane,rec,&i);
    if (r!=RF_MEDIA_OK) return r;
  }
  RFMediaReceipt receipt={0};
  /* Only the wire command targets a job. Keep the durable device intent
   * addressed to its video across uncertain delivery and restart. */
  if (i.rec_job.id[0]) {
    RFMediaIntent retry={.request={.action=RF_MEDIA_REC_RETRY,.key=i.rec_job},.frozen=1};
    strcpy(retry.id,i.id);
    r=rf_media_wire_send(&lane->noc,&retry,&receipt);
  } else r=rf_media_wire_send(&lane->noc,&i,&receipt);
  if (r==RF_MEDIA_OK) {
    i.rec_job=receipt.job;
    strcpy(i.receipt,"ack");
    i.acquisition=RF_MEDIA_JOB_ACQUIRING;
    *needs_catalog=1;
    return persist(lane,rec,&i);
  }
  if (r==RF_MEDIA_INVALID || r==RF_MEDIA_STALE || r==RF_MEDIA_MISSING) return fail(lane,rec,r);
  return r;
}
// @relation(RF-SW-MEDIA-HELM-009, RF-SW-MEDIA-HELM-010, scope=range_end)
