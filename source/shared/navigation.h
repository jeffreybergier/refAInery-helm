#ifndef RF_NAVIGATION_H
#define RF_NAVIGATION_H
// @relation(RF-SW-HELM-018, scope=range_start, role=Implementation)
/* Shared navigation operates on the normal pane stack. Never simulate an
 * arbitrary tap from URL data: in particular outbox rows are actionable. */
static int navigation_url(const Pane *p,char *url)
{
  RFRoute r={0};
  const RFMailQuery *q=&p->mail.query;
  const RFReader *reader=&p->reader;
  if (p->screen==HOME) r.kind=LINK_HOME;
  else if (p->module==RF_BUNK) {
    r.kind=p->bunk.kind;
    if (r.kind==LINK_DAY) rf_date_format(p->bunk.day,r.id[0]);
    else if (bunk_detail(&p->bunk)) strcpy(r.id[0],p->thread);
  } else if (p->module==RF_REC) {
#ifdef RF_HELM_MEDIA
    if (p->workspace==REC_MEDIA) {
      r.kind=p->media_route;
      if (p->media && rf_route_media_object(r.kind)) {
        const RFMediaKey *key=r.kind==LINK_REC_OCCURRENCE ? &p->media->playlist : &p->media->key;
        strcpy(r.id[0],key->scope);
        strcpy(r.id[1],key->id);
        if (r.kind==LINK_REC_OCCURRENCE) strcpy(r.id[2],p->media->occurrence.id);
      }
      return rf_route_format(&r,url);
    }
#endif
    if (p->rec.podcast) {
      r.kind=p->workspace==REC_SOURCES ? LINK_REC_PODCASTS :
        p->workspace==REC_ITEMS ? LINK_REC_POD_SCOPE : LINK_REC_EPISODE;
      strcpy(r.id[0],p->thread);
      return rf_route_format(&r,url);
    }
    r.kind=p->workspace==REC_SOURCES ?
#ifdef RF_HELM_MEDIA
      LINK_REC_NEWS :
#else
      LINK_REC :
#endif
      p->workspace==REC_ITEMS ? LINK_REC_SCOPE : LINK_ARTICLE;
    strcpy(r.id[0],p->thread);
  } else if (p->module==RF_FLOOR) {
    if (floor_list(p) || p->screen==DETAIL) r.params[RF_PARAM_SCOPE]=p->q.scope+1;
    if (p->screen==DETAIL && p->session_managed && !p->request_only) {
      r.params[RF_PARAM_TIER]=p->tier_pending ? p->tier_pending : p->tier;
      r.params[RF_PARAM_ORDER]=1+p->newest;
      r.params[RF_PARAM_ERRORS]=1+(p->tier_pending ? p->pending_errors : !p->access.hide_errors);
    }
    if (p->floor_destination==LINK_STATS) {
      r.kind=LINK_STATS;
      strcpy(r.id[0],p->stats_key);
      r.params[RF_PARAM_TAB]=p->stats_tab+1;
      if (p->stats_tab==2) r.params[RF_PARAM_SORT]=4+p->tool_order;
      if (p->stats_tab==3) r.params[RF_PARAM_SORT]=1+p->agent_order;
      return rf_route_format(&r,url);
    }
    if (*p->from_stats) {
      strcpy(r.from_stats,p->from_stats);
      r.params[RF_PARAM_SORT]=1+p->agent_order;
    }
    if (p->screen==LIST) r.kind=LINK_FLOOR;
    else if (*reader->selection) {
      r.kind=LINK_CARD;
      strcpy(r.id[0],reader->source);
      r.id[1][0]=(char)('0'+reader->source_tier);
      strcpy(r.id[2],reader->selection);
    } else {
      r.kind=p->floor_destination ? p->floor_destination : LINK_SESSION;
      strcpy(r.id[0],r.kind==LINK_SESSION ? p->thread : p->floor_id);
    }
  } else if (p->screen==DETAIL) {
    const char *entry=*p->photo ? p->photo : reader->selection;
    strcpy(r.id[0],p->thread);
    const char *root=*entry ? p->selection_root : p->view_root;
    if (*root) {
      r.kind=*entry ? LINK_REPLY : LINK_THREAD;
      strcpy(r.id[1],root);
      strcpy(r.id[2],entry);
    } else {
      r.kind=*entry ? LINK_MESSAGE : LINK_ROOM;
      strcpy(r.id[1],entry);
    }
  } else if (p->workspace==MESS_MENU) r.kind=LINK_MESS;
  else if (p->workspace==CHAT_LIST) r.kind=chat_destinations[chat_destination(p)].route;
  else {
    r.kind=(RFDestination)(LINK_MAIL+p->workspace-MAIL_ACCOUNTS);
    strcpy(r.id[0],q->account);
    strcpy(r.id[1],q->folder);
    if (r.kind==LINK_EMAIL && q->thread) {
      const RFMailDocument *d=&p->mail.document;
      if (p->mail.status || !*d->member_key || !*d->member_folder) return 0;
      strcpy(r.id[1],d->member_folder);
      strcpy(r.id[2],d->member_key);
    } else if (r.kind==LINK_EMAIL) strcpy(r.id[2],q->key);
  }
  return rf_route_format(&r,url);
}

