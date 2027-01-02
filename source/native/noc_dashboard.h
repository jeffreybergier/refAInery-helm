#ifndef RF_NOC_DASHBOARD_H
#define RF_NOC_DASHBOARD_H
// @relation(RF-SW-HELM-024, scope=range_start, role=Implementation)
static int count_metric(const cJSON *data,const char *name)
{
  int64_t n=number(data,name);
  return n>2147483647 ? 2147483647 : n<0 ? 0 : (int)n;
}
static int64_t recorded_count(const cJSON *data,const char *name)
{
  const cJSON *v=get(data,name);
  if (!cJSON_IsNumber(v) || !(v->valuedouble>=0 && v->valuedouble<9e15)) return -1;
  int64_t value=(int64_t)v->valuedouble;
  return (double)value==v->valuedouble ? value : -1;
}
/* Reject an oversized snapshot atomically rather than publishing a prefix. */
static void *stats_vector(const cJSON *array,size_t size,int *length)
{
  *length=cJSON_IsArray(array) ? cJSON_GetArraySize(array) : 0;
  return *length>0 && *length<=16384 ? calloc((size_t)*length,size) : NULL;
}
static int compare_stamp(const void *a,const void *b)
{
  int64_t x=*(const int64_t *)a,y=*(const int64_t *)b;
  return (x>y)-(x<y);
}
static int project_summary(RFSummary *s,const cJSON *data)
{
  const cJSON *usage=get(data,"usage"),*a=get(data,"activity"),*item;
  const cJSON *base=get(data,"baseline"),*cache=get(usage,"inputCache");
  s->records=recorded_count(usage,"records");
  s->unreadable=count_metric(data,"unreadable");
  s->first=rf_iso_ms(str(data,"firstActivity"));
  s->duration=recorded_count(data,"spanMs");
  s->width=recorded_count(a,"widthMs");
  s->responses=recorded_count(data,"assistantResponses");
  s->calls=recorded_count(data,"toolCalls");
  s->errors=recorded_count(data,"toolErrors");
  s->cost=metric_value(usage,"cost");
  s->cost_records=metric_recorded(usage,"cost");
  s->cost_partial=s->cost_records<s->records;
  s->provider_costs=count_metric(usage,"providerCostRecords");
  s->read=(double)recorded_count(cache,"read"); s->input=(double)recorded_count(cache,"total");
  s->assistant=metric_value(get(data,"assistantUsage"),"totalTokens");
  s->other=metric_value(get(data,"otherUsage"),"totalTokens");
  const cJSON *price=get(base,"value");
  s->baseline=cJSON_IsNumber(price) && isfinite(price->valuedouble) && price->valuedouble>=0 ? price->valuedouble : -1;
  s->priced=recorded_count(base,"priced"); s->prices=recorded_count(base,"totalRecords");
  s->stale=cJSON_IsTrue(get(base,"stale"));
  utf8_copy(s->fetched,sizeof s->fetched,str(base,"fetchedAt"));
  cJSON_ArrayForEach(item,get(base,"proxiesUsed")) if (cJSON_IsString(item)) {
    size_t len=strlen(s->proxies);
    if (len+strlen(item->valuestring)+3>=sizeof s->proxies) { strcpy(s->proxies,"Multiple rate proxies"); break; }
    if (len) strcat(s->proxies,", ");
    strcat(s->proxies,item->valuestring);
  }
  const char *fields[]={"input","output","cacheRead","cacheWrite","reasoning","totalTokens"};
  for (int i=0;i<6;i++) {
    s->tokens[i]=metric_value(usage,fields[i]);
    s->partial[i]=metric_recorded(usage,fields[i])<s->records;
  }
  s->compactions=count_metric(get(a,"undated"),"compactions");
  cJSON_ArrayForEach(item,get(a,"buckets")) {
    if (s->buckets==RF_BUCKETS) return 0;
    s->activity[s->buckets++]=(RFBucket){count_metric(item,"responses"),count_metric(item,"toolCalls"),
      count_metric(item,"toolErrors"),count_metric(item,"compactions"),count_metric(item,"subagentSpawns"),count_metric(item,"subagentReturns")};
    int n=count_metric(item,"compactions");
    if (n>2147483647-s->compactions) return 0;
    s->compactions+=n;
  }
  if (!cJSON_IsArray(get(a,"buckets")) && !get(get(a,"undated"),"compactions")) s->compactions=-1;
  s->delegation=stats_vector(get(a,"delegations"),sizeof *s->delegation,&s->spans);
  s->tool=stats_vector(get(data,"byTool"),sizeof *s->tool,&s->tools);
  s->model=stats_vector(get(data,"byModel"),sizeof *s->model,&s->models);
  if ((s->spans && !s->delegation) || (s->tools && !s->tool) || (s->models && !s->model)) return 0;
  int i=0,n=0;
  int64_t *points=s->spans ? calloc((size_t)s->spans*2,sizeof *points) : NULL;
  if (s->spans && !points) return 0;
  if (s->spans) cJSON_ArrayForEach(item,get(a,"delegations")) {
    RFSpan *span=s->delegation+i++;
    span->start=number(item,"startMs"); span->end=number(item,"endMs");
    utf8_copy(span->title,sizeof span->title,str(item,"title"));
    if (span->end) ++s->returned;
    if (span->start>0 && span->start<9000000000000000LL && (!span->end || span->end>span->start)) {
      points[n++]=2*span->start+1;
      if (span->end && span->end<9000000000000000LL) points[n++]=2*span->end;
    }
  }
  if (n) qsort(points,(size_t)n,sizeof *points,compare_stamp);
  int active=0;
  for (i=0;i<n;i++) { active+=(points[i]&1) ? 1 : -1; if (active>s->peak) s->peak=active; }
  free(points);
  i=0;
  if (s->tools) cJSON_ArrayForEach(item,get(data,"byTool")) {
    RFToolCount *t=s->tool+i++;
    utf8_copy(t->name,sizeof t->name,str(item,"name"));
    t->calls=recorded_count(item,"calls"); t->errors=recorded_count(item,"errors");
  }
  i=0;
  if (s->models) cJSON_ArrayForEach(item,get(data,"byModel")) {
    RFModelCount *m=s->model+i++;
    utf8_copy(m->name,sizeof m->name,str(item,"model"));
    utf8_copy(m->provider,sizeof m->provider,str(item,"provider"));
    m->cost=metric_value(get(item,"usage"),"cost");
    for (int j=0;j<6;j++) m->tokens[j]=metric_value(get(item,"usage"),fields[j]);
  }
  return 1;
}

