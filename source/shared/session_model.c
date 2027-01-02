#include "session_model.h"
#include "session_catalog.h"
#include "floor_operator.h"
#include <stdlib.h>
#include <string.h>

/* Grouping, filtering and ordering mirror the NOC web sessions model:
 * one unit per durable run request, children available in the Agents picker,
 * and scope/search/unread/sort applied over the whole projection per
 * revision, never per frame. */

typedef struct {
  const char *key, *status, *agent, *run, *unread_child;
  const RFCatalogSession *session;
  const RFCatalogRequest *request;
  size_t child_count, first_child, last_child;
  int managed, unread;
} Item;

typedef struct {
  const RFCatalogSession *session;
  size_t next;
} PendingChild;

static void copy_text(char *out, size_t cap, const char *text)
{
  size_t n = strnlen(text, cap - 1);
  memcpy(out, text, n);
  out[n] = 0;
}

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

int rf_session_contains(const char *hay, const char *needle)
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

static void update_preview(RFUnit *u, const RFCatalogSession *s)
{
  u->has_entries |= s->has_entries;
  const char *text = s->answer[0] ? s->answer : s->prompt;
  if (*text && (!u->preview[0] || s->modified > u->updated)) {
    copy_text(u->preview, sizeof u->preview, text);
    for (char *ch = u->preview; *ch; ++ch) if (*ch == '\n' || *ch == '\r') *ch = ' ';
  }
  if (s->modified > u->updated) u->updated = s->modified;
}

static int match_session(const RFCatalogSession *s, const char *q)
{
  if (!s) return 0;
  if (!q || !*q) return 1;
  return rf_session_contains(s->title, q) || rf_session_contains(s->cwd, q) ||
         rf_session_contains(s->prompt, q) || rf_session_contains(s->answer, q) ||
         rf_session_contains(s->goal, q) || rf_session_contains(s->m_kind, q);
}

/* Standalone Pi rows can lack both job and digest. Match NOC's fallback
 * without recording a modification time as a known creation date. */
static int64_t sort_time_ms(int64_t created, const RFCatalogSession *session)
{
  if (created) return created;
  int64_t mod = session ? session->modified : 0;
  return mod > 0 && mod <= INT64_MAX / 1000 ? mod * 1000 : 0;
}

/* Unit identity is the first RF_OPERATION_SIZE - 1 bytes, even for a
 * longer standalone session key. Borrow that prefix instead of copying it.
 * Tables are at most half full; duplicate keys retain the first match. */
static int compare_keys(const char *a, const char *b)
{
  return strncmp(a, b, RF_OPERATION_SIZE - 1);
}

typedef struct { const char *key; int index; } Lookup;
static Lookup *lookup(Lookup *map, size_t capacity, const char *key)
{
  unsigned hash = 5381;
  for (size_t j = 0; j < RF_OPERATION_SIZE - 1 && key[j]; ++j)
    hash = hash * 33u ^ (unsigned char)key[j];
  size_t i = hash % capacity;
  while (map[i].key && compare_keys(map[i].key, key)) if (++i == capacity) i = 0;
  return &map[i];
}

typedef struct {
  Item *item;
  int64_t created, time;
} Ordered;

static int compare_order(const Ordered *a, const Ordered *b, int oldest)
{
  if (a->time != b->time) {
    if (!a->time || !b->time) return a->time ? -1 : 1;
    return (a->time < b->time) == oldest ? -1 : 1;
  }
  int cmp = compare_keys(a->item->key, b->item->key);
  return cmp ? cmp : (a->item > b->item) - (a->item < b->item);
}

static int compare_oldest(const void *a, const void *b) { return compare_order(a, b, 1); }
static int compare_newest(const void *a, const void *b) { return compare_order(a, b, 0); }

void rf_session_clear(RFSessionModel *model)
{
  free(model->units);
  free(model->children);
  *model = (RFSessionModel){0};
}

static int managed_session(const RFCatalogSession *s)
{
  return s->m_kind[0] || s->m_run[0] || s->m_request[0];
}

