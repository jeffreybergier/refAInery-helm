#include "session_model.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Grouping, filtering and ordering mirror the NOC web sessions model:
 * one unit per durable run request, child sessions disclosed beneath it,
 * and scope/search/unread/sort applied over the whole projection per
 * revision, never per frame. */

typedef struct {
  RFUnit unit;
  int session_ix; /* -1 when request-only */
  int request_ix; /* -1 when none */
  size_t child_count, first_child, last_child;
} Item;

typedef struct {
  size_t next;
  char parent[RF_OPERATION_SIZE];
  int session_ix;
  char key[RF_ID_SIZE];
  char title[RF_TITLE_SIZE];
  char status[RF_SMALL_SIZE];
  int depth;
  int unread;
  int64_t modified;
} PendingChild;

static int request_id_ok(const char *id)
{
  if (!id || strncmp(id, "request-", 8)) return 0;
  const char *p = id + 8;
  if (!*p) return 0;
  for (; *p; ++p) {
    if (!(*p == '_' || *p == '-' || (*p >= '0' && *p <= '9') ||
          (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z'))) return 0;
  }
  return 1;
}

static int lower_contains(const char *hay, const char *needle)
{
  if (!needle || !*needle) return 1;
  if (!hay) return 0;
  for (const char *h = hay; *h; ++h) {
    size_t i = 0;
    for (; needle[i] && h[i]; ++i) {
      char a = h[i] < 'A' || h[i] > 'Z' ? h[i] : (char)(h[i] - 'A' + 'a');
      char b = needle[i] < 'A' || needle[i] > 'Z' ? needle[i]
                                                  : (char)(needle[i] - 'A' + 'a');
      if (a != b) break;
    }
    if (!needle[i]) return 1;
  }
  return 0;
}

static void update_preview(RFUnit *u, const RFSession *s)
{
  const char *text = s->answer[0] ? s->answer : s->prompt;
  if (*text && (!u->preview[0] || s->modified > u->updated)) {
    snprintf(u->preview, sizeof u->preview, "%s", text);
    for (char *ch = u->preview; *ch; ++ch) if (*ch == '\n' || *ch == '\r') *ch = ' ';
  }
  if (s->modified > u->updated) u->updated = s->modified;
}

static int match_session(const RFSession *s, const char *q)
{
  if (!s) return 0;
  if (!q || !*q) return 1;
  return lower_contains(s->title, q) || lower_contains(s->cwd, q) ||
         lower_contains(s->prompt, q) || lower_contains(s->answer, q) ||
         lower_contains(s->goal, q) || lower_contains(s->m_kind, q);
}

/* Standalone Pi rows can lack both job and digest. Match NOC's fallback
 * without recording a modification time as a known creation date. */
static int64_t sort_time_ms(const RFUnit *unit)
{
  if (unit->created_ms) return unit->created_ms;
  return unit->updated > 0 && unit->updated <= INT64_MAX / 1000 ? unit->updated * 1000 : 0;
}

static int compare_items(const Item *a, const Item *b, RFSessionSort sort)
{
  int64_t x = sort_time_ms(&a->unit), y = sort_time_ms(&b->unit);
  if (x != y) {
    if (!x || !y) return x ? -1 : 1; /* Undated rows follow dated rows in either order. */
    int ascending = x < y ? -1 : 1;
    return sort == RF_SORT_OLDEST ? ascending : -ascending;
  }
  return strcmp(a->unit.key, b->unit.key);
}

/* Temporary indices borrow immutable keys for the lifetime of a build.
 * At most half full, with first-match semantics for duplicate run ids. */
typedef struct { const char *key; int index; } Lookup;
static Lookup *lookup(Lookup *map, size_t capacity, const char *key)
{
  unsigned hash = 5381;
  for (const unsigned char *p = (const unsigned char *)key; *p; ++p) hash = hash * 33u ^ *p;
  size_t i = hash % capacity;
  while (map[i].key && strcmp(map[i].key, key)) i = (i + 1) % capacity;
  return &map[i];
}

typedef struct { Item *item; RFSessionSort sort; } Ordered;
static int compare_order(const void *left, const void *right)
{
  const Ordered *a = left, *b = right;
  int cmp = compare_items(a->item, b->item, a->sort);
  return cmp ? cmp : (a->item > b->item) - (a->item < b->item);
}

void rf_session_clear(RFSessionModel *model)
{
  free(model->units);
  free(model->children);
  free(model->requests);
  free(model->owned_requests);
  *model = (RFSessionModel){0};
}

int rf_session_refresh(RFStore *store, const RFSessionQuery *query, RFSessionModel *model)
{
  /* Count and read under a single deferred snapshot, never a writer lock. */
  sqlite3_stmt *q = NULL;
  int rc = sqlite3_prepare_v2(store->db, "SELECT (SELECT count(*) FROM sessions),"
    "(SELECT count(*) FROM requests)", -1, &q, NULL);
  if (rc != SQLITE_OK) return rc;
  rc = sqlite3_step(q);
  if (rc != SQLITE_ROW) { sqlite3_finalize(q); return rc; }
  size_t ns = (size_t)sqlite3_column_int64(q, 0), nr = (size_t)sqlite3_column_int64(q, 1);
  RFSession *sessions = ns ? calloc(ns, sizeof *sessions) : NULL;
  RFRequest *requests = nr ? calloc(nr, sizeof *requests) : NULL;
  rc = (ns && !sessions) || (nr && !requests) ? SQLITE_NOMEM : SQLITE_OK;
  if (rc == SQLITE_OK && ns) rc = rf_store_sessions_all(store, sessions, ns, &ns);
  if (rc == SQLITE_OK && nr) rc = rf_store_requests_all(store, requests, nr, &nr);
  sqlite3_finalize(q);
  if (rc == SQLITE_OK) rc = rf_session_build(sessions, ns, requests, nr, query, model);
  free(sessions);
  if (rc == SQLITE_OK) model->owned_requests = requests;
  else free(requests);
  return rc;
}

// @relation(RF-SW-HELM-009, scope=line, role=Implementation)
int rf_session_build(const RFSession *sessions, size_t ns,
                     const RFRequest *requests, size_t nr,
                     const RFSessionQuery *q, RFSessionModel *model)
{
  if (!model || !q || nr > INT_MAX || ns > (INT_MAX - nr) / 2) return SQLITE_TOOBIG;
  rf_session_clear(model);
  if (!ns && !nr) return SQLITE_OK;
  Item *items = calloc(ns + nr, sizeof *items);
  PendingChild *pending = ns ? calloc(ns, sizeof *pending) : NULL;
  Ordered *order = calloc(ns + nr, sizeof *order);
  size_t capacity_keys = 2 * (ns + nr) + 1, capacity_runs = 2 * nr + 1;
  Lookup *keys = calloc(capacity_keys, sizeof *keys);
  Lookup *runs = calloc(capacity_runs, sizeof *runs);
  if (!items || (ns && !pending) || !order || !keys || !runs) goto nomem;
  const char *query = q->search && *q->search ? q->search : NULL;

  size_t count = 0, children = 0;
  for (size_t i = 0; i < nr; ++i) {
    if (!request_id_ok(requests[i].id)) continue;
    Item *it = &items[count++];
    memset(it, 0, sizeof *it);
    it->session_ix = -1;
    it->request_ix = (int)i;
    (void)snprintf(it->unit.key, sizeof it->unit.key, "%s", requests[i].id);
    (void)snprintf(it->unit.status, sizeof it->unit.status, "%s", requests[i].status);
    (void)snprintf(it->unit.agent, sizeof it->unit.agent, "%s", requests[i].root);
    (void)snprintf(it->unit.goal, sizeof it->unit.goal, "%s", requests[i].goal);
    it->unit.managed = 1;
    it->unit.cancel = requests[i].cancel;
    it->unit.has_request = 1;
    it->unit.created_ms = rf_iso_ms(requests[i].received);
    it->unit.updated = it->unit.created_ms / 1000;
    Lookup *slot = lookup(keys, capacity_keys, it->unit.key);
    if (!slot->key) *slot = (Lookup){it->unit.key, (int)count - 1};
    if (requests[i].run[0]) {
      slot = lookup(runs, capacity_runs, requests[i].run);
      if (!slot->key) *slot = (Lookup){requests[i].run, (int)i};
    }
  }
  for (size_t i = 0; i < ns; ++i) {
    const RFSession *s = &sessions[i];
    char key[RF_OPERATION_SIZE];
    int managed = s->m_kind[0] || s->m_run[0] || s->m_request[0];
    int ix = -1;
    if (s->m_request[0]) (void)snprintf(key, sizeof key, "%s", s->m_request);
    else if (s->m_run[0]) {
      (void)snprintf(key, sizeof key, "%s", s->m_run);
      Lookup *run = lookup(runs, capacity_runs, s->m_run);
      if (run->key) (void)snprintf(key, sizeof key, "%s", requests[run->index].id);
    } else (void)snprintf(key, sizeof key, "%s", s->key);
    if (managed && !s->is_root) {
      PendingChild *pc = &pending[children++];
      pc->session_ix = (int)i;
      pc->depth = s->depth ? s->depth : 1;
      pc->unread = s->unread;
      pc->modified = s->modified;
      (void)snprintf(pc->key, sizeof pc->key, "%s", s->key);
      (void)snprintf(pc->title, sizeof pc->title, "%s", s->title);
      (void)snprintf(pc->status, sizeof pc->status, "%s", s->m_status);
      memcpy(pc->parent, key, strlen(key) + 1);
      continue;
    }
    Lookup *slot = lookup(keys, capacity_keys, key);
    if (slot->key) ix = slot->index;
    if (ix < 0) {
      ix = (int)count++;
      Item *it = &items[ix];
      memset(it, 0, sizeof *it);
      it->session_ix = -1;
      it->request_ix = -1;
      (void)snprintf(it->unit.key, sizeof it->unit.key, "%s", key);
      *slot = (Lookup){it->unit.key, ix};
    }
    Item *it = &items[ix];
    it->unit.managed = it->unit.managed || managed;
    if (it->session_ix < 0 || sessions[it->session_ix].modified < s->modified)
      it->session_ix = (int)i;
    if (it->session_ix == (int)i)
      (void)snprintf(it->unit.session_key, sizeof it->unit.session_key, "%s", s->key);
    if (managed) {
      if (!it->unit.status[0] && s->m_status[0])
        (void)snprintf(it->unit.status, sizeof it->unit.status, "%s", s->m_status);
      if (it->session_ix == (int)i && s->m_agent[0])
        (void)snprintf(it->unit.agent, sizeof it->unit.agent, "%s", s->m_agent);
    }
    it->unit.cancel = it->unit.cancel || s->cancel;
    it->unit.unread = it->unit.unread || s->unread;
  }
  /* Drop children that the query or unread filter removes. */
  size_t kept = 0;
  for (size_t c = 0; c < children; ++c) {
    PendingChild *pc = &pending[c];
    /* Modified order often places a child before its parent. */
    Lookup *slot = lookup(keys, capacity_keys, pc->parent);
    if (!slot->key) continue;
    if (!match_session(&sessions[pc->session_ix], query)) continue;
    if (q->unread && !pc->unread) continue;
    Item *parent = &items[slot->index];
    parent->unit.unread |= pc->unread;
    if (parent->child_count++) pending[parent->last_child].next = c;
    else parent->first_child = c;
    parent->last_child = c;
    ++kept;
  }
  children = kept;

  size_t visible = 0;
  for (size_t i = 0; i < count; ++i) {
    Item *it = &items[i];
    const RFSession *s = it->session_ix >= 0 ? &sessions[it->session_ix] : NULL;
    const RFRequest *r = it->request_ix >= 0 ? &requests[it->request_ix] : NULL;
    if (q->scope == RF_SCOPE_PI && it->unit.managed) continue;
    if (q->scope == RF_SCOPE_MANAGED && !it->unit.managed) continue;
    if (q->unread && !it->unit.unread) continue;
    if (query) {
      int hit = match_session(s, query) || lower_contains(it->unit.goal, query) ||
                lower_contains(r ? r->goal : NULL, query);
      /* Only matching children were linked above. */
      if (!hit && !it->child_count) continue;
    }
    it->unit.has_session = !!s;
    if (s) {
      it->unit.updated = 0;
      update_preview(&it->unit, s);
      snprintf(it->unit.participant, sizeof it->unit.participant, "%s",
               s->m_kind[0] ? s->m_kind : s->j_root[0] ? s->j_root : "Pi");
      if (!r && s->j_status[0]) snprintf(it->unit.status, sizeof it->unit.status, "%s", s->j_status);
      if (!it->unit.created_ms) it->unit.created_ms = rf_iso_ms(s->j_received);
      if (!it->unit.created_ms) it->unit.created_ms = rf_iso_ms(s->d_first);
    }
    if (r && r->goal[0])
      (void)snprintf(it->unit.title, sizeof it->unit.title, "%s", r->goal);
    else if (s)
      (void)snprintf(it->unit.title, sizeof it->unit.title, "%s", s->title);
    if (!it->unit.title[0])
      (void)snprintf(it->unit.title, sizeof it->unit.title, "(untitled)");
    order[visible++] = (Ordered){it, q->sort};
  }
  qsort(order, visible, sizeof *order, compare_order);
  size_t capacity = visible;
  for (size_t u = 0; q->expanded && u < visible; ++u) {
    Item *it = order[u].item;
    if (it->child_count) capacity += 1 + (!strcmp(q->expanded, it->unit.key) ? it->child_count : 0);
  }
  if (visible) {
    model->units = calloc(capacity, sizeof *model->units);
    model->requests = calloc(capacity, sizeof *model->requests);
    if (!model->units || !model->requests) goto nomem;
  }
  if (children) {
    model->children = calloc(children, sizeof *model->children);
    if (!model->children) goto nomem;
  }
  for (size_t u = 0; u < visible; ++u) {
    Item *it = order[u].item;
    size_t parent = model->count++;
    model->units[parent] = it->unit;
    if (it->request_ix >= 0) model->requests[parent] = &requests[it->request_ix];
    if (!it->child_count || !model->children) continue;
    int expanded = q->expanded && !strcmp(q->expanded, it->unit.key);
    if (q->expanded) {
      RFUnit *toggle = &model->units[model->count++];
      toggle->disclosure = 1;
      snprintf(toggle->key, sizeof toggle->key, "%s", it->unit.key);
      snprintf(toggle->title, sizeof toggle->title, "%s subagents (%zu)",
               expanded ? "Hide" : "Show", it->child_count);
    }
    for (size_t n = 0, c = it->first_child; n < it->child_count; ++n, c = pending[c].next) {
      RFUnitChild *row = &model->children[model->children_count++];
      row->unit = (int)parent;
      row->depth = pending[c].depth;
      row->unread = pending[c].unread;
      row->modified = pending[c].modified;
      const RFSession *child_session = &sessions[pending[c].session_ix];
      snprintf(row->participant, sizeof row->participant, "%s", child_session->m_kind);
      snprintf(row->agent, sizeof row->agent, "%s", child_session->m_agent);
      update_preview(&model->units[row->unit], child_session);
      (void)snprintf(row->key, sizeof row->key, "%s", pending[c].key);
      (void)snprintf(row->title, sizeof row->title, "%s", pending[c].title);
      (void)snprintf(row->status, sizeof row->status, "%s", pending[c].status);
      if (expanded) {
        RFUnit *child = &model->units[model->count++];
        child->child = child->managed = child->has_session = 1;
        child->unread = row->unread;
        child->updated = row->modified;
        snprintf(child->session_key, sizeof child->session_key, "%s", row->key);
        snprintf(child->title, sizeof child->title, "%s", row->title);
        snprintf(child->status, sizeof child->status, "%s", row->status);
        snprintf(child->agent, sizeof child->agent, "%s", sessions[pending[c].session_ix].m_agent);
      }
    }
  }
  free(keys); free(runs); free(order); free(pending); free(items);
  return SQLITE_OK;
nomem:
  free(keys); free(runs); free(order); free(pending); free(items);
  rf_session_clear(model);
  return SQLITE_NOMEM;
}

const RFRequest *rf_session_request(const RFSessionModel *model, size_t unit)
{
  return unit < model->count ? model->requests[unit] : NULL;
}

int rf_session_children_at(const RFSessionModel *model, size_t unit, long offset,
                           RFUnitChild *rows, size_t limit, size_t *count)
{
  *count = 0;
  if (!model || unit >= model->count || offset < 0 || limit == 0 ||
      limit > RF_PAGE_MAX) return SQLITE_RANGE;
  long skipped = 0;
  for (size_t i = 0; i < model->children_count; ++i) {
    const RFUnitChild *c = &model->children[i];
    if (c->unit != (int)unit) continue;
    if (skipped < offset) { ++skipped; continue; }
    if ((size_t)*count >= limit) break;
    rows[*count] = *c;
    ++*count;
  }
  return SQLITE_OK;
}

int rf_session_cancellable_status(const char *status, int cancel)
{
  if (!status || !status[0] || cancel) return 0;
  static const char *const active[] = { "queued", "starting", "running",
                                        "waiting", "cancelling", "blocked",
                                        "interrupted" };
  for (size_t i = 0; i < sizeof active / sizeof active[0]; ++i) {
    if (!strcmp(status, active[i]))
      return strcmp(status, "cancelling") != 0;
  }
  return 0;
}

int rf_session_wrapup_status(const char *status)
{
  if (!status || !status[0]) return 0;
  static const char *const wrap[] = { "running", "waiting", "blocked",
                                      "interrupted" };
  for (size_t i = 0; i < sizeof wrap / sizeof wrap[0]; ++i) {
    if (!strcmp(status, wrap[i])) return 1;
  }
  return 0;
}

int rf_session_cancellable(const RFRequest *request)
{
  return request ? rf_session_cancellable_status(request->status, request->cancel) : 0;
}

int rf_session_wrapup(const RFRequest *request)
{
  return request && !request->cancel ? rf_session_wrapup_status(request->status) : 0;
}