/* Only a source-matched row inside the committed timeline may open a reader.
 * Measure the window first, then check the identity again after scrolling. */
static int navigation_reader(App *app,const char *id)
{
  Pane *p=app->pane;
  RFReading anchor={0};
  strcpy(anchor.id,id);
  if (!restore_reading(app,&anchor)) return 0;
  prepare_rows(app);
  long row=reading_position(app,id), slot=p->count-1-row-p->win_first;
  if (row<0 || row>=p->count || row>INT_MAX-ELEM_ROWS || slot<0 || slot>=p->win_n ||
      strcmp(p->win_entries[slot].id,id)) return 0;
  activate_control(app,ELEM_ROWS+(int)row);
  return p->reader.text || *p->photo;
}

static int navigation_room(App *app,const RFRoute *r)
{
  RFThread room={0};
  char title[RF_TITLE_SIZE];
  if (!rf_store_room(&app->store,r->id[0],&room) || !go(app,app->leaf+1)) return 0;
  Pane *p=app->pane;
  strcpy(p->thread,r->id[0]);
  snprintf(p->title,sizeof p->title,"%s",conversation_name(&room,title));
  open_detail(app);
  if (r->kind==LINK_ROOM) return 1;
  if (r->kind==LINK_MESSAGE) return navigation_reader(app,r->id[1]);
  RFReading anchor={0};
  strcpy(anchor.id,r->id[1]);
  if (!restore_reading(app,&anchor)) return 0;
  strcpy(p->reply_root,r->id[1]);
  open_thread(app);
  return r->kind==LINK_THREAD ? p->count>0 : navigation_reader(app,r->id[2]);
}

/* Resolve only the original request. Filtering and session arrival order
 * must never transfer a queued pane to another job. */
static void navigation_promote_job(App *app)
{
  RFSessionModel all={0};
  RFSessionQuery query={.scope=RF_SCOPE_ALL};
  if (rf_session_refresh(&app->store,&query,&all)==SQLITE_OK) {
    for (size_t i=0;i<all.count;++i) {
      RFUnit *unit=&all.units[i];
      if (unit->has_session && !strcmp(unit->request_id,app->pane->request_id)) {
        open_unit(app,unit,app->pane->floor_destination);
        break;
      }
    }
  }
  rf_session_clear(&all);
}

static int navigation_collection(App *app,const RFRoute *r)
{
  unsigned value=r->params[RF_PARAM_SCOPE];
  RFSessionScope scope=value ? (RFSessionScope)(value-1) : RF_SCOPE_ALL;
  for (int i=0;i<(int)SDL_arraysize(floor_collections);++i) {
    if (floor_collections[i].scope!=scope) continue;
    activate_control(app,ELEM_ROWS+i);
    return sessions_mode(app) && app->pane->q.scope==scope;
  }
  return 0;
}

