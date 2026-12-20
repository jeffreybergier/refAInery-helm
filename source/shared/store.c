#include "store.h"

#include <string.h>

#define BIND_TEXT(stmt, index, text) \
  sqlite3_bind_text((stmt), (index), (text), -1, SQLITE_STATIC)

#define THREAD_COLUMNS "SELECT time,id,title FROM threads WHERE module=?1"
#define ENTRY_COLUMNS \
  "SELECT time,id,author,body FROM entries WHERE module=?1 AND thread=?2"

static const char *const schema =
  "BEGIN;"
  "CREATE TABLE IF NOT EXISTS threads("
  "module INTEGER NOT NULL,id TEXT NOT NULL,time INTEGER NOT NULL,"
  "title TEXT NOT NULL,PRIMARY KEY(module,id));"
  "CREATE INDEX IF NOT EXISTS threads_page ON threads(module,time DESC,id DESC);"
  "CREATE TABLE IF NOT EXISTS entries("
  "module INTEGER NOT NULL,thread TEXT NOT NULL,id TEXT NOT NULL,"
  "time INTEGER NOT NULL,author TEXT NOT NULL,body TEXT NOT NULL,"
  "PRIMARY KEY(module,thread,id));"
  "CREATE INDEX IF NOT EXISTS entries_page "
  "ON entries(module,thread,time DESC,id DESC);"
  "CREATE TABLE IF NOT EXISTS cursors("
  "module INTEGER PRIMARY KEY,cursor TEXT NOT NULL);"
  "CREATE TABLE IF NOT EXISTS outbox("
  "operation TEXT PRIMARY KEY,module INTEGER NOT NULL,thread TEXT NOT NULL,"
  "body TEXT NOT NULL,created INTEGER NOT NULL,state INTEGER NOT NULL);"
  "CREATE INDEX IF NOT EXISTS outbox_page "
  "ON outbox(module,thread,created DESC,operation DESC);"
  "COMMIT;";

static int exec(RFStore *store, const char *sql)
{
  return sqlite3_exec(store->db, sql, NULL, NULL, NULL);
}

int rf_store_open(RFStore *store, const char *path)
{
  store->db = NULL;
  int rc = sqlite3_open_v2(path, &store->db,
                           SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE |
                           SQLITE_OPEN_NOMUTEX, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_busy_timeout(store->db, 500);
  if (rc == SQLITE_OK) rc = exec(store, "PRAGMA journal_mode=WAL;");
  if (rc == SQLITE_OK) rc = exec(store, schema);
  if (rc != SQLITE_OK) rf_store_close(store);
  return rc;
}

void rf_store_close(RFStore *store)
{
  if (store->db) (void)sqlite3_close(store->db);
  store->db = NULL;
}

int rf_store_begin(RFStore *store) { return exec(store, "BEGIN IMMEDIATE"); }
int rf_store_commit(RFStore *store) { return exec(store, "COMMIT"); }
int rf_store_rollback(RFStore *store) { return exec(store, "ROLLBACK"); }

static int finish(sqlite3_stmt *stmt, int rc)
{
  int final = sqlite3_finalize(stmt);
  return rc == SQLITE_OK || rc == SQLITE_DONE ? final : rc;
}

static int write_and_finish(sqlite3_stmt *stmt, int rc)
{
  if (rc == SQLITE_OK) rc = sqlite3_step(stmt);
  return finish(stmt, rc);
}

static int valid(const char *text, size_t cap)
{
  if (!text) return 0;
  for (size_t i = 0; i < cap; ++i) {
    if (!text[i]) return 1;
  }
  return 0;
}

int rf_store_thread(RFStore *store, RFModule module, const char *id,
                    int64_t time, const char *title)
{
  if (!valid(id, RF_ID_SIZE) || !*id || !valid(title, RF_TITLE_SIZE))
    return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "INSERT INTO threads VALUES(?1,?2,?3,?4) "
    "ON CONFLICT(module,id) DO UPDATE SET time=excluded.time,"
    "title=excluded.title WHERE time!=excluded.time OR title!=excluded.title", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, id);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(stmt, 3, time);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 4, title);
  return write_and_finish(stmt, rc);
}