int rf_noc_dashboard(RFStore *db,const char *key,RFStatistics *stats)
{
  *stats=(RFStatistics){0};
  cJSON *data=statistics_data(db,key);
  const cJSON *rollup=get(data,"rollup"),*item;
  int ok=cJSON_IsObject(data) && project_summary(&stats->scope[0],data);
  if (ok && cJSON_IsObject(rollup)) {
    stats->combined=1;
    stats->missing=count_metric(rollup,"missing");
    ok=project_summary(&stats->scope[1],rollup);
    stats->agent=stats_vector(get(rollup,"agents"),sizeof *stats->agent,&stats->agents);
    if (stats->agents && !stats->agent) ok=0;
    int i=0;
    if (ok && stats->agents) cJSON_ArrayForEach(item,get(rollup,"agents")) {
      RFAgentCount *row=stats->agent+i++;
      row->badge=i;
      utf8_copy(row->id,sizeof row->id,str(item,"id"));
      if (!strncmp(row->id,"agent-",6) && strlen(row->id+6)<=8 && strspn(row->id+6,"0123456789")==strlen(row->id+6)) {
        int badge=atoi(row->id+6);
        if (badge>0) row->badge=badge;
      }
      utf8_copy(row->kind,sizeof row->kind,str(item,"agent"));
      utf8_copy(row->title,sizeof row->title,str(item,"title"));
      const char *session=str(item,"key");
      if (session && key_ok(session)) memcpy(row->key,session,65);
      row->tokens=metric_value(get(item,"usage"),"totalTokens");
      row->cost=metric_value(get(item,"usage"),"cost");
      row->start=rf_iso_ms(str(item,"firstActivity"));
      row->duration=recorded_count(item,"spanMs");
      row->calls=recorded_count(item,"toolCalls"); row->errors=recorded_count(item,"toolErrors");
    }
  }
  cJSON_Delete(data);
  if (!ok) rf_statistics_clear(stats);
  return ok;
}
// @relation(RF-SW-HELM-024, scope=range_end)
#endif