static const char *group_key(const RFCatalogSession *s, Lookup *runs, size_t capacity,
                             const RFCatalogRequest *requests)
{
  if (*s->m_request) return s->m_request;
  if (*s->m_run) {
    Lookup *run = lookup(runs, capacity, s->m_run);
    return run->key ? requests[run->index].id : s->m_run;
  }
  return s->key;
}

static int active_status(const char *status)
{
  static const char *const active[]={"queued","starting","running","waiting","cancelling"};
  if (!status || !*status) return 0;
  for (size_t i=0;i<sizeof active/sizeof active[0];++i)
    if (!strcmp(status,active[i])) return 1;
  return 0;
}

static const char *item_status(const Item *item)
{
  if (!item->request && item->session && *item->session->j_status) return item->session->j_status;
  return item->status;
}

static int in_scope(const Item *item, RFSessionScope scope)
{
  if (scope==RF_SCOPE_PROGRESS)
    return item->managed && (item->unread || active_status(item_status(item)));
  return scope == RF_SCOPE_PI ? !item->managed : scope != RF_SCOPE_MANAGED || item->managed;
}

static int64_t creation_time(const Item *it)
{
  int64_t created = it->request && *it->request->received ? rf_iso_ms(it->request->received) : 0;
  if (created || !it->session) return created;
  const RFCatalogSession *s = it->session;
  if (*s->j_received) created = rf_iso_ms(s->j_received);
  return created || !*s->d_first ? created : rf_iso_ms(s->d_first);
}

static void write_unit(RFUnit *u, const Ordered *order)
{
  const Item *it = order->item;
  const RFCatalogSession *s = it->session;
  const RFCatalogRequest *r = it->request;
  const char *status = item_status(it), *title = r && *r->goal ? r->goal : s ? s->title : "";
  u->created_ms = order->created;
  u->managed = it->managed;
  u->unread = it->unread;
  u->has_session = !!s;
  u->has_request = !!r;
  if (r && rf_floor_cancel_status(r->status)) {
    u->can_cancel = !r->cancel;
    if (r->cancel) status="cancelling";
  }
  /* A child can identify an unread group for acknowledgement, but only
   * a managed root can be marked unread. */
  const char *read_key=s && s->is_root && managed_session(s) ? s->key : it->unread_child;
  if (it->managed && read_key && strlen(read_key)<sizeof u->read_key)
    strcpy(u->read_key,read_key);
  copy_text(u->key, sizeof u->key, it->key);
  copy_text(u->title, sizeof u->title, *title ? title : "(untitled)");
  if (it->agent) copy_text(u->agent, sizeof u->agent, it->agent);
  if (it->run) copy_text(u->run_id, sizeof u->run_id, it->run);
  if (r || s) copy_text(u->request_id, sizeof u->request_id, r ? r->id : s->m_request);
  if (s) {
    u->deadline = s->deadline;
    update_preview(u, s);
    copy_text(u->session_key, sizeof u->session_key, s->key);
    copy_text(u->participant, sizeof u->participant, *s->m_kind ? s->m_kind : *s->j_root ? s->j_root : "Pi");
  } else u->updated = u->created_ms / 1000;
  if (status) copy_text(u->status, sizeof u->status, status);
}

static void write_child(RFUnitChild *row, int parent, const RFCatalogSession *s)
{
  row->unit = parent;
  row->depth = s->depth ? s->depth : 1;
  copy_text(row->participant, sizeof row->participant, s->m_kind);
  copy_text(row->agent, sizeof row->agent, s->m_agent);
  copy_text(row->status,sizeof row->status,rf_floor_agent_status(s->m_status));
  copy_text(row->key, sizeof row->key, s->key);
  copy_text(row->title, sizeof row->title, s->title);
}