int rf_store_entry(RFStore *store, RFModule module, const char *thread,
                   const char *id, int64_t time, const char *author,
                   const char *text)
{
  if (!valid(thread, RF_ID_SIZE) || !*thread || !valid(id, RF_ID_SIZE) ||
      !*id || !valid(author, RF_TITLE_SIZE) || !valid(text, RF_TEXT_SIZE))
    return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "INSERT INTO entries VALUES(?1,?2,?3,?4,?5,?6) "
    "ON CONFLICT(module,thread,id) DO UPDATE SET time=excluded.time,"
    "author=excluded.author,body=excluded.body WHERE time!=excluded.time "
    "OR author!=excluded.author OR body!=excluded.body", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 3, id);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(stmt, 4, time);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 5, author);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 6, text);
  return write_and_finish(stmt, rc);
}

static int copy_column(sqlite3_stmt *stmt, int column, char *out, size_t cap)
{
  const unsigned char *src = sqlite3_column_text(stmt, column);
  int n = sqlite3_column_bytes(stmt, column);
  if (!src || n < 0 || (size_t)n >= cap || memchr(src, '\0', (size_t)n))
    return SQLITE_CORRUPT;
  memcpy(out, src, (size_t)n + 1);
  return SQLITE_OK;
}

static int key(sqlite3_stmt *stmt, RFKey *out, char *id)
{
  out->time = sqlite3_column_int64(stmt, 0);
  int rc = copy_column(stmt, 1, out->id, sizeof out->id);
  if (rc == SQLITE_OK) memcpy(id, out->id, strlen(out->id) + 1);
  return rc;
}

static int window(RFStore *store, const char *sql, RFModule module,
                  const char *thread, long offset, size_t limit,
                  sqlite3_stmt **stmt)
{
  if (limit == 0 || limit > RF_PAGE_MAX || offset < 0) return SQLITE_RANGE;
  int rc = sqlite3_prepare_v2(store->db, sql, -1, stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(*stmt, 1, module);
  if (rc == SQLITE_OK && thread) rc = BIND_TEXT(*stmt, 2, thread);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(*stmt, 3, offset);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(*stmt, 4, (int)limit);
  return rc;
}

static int count_rows(RFStore *store, const char *sql, RFModule module,
                      const char *thread, long *count)
{
  *count = 0;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db, sql, -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK && thread) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = sqlite3_step(stmt);
  if (rc == SQLITE_ROW) *count = (long)sqlite3_column_int64(stmt, 0);
  return finish(stmt, rc == SQLITE_ROW ? SQLITE_OK : rc);
}

int rf_store_thread_count(RFStore *store, RFModule module, long *count)
{
  return count_rows(store, "SELECT COUNT(*) FROM threads WHERE module=?1",
                    module, NULL, count);
}

int rf_store_entry_count(RFStore *store, RFModule module, const char *thread,
                         long *count)
{
  return count_rows(store, "SELECT COUNT(*) FROM entries WHERE module=?1 AND thread=?2",
                    module, thread, count);
}

int rf_store_threads_at(RFStore *store, RFModule module, long offset,
                        RFThread *rows, size_t limit, size_t *count)
{
  sqlite3_stmt *stmt = NULL;
  *count = 0;
  int rc = window(store, THREAD_COLUMNS " ORDER BY time DESC,id DESC"
                  " LIMIT ?4 OFFSET ?3", module, NULL, offset, limit, &stmt);
  while (rc == SQLITE_OK && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    RFThread *row = &rows[*count];
    rc = key(stmt, &row->key, row->id);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 2, row->title, sizeof row->title);
    if (rc == SQLITE_OK) ++*count;
  }
  return finish(stmt, rc);
}

int rf_store_entries_at(RFStore *store, RFModule module, const char *thread,
                        long offset, RFEntry *rows, size_t limit, size_t *count)
{
  sqlite3_stmt *stmt = NULL;
  *count = 0;
  int rc = window(store, ENTRY_COLUMNS " ORDER BY time DESC,id DESC"
                  " LIMIT ?4 OFFSET ?3", module, thread, offset, limit, &stmt);
  while (rc == SQLITE_OK && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    RFEntry *row = &rows[*count];
    rc = key(stmt, &row->key, row->id);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 2, row->author, sizeof row->author);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 3, row->text, sizeof row->text);
    if (rc == SQLITE_OK) ++*count;
  }
  return finish(stmt, rc);
}

