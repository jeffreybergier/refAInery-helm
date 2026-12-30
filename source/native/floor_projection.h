/* Worker-only projections. Rows are replaced in the same transaction as
 * their authority. A pane reads just one window, never JSON or network. */
typedef struct { RFStore *db; const char *owner; int section,n,failed; } FloorRows;
static void floor_row(FloorRows *r,const char *title,const char *detail,int action,int value,const char *target)
{
  if (r->failed || r->n>=8192) return;
  RFFloorLine line={0};
  utf8_copy(line.title,sizeof line.title,title);
  utf8_copy(line.detail,sizeof line.detail,detail);
  if (++r->n==8192) { strcpy(line.title,"Display limit reached"); line.detail[0]=0; action=0; }
  r->failed=!mail_sql(r->db,"INSERT INTO floor_lines VALUES(%Q,%d,%d,%Q,%Q,%d,%d,%Q) "
    "ON CONFLICT(owner,section,n) DO UPDATE SET title=excluded.title,detail=excluded.detail,"
    "action=excluded.action,value=excluded.value,target=excluded.target WHERE title!=excluded.title OR "
    "detail!=excluded.detail OR action!=excluded.action OR value!=excluded.value OR target!=excluded.target",
    r->owner,r->section,r->n,line.title,line.detail,action,value,target ? target : "");
}
static void floor_line(FloorRows *r,const char *title,const char *fmt,...)
{
  va_list ap;
  va_start(ap,fmt);
  char *text=sqlite3_vmprintf(fmt,ap);
  va_end(ap);
  if (!text) { r->failed=1; return; }
  /* A long outcome, task or catalog description must remain readable on
   * a phone. Split on word boundaries without cutting UTF-8 sequences. */
  char *start=text;
  do {
    char *end=start,*space=NULL;
    int width=0;
    while (*end && width<70 && *end!='\n') {
      if (*end==' ') space=end;
      width+=(unsigned char)*end<128 ? 1 : 2;
      do { ++end; } while (((unsigned char)*end&0xc0)==0x80);
    }
    if (*end && *end!='\n' && space && space>start+24) end=space;
    char next=*end;
    *end=0;
    floor_row(r,start==text ? title : "Continued",start,0,0,NULL);
    *end=next;
    start=end;
    while (*start==' ' || *start=='\n') ++start;
  } while (*start && !r->failed && r->n<8192);
  sqlite3_free(text);
}
static int floor_end(FloorRows *r)
{
  return !r->failed && mail_sql(r->db,"DELETE FROM floor_lines WHERE owner=%Q AND section=%d AND n>%d",r->owner,r->section,r->n);
}
static void floor_array(FloorRows *r,const char *title,const cJSON *items)
{
  const cJSON *item;
  cJSON_ArrayForEach(item,items) if (cJSON_IsString(item)) floor_line(r,title,"%s",item->valuestring);
}
static const char *floor_yes(const cJSON *v,const char *field)
{ return cJSON_IsTrue(get(v,field)) ? "Yes" : cJSON_IsFalse(get(v,field)) ? "No" : "—"; }

static int floor_run(RFStore *db,const char *key,const cJSON *s)
{
  const cJSON *m=get(s,"managed"),*run=get(m,"run"),*job=get(s,"job");
  FloorRows rows={db,key,FLOOR_RUN,0,0};
  if (job) {
    floor_line(&rows,"Goal","%s · %s · %s",str_or(job,"rootAgent"),str_or(job,"priority"),str_or(job,"status"));
    if (str(job,"error")) floor_line(&rows,"Request error","%s",str(job,"error"));
    floor_line(&rows,"Received / updated","%s · %s",str_or(job,"receivedAt"),str_or(job,"updatedAt"));
  }
  if (run) {
    floor_line(&rows,"Objective","%s",str_or(run,"objective"));
    floor_line(&rows,"Delegations","%lld spawned · %lld active · %lld done",number(run,"spawned"),number(run,"active"),number(run,"done"));
    floor_line(&rows,"Other outcomes","%lld failed · %lld blocked · %lld interrupted · %lld skipped",
      number(run,"failed"),number(run,"blocked"),number(run,"interrupted"),number(run,"skipped"));
  }
  if (m) {
    floor_line(&rows,str_or(m,"agentId"),"%s · %s · %s",str_or(m,"kind"),str_or(m,"status"),str_or(m,"title"));
    if (str(m,"report")) floor_line(&rows,"Report","%s",str(m,"report"));
  }
  if (str(s,"readAt")) floor_line(&rows,"Read at","%s",str(s,"readAt"));
  return floor_end(&rows);
}

