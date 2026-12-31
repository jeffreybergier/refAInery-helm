/* Preserve missing measurements: zero is a recorded value, not a fallback. */
static void floor_metrics(FloorRows *rows,const char *title,const cJSON *values,int aggregate)
{
  const cJSON *v;
  cJSON_ArrayForEach(v,values) {
    const cJSON *metric=aggregate ? get(v,"value") : v;
    if (!v->string || !cJSON_IsNumber(metric) || !isfinite(metric->valuedouble)) continue;
    if (aggregate) floor_line(rows,title,"%s: %.9g · %lld recorded",v->string,metric->valuedouble,number(v,"recorded"));
    else floor_line(rows,title,"%s: %.9g",v->string,metric->valuedouble);
  }
}
static void floor_measurements(FloorRows *rows,const cJSON *usage)
{
  if (!cJSON_IsObject(usage)) { floor_line(rows,"Usage","Not Recorded"); return; }
  floor_metrics(rows,"Tokens",get(usage,"tokens"),0);
  floor_metrics(rows,"Cost ($)",get(usage,"cost"),0);
  if (str(usage,"stopReason")) floor_line(rows,"Stop Reason","%s",str(usage,"stopReason"));
  if (get(usage,"durationMs")) floor_line(rows,"Duration","%lld ms",number(usage,"durationMs"));
}
static int floor_card_info(RFStore *db,const char *session,const char *id,const cJSON *item,const cJSON *doc)
{
  const char *child=str(item,"delegationId");
  if (!child && !get(item,"usage")) return 1;
  char owner[128];
  snprintf(owner,sizeof owner,"%s:%s",session,id);
  FloorRows rows={db,owner,FLOOR_INFO,0,0};
  if (child) {
    const cJSON *link;
    cJSON_ArrayForEach(link,get(doc,"delegations")) if (!strcmp(child,str_or(link,"id"))) {
      const char *key=str(get(link,"transcript"),"key");
      if (key_ok(key)) floor_row(&rows,"Open Delegated Transcript",child,FLOOR_OPEN_AGENT,0,key);
      floor_row(&rows,"Read Task",str_or(item,"context"),FLOOR_TASK,0,NULL);
      floor_line(&rows,str_or(link,"status"),"%s",str_or(link,"preview"));
      break;
    }
  } else {
    floor_line(&rows,str_or(item,"title"),"%s",str_or(item,"context"));
    floor_measurements(&rows,get(item,"usage"));
    const cJSON *miss=get(item,"cacheMiss");
    floor_metrics(&rows,"Cache Miss",miss,0);
    if (str(miss,"reason")) floor_line(&rows,"Cache Miss","%s",str(miss,"reason"));
  }
  return floor_end(&rows);
}
static void floor_totals(FloorRows *rows,const char *title,const cJSON *u)
{
  if (!u) return;
  floor_line(rows,title,"%lld records · %lld provider costs",number(u,"records"),number(u,"providerCostRecords"));
  floor_metrics(rows,"Usage",get(u,"metrics"),1);
  floor_metrics(rows,"Output Split",get(u,"tokenMix"),1);
  const cJSON *cache=get(u,"inputCache");
  if (number(cache,"total")) floor_line(rows,"Cache Read Ratio","%.1f%% · %lld / %lld tokens",
      100.0*number(cache,"read")/number(cache,"total"),number(cache,"read"),number(cache,"total"));
}
static int floor_breakdown(RFStore *db,const char *session,const cJSON *stats,int combined)
{
  FloorRows rows={db,session,combined ? FLOOR_COMBINED : FLOOR_USAGE,0,0};
  const cJSON *baseline=get(stats,"baseline"),*item;
  if (cJSON_IsNumber(get(baseline,"value"))) {
    floor_line(&rows,"OpenRouter Baseline","$%.6f · %lld / %lld priced",get(baseline,"value")->valuedouble,
      number(baseline,"priced"),number(baseline,"totalRecords"));
    floor_array(&rows,"Pricing Proxy",get(baseline,"proxiesUsed"));
  }
  floor_totals(&rows,"Total",get(stats,"usage"));
  floor_totals(&rows,"Assistant",get(stats,"assistantUsage"));
  floor_totals(&rows,"Other",get(stats,"otherUsage"));
  cJSON_ArrayForEach(item,get(stats,"byModel")) {
    floor_line(&rows,"Model","%s / %s",str_or(item,"provider"),str_or(item,"model"));
    floor_totals(&rows,"Model Totals",get(item,"usage"));
  }
  cJSON_ArrayForEach(item,get(stats,"byTool")) floor_line(&rows,str_or(item,"name"),"%lld calls",number(item,"calls"));
  return floor_end(&rows);
}
int rf_floor_responses(const RFNoc *noc,RFStore *db,const char *session,int offset)
{
  if (!key_ok(session) || offset<0 || offset>999999999) return 0;
  char path[192];
  snprintf(path,sizeof path,"/api/pi-sessions/%s/statistics/responses?offset=%d",session,offset);
  cJSON *data=json_get(noc,path);
  const cJSON *records=get(data,"responses"),*record;
  int ok=cJSON_IsArray(records) && cJSON_GetArraySize(records)<=50 && rf_store_begin(db)==SQLITE_OK;
  if (ok) {
    FloorRows rows={db,session,FLOOR_RESPONSES,0,0};
    if (offset) floor_row(&rows,"Previous Responses","",FLOOR_PAGE,offset>50 ? offset-50 : 0,NULL);
    int i=offset;
    cJSON_ArrayForEach(record,records) {
      char title[80];
      snprintf(title,sizeof title,"Response %d · Line %lld",++i,(long long)number(record,"line"));
      floor_line(&rows,title,"%s · %s / %s",str_or(record,"timestamp"),str_or(record,"provider"),str_or(record,"model"));
      floor_measurements(&rows,get(record,"usage"));
    }
    int64_t next=number(data,"nextOffset");
    if (next>offset && next<=999999999) floor_row(&rows,"Next Responses","",FLOOR_PAGE,(int)next,NULL);
    ok=finish(db,floor_end(&rows));
  }
  cJSON_Delete(data); return ok;
}
