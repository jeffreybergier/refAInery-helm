#include "session_model.h"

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
  char cwd[RF_TITLE_SIZE];
  char prompt[RF_TITLE_SIZE];
  char answer[RF_TITLE_SIZE];
} Item;

typedef struct {
  int item_ix;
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

static int64_t iso_seconds(const char *s)
{
  int y, mo, d, hh, mm, ss;
  if (!s || sscanf(s, "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &hh, &mm, &ss) != 6)
    return 0;
  int yy = y - (mo <= 2);
  int64_t era = (yy >= 0 ? yy : yy - 399) / 400;
  int yoe = yy - (int)(era * 400);
  int doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  int64_t days = era * 146097 + doe - 719468;
  return days * 86400 + hh * 3600 + mm * 60 + ss;
}

static int64_t submitted_of(const RFRequest *r, const RFSession *s)
{
  int64_t v = r ? iso_seconds(r->received) : 0;
  if (!v && s) v = iso_seconds(s->j_received);
  if (!v && s) v = iso_seconds(s->d_first);
  return v;
}

static int match_session(const RFSession *s, const char *q)
{
  if (!s) return 0;
  if (!q || !*q) return 1;
  return lower_contains(s->title, q) || lower_contains(s->cwd, q) ||
         lower_contains(s->prompt, q) || lower_contains(s->answer, q) ||
         lower_contains(s->goal, q) || lower_contains(s->m_kind, q);
}

static int compare_items(const Item *a, const Item *b, RFSessionSort sort)
{
  int c;
  if (sort == RF_SORT_UPDATED)
    c = b->unit.updated < a->unit.updated ? -1 : b->unit.updated > a->unit.updated ? 1 : 0;
  else if (sort == RF_SORT_UPDATED_ASC)
    c = a->unit.updated < b->unit.updated ? -1 : a->unit.updated > b->unit.updated ? 1 : 0;
  else
    c = b->unit.submitted < a->unit.submitted ? -1 : b->unit.submitted > a->unit.submitted ? 1 : 0;
  if (c) return c;
  return strcmp(a->unit.key, b->unit.key);
}

// @relation(RF-SW-HELM-009, scope=line, role=Implementation)
int rf_session_build(const RFSession *sessions, size_t ns,
                     const RFRequest *requests, size_t nr,
                     const RFSessionQuery *q, RFSessionModel *model)
{
  static Item items[RF_MODEL_UNITS];
  static PendingChild pending[RF_MODEL_CHILDREN];
  if (ns > RF_MODEL_CHILDREN || nr > RF_MODEL_UNITS || !model || !q)
    return SQLITE_TOOBIG;
  memset(model, 0, sizeof *model);
  memset(pending, 0, sizeof pending);
  const char *query = q->search && *q->search ? q->search : NULL;

  size_t count = 0, children = 0;
  for (size_t i = 0; i < nr; ++i) {
    if (!request_id_ok(requests[i].id)) continue;
    if (count >= RF_MODEL_UNITS) return SQLITE_TOOBIG;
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
    it->unit.submitted = iso_seconds(requests[i].received);
    it->unit.updated = it->unit.submitted;
  }
  for (size_t i = 0; i < ns; ++i) {
    const RFSession *s = &sessions[i];
    char key[RF_OPERATION_SIZE];
    int managed = s->m_kind[0] || s->m_run[0] || s->m_request[0];
    int ix = -1;
    if (s->m_request[0]) (void)snprintf(key, sizeof key, "%s", s->m_request);
    else if (s->m_run[0]) {
      (void)snprintf(key, sizeof key, "%s", s->m_run);
      for (size_t r = 0; r < nr; ++r) {
        if (requests[r].id[0] && request_id_ok(requests[r].id) &&
            requests[r].run[0] && !strcmp(requests[r].run, s->m_run)) {
          (void)snprintf(key, sizeof key, "%s", requests[r].id);
          break;
        }
      }
    } else (void)snprintf(key, sizeof key, "%s", s->key);
    if (managed && !s->is_root) {
      if (children >= RF_MODEL_CHILDREN) return SQLITE_TOOBIG;
      PendingChild *pc = &pending[children++];
      pc->session_ix = (int)i;
      pc->depth = s->depth ? s->depth : 1;
      pc->unread = s->unread;
      pc->modified = s->modified;
      (void)snprintf(pc->key, sizeof pc->key, "%s", s->key);
      (void)snprintf(pc->title, sizeof pc->title, "%s", s->title);
      (void)snprintf(pc->status, sizeof pc->status, "%s", s->m_status);
      for (size_t u = 0; u < count; ++u) {
        if (!strcmp(items[u].unit.key, key)) { ix = (int)u; break; }
      }
      pc->item_ix = ix;
      continue;
    }
    for (size_t u = 0; u < count; ++u) {
      if (!strcmp(items[u].unit.key, key)) { ix = (int)u; break; }
    }
    if (ix < 0) {
      if (count >= RF_MODEL_UNITS) return SQLITE_TOOBIG;
      ix = (int)count++;
      Item *it = &items[ix];
      memset(it, 0, sizeof *it);
      it->session_ix = -1;
      it->request_ix = -1;
      (void)snprintf(it->unit.key, sizeof it->unit.key, "%s", key);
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
      if (!it->unit.agent[0] && s->m_kind[0])
        (void)snprintf(it->unit.agent, sizeof it->unit.agent, "%s", s->m_kind);
    }
    (void)snprintf(it->cwd, sizeof it->cwd, "%s", s->cwd);
    (void)snprintf(it->prompt, sizeof it->prompt, "%s", s->prompt);
    (void)snprintf(it->answer, sizeof it->answer, "%s", s->answer);
    it->unit.cancel = it->unit.cancel || s->cancel;
    it->unit.unread = it->unit.unread || s->unread;
  }
  /* Drop children that the query or unread filter removes. */
  size_t kept = 0;
  for (size_t c = 0; c < children; ++c) {
    PendingChild *pc = &pending[c];
    if (pc->item_ix < 0) continue;
    if (!match_session(&sessions[pc->session_ix], query)) continue;
    if (q->unread && !pc->unread) continue;
    pending[kept++] = *pc;
  }
  children = kept;

  size_t order[RF_MODEL_UNITS];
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
      if (!hit) {
        for (size_t c = 0; c < children; ++c) {
          if (pending[c].item_ix == (int)i &&
              match_session(&sessions[pending[c].session_ix], query)) { hit = 1; break; }
        }
      }
      if (!hit) continue;
    }
    it->unit.has_session = !!s;
    if (s) {
      it->unit.updated = s->modified;
      it->unit.submitted = submitted_of(r, s);
    }
    if (r && r->goal[0])
      (void)snprintf(it->unit.title, sizeof it->unit.title, "%s", r->goal);
    else if (s)
      (void)snprintf(it->unit.title, sizeof it->unit.title, "%s", s->title);
    if (!it->unit.title[0])
      (void)snprintf(it->unit.title, sizeof it->unit.title, "(untitled)");
    order[visible++] = i;
  }
  for (size_t i = 1; i < visible; ++i) {
    size_t j = i, v = order[i];
    while (j && compare_items(&items[order[j - 1]], &items[v], q->sort) > 0) --j;
    for (size_t k = i; k > j; --k) order[k] = order[k - 1];
    order[j] = v;
  }
  for (size_t u = 0; u < visible; ++u) {
    model->units[u] = items[order[u]].unit;
    model->requests[u] = items[order[u]].request_ix >= 0
                           ? &requests[items[order[u]].request_ix] : NULL;
  }
  /* Children in final unit order, key order within a unit. */
  for (size_t u = 0; u < visible; ++u) {
    int ix = (int)order[u];
    for (size_t c = 0; c < children; ++c) {
      if (pending[c].item_ix != ix) continue;
      if (model->children_count >= RF_MODEL_CHILDREN) return SQLITE_TOOBIG;
      RFUnitChild *row = &model->children[model->children_count++];
      row->unit = (int)u;
      row->depth = pending[c].depth;
      row->unread = pending[c].unread;
      row->modified = pending[c].modified;
      (void)snprintf(row->key, sizeof row->key, "%s", pending[c].key);
      (void)snprintf(row->title, sizeof row->title, "%s", pending[c].title);
      (void)snprintf(row->status, sizeof row->status, "%s", pending[c].status);
    }
  }
  model->count = visible;
  return SQLITE_OK;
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