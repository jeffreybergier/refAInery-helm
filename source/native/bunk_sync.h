/* Included by noc_sync.c. Only the worker connection sees TEMP. Closing it
 * abandons an interrupted batch; the durable cursor always names public data. */
// @relation(RF-SW-BUNK-SYNC, scope=range_start, role=Implementation)
#define BUNK_CLEAR "DELETE FROM bunk_fields;DELETE FROM bunk_contacts;DELETE FROM bunk_occurrences;" \
                   "DELETE FROM bunk_books;DELETE FROM bunk_calendars;"
#define BUNK_RESET(failed) BUNK_CLEAR "UPDATE bunk_version SET cursor='';" \
  "UPDATE bunk_meta SET ready=0,stale=0,failed=" failed ",first_day='',last_day='',zone='',revision=revision+1;"
#define BUNK_DISCARD "DELETE FROM b_pages;DELETE FROM b_changes;DELETE FROM b_fields;" \
                     "DELETE FROM b_contacts;DELETE FROM b_occurrences;DELETE FROM b_books;DELETE FROM b_calendars;"
static const char bunk_stage[] =
  "CREATE TEMP TABLE IF NOT EXISTS b_pages(cursor TEXT PRIMARY KEY,first_day,last_day,zone,full,revision INTEGER);"
  "CREATE TEMP TABLE IF NOT EXISTS b_changes(id TEXT PRIMARY KEY,kind TEXT);"
  "CREATE TEMP TABLE IF NOT EXISTS b_books AS SELECT * FROM bunk_books LIMIT 0;"
  "CREATE TEMP TABLE IF NOT EXISTS b_calendars AS SELECT * FROM bunk_calendars LIMIT 0;"
  "CREATE TEMP TABLE IF NOT EXISTS b_contacts AS SELECT * FROM bunk_contacts LIMIT 0;"
  "CREATE TEMP TABLE IF NOT EXISTS b_occurrences AS SELECT * FROM bunk_occurrences LIMIT 0;"
  "CREATE TEMP TABLE IF NOT EXISTS b_fields AS SELECT * FROM bunk_fields LIMIT 0;";

static int bunk_finish(RFStore *s,int ok)
{
  if (ok && sql(s,"COMMIT")) return 1;
  sql(s,"ROLLBACK");
  return 0;
}

int rf_bunk_invalidate(RFStore *s)
{
  if (!sql(s,"BEGIN IMMEDIATE")) return 0;
  /* Retain the preference owner, not its cursor. Advance the revision even
   * before the first publication so another connection cannot commit old pages. */
  int cleared=bunk_finish(s,sql(s,BUNK_RESET("1")));
  return sql(s,bunk_stage) && sql(s,BUNK_DISCARD) && cleared;
}

static int bunk_failed(RFStore *s)
{
  sql(s,BUNK_DISCARD);
  sql(s,"UPDATE bunk_meta SET failed=NOT ready,stale=ready,revision=revision+1 "
        "WHERE (ready AND NOT stale) OR (NOT ready AND NOT failed)");
  return -1;
}

static int bunk_hex(const char *v,size_t n);

/* The adapters already select private files by origin/PAT or authenticated
 * browser scope. Also guard callers reusing a connection. Hash the bounded
 * tuple with the existing document SHA-256 compressor; never bind a PAT. */