/* -1: absent from this projection; 0: found but could not open; 1: opened. */
static int navigation_floor_target(App *app,const RFRoute *r,const RFSessionModel *model)
{
  for (size_t i=0;i<model->count;++i) {
    const RFUnit *u=&model->units[i];
    const char *key=r->kind==LINK_JOB ? u->request_id : r->kind==LINK_RUN ? u->run_id : u->session_key;
    if (strcmp(key,r->id[0])) continue;
    if (*r->from_stats) return 0;
    if (r->kind==LINK_STATS) {
      if (!u->managed || !u->has_session) return 0;
      RFDestination kind=*u->request_id ? LINK_JOB : *u->run_id ? LINK_RUN : LINK_SESSION;
      return open_unit_at(app,u,kind,CHAT_DEPTH,r,NULL) && open_statistics(app,r);
    }
    if (!open_unit_at(app,u,r->kind==LINK_CARD ? LINK_SESSION : r->kind,CHAT_DEPTH,r,NULL)) return 0;
    return r->kind!=LINK_CARD || navigation_reader(app,r->id[2]);
  }
  if (r->kind==LINK_SESSION || r->kind==LINK_CARD) {
    for (size_t i=0;i<model->children_count;++i) {
      const RFUnitChild *child=&model->children[i];
      if (strcmp(child->key,r->id[0])) continue;
      if (!agent_path(app,model,child->unit,child->key,r,0)) return 0;
      return r->kind!=LINK_CARD || navigation_reader(app,r->id[2]);
    }
  }
  return -1;
}

static int navigation_floor(App *app,const RFRoute *r)
{
  if (!navigation_collection(app,r)) return 0;
  Pane *list=app->pane;
  int result=navigation_floor_target(app,r,&list->smodel);
  if (result>=0 || list->q.scope==RF_SCOPE_ALL) return result>0;
  /* The selected job may have left In Progress. Resolve against the full
   * catalog without changing the parent list or inserting a filtered row. */
  RFSessionModel all={0};
  RFSessionQuery query={.scope=RF_SCOPE_ALL};
  int ok=rf_session_refresh(&app->store,&query,&all)==SQLITE_OK && navigation_floor_target(app,r,&all)>0;
  rf_session_clear(&all);
  return ok;
}

/* Resolve account and folder using source IDs, never rendered names. The
 * requested email need not appear on the first page (or any cached page). */
static int navigation_mail(App *app,const RFRoute *r)
{
  Pane *p=app->pane;
  RFMailView *m=&p->mail;
  if (m->loading || rf_noc_worker_busy(app->noc)) return 0;
  int level=p->workspace-MAIL_ACCOUNTS;
  if (level<0 || level>3) return -1;
  if ((int)r->kind==LINK_MAIL+level) return level==3 && !m->document.text ? -1 : 1;
  int i=0;
  while (i<m->count && strcmp(m->rows[i].id,r->id[level])) ++i;
  if (level<2) {
    if (i==m->count || m->status) return -1;
    activate_control(app,ELEM_ROWS+i);
  } else {
    if (!go(app,app->leaf+1)) return -1;
    RFMailView *child=&app->pane->mail;
    child->query=m->query;
    child->local=m->local;
    child->unread=i<m->count && m->rows[i].unread;
    mail_request(app,MAIL_READ,r->id[2]);
    select_screen(app);
  }
  return p==app->pane ? -1 : 0;
}

// @relation(RF-SW-BUNK-UI, scope=range_start, role=Implementation)
/* The replica is complete, including unvisited records. A cold destination
 * stays bound to its ID during initial sync, not to a provisional row. */
static int navigation_bunk(App *a,const RFRoute *r)
{
  RFCivil day=rf_date_parse(r->id[0]);
  RFCivil grid[42];
  if (!a->networked || !rf_route_bunk_valid(r) ||
      (r->kind==LINK_DAY && !rf_date_grid(day,0,grid))) return -1;
  activate_control(a,ELEM_BUNK);
  if (a->leaf!=LIST || a->pane->module!=RF_BUNK) return -1;
  if (r->kind==LINK_BUNK) return 1;
  int contact=r->kind==LINK_CONTACTS || r->kind==LINK_CONTACT;
  if (!bunk_open(a,contact ? LINK_CONTACTS : LINK_DAY,NULL)) return -1;
  if (r->kind==LINK_DAY) {
    a->pane->bunk.day=day;
    a->pane->bunk.valid=0;
    bunk_prepare(a);
  }
  if (r->kind!=LINK_CONTACT && r->kind!=LINK_OCCURRENCE) return 1;
  if (!bunk_open(a,r->kind,r->id[0])) return -1;
  a->pane->bunk.locate=1;
  bunk_prepare(a);
  return 1;
}
// @relation(RF-SW-BUNK-UI, scope=range_end)