static int floor_detail(RFStore *db,const char *key,const cJSON *doc,RFFloorAccess view)
{
  const char *follow=str_or(doc,"followup");
  int prompt=!view.tip && (!strcmp(follow,"idle") || !strcmp(follow,"failed"));
  int reply=!view.tip && cJSON_IsTrue(get(doc,"canReply"));
  if (!save_target(db,RF_FLOOR,key,NULL,NULL,reply || prompt) ||
      !mail_sql(db,"INSERT INTO floor_view VALUES(%Q,%d,%d,%d,%d,%d) ON CONFLICT(id) DO UPDATE SET "
        "tip=excluded.tip,hide_errors=excluded.hide_errors,usage=excluded.usage,reply=excluded.reply,prompt=excluded.prompt "
        "WHERE tip!=excluded.tip OR hide_errors!=excluded.hide_errors OR usage!=excluded.usage OR "
        "reply!=excluded.reply OR prompt!=excluded.prompt",key,view.tip,view.hide_errors,view.usage,reply,prompt)) return 0;
  FloorRows info={db,key,FLOOR_INFO,0,0},branches={db,key,FLOOR_BRANCHES,0,0},links={db,key,FLOOR_DELEGATES,0,0};
  const cJSON *outcome=get(doc,"outcome"),*item;
  if (*follow) floor_line(&info,"Follow-up","%s",follow);
  if (outcome) floor_line(&info,str_or(outcome,"title"),"%s",str_or(outcome,"reason"));
  if (number(doc,"unreadable")) floor_line(&info,"Unreadable records","%lld",number(doc,"unreadable"));
  floor_row(&branches,"Latest branch",view.tip ? "Return to live history" : "Selected",FLOOR_PIN,0,NULL);
  cJSON_ArrayForEach(item,get(doc,"tips")) {
    int64_t line=number(item,"line");
    if (line<=0 || line>999999999) continue;
    char title[80];
    snprintf(title,sizeof title,"Line %d%s%s",(int)line,line==view.tip ? " · pinned" : "",line==number(doc,"latest") ? " · latest" : "");
    floor_row(&branches,title,str_or(item,"timestamp"),FLOOR_PIN,(int)line,NULL);
  }
  cJSON_ArrayForEach(item,get(doc,"delegations")) {
    const char *child=str(get(item,"transcript"),"key");
    char title[192];
    snprintf(title,sizeof title,"%.64s · %.64s",str_or(item,"id"),str_or(item,"status"));
    floor_row(&links,title,key_ok(child) ? "Open transcript" : "No transcript",key_ok(child) ? FLOOR_OPEN_AGENT : 0,0,key_ok(child) ? child : NULL);
    if (str(item,"preview")) floor_line(&links,"Report","%s",str(item,"preview"));
  }
  return floor_end(&info) && floor_end(&branches) && floor_end(&links);
}

static void floor_timer(FloorRows *rows,const cJSON *doc,const char *key,const char *title)
{
  if (!cJSON_IsNumber(get(doc,key))) return;
  int64_t seconds=number(doc,key)/1000;
  floor_line(rows,title,"%lld:%02lld:%02lld",seconds/3600,seconds/60%60,seconds%60);
}

