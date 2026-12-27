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
  } else if (service_filter_on(app)) {
    for (int i = 0; i < SERVICE_COUNT; ++i)
      rf_control(pass, (RFControl){ .id = ELEM_SERVICE0 + i, .frame = chip_box(app, i),
        .title = service_labels[i], .style = RF_COMPACT,
        .selected = !strcmp(p->service, service_values[i]) });
  }
}

static void composer_controls(App *app, RFControls *pass, RFModule module, int live)
{
  Pane *p = app->pane;
  const char *prompt = module == RF_MESS ? "Write a message" :
    floor_list(p) ? "Describe a new goal…" :
    p->steer ? "Steer instruction" : p->session_managed ? "Write a reply" : "Write a follow-up";
  if (live && p->artwork[0]) prompt = "Sticker attached";
#ifdef RF_PLATFORM_EDITOR
  else if (live && p->writing) prompt = ""; /* Native text inside the SDL plate. */
#endif
  else if (live && p->draft[0]) prompt = p->draft;
  rf_control(pass, (RFControl){ .id = ELEM_COMPOSER, .frame = composer_box(app),
    .title = prompt, .style = RF_FIELD, .disabled = !!p->artwork[0] });
  rf_control(pass, (RFControl){ .id = ELEM_QUEUE, .frame = queue_box(app),
    .title = floor_list(p) ? "Goal" : p->steer ? "Steer" : "Send", .disabled = !live || !compose_ready(app) });
}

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
  SDL_Color ink = id == ELEM_FINISH || state != RF_STATE_NORMAL ? t->brass : t->dim;
  if (state != RF_STATE_NORMAL) rf_icon(&app->ui,RF_ICON_DISC,x,y,bg);
  RFIcon icon = id != ELEM_FINISH ? RF_ICON_CLOSE :
                t == &rf_cleanroom ? RF_ICON_MOON : RF_ICON_SUN;
  rf_icon(&app->ui,icon,x,y,ink);
}

static void theme_button(App *app, RFControls *pass, int slot)
{
  if (!global_header(app)) return;
  header_button(app,pass,slot,ELEM_FINISH,
                app->theme == &rf_cleanroom ? "Use After Hours" : "Use Cleanroom");
}

#include "mail_toolbar.h"

