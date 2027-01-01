#ifndef HELM_CONTROLS_H
#define HELM_CONTROLS_H

/* Private screen declarations. Paint and input both evaluate these against
 * the current pane. Only the live pane participates in input. */
static RFControls paint_pass(App *app, int dx)
{
  return (RFControls){ .paint = &app->ui, .dx = dx,
    .pressed = app->pane->pressed, .hover = app->pane->hover };
}

static const char *const scope_titles[] = {
  [RF_SCOPE_MANAGED] = "Goals", [RF_SCOPE_PI] = "Pi", [RF_SCOPE_ALL] = "All"
};
static const char *const sort_titles[] = { [RF_SORT_NEWEST] = "Newest", [RF_SORT_OLDEST] = "Oldest" };

static void list_controls(App *app, RFControls *pass)
{
  Pane *p = app->pane;
  if (sessions_mode(app)) {
    rf_control(pass, (RFControl){ .id = ELEM_SCOPE, .frame = chip_box(app, 0),
      .style = RF_SELECTOR, .selected = p->list_menu == ELEM_SCOPE,
      .title = scope_titles[p->q.scope] });
    rf_control(pass, (RFControl){ .id = ELEM_SORT, .frame = chip_box(app, 1),
      .style = RF_SELECTOR, .selected = p->list_menu == ELEM_SORT,
      .title = sort_titles[p->q.sort] });
    rf_control(pass, (RFControl){ .id = ELEM_UNREAD, .frame = chip_box(app, 2),
      .style = RF_CHECKBOX, .selected = p->q.unread, .title = "Unread" });
    rf_button(pass, ELEM_FIND, chip_box(app, 3), p->search_on ? "Close" : "Find");
    if (p->search_on) {
      const char *title = p->search[0] ? p->search : "Search sessions";
#ifdef RF_PLATFORM_EDITOR
      if (app->text_pane == p) title = ""; /* The editor paints text and placeholder. */
#endif
      rf_control(pass, (RFControl){ .id = ELEM_SEARCH, .frame = search_box(app),
        .style = RF_SEARCH, .placeholder = !p->search[0], .title = title });
    }
  }
}

#include "composer_controls.h"

/* Keep a generous hit box and a semantic title even though only the icon
 * is painted. Rightmost slot is reserved for close on desktop panels. */
static void header_button(App *app, RFControls *pass, int slot, int id, const char *title)
{
  SDL_Rect box = header_icon(app,slot);
  RFState state = rf_control(pass,(RFControl){.id=id,.frame=box,.style=RF_CUSTOM,.title=title});
  if (!pass->paint) return;
  int x = box.x+22+pass->dx, y = box.y+22;
  const RFTheme *t = app->theme;
  SDL_Color bg = state == RF_STATE_NORMAL ? t->soot : t->plate;
  SDL_Color ink = id == ELEM_BACK && state == RF_STATE_NORMAL ? t->dim : t->brass;
  if (state != RF_STATE_NORMAL) rf_icon(&app->ui,RF_ICON_DISC,x,y,bg);
  RFIcon icon = RF_ICON_CLOSE;
  if (id == ELEM_FINISH) icon = t == &rf_cleanroom ? RF_ICON_MOON : RF_ICON_SUN;
#ifdef RF_HELM_MEDIA
  if (id == ELEM_MEDIA_NOW)
    icon = app->media_state == RF_MEDIA_SESSION_PAUSED ? RF_ICON_PAUSE : RF_ICON_PLAY;
#endif
  rf_icon(&app->ui,icon,x,y,ink);
}

static int now_playing_visible(const App *app)
{
#ifdef RF_HELM_MEDIA
  return app->media_recent;
#else
  (void)app;
  return 0;
#endif
}

#include "mail_toolbar.h"

static SDL_Rect heading_box(const App *app)
{
  int left=app->multi ? 20 : back_box().w+4;
  int right=app->multi ? 58 : 12;
  if (global_header(app)) right+=46*(1+!!app->networked+now_playing_visible(app));
  return (SDL_Rect){left,0,app->width-left-right,NAV_BAR_H};
}