int rf_floor_live(const RFNoc *noc,RFStore *db,const char *selection)
{
  RFFloorAccess a=rf_floor_access(db,selection);
  const char *id=a.request;
  if (strncmp(id,"request-",8) || !id[8] || id[strspn(id,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")]) return 0;
  char path[192];
  snprintf(path,sizeof path,"/api/request-state/%s",id);
  cJSON *doc=json_get(noc,path);
  int ok=doc && !strcmp(str_or(doc,"id"),id) && str(doc,"status");
  if (rf_store_begin(db)!=SQLITE_OK) { cJSON_Delete(doc); return 0; }
  FloorRows rows={db,id,FLOOR_LIVE,0,0};
  if (!ok) {
    floor_line(&rows,"Request state unavailable","Live controls disabled");
    finish(db,by_id(db,"DELETE FROM floor_live WHERE id=?1",id) && floor_end(&rows));
    cJSON_Delete(doc); return 0;
  }
  int running=!strcmp(str_or(doc,"status"),"running") && !cJSON_IsTrue(get(doc,"cancelRequested"));
  ok=mail_sql(db,"INSERT INTO floor_live VALUES(%Q,%Q,%d,%d,strftime('%%s','now')) ON CONFLICT(id) DO UPDATE SET "
    "run=excluded.run,steer=excluded.steer,wrap=excluded.wrap,checked=excluded.checked",id,str_or(doc,"runId"),
    running && cJSON_IsTrue(get(doc,"canSteer")),running && cJSON_IsTrue(get(doc,"canWrapUp")));
  floor_line(&rows,"Request", "%s · %s",id,str_or(doc,"status"));
  floor_line(&rows,"Run permissions","Steer: %s · Wrap up: %s",floor_yes(doc,"canSteer"),floor_yes(doc,"canWrapUp"));
  const char *limit=str_or(doc,"timeBound"),*stage=str_or(doc,"timeBoundStage");
  if (*limit || *stage) floor_line(&rows,"Time limit","%s%s%s",!strcmp(limit,"unbound") ? "Unlimited" : limit,
    *limit && *stage ? " · " : "",stage);
  floor_timer(&rows,doc,"timeBoundRemainingMs","Remaining");
  floor_timer(&rows,doc,"timeBoundCancelRemainingMs","Cancellation in");
  if (cJSON_IsTrue(get(doc,"timeBoundTriggered"))) floor_line(&rows,"Automatic wrap-up","Time limit reached");
  if (cJSON_IsTrue(get(doc,"cancelRequested")) || str(doc,"cancellationReason"))
    floor_line(&rows,"Cancellation","%s",str(doc,"cancellationReason") ? str(doc,"cancellationReason") : "Requested");
  const cJSON *recovery=get(doc,"piAbortRecovery"),*op,*target;
  if (recovery) {
    floor_line(&rows,"Pi recovery","%s · attempt %lld of %lld",str_or(recovery,"reason"),number(recovery,"attempt"),number(recovery,"limit"));
    floor_array(&rows,"Recovering",get(recovery,"agents"));
  }
  cJSON_ArrayForEach(op,get(doc,"steering")) {
    floor_line(&rows,str_or(op,"kind"),"%s %s",str_or(op,"operationId"),str_or(op,"trigger"));
    cJSON_ArrayForEach(target,get(op,"targets")) floor_line(&rows,str_or(target,"id"),"%s%s · %s",str_or(target,"state"),
      cJSON_IsTrue(get(target,"skipped")) ? " · skipped" : "",str_or(target,"title"));
  }
  cJSON_Delete(doc);
  return finish(db,ok && floor_end(&rows));
}

int rf_floor_config(const RFNoc *noc,RFStore *db,int refresh)
{
  cJSON *status=json_get(noc,"/api/status"), *config=json_get(noc,refresh ? "/api/config?refresh=1" : "/api/config");
  const cJSON *pi=get(config,"pi"),*item;
  int ok=(status || config) && rf_store_begin(db)==SQLITE_OK;
  if (ok) {
    FloorRows rows={db,"",FLOOR_CONFIG,0,0};
    floor_line(&rows,"Coordinator",status ? "Enabled: %s · Busy: %s · Halted: %s" : "Unavailable",
      floor_yes(status,"enabled"),floor_yes(status,"busy"),floor_yes(status,"halted"));
    if (!config) floor_line(&rows,"Catalog unavailable","Try Refresh");
    else {
      floor_line(&rows,"Pi / default agent","%s · %s",str_or(pi,"version"),str_or(config,"rootAgent"));
      floor_line(&rows,"Tool catalog","%s · %s",str_or(config,"toolCatalogVersion"),str_or(get(pi,"catalog"),"probedAt"));
      if (!cJSON_IsArray(get(config,"tools"))) floor_line(&rows,"Tool probe unavailable","Refresh to try again");
    }
    cJSON_ArrayForEach(item,get(config,"agents")) {
      floor_line(&rows,str_or(item,"name"),"%s · %s · %s",str_or(item,"id"),cJSON_IsTrue(get(item,"root")) ? "Root" : "Worker",str_or(item,"model"));
      floor_array(&rows,"May delegate to",get(item,"allowedAgents"));
      floor_array(&rows,"Tool",get(item,"availableTools"));
      floor_array(&rows,"Skill",get(item,"skills"));
    }
    for (int i=0;i<2;i++) {
      floor_line(&rows,i ? "Skills" : "Tools","%d entries",cJSON_GetArraySize(get(config,i ? "skills" : "tools")));
      cJSON_ArrayForEach(item,get(config,i ? "skills" : "tools")) {
        floor_line(&rows,str_or(item,"name"),"%s %s",str_or(item,"invocation"),str_or(item,"description"));
        floor_array(&rows,"Granted to",get(item,"grantedBy"));
      }
    }
    ok=finish(db,floor_end(&rows));
  }
  cJSON_Delete(config); cJSON_Delete(status); return ok;
}