static int build_catalog(const RFCatalogSession *sessions, size_t ns,
                         const RFCatalogRequest *requests, size_t nr,
                         const RFSessionQuery *q, RFSessionModel *model)
{
  rf_session_clear(model);
  if (!ns && !nr) return SQLITE_OK;
  Item *items = calloc(ns + nr, sizeof *items);
  PendingChild *pending = ns ? calloc(ns, sizeof *pending) : NULL;
  Ordered *order = calloc(ns + nr, sizeof *order);
  size_t capacity_keys = 2 * (ns + nr) + 1, capacity_runs = 2 * nr + 1;
  Lookup *keys = calloc(capacity_keys, sizeof *keys);
  Lookup *runs = calloc(capacity_runs, sizeof *runs);
  int rc = SQLITE_NOMEM;
  if (!items || (ns && !pending) || !order || !keys || !runs) goto done;
  const char *query = q->search && *q->search ? q->search : NULL;

  size_t count = 0, children = 0;
  for (size_t i = 0; i < nr; ++i) {
    const RFCatalogRequest *r = &requests[i];
    if (!request_id_ok(r->id)) continue;
    Item *it = &items[count];
    it->key = r->id;
    it->request = r;
    it->managed = 1;
    it->status = r->status;
    it->agent = r->root;
    it->run = r->run;
    Lookup *slot = lookup(keys, capacity_keys, it->key);
    if (!slot->key) *slot = (Lookup){it->key, (int)count};
    ++count;
    if (*r->run) {
      slot = lookup(runs, capacity_runs, r->run);
      if (!slot->key) *slot = (Lookup){r->run, (int)i};
    }
  }
  /* Classify groups before applying scope: an unmarked root can collide
   * with a request or managed root, and a child can attach to a Pi unit. */
  for (size_t i = 0; i < ns; ++i) {
    const RFCatalogSession *s = &sessions[i];
    int managed = managed_session(s);
    if (managed && !s->is_root) {
      pending[children++].session = s;
      continue;
    }
    const char *key = group_key(s, runs, capacity_runs, requests);
    Lookup *slot = lookup(keys, capacity_keys, key);
    if (!slot->key) {
      items[count].key = key;
      *slot = (Lookup){key, (int)count};
      ++count;
    }
    Item *it = &items[slot->index];
    it->managed |= managed;
    if (!it->session || it->session->modified < s->modified) {
      it->session = s;
      if (*s->m_run) it->run = s->m_run;
      if (managed && *s->m_agent) it->agent = s->m_agent;
    }
    if (managed && (!it->status || !*it->status) && *s->m_status) it->status = s->m_status;
    it->unread = it->unread || s->unread;
  }
  for (size_t c = 0; c < children; ++c) {
    const RFCatalogSession *s = pending[c].session;
    const char *key = group_key(s, runs, capacity_runs, requests);
    Lookup *slot = lookup(keys, capacity_keys, key);
    if (!slot->key) continue;
    Item *parent = &items[slot->index];
    /* Decide In Progress membership only after every child has contributed.
     * A search may match the root while a different participant is unread. */
    parent->unread |= s->unread;
    if (s->unread) parent->unread_child=s->key;
    if ((q->unread && !s->unread) || !match_session(s,query)) continue;
    if (parent->child_count++) pending[parent->last_child].next = c;
    else parent->first_child = c;
    parent->last_child = c;
  }

  size_t visible = 0, kept_children = 0;
  int sorted = 1, oldest = q->sort == RF_SORT_OLDEST;
  for (size_t i = 0; i < count; ++i) {
    Item *it = &items[i];
    if (q->scope==RF_SCOPE_MENU) {
      model->badges[RF_SCOPE_PROGRESS]+=in_scope(it,RF_SCOPE_PROGRESS);
      model->badges[it->managed ? RF_SCOPE_MANAGED : RF_SCOPE_PI]+=!!it->unread;
      continue;
    }
    if (!in_scope(it, q->scope) || (q->unread && !it->unread)) continue;
    if (query && !it->child_count && !match_session(it->session, query) &&
        !rf_session_contains(it->request ? it->request->goal : NULL, query)) continue;
    int64_t created = creation_time(it);
    order[visible] = (Ordered){it, created, sort_time_ms(created, it->session)};
    if (sorted && visible && compare_order(&order[visible-1], &order[visible], oldest) > 0) sorted = 0;
    ++visible;
    kept_children += it->child_count;
  }
  if (!sorted) qsort(order, visible, sizeof *order, oldest ? compare_oldest : compare_newest);
  if (visible && !(model->units = calloc(visible, sizeof *model->units))) goto done;
  if (kept_children && !(model->children = calloc(kept_children, sizeof *model->children))) goto done;
  for (size_t u = 0; u < visible; ++u) {
    const Item *it = order[u].item;
    write_unit(&model->units[u], &order[u]);
    for (size_t n = 0, c = it->first_child; n < it->child_count; ++n, c = pending[c].next) {
      const RFCatalogSession *child = pending[c].session;
      write_child(&model->children[model->children_count++], (int)u, child);
      update_preview(&model->units[u], child);
    }
  }
  model->count = visible;
  rc = SQLITE_OK;
done:
  free(keys); free(runs); free(order); free(pending); free(items);
  if (rc != SQLITE_OK) rf_session_clear(model);
  return rc;
}