static int navigation_start(App *app,const RFRoute *r)
{
  if (r->kind==LINK_HOME) return 1;
  if (r->kind>=LINK_BUNK && r->kind<LINK_COUNT) return navigation_bunk(app,r);
  if (r->kind>=LINK_REC) {
    activate_control(app,ELEM_REC);
    if (app->leaf!=LIST) return -1;
#ifdef RF_HELM_MEDIA
    if (r->kind==LINK_REC_HISTORY) return 1; /* Retired menu, keep old addresses safe. */
    if (rf_route_media(r->kind)) {
      if ((r->kind==LINK_REC_PLAYLIST || r->kind==LINK_REC_OCCURRENCE) &&
          !media_open(app,LINK_REC_YOUTUBE,NULL,RF_MEDIA_PLAYLISTS,NULL,NULL)) return -1;
      if (r->kind==LINK_REC_OCCURRENCE) {
        RFMediaKey playlist={0};
        strcpy(playlist.scope,r->id[0]); strcpy(playlist.id,r->id[1]);
        if (!media_open(app,LINK_REC_PLAYLIST,&playlist,RF_MEDIA_PLAYLISTS,NULL,NULL)) return -1;
      }
      return media_link_start(app,r);
    }
    if (r->kind!=LINK_REC && !media_open(app,rf_route_podcast(r->kind) ? LINK_REC_PODCASTS : LINK_REC_NEWS,
        NULL,RF_MEDIA_ITEMS,NULL,NULL)) return -1;
    if (r->kind==LINK_REC_NEWS || r->kind==LINK_REC_PODCASTS || r->kind==LINK_REC_POD_SETTINGS) return 1;
#else
    if (r->kind==LINK_REC_NEWS) return 1;
    if (rf_route_media(r->kind) || rf_route_podcast(r->kind)) return -1;
#endif
    return r->kind==LINK_REC ? 1 : 0;
  }
  activate_control(app,r->kind>=LINK_FLOOR ? ELEM_FLOOR : ELEM_MESS);
  if (app->leaf!=LIST) return -1;
  if (r->kind==LINK_FLOOR && r->params[RF_PARAM_SCOPE]) return navigation_collection(app,r) ? 1 : -1;
  if (r->kind==LINK_MESS || r->kind==LINK_FLOOR) return 1;
  if (r->kind<LINK_FLOOR) {
    /* Resolve old placement links through the full browser, never by a
     * shortcut that may be missing, stale or ordered differently. */
    int row=r->kind>=LINK_MAIL ? (int)app->pane->count-1 : 0;
    for (int i=0;i<CHAT_DESTINATIONS;i++) if (r->kind==chat_destinations[i].route) row=i;
    activate_control(app,ELEM_ROWS+row);
    if (app->leaf!=WORKSPACE_DEPTH) return -1;
    if (r->kind<LINK_ROOM || r->kind==LINK_MAIL) return 1;
    if (r->kind>=LINK_MAIL) return 0;
  }
  rf_noc_worker_link(app->noc,r);
  return 0;
}

