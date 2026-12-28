#ifndef RF_GOAL_CATALOG_H
#define RF_GOAL_CATALOG_H
#include "goal.h"

static const cJSON *goal_agent(const cJSON *agents,const char *id)
{
  const cJSON *agent;
  cJSON_ArrayForEach(agent,agents) if (!strcmp(id,str_or(agent,"id"))) return agent;
  return NULL;
}

/* Traverse once per root, including indirect roles. The visited bit closes
 * cycles and repeated edges without exposing child-only roles as roots. */
static int goal_visit(RFRoots *r,const cJSON *agents,const char *id,uint32_t bit)
{
  if (!id || !*id || strlen(id)>128) return 0;
  const cJSON *agent=goal_agent(agents,id), *child, *level;
  if (!agent) return 1; /* Older catalogs may only describe the roots. */
  int i=0;
  while (i<r->nroles && strcmp(id,r->roles[i].id)) ++i;
  if (i==RF_ROLE_LIMIT) return 0;
  RFThinkingRole *role=&r->roles[i];
  if (role->roots & bit) return 1;
  if (i==r->nroles) {
    ++r->nroles;
    utf8_copy(role->id,sizeof role->id,id);
    const char *name=str(agent,"name"), *base=str(agent,"thinkingLevel");
    utf8_copy(role->name,sizeof role->name,name && *name ? name : id);
    if (!base) base=str(agent,"defaultThinkingLevel");
    role->base=goal_index(base,goal_levels,7);
    cJSON_ArrayForEach(level,get(agent,"thinkingLevels")) {
      int index=goal_index(cJSON_GetStringValue(level),goal_levels,7);
      if (index>=0) role->supported|=1u<<index;
    }
    if (role->base<0 || !(role->supported & (1u<<role->base))) role->base=-1;
    role->level=role->base;
  }
  role->roots|=bit;
  cJSON_ArrayForEach(child,get(agent,"allowedAgents"))
    if (!goal_visit(r,agents,cJSON_GetStringValue(child),bit)) return 0;
  return 1;
}

static void goal_restore(RFRoots *r,const cJSON *saved)
{
  if (!saved) return;
  for (int i=0;i<r->count;++i) if (!strcmp(r->ids[i],str_or(saved,"root"))) r->selected=i;
  int priority=goal_index(str(saved,"priority"),goal_priorities,3);
  int bound=goal_index(str(saved,"timeBound"),goal_bounds,4);
  if (priority>=0) r->priority=priority;
  if (bound>=0) r->bound=bound;
  for (int i=0;i<r->nroles;++i) {
    RFThinkingRole *role=&r->roles[i];
    int level=goal_index(str(get(saved,"thinkingLevels"),role->id),goal_levels,7);
    if (level>=0 && (role->supported & (1u<<level))) role->level=level;
  }
}

/* Read the roots and their capabilities from one committed snapshot. */
int rf_store_roots(RFStore *db, RFRoots *roots)
{
  sqlite3_stmt *q=NULL;
  int ok=sqlite3_prepare_v2(db->db,"SELECT agents,(SELECT settings FROM noc_goal_settings) FROM noc_goal_catalog",-1,&q,NULL)==SQLITE_OK && sqlite3_step(q)==SQLITE_ROW;
  cJSON *agents=ok ? cJSON_Parse((const char *)sqlite3_column_text(q,0)) : NULL;
  cJSON *saved=ok && sqlite3_column_type(q,1)==SQLITE_TEXT ? cJSON_Parse((const char *)sqlite3_column_text(q,1)) : NULL;
  RFRoots *next=calloc(1,sizeof *next);
  sqlite3_stmt *rows=NULL;
  ok=ok && next && agents && sqlite3_prepare_v2(db->db,"SELECT id,name,preferred FROM noc_roots ORDER BY rowid",-1,&rows,NULL)==SQLITE_OK;
  int rc=SQLITE_ERROR;
  while (ok && (rc=sqlite3_step(rows))==SQLITE_ROW && next->count<RF_ROOT_LIMIT) {
    int i=next->count++;
    utf8_copy(next->ids[i],sizeof next->ids[i],(const char *)sqlite3_column_text(rows,0));
    utf8_copy(next->names[i],sizeof next->names[i],(const char *)sqlite3_column_text(rows,1));
    if (sqlite3_column_int(rows,2)) next->selected=i;
    ok=goal_visit(next,agents,next->ids[i],UINT32_C(1)<<i);
  }
  sqlite3_finalize(rows); sqlite3_finalize(q);
  if (ok && rc==SQLITE_DONE) { goal_restore(next,saved); *roots=*next; }
  free(next); cJSON_Delete(agents); cJSON_Delete(saved);
  return ok && rc==SQLITE_DONE;
}
#endif
