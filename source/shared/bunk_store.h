#ifndef RF_BUNK_STORE_H
#define RF_BUNK_STORE_H

// @relation(RF-SW-BUNK-SYNC, scope=range_start, role=Implementation)
/* One committed snapshot per profile database. No pending pages in main. */
static const char bunk_schema[] =
  "CREATE TABLE IF NOT EXISTS bunk_meta(ready INTEGER,stale INTEGER,failed INTEGER,"
    "first_day TEXT,last_day TEXT,zone TEXT,revision INTEGER);"
  "INSERT INTO bunk_meta SELECT 0,0,0,'','','',0 WHERE NOT EXISTS(SELECT 1 FROM bunk_meta);"
  "CREATE TABLE IF NOT EXISTS bunk_version(profile TEXT,cursor TEXT);"
  "INSERT INTO bunk_version SELECT '','' WHERE NOT EXISTS(SELECT 1 FROM bunk_version);"
  "CREATE TABLE IF NOT EXISTS bunk_books(id TEXT PRIMARY KEY,name TEXT);"
  "CREATE TABLE IF NOT EXISTS bunk_calendars(id TEXT PRIMARY KEY,name TEXT,color TEXT);"
  "CREATE TABLE IF NOT EXISTS bunk_contacts(id TEXT PRIMARY KEY,parent TEXT,name TEXT,sort TEXT,mine INTEGER);"
  "CREATE INDEX IF NOT EXISTS bunk_names_nocase ON bunk_contacts(mine DESC,sort COLLATE NOCASE,id);"
  "DROP INDEX IF EXISTS bunk_names;"
  "CREATE TABLE IF NOT EXISTS bunk_occurrences(id TEXT PRIMARY KEY,parent TEXT,title TEXT,location TEXT,"
    "start TEXT,end TEXT,all_day INTEGER,recurring INTEGER,first_day TEXT,last_day TEXT,start_time TEXT,end_time TEXT);"
  "CREATE INDEX IF NOT EXISTS bunk_days ON bunk_occurrences(last_day,first_day);"
  "CREATE TABLE IF NOT EXISTS bunk_fields(id TEXT,ordinal INTEGER,label TEXT,value TEXT,PRIMARY KEY(id,ordinal));"
  "CREATE TABLE IF NOT EXISTS bunk_hidden(id TEXT PRIMARY KEY);"
  "CREATE TABLE IF NOT EXISTS bunk_week(singleton INTEGER PRIMARY KEY,monday INTEGER);";
// @relation(RF-SW-BUNK-SYNC, scope=range_end)
#endif