// @relation(RF-SW-HELM-POD-001, scope=range_start, role=Implementation)
static int navigation_rec(App *app,const RFRoute *r)
{
  int podcast=rf_route_podcast(r->kind), reader=r->kind==LINK_ARTICLE || r->kind==LINK_REC_EPISODE;
  const char *id=r->id[0];
  if (podcast && !strcmp(id,"unplayed")) id="up-next";
  if (app->sync.rec.state==RF_UNAUTHORIZED) return -1;
  const char *title=podcast ? rec_podcast_title(id) : !strcmp(id,"all") ? "All" :
    !strcmp(id,"unread") ? "Unread" : NULL;
  if (!reader && !title && (!strcmp(id,"history") || (podcast && rf_podcast_builtin(id)))) return 1;
  if (!reader && title) return rec_open(app,id,title,0,0) ? 1 : -1;
  if (!rf_rec_id(id)) return -1;

  const char *lookup;
  if (reader) lookup=podcast ?
    "SELECT h.active FROM rec_visible i JOIN rec_shows h ON h.stage=0 AND h.id=i.source AND h.known=1 WHERE i.id=?1" :
    "SELECT active FROM rec_visible WHERE id=?1 AND (active=1 OR source IN (SELECT id FROM rec_news_known WHERE stage=0))";
  else lookup=podcast ?
    "SELECT title FROM rec_shows WHERE stage=0 AND active=1 AND id=?1 "
      "UNION ALL SELECT title FROM rec_show_folders WHERE stage=0 AND id=?1 LIMIT 1" :
    "SELECT title FROM rec_sources WHERE stage=0 AND active=1 AND id=?1 "
      "UNION ALL SELECT title FROM rec_folders WHERE stage=0 AND id=?1 LIMIT 1";
  sqlite3_stmt *s=rec_query(&app->store,lookup,id);
  int found=s && sqlite3_step(s)==SQLITE_ROW;
  char name[RF_TITLE_SIZE]="";
  int active=0;
  if (found) {
    if (reader) active=sqlite3_column_int(s,0);
    else sqlite3_snprintf(sizeof name,name,"%!.128s",rec_column(s,0));
  }
  sqlite3_finalize(s);
  if (!found) return !app->sync.rec_absent && app->sync.rec.state==RF_CONNECTING ? 0 : -1;
  if (!reader) return rec_open(app,id,name,0,0) ? 1 : -1;
  if (!active) return rec_open(app,id,podcast ? "Episode notes" : "Article",1,0) ? 1 : -1;
  if (!rec_open(app,"all","All",0,0)) return -1;
  Pane *list=app->pane;
  int row=rec_collection_position(&app->store,list->thread,id,podcast);
  list->lv.pos=RF_CELL_HEIGHT*(double)SDL_max(0,row);
  rec_prepare(app);
  return rec_open(app,id,podcast ? "Episode notes" : "Article",1,0) ? 1 : -1;
}
// @relation(RF-SW-HELM-POD-001, scope=range_end)

static int navigation_continue(App *app,const RFRoute *r)
{
#ifdef RF_HELM_MEDIA
  if (rf_route_media(r->kind)) return media_link_continue(app);
#endif
  if (r->kind==LINK_REC_SCOPE || r->kind==LINK_ARTICLE || rf_route_podcast(r->kind))
    return navigation_rec(app,r);
  if (r->kind>=LINK_MAIL && r->kind<LINK_FLOOR) return navigation_mail(app,r);
  int result=rf_noc_link_result(app->noc);
  if (result<=0) return result;
  int ok=r->kind>=LINK_JOB ? navigation_floor(app,r) : navigation_room(app,r);
  return ok ? 1 : -1;
}

static int navigation_visible_url(App *app,char *url)
{
#ifdef RF_HELM_MEDIA
  if (app->player.open && !app->overlay.dismiss) return rf_route_format(&(RFRoute){.kind=LINK_REC_NOW},url);
#endif
  return navigation_url(&app->panes[app->leaf],url);
}

/* While restoring, intermediate panes are not new history entries. Explicit
 * local navigation and a newer fragment both supersede an outstanding read. */