static int bunk_profile(const RFNoc *noc,char out[65])
{
  if (!noc || !noc->origin || !*noc->origin || !noc->pat) return 0;
#ifdef __EMSCRIPTEN__
  /* Web mount and transport are already scoped by authenticated cacheScope. */
  if (!bunk_hex(noc->origin,64)) return 0;
  memcpy(out,noc->origin,65);
  return 1;
#else
  if (!*noc->pat) return 0;
  size_t a=strlen(noc->origin), b=strlen(noc->pat);
  if (a>=280 || b>68) return 0;
  unsigned char block[384]={0};
  memcpy(block,noc->origin,a);
  memcpy(block+a+1,noc->pat,b);
  size_t n=a+1+b, end=(n+9+63)/64*64;
  block[n]=128;
  block[end-2]=(unsigned char)(n>>5);
  block[end-1]=(unsigned char)(n<<3);
  uint32_t h[]={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
                0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
  for (size_t i=0;i<end;i+=64) digest_block(h,block+i);
  for (int i=0;i<8;i++) snprintf(out+8*i,9,"%08x",(unsigned)h[i]);
  return 1;
#endif
}

static int bunk_hex(const char *v,size_t n)
{
  return v && strlen(v)==n && strspn(v,"0123456789abcdef")==n;
}

/* All values are bound, including display text. NULL means missing or a
 * wrong wire type, never an empty string. */
static int bunk_put(RFStore *s,const char *query,const char *const *values)
{
  sqlite3_stmt *q=NULL;
  if (sqlite3_prepare_v2(s->db,query,-1,&q,NULL)!=SQLITE_OK) return 0;
  int ok=1;
  for (int i=0;ok && i<sqlite3_bind_parameter_count(q);i++)
    ok=values[i] && sqlite3_bind_text(q,i+1,values[i],-1,SQLITE_STATIC)==SQLITE_OK;
  ok=ok && sqlite3_step(q)==SQLITE_DONE;
  sqlite3_finalize(q);
  return ok;
}
#define BUNK_PUT(s,query,...) bunk_put(s,query,(const char *[]){__VA_ARGS__})

static int bunk_clock(const char *iso,int all_day,int exclusive,char day[11],char clock[6])
{
  if (!iso || strlen(iso)!=(all_day?10u:20u)) return 0;
  memcpy(day,iso,10); day[10]=0;
  RFCivil d=rf_date_parse(day);
  if (!d.year) return 0;
  clock[0]=0;
  if (all_day) {
    if (exclusive) rf_date_format(rf_date_add_days(d,-1),day);
    return !!*day;
  }
  if (iso[10]!='T' || iso[13]!=':' || iso[16]!=':' || iso[19]!='Z') return 0;
  int parts[3];
  for (int i=0;i<3;i++) {
    const char *p=iso+11+i*3;
    if (strspn(p,"0123456789")!=2) return 0;
    parts[i]=10*(p[0]-'0')+p[1]-'0';
  }
  if (parts[0]>23 || parts[1]>59 || parts[2]>59) return 0;
  int64_t days=dt_from_ymd(d.year,d.month,d.day)-dt_from_ymd(1970,1,1);
  int64_t instant=days*86400+parts[0]*3600+parts[1]*60+parts[2];
  time_t t=(time_t)instant;
  struct tm local;
  if ((int64_t)t!=instant || !localtime_r(&t,&local)) return 0;
  rf_date_write_digits(clock,2,local.tm_hour);
  clock[2]=':'; rf_date_write_digits(clock+3,2,local.tm_min); clock[5]=0;
  /* Convert the last included instant separately: midnight may be skipped. */
  if (exclusive) {
    t=(time_t)(instant-1);
    if ((int64_t)t!=instant-1 || !localtime_r(&t,&local)) return 0;
  }
  rf_date_format((RFCivil){local.tm_year+1900,local.tm_mon+1,local.tm_mday},day);
  return !!*day;
}

typedef struct {
  char first[11],last[11],until[11],cursor[65],profile[65];
  sqlite3_int64 revision;
  const char *zone;
  int full,pending,stale,coverage_changed;
} BunkWindow;

static int bunk_occurrence(RFStore *s,const cJSON *row,const BunkWindow *w)
{
  const char *start=str(row,"start"), *end=str(row,"end");
  int day=cJSON_IsTrue(get(row,"allDay"));
  char first[11],last[11],a[6],b[6];
  if (!cJSON_IsBool(get(row,"allDay")) || !cJSON_IsBool(get(row,"recurring")) ||
      !start || !end || strcmp(start,end)>0 || (day && !strcmp(start,end)) ||
      !bunk_clock(start,day,0,first,a) || !bunk_clock(end,day,strcmp(start,end)!=0,last,b) ||
      strcmp(first,w->last)>0 || strcmp(last,w->first)<0) return 0;
  return BUNK_PUT(s,"INSERT INTO b_occurrences VALUES(?,?,?,?,?,?,?,?,?,?,?,?)",
    str(row,"id"),str(row,"parent"),str(row,"title"),str(row,"location"),start,end,
    day?"1":"0",cJSON_IsTrue(get(row,"recurring"))?"1":"0",first,last,a,b);
}

static int bunk_row(RFStore *s,const cJSON *row,const BunkWindow *w)
{
  const char *id=str(row,"id"), *type=str(row,"type"), *name=str(row,"name");
  if (!cJSON_IsObject(row) || !bunk_hex(id,64) || !type ||
      (strcmp(type,"book") && strcmp(type,"calendar") && strcmp(type,"contact") && strcmp(type,"occurrence")) ||
      !BUNK_PUT(s,"INSERT INTO b_changes VALUES(?,?)",id,type)) return 0;
  int keys=cJSON_GetArraySize(row);
  if (get(row,"deleted")) return keys==3 && cJSON_IsTrue(get(row,"deleted"));
  /* Every required key is checked below; the exact count also rejects
   * duplicate keys and unsupported payloads. */
  if (keys!=(!strcmp(type,"book")?3:!strcmp(type,"calendar")?4:!strcmp(type,"contact")?7:10)) return 0;
  if (!strcmp(type,"book")) return BUNK_PUT(s,"INSERT INTO b_books VALUES(?,?)",id,name);
  if (!strcmp(type,"calendar")) {
    const char *color=str(row,"color");
    return color && (!*color || (*color=='#' && bunk_hex(color+1,6))) &&
      BUNK_PUT(s,"INSERT INTO b_calendars VALUES(?,?,?)",id,name,color);
  }
  const char *parent=str(row,"parent");
  const cJSON *fields=get(row,"fields"), *field;
  if (!bunk_hex(parent,64) || !cJSON_IsArray(fields)) return 0;
  if (!strcmp(type,"contact")) {
    if (!cJSON_IsBool(get(row,"mine")) || !BUNK_PUT(s,"INSERT INTO b_contacts VALUES(?,?,?,?,?)",
        id,parent,name,str(row,"sort"),cJSON_IsTrue(get(row,"mine"))?"1":"0")) return 0;
  } else if (!bunk_occurrence(s,row,w)) return 0;
  int ordinal=0;
  cJSON_ArrayForEach(field,fields) {
    char index[16];
    snprintf(index,sizeof index,"%d",ordinal++);
    if (!cJSON_IsObject(field) || cJSON_GetArraySize(field)!=2 || !BUNK_PUT(s,"INSERT INTO b_fields VALUES(?,?,?,?)",
        id,index,str(field,"label"),str(field,"value"))) return 0;
  }
  return 1;
}

static int bunk_publish(RFStore *s,const BunkWindow *w,const char *cursor)
{
  /* Replace a changed record and its entire field set, even when newly
   * empty. Check references after all pages, not in wire order. */
  if (!w->full) {
    sqlite3_stmt *check=NULL;
    int consistent=sqlite3_prepare_v2(s->db,
      "SELECT 1 FROM b_changes WHERE (kind!='book' AND id IN (SELECT id FROM bunk_books)) "
      "OR (kind!='calendar' AND id IN (SELECT id FROM bunk_calendars)) "
      "OR (kind!='contact' AND id IN (SELECT id FROM bunk_contacts)) "
      "OR (kind!='occurrence' AND id IN (SELECT id FROM bunk_occurrences)) LIMIT 1",
      -1,&check,NULL)==SQLITE_OK && sqlite3_step(check)==SQLITE_DONE;
    sqlite3_finalize(check);
    if (!consistent) return 0;
  }
  if (!sql(s,w->full ? BUNK_CLEAR :
      "DELETE FROM bunk_fields WHERE id IN (SELECT id FROM b_changes);"
      "DELETE FROM bunk_books WHERE id IN (SELECT id FROM b_changes WHERE kind='book');"
      "DELETE FROM bunk_calendars WHERE id IN (SELECT id FROM b_changes WHERE kind='calendar');"
      "DELETE FROM bunk_contacts WHERE id IN (SELECT id FROM b_changes WHERE kind='contact');"
      "DELETE FROM bunk_occurrences WHERE id IN (SELECT id FROM b_changes WHERE kind='occurrence');") ||
      !sql(s,"INSERT INTO bunk_books SELECT * FROM b_books;"
             "INSERT INTO bunk_calendars SELECT * FROM b_calendars;"
             "INSERT INTO bunk_contacts SELECT * FROM b_contacts;"
             "INSERT INTO bunk_occurrences SELECT * FROM b_occurrences;"
             "INSERT INTO bunk_fields SELECT * FROM b_fields;")) return 0;
  /* Only expire rows as part of publication. Spans still intersecting the
   * inclusive window stay put, and an empty delta can still move coverage. */
  if (!w->full && w->coverage_changed &&
      (!BUNK_PUT(s,"DELETE FROM bunk_fields WHERE id IN (SELECT id FROM bunk_occurrences "
                   "WHERE last_day<? OR first_day>?)",w->first,w->last) ||
       !BUNK_PUT(s,"DELETE FROM bunk_occurrences WHERE last_day<? OR first_day>?",w->first,w->last))) return 0;
  sqlite3_stmt *q=NULL;
  int valid=sqlite3_prepare_v2(s->db,
    "SELECT 1 FROM bunk_contacts WHERE parent NOT IN (SELECT id FROM bunk_books) "
    "UNION ALL SELECT 1 FROM bunk_occurrences WHERE parent NOT IN (SELECT id FROM bunk_calendars) LIMIT 1",
    -1,&q,NULL)==SQLITE_OK && sqlite3_step(q)==SQLITE_DONE;
  sqlite3_finalize(q);
  return valid && by_id(s,"UPDATE bunk_version SET cursor=?",cursor) &&
    BUNK_PUT(s,"UPDATE bunk_meta SET ready=1,failed=0,stale=0,first_day=?,last_day=?,zone=?,revision=revision+1",
             w->first,w->last,w->zone) && sql(s,BUNK_DISCARD);
}

static const char *bunk_col(sqlite3_stmt *q,int i)
{
  return (const char *)sqlite3_column_text(q,i);
}

static int bunk_bind_profile(RFStore *s,const char *profile)
{
  sqlite3_stmt *q=NULL;
  int ok=sqlite3_prepare_v2(s->db,"SELECT profile FROM bunk_version",-1,&q,NULL)==SQLITE_OK &&
    sqlite3_step(q)==SQLITE_ROW && bunk_col(q,0);
  int different=ok && strcmp(bunk_col(q,0),profile);
  sqlite3_finalize(q);
  if (!ok || !sql(s,bunk_stage)) return 0;
  if (!different) return 1;
  if (!sql(s,"BEGIN IMMEDIATE")) return 0;
  /* Reusing a store must never carry presentation choices into a new scope. */
  ok=sql(s,BUNK_RESET("0") "DELETE FROM bunk_hidden;DELETE FROM bunk_week;" BUNK_DISCARD) &&
    by_id(s,"UPDATE bunk_version SET profile=?",profile);
  return bunk_finish(s,ok);
}

static int bunk_resume(RFStore *s,BunkWindow *w)
{
  sqlite3_stmt *q=NULL;
  int ok=sqlite3_prepare_v2(s->db,
    "SELECT m.revision,m.ready,m.stale,m.first_day,m.last_day,m.zone,v.cursor,"
    "p.cursor,p.full,p.revision,p.first_day,p.last_day,p.zone "
    "FROM bunk_meta m CROSS JOIN bunk_version v "
    "LEFT JOIN (SELECT * FROM b_pages ORDER BY rowid DESC LIMIT 1) p ON 1",
    -1,&q,NULL)==SQLITE_OK && sqlite3_step(q)==SQLITE_ROW;
  int discard=0;
  if (ok) {
    w->revision=sqlite3_column_int64(q,0);
    w->stale=sqlite3_column_int(q,2);
    if (sqlite3_column_int(q,1)) {
      const char *first=bunk_col(q,3), *last=bunk_col(q,4), *zone=bunk_col(q,5), *cursor=bunk_col(q,6);
      ok=first && last && zone && bunk_hex(cursor,64);
      if (ok) {
        /* NOC can diff a new window against the committed version. A new
         * zone still needs a full refresh of both wire and local fields. */
        int same_zone=!strcmp(zone,w->zone);
        w->coverage_changed=!same_zone || strcmp(first,w->first) || strcmp(last,w->last);
        if (same_zone) memcpy(w->cursor,cursor,65);
      }
    }
    const char *cursor=bunk_col(q,7);
    if (ok && cursor) {
      /* A continuation, unlike the committed cursor, is window-specific. */
      const char *first=bunk_col(q,10), *last=bunk_col(q,11), *zone=bunk_col(q,12);
      if (sqlite3_column_int64(q,9)==w->revision && first && last && zone && bunk_hex(cursor,64) &&
          !strcmp(first,w->first) && !strcmp(last,w->last) && !strcmp(zone,w->zone)) {
        memcpy(w->cursor,cursor,65);
        w->full=sqlite3_column_int(q,8);
        w->pending=1;
      } else discard=1;
    }
  }
  sqlite3_finalize(q);
  return ok && (!discard || sql(s,BUNK_DISCARD));
}

static int bunk_page(RFStore *s,BunkWindow *w,const cJSON *body)
{
  const cJSON *rows=get(body,"rows"), *row;
  const char *cursor=str(body,"cursor");
  int reset=cJSON_IsTrue(get(body,"reset")), more=cJSON_IsTrue(get(body,"more"));
  if (!cJSON_IsObject(body) || cJSON_GetArraySize(body)!=7 || !cJSON_IsArray(rows) || cJSON_GetArraySize(rows)>100 ||
      !cJSON_IsBool(get(body,"reset")) || !cJSON_IsBool(get(body,"more")) || !bunk_hex(cursor,64) ||
      strcmp(str_or(body,"from"),w->first) || strcmp(str_or(body,"until"),w->until) ||
      strcmp(str_or(body,"zone"),w->zone) || (!reset && !*w->cursor) ||
      (more && (!rows->child || !strcmp(cursor,w->cursor)))) return -1;
  int unchanged=!reset && !more && !rows->child && !w->pending && !w->stale && !w->coverage_changed;
  if (unchanged && !strcmp(cursor,w->cursor)) return 0;
  if (!sql(s,more?"BEGIN":"BEGIN IMMEDIATE")) return -1;
  /* Never publish a delayed response over a newer snapshot or revocation
   * on a different connection. Check under the publication write lock. */
  sqlite3_stmt *guard=NULL;
  int ok=sqlite3_prepare_v2(s->db,"SELECT profile,revision FROM bunk_version,bunk_meta",-1,&guard,NULL)==SQLITE_OK &&
    sqlite3_step(guard)==SQLITE_ROW && bunk_col(guard,0) && !strcmp(bunk_col(guard,0),w->profile) &&
    sqlite3_column_int64(guard,1)==w->revision;
  sqlite3_finalize(guard);
  if (unchanged) {
    ok=ok && by_id(s,"UPDATE bunk_version SET cursor=?",cursor);
    return bunk_finish(s,ok) ? 0 : -1;
  }
  if (ok && reset) ok=sql(s,BUNK_DISCARD);
  if (reset) w->full=1;
  cJSON_ArrayForEach(row,rows) {
    if (!ok || !bunk_row(s,row,w)) { ok=0; break; }
  }
  if (ok && more) ok=BUNK_PUT(s,"INSERT INTO b_pages SELECT ?,?,?,?,?,revision FROM bunk_meta",cursor,w->first,w->last,w->zone,w->full?"1":"0");
  else if (ok) ok=bunk_publish(s,w,cursor);
  return bunk_finish(s,ok) ? (more?2:1) : -1;
}

static cJSON *bunk_parse(const RFResponse *r)
{
  if (!r->data || !r->length || r->length>1048576 || memchr(r->data,0,r->length)) return NULL;
  /* Bound recursion before calling cJSON on a small worker stack. Embedded
   * JSON NUL escapes would silently truncate C strings. */
  int depth=0,quoted=0;
  for (size_t i=0;i<r->length;i++) {
    char c=r->data[i];
    if (quoted && c=='\\') {
      if (++i+5<=r->length && !memcmp(r->data+i,"u0000",5)) return NULL;
    } else if (c=='"') quoted=!quoted;
    else if (!quoted && (c=='{' || c=='[')) { if (++depth>6) return NULL; }
    else if (!quoted && (c=='}' || c==']')) --depth;
  }
  if (depth || quoted) return NULL;
  return cJSON_ParseWithLengthOpts(r->data,r->length+1,NULL,1);
}

int rf_bunk_sync_step(const RFNoc *noc,RFStore *s,RFCivil today,const char *zone)
{
  BunkWindow w={.zone=zone};
  if (!bunk_profile(noc,w.profile)) return RF_UNAUTHORIZED;
  if (!bunk_bind_profile(s,w.profile)) return bunk_failed(s);
  RFCivil last=rf_date_add_months(today,24);
  rf_date_format(rf_date_add_months(today,-12),w.first);
  rf_date_format(last,w.last);
  rf_date_format(rf_date_add_days(last,1),w.until);
  char encoded[384],path[576];
  if (!*w.first || !*w.until || !zone || !*zone || strlen(zone)>=128) return bunk_failed(s);
  size_t used=0;
  for (const char *p=zone;*p;p++) {
    if (*p=='/' || *p=='+') {
      memcpy(encoded+used,*p=='/'?"%2F":"%2B",3); used+=3;
    } else if (strchr("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-.",*p)) encoded[used++]=*p;
    else return bunk_failed(s);
  }
  encoded[used]=0;
  if (!bunk_resume(s,&w)) return bunk_failed(s);
  snprintf(path,sizeof path,"/api/bunk/sync?from=%s&until=%s&zone=%s%s%s",w.first,w.until,encoded,
           *w.cursor?"&cursor=":"",w.cursor);
  RFResponse r={0};
  int delivered=rf_noc_request(noc,path,NULL,&r);
  long status=r.status;
  cJSON *body=delivered && status==200 ? bunk_parse(&r) : NULL;
  rf_noc_response_free(&r);
  if (status==401 || status==403) return RF_UNAUTHORIZED;
  if (status==404) return -2;
  int result=body ? bunk_page(s,&w,body) : -1;
  cJSON_Delete(body);
  return result<0 ? bunk_failed(s) : result;
}

int rf_bunk_sync(const RFNoc *noc,RFStore *s,RFCivil today,const char *zone)
{
  int result=rf_bunk_sync_step(noc,s,today,zone);
  if (result==-2 || result==RF_UNAUTHORIZED) rf_bunk_invalidate(s);
  return result;
}
#undef BUNK_PUT
#undef BUNK_CLEAR
#undef BUNK_RESET
#undef BUNK_DISCARD
// @relation(RF-SW-BUNK-SYNC, scope=range_end)