int rf_store_cursor_get(RFStore *store, RFModule module, char *out)
{
  sqlite3_stmt *stmt = NULL;
  out[0] = '\0';
  int rc = sqlite3_prepare_v2(store->db,
    "SELECT cursor FROM cursors WHERE module=?1", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = sqlite3_step(stmt);
  if (rc == SQLITE_ROW) rc = copy_column(stmt, 0, out, RF_CURSOR_SIZE);
  return finish(stmt, rc);
}

int rf_store_cursor_set(RFStore *store, RFModule module, const char *cursor)
{
  if (!valid(cursor, RF_CURSOR_SIZE)) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "INSERT INTO cursors VALUES(?1,?2) "
    "ON CONFLICT(module) DO UPDATE SET cursor=excluded.cursor", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, cursor);
  return write_and_finish(stmt, rc);
}

int rf_store_send(RFStore *store, const RFSend *send)
{
  if (!valid(send->operation, sizeof send->operation) || !send->operation[0] ||
      !valid(send->thread, sizeof send->thread) || (!send->thread[0] && send->module != RF_FLOOR) ||
      !valid(send->text, sizeof send->text) || !send->text[0]) return SQLITE_RANGE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "INSERT INTO outbox VALUES(?1,?2,?3,?4,?5,?6) "
    "ON CONFLICT(operation) DO UPDATE SET operation=operation "
    "WHERE module=excluded.module AND thread=excluded.thread "
    "AND body=excluded.body AND created=excluded.created", -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 1, send->operation);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 2, send->module);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 3, send->thread);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 4, send->text);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int64(stmt, 5, send->created);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 6, RF_QUEUED);
  rc = write_and_finish(stmt, rc);
  if (rc == SQLITE_OK && sqlite3_changes(store->db) != 1) rc = SQLITE_CONSTRAINT;
  return rc;
}

int rf_store_send_state(RFStore *store, const char *operation,
                        RFSendState previous, RFSendState next)
{
  if (!(((previous == RF_QUEUED || previous == RF_SENDING || previous == RF_UNKNOWN) && next == RF_SENDING) ||
        (previous == RF_SENDING && next == RF_UNKNOWN) ||
        ((previous == RF_SENDING || previous == RF_UNKNOWN) &&
         (next == RF_ACCEPTED || next == RF_FAILED)))) return SQLITE_MISUSE;
  sqlite3_stmt *stmt = NULL;
  int rc = sqlite3_prepare_v2(store->db,
    "UPDATE outbox SET state=?1 WHERE operation=?2 AND state=?3", -1,
    &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, next);
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, operation);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 3, previous);
  rc = write_and_finish(stmt, rc);
  if (rc == SQLITE_OK && sqlite3_changes(store->db) != 1) rc = SQLITE_NOTFOUND;
  return rc;
}

int rf_store_outbox(RFStore *store, RFModule module, const char *thread,
                    RFSend *rows, size_t limit, size_t *count)
{
  sqlite3_stmt *stmt = NULL;
  *count = 0;
  int rc = sqlite3_prepare_v2(store->db,
    "SELECT operation,body,created,state FROM outbox "
    "WHERE module=?1 AND thread=?2 ORDER BY created DESC,operation DESC LIMIT ?3",
    -1, &stmt, NULL);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 1, module);
  if (rc == SQLITE_OK && limit == 0) rc = SQLITE_RANGE;
  if (rc == SQLITE_OK) rc = BIND_TEXT(stmt, 2, thread);
  if (rc == SQLITE_OK) rc = sqlite3_bind_int(stmt, 3, (int)limit);
  while (rc == SQLITE_OK && (rc = sqlite3_step(stmt)) == SQLITE_ROW) {
    RFSend *row = &rows[*count];
    row->module = module;
    row->created = sqlite3_column_int64(stmt, 2);
    row->status = (RFSendState)sqlite3_column_int(stmt, 3);
    rc = copy_column(stmt, 0, row->operation, sizeof row->operation);
    if (rc == SQLITE_OK) rc = copy_column(stmt, 1, row->text, sizeof row->text);
    if (rc == SQLITE_OK) {
      size_t len = strlen(thread);
      if (len >= sizeof row->thread) rc = SQLITE_RANGE;
      else memcpy(row->thread, thread, len + 1);
    }
    if (rc == SQLITE_OK) ++*count;
  }
  return finish(stmt, rc);
}