static void screen_controls(App *app, RFControls *pass, Screen screen, RFModule module, int live)
{
  Pane *p = app->pane;
  int slot=app->multi && screen!=HOME;
  if (live && global_header(app)) {
    header_button(app,pass,slot++,ELEM_FINISH,
                  app->theme == &rf_cleanroom ? "Use After Hours" : "Use Cleanroom");
    if (now_playing_visible(app)) header_button(app,pass,slot++,ELEM_MEDIA_NOW,"Now Playing");
    if (app->networked) {
      SDL_Rect box=header_icon(app,slot);
      rf_control(pass,(RFControl){.id=ELEM_SYNC,.frame=box,.style=RF_CUSTOM,.title="Sync Status"});
      if (pass->paint) sync_mark(app,app->sync_level,box.x+22+pass->dx,box.y+22);
    }
  }
  if (screen == HOME) return;
  if (app->multi) header_button(app,pass,0,ELEM_BACK,
    screen == LIST && p->workspace!=MAIL_READ ? "Close list" : "Close detail");
  else rf_control(pass, (RFControl){ .id = ELEM_BACK, .frame = back_box(),
    .title = "< Back", .style = RF_NAVIGATION });
  if (!live) {
    if (screen == DETAIL && !app->networked && !p->view_root[0])
      composer_controls(app, pass, module, 0);
    return;
  }
  SDL_Rect heading=heading_box(app);
  if (heading.w>0) rf_control(pass,(RFControl){.id=ELEM_HEADING,.frame=heading,.style=RF_CUSTOM,.title="Show full title"});
  if (screen == LIST) {
#ifdef RF_NOC_CLIENT
    if (module==RF_BUNK) { bunk_controls(app,pass,p,list_top(app),list_height(app)); return; }
    if (module==RF_REC) { rec_controls(app,pass); return; }
#endif
    if (p->workspace==MAIL_READ) { mail_controls(app,pass); return; }
    list_controls(app, pass);
    if (composer_allowed(app,p)) {
      SDL_Rect create=search_box(app),tools=create;
      tools.w=SDL_min(108,create.w/3); tools.x+=create.w-tools.w;
      create.w-=tools.w+6;
      rf_button(pass,ELEM_NEW_GOAL,create,"New Goal");
      rf_button(pass,ELEM_F_CONFIG,tools,"Manage");
    }
    return;
  }
  if (floor_controls(app)) floor_timeline(app,pass);
  else if (tools_visible(app)) {
    static const char *const tiers[]={"View","Goal","Chat","Activity","Thinking"};
    const char *view=p->tier_pending ? "View…" : p->access.tip ? "Pinned" : tiers[p->tier>=1 && p->tier<=4 ? p->tier : 0];
    const char *labels[] = {view, "Agents", "Stats", "More"};
    const int ids[] = {ELEM_TIER, ELEM_AGENTS, ELEM_TOOL0+3, ELEM_MORE};
    for (int i=0;i<4;++i)
      rf_control(pass,(RFControl){.id=ids[i], .frame=chip_box(app,i), .title=labels[i], .style=i ? RF_BUTTON : RF_COMPACT,
        .disabled=(i!=3 && p->request_only) || (i==0 && p->tier_pending)});
  }
  if (p->view_root[0]) return;
  if (composer_allowed(app, p))
    composer_controls(app, pass, module, 1);
}

#include "floor_panel.h"
#include "dashboard.h"

#include "presentation_controls.h"

#ifdef RF_HELM_MEDIA
static void player_rate_menu(App *app,RFControls *pass,double rate)
{
  char labels[PLAYER_RATES][16];
  RFMenuItem items[PLAYER_RATES];
  for (int i=0;i<PLAYER_RATES;++i) {
    double value=(i+2)*.25;
    snprintf(labels[i],sizeof labels[i],"%g×",value);
    items[i]=(RFMenuItem){.id=ELEM_PLAYER_RATE_OPTION+i,.title=labels[i],.checked=rate==value};
  }
  RFMenu menu={.items=items,.count=PLAYER_RATES,.focus=app->player.rate_focus,.mode=MENU_SINGLE,.fullscreen=1};
  choice_menu(app,pass,player_rate_box(app),&menu,144);
}
#endif

static SDL_Rect agent_search_box(const App *app)
{
  SDL_Rect s=sheet_bounds(app);
  return (SDL_Rect){s.x+10,s.y+58,s.w-20,36};
}
static int agent_capacity(const App *app)
{ return (int)fmax(1,(sheet_bounds(app).h-78-(app->pane->session_managed ? 78 : 0))/RF_CELL_HEIGHT); }
static int agent_member(const Pane *p,int slot)
{
  if (!slot || !p->search[0]) return slot;
  return p->smodel.children[p->agent_begin+slot-1].roster_index;
}