static void screen_controls(App *app, RFControls *pass, Screen screen, RFModule module, int live)
{
  Pane *p = app->pane;
  int slot=app->multi && screen!=HOME;
  if (live) theme_button(app,pass,slot);
  if (live && app->networked && global_header(app)) {
    SDL_Rect box=header_icon(app,slot+1);
    rf_control(pass,(RFControl){.id=ELEM_SYNC,.frame=box,.style=RF_CUSTOM,.title="Sync Status"});
    if (pass->paint) sync_mark(app,app->sync_level,box.x+22+pass->dx,box.y+22);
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
  if (screen == LIST) {
    if (p->workspace==MAIL_READ) { mail_controls(app,pass); return; }
    list_controls(app, pass);
    if (composer_allowed(app, p)) composer_controls(app, pass, module, 1);
    return;
  }
  if (tools_visible(app)) {
    const char *labels[] = {p->tier_pending ? "View…" : "View", "Agents", "Stats", "More"};
    const int ids[] = {ELEM_TIER, ELEM_AGENTS, ELEM_TOOL0+3, ELEM_MORE};
    for (int i=0;i<4;++i)
      rf_control(pass,(RFControl){.id=ids[i], .frame=chip_box(app,i), .title=labels[i],
        .disabled=(i!=3 && p->request_only) || (i==0 && p->tier_pending)});
  }
  if (p->view_root[0]) return;
  if (composer_allowed(app, p))
    composer_controls(app, pass, module, 1);
  if (packs_toolbar(app) && !p->picker_view) {
    SDL_Rect packs = toolbar_box(app), read = packs;
    read.x += read.w - SEND_WIDTH;
    read.w = SEND_WIDTH;
    packs.w -= SEND_WIDTH + SEND_GAP;
    rf_button(pass, p->artwork[0] ? ELEM_PICKERCLEAR : ELEM_PICKER,
              packs, p->artwork[0] ? "CLEAR" : "PACKS");
    int disabled = !p->read_target[0];
#ifdef RF_NOC_CLIENT
    disabled |= app->noc && rf_noc_worker_busy(app->noc);
#endif
    rf_control(pass,(RFControl){.id=ELEM_MESS_READ,.frame=read,.style=RF_BUTTON,
      .title="Read",.disabled=disabled});
  }
}

#include "dashboard.h"

static int agent_capacity(const App *app)
{ return (int)fmax(1, (app->height-144)/58); }

static void session_menu(App *app, RFControls *pass)
{
  Pane *p = app->pane;
  int w = app->width, bottom = app->height-54;
  if (pass->paint) {
    rf_fill(app->renderer,(SDL_Rect){0,0,w,app->height},app->theme->soot);
    rf_label(&app->ui,p->agents_open ? "Agents" : "Conversation",20,16,w-126,1,RF_NAV_TITLE);
    rf_label(&app->ui,p->title,20,51,w-40,1,RF_CAPTION);
  }
  theme_button(app,pass,app->multi);
  if (app->multi) header_button(app,pass,0,ELEM_MENU_CLOSE,"Close menu");
  if (p->agents_open) {
    int cap = agent_capacity(app);
    if (!p->agent_count && pass->paint) rf_label(&app->ui,"No participants available",22,90,w-44,1,RF_DETAIL);
    for (int i=0;i<cap && i+p->agent_first<p->agent_count;++i) {
      int n = i+p->agent_first;
      const RFUnit *root = &p->smodel.units[p->agent_root];
      const RFUnitChild *child = n ? &p->smodel.children[p->agent_begin+n-1] : NULL;
      int indent = child ? (int)fmin(3,child->depth)*12 : 0;
      const char *key = child ? child->key : root->session_key;
      int selected = !strcmp(key,p->thread);
      SDL_Rect box = {16+indent,78+i*58,w-32-indent,52};
      RFState state = rf_control(pass,(RFControl){.id=ELEM_AGENT+i,.frame=box,.style=RF_CUSTOM,.selected=selected});
      if (!pass->paint) continue;
      identity(app,box,state,"",1,0);
      const char *name = child ? child->participant : root->participant;
      char label[196];
      snprintf(label,sizeof label,"%s  ·  %s%s",*name ? name : "Agent",child ? child->agent : "Lead",selected ? "  ·  Viewing" : "");
      rf_label(&app->ui,label,box.x+52,box.y+6,box.w-60,1,selected ? RF_SIGNAL : RF_ACCENT);
      rf_label(&app->ui,child ? child->title : root->title,box.x+52,box.y+26,box.w-60,1,RF_DETAIL);
    }
    if (p->agent_first) rf_button(pass,ELEM_PREV,(SDL_Rect){16,bottom,80,36},"Prev");
    if (p->agent_first+cap<p->agent_count) rf_button(pass,ELEM_NEXT,(SDL_Rect){w-96,bottom,80,36},"Next");
  } else {
    int y = 78, step = (int)fmin(50,(bottom-y)/5);
    if (!p->request_only) {
      rf_button(pass,ELEM_ORDER,(SDL_Rect){20,y,w-40,step-4},p->newest ? "Newest first" : "Oldest first");
      y += step;
    }
    const char *names[] = {"Mark as read", "Wrap up", "Cancel goal", "", "Steer agent"};
    for (int i=0;app->writable && i<5;++i) {
      if (i==3 || (p->request_only && i!=1 && i!=2)) continue;
      if ((i==1 && !p->can_wrap) || (i==2 && !p->can_cancel) ||
          (i==4 && !p->steer && (!p->can_queue || !p->can_cancel || strncmp(p->agent_id,"agent-",6)))) continue;
      const char *title = i==2 && p->cancel_armed ? "Confirm cancellation" : i==4 && p->steer ? "Return to reply" : names[i];
      rf_button(pass,ELEM_TOOL0+i,(SDL_Rect){20,y,w-40,step-4},title);
      y += step;
    }
  }
  if (!app->multi) rf_button(pass,ELEM_MENU_CLOSE,(SDL_Rect){w/2-44,bottom,88,36},"Close");
}

static void list_choices(App *app, RFControls *pass)
{
  Pane *p = app->pane;
  int scope = p->list_menu == ELEM_SCOPE;
  SDL_Rect anchor = chip_box(app, scope ? 0 : 1);
  int count = scope ? 3 : 2;
  int width = anchor.w < 126 ? 126 : anchor.w;
  int top = anchor.y - 6 - count * 42;
  /* The backdrop consumes taps before any underlying row or composer. */
  if (!pass->paint) {
    rf_control(pass, (RFControl){ .id = ELEM_LIST_DISMISS,
      .frame = {0, 0, app->width, app->height}, .style = RF_CUSTOM });
  } else {
    rf_fill(app->renderer, (SDL_Rect){anchor.x-3, top-3, width+6, count*42+5}, app->theme->soot);
  }
  int current = scope ? (int)p->q.scope : (int)p->q.sort;
  int base = scope ? ELEM_SCOPE_OPTION : ELEM_SORT_OPTION;
  for (int i = 0; i < count; ++i) {
    rf_control(pass, (RFControl){ .id = base + i, .title = scope ? scope_titles[i] : sort_titles[i],
      .frame = {anchor.x, top + i*42, width, 40}, .selected = i == current });
  }
}

static int modal_controls(App *app, RFControls *pass)
{
  Pane *p = app->pane;
  if (p->list_menu) {
    list_choices(app, pass);
  } else if (p->reader.text) {
    int w = (app->width - 24) / 4, y = app->height - 50;
    if (p->reader.page) rf_button(pass, ELEM_PREV, (SDL_Rect){ 12, y, w - 4, 34 }, "Prev");
    size_t next = reader_page(&p->reader, app->width, app->height, NULL);
    if (p->reader.text[next]) rf_button(pass, ELEM_NEXT, (SDL_Rect){ 12 + w, y, w - 4, 34 }, "Next");
    if (p->reader.quote[0]) rf_button(pass, ELEM_QUOTE, (SDL_Rect){ 12 + 2*w, y, w - 4, 34 }, "Quote");
    rf_button(pass, ELEM_CLOSE_TEXT, (SDL_Rect){ 12 + 3*w, y, w - 4, 34 }, "Close");
  } else if (p->tier_open) {
    static const char *const labels[] = { "1 · Goal & reports", "2 · Conversation", "3 · Activity", "4 · Thinking" };
    for (int i = 0; i < 4; ++i)
      rf_control(pass, (RFControl){ .id = ELEM_TIER1 + i, .frame = {28, 72 + 44*i, app->width - 56, 38},
        .style = RF_BUTTON, .title = labels[i], .selected = p->tier == i + 1 });
    rf_button(pass, ELEM_TIER_CLOSE, (SDL_Rect){28, 250, app->width - 56, 36}, "Close");
  } else if (p->stats_open) {
    dashboard(app,pass);
    theme_button(app,pass,app->multi ? 1 : 2);
  } else if (p->agents_open || p->more_open) {
    session_menu(app,pass);
  } else if (p->reply_open) {
    rf_button(pass, ELEM_REPLYCLOSE, reply_close_box(), "CLOSE");
    long replies = reply_thread_count(app);
    if (replies > 0) {
      char title[32];
      (void)snprintf(title, sizeof title, "REPLIES %ld", replies);
      rf_button(pass, ELEM_THREADOPEN, reply_thread_box(), title);
    }
  } else if (p->picker_view) {
    size_t count = p->picker_view == 2 ? p->picker_assets_n : p->picker_packs_n;
    int cap = picker_row_cap(app);
    for (int i = 0; i < cap && (size_t)i < count; ++i)
      rf_control(pass, (RFControl){ .id = ELEM_ROWS + i,
        .frame = picker_row_box(i), .style = RF_CUSTOM });
    if (p->picker_view == 2) {
      if (!picker_pack_imported(app))
        rf_button(pass, ELEM_PICKERIMPORT, picker_import_box(app), "IMPORT");
      rf_button(pass, ELEM_PICKERBACK, picker_back_box(app), "BACK");
    }
    rf_button(pass, ELEM_PICKERCLOSE, picker_close_box(app), "CLOSE");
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
    for (int i = 0; i < 2; ++i)
      rf_control(pass, (RFControl){ .id = i ? ELEM_FLOOR : ELEM_MESS,
        .frame = card_box(app, i), .style = RF_CUSTOM });
  }
  return 0;
}
#endif
