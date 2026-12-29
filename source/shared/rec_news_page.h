/* Included by rec_store.h. Merge ordered source ranges using SQLite's
 * recursive queue as a priority queue (one head per source). Every pop
 * advances just that source. Read payloads only for the emitted page. */
#define REC_NEWS_FIELDS "SELECT i.id,b.title,s.title,NOT i.seen,i.stamp,b.summary,i.date_key "
#define REC_NEWS_PAYLOAD REC_NEWS_SOURCE "CROSS JOIN rec_items b ON b.stage=0 AND b.id=i.id "
#define REC_NEWS_HEAD "SELECT i.id FROM rec_list_keys i INDEXED BY rec_list_source_date " \
  "WHERE i.source=%s%s%s ORDER BY %s LIMIT 1"

static void rec_news_page_sql(RFStore *db,char *sql,int cap,const char *scope,int first,int direction)
{
  RFNewsScope kind=rec_news_scope(scope);
  const char *order=direction<0 ? "i.date_key DESC,i.id DESC" : "i.date_key,i.id";
  const char *start=direction>0 ? " AND (i.date_key,i.id)>=(?4,?5)" :
    direction<0 ? " AND (i.date_key,i.id)<=(?4,?5)" : "";
  if (kind==NEWS_UNREAD && rec_news_small_unread(db)) {
    sqlite3_snprintf(cap,sql,REC_NEWS_FIELDS "FROM rec_list_keys i INDEXED BY rec_list_seen" REC_NEWS_PAYLOAD
      "WHERE i.seen=0 AND s.active=1%s ORDER BY %s LIMIT ?2 OFFSET ?3",start,order);
    return;
  }
  if (kind==NEWS_PLACEMENT && !rec_is_folder(db,scope,0)) {
    /* Avoid the queue entirely when an ordinary feed has one range. For
     * disjoint jumps, walk the offset in that index before joining payloads. */
    if (!direction && first>0) sqlite3_snprintf(cap,sql,
      "WITH page AS (SELECT i.id,i.source,i.date_key,i.stamp,i.seen FROM rec_sources s "
      "CROSS JOIN rec_list_keys i INDEXED BY rec_list_source_date ON i.source=s.id "
      "WHERE s.stage=0 AND s.id=?1 AND s.active=1 ORDER BY i.date_key,i.id LIMIT ?2 OFFSET ?3) "
      REC_NEWS_FIELDS "FROM page i" REC_NEWS_PAYLOAD "ORDER BY i.date_key,i.id");
    else sqlite3_snprintf(cap,sql,REC_NEWS_FIELDS "FROM rec_list_keys i" REC_NEWS_PAYLOAD
      "WHERE i.source=?1 AND s.active=1%s ORDER BY %s LIMIT ?2 OFFSET ?3",start,order);
    return;
  }
  const char *unread=rec_news_unread(kind);
  char head[384],same[384],next[384],legacy[480]="";
  sqlite3_snprintf(sizeof head,head,REC_NEWS_HEAD,"s.id",unread,start,order);
  /* Split a correlated tuple seek into two index ranges. SQLite can
   * otherwise restart at the beginning of a whole run of timestamp ties. */
  sqlite3_snprintf(sizeof same,same,REC_NEWS_HEAD,"p.source",unread,
    direction<0 ? " AND i.date_key IS p.date_key AND i.id<p.id" : " AND i.date_key IS p.date_key AND i.id>p.id",order);
  sqlite3_snprintf(sizeof next,next,REC_NEWS_HEAD,"p.source",unread,
    direction<0 ? " AND i.date_key<p.date_key" : " AND i.date_key>p.date_key",order);
  if (!direction) {
    /* Cold/offset paging can start on legacy NULL stamps. Advance from
     * the last NULL straight to the first dated key of this source. */
    char dated[384];
    sqlite3_snprintf(sizeof dated,dated,REC_NEWS_HEAD,"p.source",unread," AND i.date_key IS NOT NULL",order);
    sqlite3_snprintf(sizeof legacy,legacy,",CASE WHEN p.date_key IS NULL THEN (%s) END",dated);
  }
  sqlite3_snprintf(cap,sql,"WITH RECURSIVE sources(id) AS (%s),page(source,id,date_key,stamp,seen) AS ("
    "SELECT k.source,k.id,k.date_key,k.stamp,k.seen FROM sources s CROSS JOIN rec_list_keys k ON k.id=(%s) "
    "UNION ALL SELECT k.source,k.id,k.date_key,k.stamp,k.seen FROM page p CROSS JOIN rec_list_keys k "
    "ON k.id=coalesce((%s),(%s)%s) ORDER BY %s LIMIT ?2 OFFSET ?3) "
    REC_NEWS_FIELDS "FROM page i" REC_NEWS_PAYLOAD "ORDER BY %s",
    rec_news_sources(kind),head,same,next,legacy,direction<0 ? "3 DESC,2 DESC" : "3,2",order);
}
#undef REC_NEWS_HEAD
#undef REC_NEWS_PAYLOAD
#undef REC_NEWS_FIELDS
