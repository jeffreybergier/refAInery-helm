#include "session_model.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static void set_session(RFSession *s, const char *key, const char *title,
                        int64_t modified, const char *run, int root,
                        const char *kind, const char *status, int unread,
                        const char *cwd, const char *prompt)
{
  memset(s, 0, sizeof *s);
  (void)snprintf(s->key, sizeof s->key, "%s", key);
  (void)snprintf(s->title, sizeof s->title, "%s", title);
  s->modified = modified;
  (void)snprintf(s->m_run, sizeof s->m_run, "%s", run ? run : "");
  (void)snprintf(s->m_kind, sizeof s->m_kind, "%s", kind ? kind : "");
  (void)snprintf(s->m_status, sizeof s->m_status, "%s", status ? status : "");
  s->is_root = root;
  s->unread = unread;
  (void)snprintf(s->cwd, sizeof s->cwd, "%s", cwd ? cwd : "");
  (void)snprintf(s->prompt, sizeof s->prompt, "%s", prompt ? prompt : "");
}

static void set_request(RFRequest *r, const char *id, const char *status,
                        const char *received, const char *goal, int cancel)
{
  memset(r, 0, sizeof *r);
  (void)snprintf(r->id, sizeof r->id, "%s", id);
  (void)snprintf(r->status, sizeof r->status, "%s", status);
  (void)snprintf(r->received, sizeof r->received, "%s", received);
  (void)snprintf(r->goal, sizeof r->goal, "%s", goal);
  (void)snprintf(r->root, sizeof r->root, "agent-001");
  r->cancel = cancel;
}

static RFSession sessions[8];
static RFRequest requests[4];

static RFSessionQuery base_query(void)
{
  RFSessionQuery q = { .scope = RF_SCOPE_MANAGED, .sort = RF_SORT_NEWEST };
  return q;
}