static void session_menu(App *app, RFControls *pass)
{
  Pane *p = app->pane;
  SDL_Rect s=sheet_bounds(app);
  if (p->agents_open) {
    sheet_header(app,pass,"Agents",ELEM_MENU_CLOSE);
    if (p->session_managed) {
      rf_control(pass,(RFControl){.id=ELEM_SEARCH,.frame=agent_search_box(app),.style=RF_SEARCH,
        .title=*p->search ? p->search : "Name, Number or Assignment",.placeholder=!*p->search});
      floor_chip(pass,(RFControl){.id=ELEM_ALL_AGENTS,.frame={s.x+6,s.y+s.h-46,100,38},
        .title="All Agents"},12,CHIP_ACTION);
      floor_chip(pass,(RFControl){.id=ELEM_F_AGENT,.frame={s.x+110,s.y+s.h-46,s.w-116,38},
        .title="Selected Agent Progress"},12,CHIP_ACTION);
    }
    int cap=agent_capacity(app),shift=p->presentation.touch.shift;
    int top=s.y+(p->session_managed ? 100 : 68);
    if (!body_begin(app,pass,(SDL_Rect){s.x,top,s.w,cap*RF_CELL_HEIGHT})) return;
    if (!p->agent_count && pass->paint) rf_label(&app->ui,"No participants available",s.x+16,top+12-shift,s.w-32,1,RF_DETAIL);
    if (p->agent_count==1 && *p->search && pass->paint) rf_label(&app->ui,"No Matching Delegates",s.x+16,top+64,s.w-32,1,RF_CAPTION);
    for (int i=cap+(shift>0)-1;i>=0;i--) {
      int slot=i ? i+p->agent_first : 0;
      if (slot>=p->agent_count) continue;
      int n=agent_member(p,slot);
      const RFUnit *root = &p->smodel.units[p->agent_root];
      const RFUnitChild *child = n ? &p->smodel.children[p->agent_begin+n-1] : NULL;
      int indent = child ? (int)fmin(3,child->depth)*12 : 0;
      const char *key = child ? child->key : root->session_key;
      int selected = !strcmp(key,p->thread) && (!p->session_managed || p->lead_only);
      SDL_Rect box = {s.x+indent,top+i*RF_CELL_HEIGHT-(i ? shift : 0),s.w-indent,RF_CELL_HEIGHT};
      RFState state = rf_control(pass,(RFControl){.id=ELEM_AGENT+i,.frame=box,.style=RF_CUSTOM,.selected=selected});
      if (!pass->paint) continue;
      char name[RF_TITLE_SIZE],status[RF_TITLE_SIZE],label[196];
      floor_task_title(name,child ? child->participant : root->participant);
      floor_task_title(status,child ? child->status : root->status);
      snprintf(label,sizeof label,"%.62s · %.60s · %.60s",*name ? name : "Agent",status,child ? child->agent : "Lead");
      char assignment[RF_TITLE_SIZE];
      floor_task_title(assignment,child ? child->title : root->title);
      rf_cell_draw(pass->paint,box,(RFCell){.style=RF_CELL_SUBTITLE,.image=CELL_AGENT,
        .title=label,.subtitle=assignment,.selected=selected,
        .accessory=selected ? CELL_CHECK : CELL_PLAIN},state);
    }
    body_end(app,pass);
  } else conversation_actions(app,pass);
}

static RFMenu floor_menu(const Pane *p,RFMenuItem items[RF_ROOT_LIMIT])
{
  static const char *const tiers[]={"1 · Goal","2 · Chat","3 · Activity","4 · Thinking"};
  int scope=p->list_menu==ELEM_SCOPE;
  int current=p->tier_open ? p->tier-1 : scope ? (int)p->q.scope : (int)p->q.sort;
  const char *const *names=p->tier_open ? tiers : scope ? scope_titles : sort_titles;
  int count=menu_count(p);
  for (int i=0;i<count;++i)
    items[i]=(RFMenuItem){.id=menu_base(p)+i,.checked=i==current,.title=names[i]};
  return (RFMenu){.items=items,.count=count,.focus=p->menu_focus,.mode=MENU_SINGLE};
}