int rf_session_refresh(RFStore *store, const RFSessionQuery *query, RFSessionModel *model)
{
  if (!query || !model) return SQLITE_TOOBIG;
  RFSessionCatalog catalog;
  /* Pi still needs request IDs and the run map to resolve key collisions,
   * but can never emit the payload of a request-backed (managed) group. */
  int rc = rf_store_session_catalog(store, query->search && *query->search,
                                    query->scope != RF_SCOPE_PI, &catalog);
  if (rc == SQLITE_OK) {
    rc = build_catalog(catalog.sessions, catalog.ns, catalog.requests, catalog.nr, query, model);
    rf_store_session_catalog_clear(&catalog);
  }
  return rc;
}

/* Full C rows use the same builder, without copying their text. Validate the
 * fixed arrays before borrowing them, including for callers outside SQLite. */
#define VIEW(field) do { \
  if (!memchr(s->field, 0, sizeof s->field)) return SQLITE_CORRUPT; \
  out->field = s->field; \
} while (0)

static int session_view(const RFSession *s, RFCatalogSession *out, int searching)
{
  VIEW(key); VIEW(title); VIEW(prompt); VIEW(answer);
  VIEW(m_status); VIEW(m_kind); VIEW(m_agent); VIEW(m_run); VIEW(m_request);
  VIEW(j_status); VIEW(j_root); VIEW(j_received); VIEW(d_first);
  out->cwd = out->goal = "";
  if (searching) { VIEW(cwd); VIEW(goal); }
  out->modified = s->modified;
  out->unread = s->unread;
  out->is_root = s->is_root;
  out->depth = s->depth;
  out->has_entries = s->has_entries;
  out->deadline = 0;
  return SQLITE_OK;
}

static int request_view(const RFRequest *s, RFCatalogRequest *out)
{
  VIEW(id); VIEW(status); VIEW(received); VIEW(run); VIEW(goal); VIEW(root);
  out->cancel = s->cancel;
  return SQLITE_OK;
}
#undef VIEW

// @relation(RF-SW-HELM-009, scope=line, role=Implementation)
int rf_session_build(const RFSession *sessions, size_t ns,
                     const RFRequest *requests, size_t nr,
                     const RFSessionQuery *q, RFSessionModel *model)
{
  if (!model || !q || !rf_catalog_size_ok(ns, nr)) return SQLITE_TOOBIG;
  if ((ns && !sessions) || (nr && !requests)) return SQLITE_MISUSE;
  RFCatalogSession *ss = ns ? malloc(ns * sizeof *ss) : NULL;
  RFCatalogRequest *rr = nr ? malloc(nr * sizeof *rr) : NULL;
  int rc = (ns && !ss) || (nr && !rr) ? SQLITE_NOMEM : SQLITE_OK;
  for (size_t i = 0; rc == SQLITE_OK && i < ns; ++i)
    rc = session_view(&sessions[i], &ss[i], q->search && *q->search);
  for (size_t i = 0; rc == SQLITE_OK && i < nr; ++i)
    rc = request_view(&requests[i], &rr[i]);
  if (rc == SQLITE_OK) rc = build_catalog(ss, ns, rr, nr, q, model);
  else if (rc == SQLITE_NOMEM) rf_session_clear(model);
  free(ss);
  free(rr);
  return rc;
}

static int rf_session_wrapup_status(const char *status)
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
  return request && !request->cancel &&
    (!strcmp(request->status,"queued") || !strcmp(request->status,"starting") ||
     rf_session_wrapup_status(request->status));
}

int rf_session_wrapup(const RFRequest *request)
{
  return request && !request->cancel ? rf_session_wrapup_status(request->status) : 0;
}