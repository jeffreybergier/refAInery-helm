#ifndef RF_NOC_DASHBOARD_H
#define RF_NOC_DASHBOARD_H
/* Private projection in noc_sync.c. Activity and rollups are already computed
 * by FLOOR; never fabricate points by distributing totals over the duration. */
static int count_metric(const cJSON *data, const char *name)
{
  int64_t n = number(data, name);
  return n > 2147483647 ? 2147483647 : (int)n;
}

static void project_summary(RFSummary *s, const cJSON *data)
{
  const cJSON *usage = get(data, "usage"), *a = get(data, "activity"), *item;
  s->records = count_metric(usage, "records");
  s->first = rf_iso_ms(str(data, "firstActivity"));
  s->duration = cJSON_IsNumber(get(data, "spanMs")) ? number(data, "spanMs") : -1;
  s->width = number(a, "widthMs");
  s->responses = count_metric(data, "assistantResponses");
  s->calls = count_metric(data, "toolCalls");
  s->cost = metric_value(usage, "cost");
  s->cost_partial = metric_recorded(usage, "cost") < s->records;
  const char *fields[] = {"input", "output", "cacheRead", "cacheWrite"};
  for (int i = 0; i < 4; ++i) {
    s->tokens[i] = metric_value(usage, fields[i]);
    s->partial[i] = metric_recorded(usage, fields[i]) < s->records;
  }
  cJSON_ArrayForEach(item, get(a, "buckets")) {
    if (s->buckets == RF_BUCKETS) { s->truncated = 1; break; }
    s->activity[s->buckets++] = (RFBucket){ count_metric(item,"responses"), count_metric(item,"toolCalls"),
      count_metric(item,"toolErrors"), count_metric(item,"compactions"), count_metric(item,"subagentSpawns"),
      count_metric(item,"subagentReturns") };
  }
  cJSON_ArrayForEach(item, get(a, "delegations")) {
    if (s->spans == RF_SPANS) { s->truncated = 1; break; }
    RFSpan *span = &s->delegation[s->spans++];
    span->start = number(item,"startMs"); span->end = number(item,"endMs");
    utf8_copy(span->title, sizeof span->title, str(item,"title"));
  }
  for (int tools = 0; tools < 2; ++tools) {
    cJSON_ArrayForEach(item, get(data, tools ? "byTool" : "byModel")) {
      if (s->rows == RF_BREAKDOWN) { s->truncated = 1; break; }
      char name[52] = "", value[36] = "Not recorded";
      utf8_copy(name, sizeof name, str(item, tools ? "name" : "model"));
      double tokens = metric_value(get(item, "usage"), "totalTokens");
      if (tools) snprintf(value, sizeof value, "%d calls", count_metric(item, "calls"));
      else if (tokens >= 0) snprintf(value, sizeof value, "%.0f tokens", tokens);
      snprintf(s->breakdown[s->rows++], 96, "%s  ·  %s", *name ? name : "Unknown", value);
    }
  }
}

int rf_noc_dashboard(RFStore *db, const char *key, RFStatistics *stats)
{
  memset(stats, 0, sizeof *stats);
  cJSON *data = statistics_data(db, key);
  if (!data) return 0;
  project_summary(&stats->scope[0], data);
  const cJSON *rollup = get(data, "rollup"), *item;
  if (cJSON_IsObject(rollup)) {
    stats->combined = 1;
    stats->missing = count_metric(rollup, "missing");
    project_summary(&stats->scope[1], rollup);
    cJSON_ArrayForEach(item, get(rollup, "agents")) {
      if (stats->agents == RF_AGENTS) { stats->truncated = 1; break; }
      int i = stats->agents++;
      utf8_copy(stats->agent[i].id, sizeof stats->agent[i].id, str(item, "id"));
      utf8_copy(stats->agent[i].title, sizeof stats->agent[i].title, str(item, "title"));
      const char *session = str(item, "key");
      if (session && strlen(session) == 64) memcpy(stats->agent[i].key, session, 65);
      stats->agent[i].tokens = metric_value(get(item, "usage"), "totalTokens");
      stats->agent[i].depth = count_metric(item, "depth");
    }
  }
  cJSON_Delete(data);
  return 1;
}
#endif