#include "goal_controls.h"

#ifdef RF_HELM_MEDIA
static void rec_confirmation(App *app,RFControls *pass)
{
  Pane *p=app->pane;
  int storage=p->workspace==REC_MEDIA,choice=p->rec.confirm;
  int seen=choice==ELEM_REC_READ;
  const char *verb=storage ? "Remove" : p->rec.podcast ? (seen ? "Mark Played" : "Mark Unplayed") :
    seen ? "Mark Read" : "Mark Unread";
  int w=SDL_min(336,app->width-32),h=194;
  SDL_Rect box={(app->width-w)/2,(app->height-h)/2,w,h};
  if (pass->paint) {
    char title[128],message[256];
    if (storage) {
      char amount[32];
      storage_size(amount,p->media->confirmed.bytes[choice]);
      snprintf(title,sizeof title,"Remove %s?",choice==RF_STORAGE_AUDIO || choice==RF_STORAGE_REC_AUDIO ? "podcast audio" : "YouTube videos");
      snprintf(message,sizeof message,"Free %s on %s. Keep notes and playback progress.",amount,
        choice>=RF_STORAGE_REC_NEWS ? "the REC server" : "this device");
    } else {
      snprintf(title,sizeof title,"Mark %d %s%s %s?",p->rec.affected,p->rec.podcast ? "episode" : "article",
        p->rec.affected==1 ? "" : "s",p->rec.podcast ? (seen ? "played" : "unplayed") : seen ? "read" : "unread");
      sqlite3_snprintf(sizeof message,message,"Collection: %!.60s",p->title);
    }
    surface(app,box,4,0);
    rf_center_label(&app->ui,(SDL_Rect){box.x,box.y+9,w,30},title,17,app->theme->ink);
    rf_label(&app->ui,message,box.x+16,box.y+44,w-32,2,RF_DETAIL);
    rf_fill(app->renderer,(SDL_Rect){box.x,box.y+104,w,1},app->theme->edge);
  }
  SDL_Rect row={box.x+4,box.y+106,w-8,44};
  action_row(app,pass,row,ELEM_VIDEO_CONFIRM,verb,storage,0);
  row.y+=44;
  action_row(app,pass,row,ELEM_VIDEO_DISMISS,"Cancel",0,0);
}

static void video_dialog(App *app,RFControls *pass)
{
  const RFMediaVideo *video=&app->pane->media->target;
  RFVideoState state=rf_video_state(video);
  int failed=state==VIDEO_FAILED, active=state==VIDEO_ACTIVE;
  RFMediaRequest request;
  int enabled=video_request(video,app->media_status.access,0,&request);
  int w=SDL_min(336,app->width-32),h=106+(failed ? 3 : 2)*44;
  SDL_Rect box={(app->width-w)/2,(app->height-h)/2,w,h};
  if (pass->paint) {
    surface(app,box,4,0);
    const char *title=failed ? "Download failed" : active ? "Cancel download?" : "Download video?";
    rf_center_label(&app->ui,(SDL_Rect){box.x,box.y+9,w,30},title,18,app->theme->ink);
    const char *message=video->label.title[0] ? video->label.title : "Untitled video";
    char detail[256];
    if (failed) {
      int remote=rf_video_rec_failure(video);
      const RFVideoJob *job=remote ? &video->rec : &video->device;
      const char *reason=job->failure==RF_MEDIA_JOB_NO_SPACE ? "Not enough storage" : media_failure_text(job->failure,job->error);
      snprintf(detail,sizeof detail,"%s: %s",remote ? "REC" : "HELM",reason ? reason : "Download interrupted");
      message=detail;
    } else if (!enabled) message="Download unavailable";
    rf_label(&app->ui,message,box.x+16,box.y+46,w-32,2,RF_DETAIL);
    rf_fill(app->renderer,(SDL_Rect){box.x,box.y+104,w,1},app->theme->edge);
  }
  SDL_Rect row={box.x+4,box.y+106,w-8,44};
  action_row(app,pass,row,ELEM_VIDEO_CONFIRM,failed ? "Retry" : active ? "Cancel Download" : "Download",
             active,!enabled || app->media_ticket);
  if (failed) {
    row.y+=44;
    action_row(app,pass,row,ELEM_VIDEO_DELETE,"Delete Download",1,app->media_ticket ||
      (!video_can_cancel(video) && !rf_video_rec_failure(video)));
  }
  row.y+=44;
  action_row(app,pass,row,ELEM_VIDEO_DISMISS,active ? "Keep Downloading" : "Cancel",0,0);
}
#endif