int main(void)
{
  set_session(&sessions[0], "k1", "Kiln rebuild", 100, "request-a", 1,
              "managed", "running", 1, "/var/kiln", NULL);
  set_session(&sessions[1], "k2", "Child check", 90, "request-a", 0,
              "managed", "queued", 0, NULL, NULL);
  set_session(&sessions[2], "k3", "Other work", 95, "request-a", 0,
              "managed", "queued", 1, NULL, NULL);
  set_session(&sessions[3], "k4", "Ad-hoc prompt", 80, NULL, 1, NULL, NULL,
              0, NULL, "hello");
  set_request(&requests[0], "request-a", "running",
              "2026-12-20T00:00:00Z", "Rebuild the kiln", 0);

  RFSessionModel model = {0};
  RFSessionQuery q = base_query();
  assert(rf_session_build(sessions, 4, requests, 1, &q, &model) == SQLITE_OK);
  assert(model.count == 1);
  assert(!strcmp(model.units[0].key, "request-a"));
  assert(!strcmp(model.units[0].title, "Rebuild the kiln"));
  assert(!strcmp(model.units[0].status, "running"));
  assert(model.units[0].managed && model.units[0].unread);
  assert(model.units[0].has_session && model.units[0].has_request);

  /* The Agents picker reads contiguous children, never extra inbox rows. */
  assert(model.children_count == 2);
  assert(model.children[0].unit == 0 && model.children[1].unit == 0);
  assert(!strcmp(model.children[0].key, "k2") && !strcmp(model.children[1].key, "k3"));
  assert(!strcmp(model.children[1].title, sessions[2].title));
  /* The caller may release both input arrays immediately after building. */
  char first = sessions[2].title[0];
  sessions[2].title[0] = requests[0].goal[0] = '\0';
  assert(model.children[1].title[0] == first && !strcmp(model.units[0].title, "Rebuild the kiln"));
  sessions[2].title[0] = first;
  requests[0].goal[0] = 'R';

  RFSession reversed[] = { sessions[2], sessions[0] };
  reversed[1].unread = 0;
  q.unread = 1;
  assert(rf_session_build(reversed, 2, NULL, 0, &q, &model) == SQLITE_OK);
  assert(model.count == 1 && model.children_count == 1);
  q.unread = 0;
  assert(rf_session_build(reversed, 2, NULL, 0, &q, &model) == SQLITE_OK);
  assert(model.count == 1 && model.children_count == 1 && !strcmp(model.children[0].key, "k3"));
  /* Scope pi drops managed units and shows the ad-hoc session. */
  q.scope = RF_SCOPE_PI;
  assert(rf_session_build(sessions, 4, requests, 1, &q, &model) == SQLITE_OK);
  assert(model.count == 1 && !strcmp(model.units[0].key, "k4"));
  assert(!strcmp(model.units[0].title, "Ad-hoc prompt"));

  /* Search matches child titles and the goal. */
  q = base_query();
  q.search = "other";
  assert(rf_session_build(sessions, 4, requests, 1, &q, &model) == SQLITE_OK);
  assert(model.count == 1);
  q.search = "kiln";
  assert(rf_session_build(sessions, 4, requests, 1, &q, &model) == SQLITE_OK);
  assert(model.count == 1);
  q.search = "zzz";
  assert(rf_session_build(sessions, 4, requests, 1, &q, &model) == SQLITE_OK);
  assert(model.count == 0);

  /* Unread filter keeps only the unit with unread sessions. */
  set_session(&sessions[4], "k5", "Settled run", 110, "request-b", 1,
              "managed", "settled", 0, NULL, NULL);
  set_request(&requests[1], "request-b", "settled",
              "2026-12-21T00:00:00Z", "Settled job", 0);
  q = base_query();
  q.unread = 1;
  assert(rf_session_build(sessions, 5, requests, 2, &q, &model) == SQLITE_OK);
  assert(model.count == 1 && !strcmp(model.units[0].key, "request-a"));
  assert(!strcmp(model.units[0].session_key, "k1"));

  /* Later edits must not move an older goal ahead of a newer one. */
  sessions[0].modified = 999;
  q = base_query();
  assert(rf_session_build(sessions, 5, requests, 2, &q, &model) == SQLITE_OK);
  assert(model.count == 2 && !strcmp(model.units[0].key, "request-b"));
  q.sort = RF_SORT_OLDEST;
  assert(rf_session_build(sessions, 5, requests, 2, &q, &model) == SQLITE_OK);
  assert(!strcmp(model.units[0].key, "request-a"));

  /* First activity orders Pi sessions, even within a second. Sessions with
   * neither first activity nor modification time stay last. */
  RFSession pi[3] = {sessions[3], sessions[3], sessions[3]};
  pi[0].modified = 0;
  strcpy(pi[0].key, "a");
  strcpy(pi[1].key, "b");
  strcpy(pi[2].key, "c");
  strcpy(pi[1].d_first, "2026-12-20T00:00:00.900Z");
  strcpy(pi[2].d_first, "2026-12-20T00:00:00.100Z");
  q.scope = RF_SCOPE_PI;
  assert(rf_session_build(pi, 3, NULL, 0, &q, &model) == SQLITE_OK);
  assert(model.count == 3 && !strcmp(model.units[0].key, "c") && !strcmp(model.units[2].key, "a"));
  q = base_query();
  q.scope = RF_SCOPE_PI;
  assert(rf_session_build(pi, 3, NULL, 0, &q, &model) == SQLITE_OK);
  assert(model.count == 3 && !strcmp(model.units[0].key, "b") && !strcmp(model.units[2].key, "a"));

  /* Standalone Pi projections often have only modified seconds. Neither
   * direction should degrade to key order when all digests are absent. */
  pi[1].d_first[0] = pi[2].d_first[0] = 0;
  pi[0].modified = 200;
  pi[1].modified = 300;
  pi[2].modified = 100;
  assert(rf_session_build(pi, 3, NULL, 0, &q, &model) == SQLITE_OK);
  assert(model.count == 3 && !strcmp(model.units[0].key, "b") && !strcmp(model.units[2].key, "c"));
  q.sort = RF_SORT_OLDEST;
  assert(rf_session_build(pi, 3, NULL, 0, &q, &model) == SQLITE_OK);
  assert(model.count == 3 && !strcmp(model.units[0].key, "c") && !strcmp(model.units[2].key, "b"));

  /* Action gates. */
  assert(rf_session_cancellable(&requests[0]));
  requests[0].cancel = 1;
  assert(!rf_session_cancellable(&requests[0]) && !rf_session_wrapup(&requests[0]));
  requests[0].cancel = 0;
  (void)snprintf(requests[0].status, sizeof requests[0].status, "cancelling");
  assert(!rf_session_cancellable(&requests[0]) && !rf_session_wrapup(&requests[0]));
  (void)snprintf(requests[0].status, sizeof requests[0].status, "running");
  assert(rf_session_wrapup(&requests[0]) && rf_session_cancellable(&requests[0]));

  /* Sort stress: a full page must sort completely and lose no unit. */
  {
    static RFSession many[320];
    RFSessionModel big = {0};
    char key[64], title[32];
    for (int i = 0; i < 320; ++i) {
      (void)snprintf(key, sizeof key, "k%02d", i);
      (void)snprintf(title, sizeof title, "t%02d", i);
      set_session(&many[i], key, title, 5000 - i, "", 1, "", "", 0, "", "");
      snprintf(many[i].d_first, sizeof many[i].d_first, "2026-12-20T00:00:00.%03dZ", i);
    }
    RFSessionQuery q2 = { .scope = RF_SCOPE_PI, .sort = RF_SORT_NEWEST };
    assert(rf_session_build(many, 320, requests, 0, &q2, &big) == SQLITE_OK);
    assert(big.count == 320);
    for (int i = 1; i < 320; ++i) {
      assert(big.units[i].created_ms < big.units[i - 1].created_ms);
      for (int j = 0; j < i; ++j)
        assert(strcmp(big.units[i].key, big.units[j].key));
    }
    rf_session_clear(&big);
  }

  /* Exercise the same SQLite snapshot and reverse sort used on refresh. */
  RFStore db;
  assert(rf_store_open(&db, ":memory:") == SQLITE_OK && rf_store_begin(&db) == SQLITE_OK);
  for (int i = 0; i < 6000; ++i) {
    RFSession s;
    char key[32];
    snprintf(key, sizeof key, "session-%05d", i);
    set_session(&s, key, "large", 6000 - i, "", 1, "", "", 0, "", "");
    snprintf(s.d_first, sizeof s.d_first, "2026-12-20T00:00:%02d.%03dZ", i / 1000, i % 1000);
    assert(rf_store_session(&db, &s) == SQLITE_OK);
  }
  assert(rf_store_commit(&db) == SQLITE_OK);
  clock_t start = clock();
  RFSessionQuery all = {.scope = RF_SCOPE_PI, .sort = RF_SORT_OLDEST};
  assert(rf_session_refresh(&db, &all, &model) == SQLITE_OK && model.count == 6000);
  printf("6000-session refresh: %.1f ms CPU\n", (clock() - start) * 1000.0 / CLOCKS_PER_SEC);
  for (size_t i = 0; i < model.count; ++i)
    assert(model.units[i].created_ms == model.units[0].created_ms + (int64_t)i);
  rf_store_close(&db);
  rf_session_clear(&model);
  puts("session-model: grouping, scope, search, unread, sort and gates passed");
  return 0;
}