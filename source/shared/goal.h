#ifndef RF_GOAL_H
#define RF_GOAL_H
#include "store.h"
#include <string.h>

/* Index zero is the intake default. Never expose the internal worker tier. */
static const char *const goal_priorities[]={"user-initiated","user-interactive","background"};
static const char *const goal_bounds[]={"unbound","2h","4h","8h"};
static const char *const goal_levels[]={"off","minimal","low","medium","high","xhigh","max"};
static inline int goal_index(const char *value,const char *const *names,int count)
{
  for (int i=0;value && i<count;++i) if (!strcmp(value,names[i])) return i;
  return -1;
}
static inline int goal_reachable(const RFRoots *r,int role)
{
  return r->selected>=0 && r->selected<r->count && role>=0 && role<r->nroles &&
    (r->roles[role].roots & (UINT32_C(1)<<r->selected))!=0;
}
#endif