static int modal_controls(App *app, RFControls *pass)
{
  Pane *p = app->pane;
#ifdef RF_HELM_MEDIA
  if (p->rec.confirm) { rec_confirmation(app,pass); return 1; }
  if (p->video_dialog) { video_dialog(app,pass); return 1; }
#endif
  if (p->goal_open) {
    goal_controls(app,pass);
  } else if (p->failed_operation[0]) {
    failed_confirmation(app,pass);
  } else if (p->cancel_armed || p->mail.confirming) {
    confirmation(app,pass);
  } else if (p->image_sources || p->confirm_image) {
    int w=SDL_min(336,app->width-24);
    SDL_Rect b={(app->width-w)/2,app->height-158,w,146};
    if (pass->paint) surface(app,b,6,0);
    SDL_Rect row={b.x+4,b.y+4,w-8,46};
    if (p->image_sources) action_row(app,pass,row,ELEM_LIBRARY,"Photo Library",0,0);
    else if (pass->paint) rf_center_label(&app->ui,row,"Preview unavailable",14,app->theme->ink);
    row.y+=46;
    if (p->image_sources) action_row(app,pass,row,ELEM_FILE,"Choose File",0,0);
    else action_row(app,pass,row,ELEM_IMAGE_CONFIRM,"Send without preview",0,!compose_ready(app));
    row.y+=46;
    action_row(app,pass,row,ELEM_IMAGE_CANCEL,"Cancel",0,0);
  } else if (p->review_image) {
    SDL_Rect frame={0,0,app->width,app->height};
    if (pass->paint) rf_fill(app->renderer,frame,app->theme->soot);
    if (modal_body_begin(app,pass,frame,"Photo",ELEM_PHOTO_DONE,0,0,NULL) && pass->paint) {
      char info[64]; photo_label(&p->photo_draft,info);
      frame.y=NAV_BAR_H; frame.h-=NAV_BAR_H+46;
      if (photo_available(app)) photo_paint(app,frame);
      else rf_center_label(&app->ui,frame,"Preview unavailable",15,app->theme->ink);
      rf_center_label(&app->ui,(SDL_Rect){0,app->height-44,app->width,44},
        p->photo_draft.allowed ? info : "Photo sending no longer permitted",14,app->theme->dim);
      body_end(app,pass);
    }
  } else if (p->photo[0] || p->mail.image) {
    SDL_Rect frame={0,0,app->width,app->height};
    if (pass->paint) rf_fill(app->renderer,frame,app->theme->soot);
    else rf_control(pass,(RFControl){.id=ELEM_PHOTO_DONE,.frame=frame,.style=RF_CUSTOM});
    const char *title=p->mail.image ? p->mail.filename : *p->title ? p->title : "Photo";
    if (modal_body_begin(app,pass,frame,title,ELEM_PHOTO_DONE,0,ELEM_PHOTO_FIT,NULL) && pass->paint) {
      int shift=p->presentation.touch.shift;
      frame.y=NAV_BAR_H-shift; frame.h-=NAV_BAR_H+6;
      int loaded=0;
      if (p->mail.image) {
        int w=0,h=0;
        SDL_QueryTexture(p->mail.image,NULL,NULL,&w,&h);
        SDL_Rect dest=photo_rect(&p->zoom,frame,w,h);
        loaded=SDL_RenderCopy(app->renderer,p->mail.image,NULL,&dest)==0 ? 1 : -1;
      } else {
#ifdef RF_NOC_CLIENT
        loaded=chat_image_at(app,p->thread,p->photo,RF_PHOTO_FULL,frame,&p->zoom);
#endif
        if (loaded<=0) loaded=chat_image_at(app,p->thread,p->photo,-1,frame,&p->zoom);
      }
      if (!loaded) chat_image_loading(app,frame);
      else if (loaded<0) rf_label(&app->ui,"Image unavailable",24,app->height/2-shift,260,1,RF_NOTE);
      body_end(app,pass);
    }
  } else if (p->list_menu || p->tier_open) {
    RFMenuItem items[RF_ROOT_LIMIT];
    RFMenu menu=floor_menu(p,items);
    SDL_Rect anchor=chip_box(app,p->list_menu==ELEM_SORT);
    choice_menu(app,pass,anchor,&menu,p->tier_open ? 252 : 174);
  } else if (p->reader.text) {
    int review=!!p->mail.token[0],busy=review && p->mail.pending;
    int w=app->width,h=reader_height(app);
    int exposed=layer_exposed_height(app,&p->presentation);
    if (pass->paint && !exposed) return 1;
    const char *title=p->reply_open ? "Quote" :
      !review ? (*p->reader.sender ? p->reader.sender : "Message") :
      p->mail.draft && p->mail.draft->forward ? "Review Forward" : "Review Reply";
    if (pass->paint) rf_fill(app->renderer,(SDL_Rect){0,0,w,app->height},app->theme->soot);
    if (modal_body_begin(app,pass,(SDL_Rect){0,0,w,h},title,review ? ELEM_MAIL_CANCEL : ELEM_CLOSE_TEXT,
                         busy,p->reader.quote[0] ? ELEM_QUOTE : 0,review || p->reply_open ? p->title : NULL)) {
      if (pass->paint) reader_draw(app,&p->reader,w,h,exposed);
      body_end(app,pass);
    }
    if (p->reader.pages>1 && (!pass->paint || h<exposed)) {
      int page=p->reader.page+1;
      if (pass->paint) {
        char label[32]; snprintf(label,sizeof label,"%d / %d",page,p->reader.pages);
        rf_fill(app->renderer,(SDL_Rect){0,h,w,64},app->theme->plate);
        rf_center_label(&app->ui,(SDL_Rect){88,h,w-176,64},label,14,app->theme->ink);
      }
      rf_header_action(pass,ELEM_FILE_PREV,(SDL_Rect){8,h+10,80,44},"Previous",page==1);
      rf_header_action(pass,ELEM_FILE_NEXT,(SDL_Rect){w-88,h+10,80,44},"Next",page==p->reader.pages);
    }
    if (pass->paint && review && h<exposed) {
      rf_fill(app->renderer,(SDL_Rect){0,h,w,64},app->theme->plate);
      rf_label(&app->ui,p->notice ? p->notice : "Done returns to your draft",16,h+22,w-126,1,RF_DETAIL);
    }
    if (review && (!pass->paint || h<exposed)) rf_header_action(pass,ELEM_MAIL_CONFIRM,(SDL_Rect){w-104,h+10,96,44},"Queue",busy || !mail_writable(app,p));
  } else if (p->panel.section) {
    floor_panel(app,pass);
  } else if (p->stats_open) {
    dashboard(app,pass);
  } else if (p->agents_open || p->more_open) {
    session_menu(app,pass);
  } else if (p->reply_open) {
    sheet_header(app,pass,"QUOTED MESSAGE",ELEM_REPLYCLOSE);
    SDL_Rect s=sheet_bounds(app);
    if (pass->paint) {
      rf_label(&app->ui,p->reply_author,s.x+16,s.y+68,s.w-32,1,RF_SIGNAL);
      rf_label(&app->ui,p->reply_body,s.x+16,s.y+94,s.w-32,6,RF_NOTE);
    }
    long replies = reply_thread_count(app);
    int span=replies>0 ? (s.w-36)/2 : s.w-32;
    rf_button(pass,ELEM_QUOTE_TEXT,(SDL_Rect){s.x+16,s.y+s.h-54,span,44},"Read quote");
    if (replies > 0) {
      char title[32];
      (void)snprintf(title, sizeof title, "REPLIES %ld", replies);
      rf_button(pass,ELEM_THREADOPEN,(SDL_Rect){s.x+s.w-16-span,s.y+s.h-54,span,44},title);
    }
  } else if (p->picker_view) {
    pack_sheet(app,pass);
  } else return 0;
  return 1;
}

/* Return true when a modal consumes the query, even on empty space. */
static int query_controls(App *app, RFControls *pass)
{
  Pane *p = app->pane;
  if (modal_controls(app, pass)) return 1;
  screen_controls(app, pass, p->screen, p->module, 1);
  if (p->screen == HOME) {
    for (int i = 0; i < room_count(app); ++i)
      rf_control(pass, (RFControl){ .id = room_element(i),
        .frame = card_box(app, i), .style = RF_CUSTOM });
  }
  return 0;
}
#endif