static void navigation_tick(App *app)
{
  if (!app->navigation.read) return;
  char *url=app->navigation.buffer, *current=app->navigation.current;
  RFRoute *r=&app->navigation.target;
  int incoming=app->navigation.read(url,RF_URL_SIZE);
  int result=0;
  if (incoming) {
    rf_noc_worker_link(app->noc,NULL);
#ifdef RF_HELM_MEDIA
    media_link_cancel(app);
#endif
    app->navigation.pending=1;
    app->navigation.since=SDL_GetTicks();
    app->navigation.started=0;
    if (incoming<0 || !rf_route_parse(url,r)) r->kind=LINK_COUNT;
  } else if (!app->navigation.pending || app->navigation.started) {
    if (!navigation_visible_url(app,url)) return;
    if (strcmp(current,url)) {
      if (app->navigation.pending) {
        rf_noc_worker_link(app->noc,NULL);
#ifdef RF_HELM_MEDIA
        media_link_cancel(app);
#endif
      }
      app->navigation.pending=0;
      /* The agenda is one history stop, not a new entry per scrolled day. */
      int replace=app->panes[app->leaf].bunk.kind==LINK_DAY &&
        !strncmp(current,"/bunk/calendar/",15);
      if (app->panes[app->leaf].module==RF_FLOOR && app->panes[app->leaf].session_managed) {
        RFRoute before,after;
        if (rf_route_parse(current,&before) && rf_route_parse(url,&after) && before.kind==after.kind &&
            before.params[RF_PARAM_SCOPE]==after.params[RF_PARAM_SCOPE] && !strcmp(before.from_stats,after.from_stats) &&
            !memcmp(before.id,after.id,sizeof before.id))
          replace=1;
      }
      app->navigation.write(url,replace);
      strcpy(current,url);
    }
  }
  if (!app->navigation.pending) return;
  if (r->kind==LINK_COUNT || SDL_GetTicks()-app->navigation.since>60000u) result=-1;
#ifdef RF_HELM_MEDIA
  if (result<0 && app->navigation.started && rf_route_media(r->kind) && app->pane->media) {
    media_link_cancel(app);
    app->pane->media->resolving=0;
    app->pane->media->resolved=RF_MEDIA_OFFLINE;
    app->pane->media->valid=0;
    app->dirty=1;
    result=1;
  }
#endif
  if (!app->navigation.started) {
    if (app->captured || app->pane->mail.pending ||
        (!rf_route_media(r->kind) && rf_noc_worker_busy(app->noc))) return;
#ifdef RF_HELM_MEDIA
    if (app->player.open) {
      /* Browser Back to the presenting route preserves its scroll position. */
      if (!result && navigation_url(&app->panes[app->leaf],current) && !strcmp(current,url)) {
        app->navigation.pending=0;
        dismiss_presentation(app,ELEM_PLAYER_DONE,SDL_GetTicks());
        return;
      }
      player_done(app);
    }
#endif
    if (!result && r->kind>=LINK_JOB && r->kind<=LINK_STATS) {
      for (int i=app->leaf-1;i>=CHAT_DEPTH;--i) {
        Pane *ancestor=&app->panes[i];
        char prior[RF_URL_SIZE];
        if (ancestor->session_managed && !ancestor->access.removed && navigation_url(ancestor,prior) && !strcmp(prior,url)) {
          app->pane=&app->panes[app->leaf];
          if (go(app,i)) {
            app->navigation.pending=app->sync_open=0;
            strcpy(current,url);
            select_screen(app);
            return;
          }
        }
      }
    }
    /* Browser Back to an existing reader retains its exact scroll inset.
     * A link to a different object still rebuilds from authoritative IDs. */
    if (!result && r->kind>=LINK_BUNK && app->leaf>=WORKSPACE_DEPTH &&
        app->panes[LIST].module==RF_BUNK) {
      /* Forward after Back keeps even a multi-day occurrence on the day
       * it came from. Only reuse the exact prior choice in this reader. */
      BunkView *parent=&app->pane->bunk;
      if (app->leaf==WORKSPACE_DEPTH && parent->panel==BUNK_MAIN &&
          ((parent->kind==LINK_CONTACTS && r->kind==LINK_CONTACT) ||
           (parent->kind==LINK_DAY && r->kind==LINK_OCCURRENCE)) &&
          !strcmp(parent->selected,r->id[0]) && bunk_open(app,r->kind,r->id[0])) {
        app->navigation.pending=app->sync_open=0;
        strcpy(current,url);
        return;
      }
      for (int i=app->leaf-1;i>=LIST;i--) {
        if (navigation_url(&app->panes[i],current) && !strcmp(current,url) && go(app,i)) {
          app->navigation.pending=app->sync_open=0;
          select_screen(app);
          return;
        }
      }
    }
    if (app->leaf!=HOME && !go(app,HOME)) {
      app->navigation.pending=0;
      app->navigation.write(current,1);
      return;
    }
    app->sync_open=0;
    app->pane->notice=NULL;
    select_screen(app);
    app->navigation.started=1;
    if (!result) result=navigation_start(app,r);
  } else if (!result) result=navigation_continue(app,r);
  if (result<0) {
    rf_noc_worker_link(app->noc,NULL);
    if (app->leaf!=HOME && go(app,HOME)) select_screen(app);
    app->pane->notice="Link unavailable";
    app->pane->toast[0]=0;
    app->dirty=1;
  }
  if (result) app->navigation.pending=0;
  if (navigation_visible_url(app,current) && result>0) app->navigation.write(current,1);
}
// @relation(RF-SW-HELM-018, scope=range_end)
#endif
