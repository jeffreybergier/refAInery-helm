#ifndef HELM_CONTROLS_H
#define HELM_CONTROLS_H

/* Private screen declarations. Paint and input both evaluate these against
 * the current pane. Only the live pane participates in input. */
static RFControls paint_pass(App *app, int dx)
{
  return (RFControls){ .paint = &app->ui, .dx = dx,
    .pressed = app->pane->pressed, .hover = app->pane->hover };
}

static void list_controls(App *app, RFControls *pass)
{
  Pane *p = app->pane;
  if (sessions_mode(app)) {
    rf_button(pass, ELEM_SCOPE, chip_box(app, 0), p->q.scope == RF_SCOPE_MANAGED ? "RUNS" : "PI");
    rf_button(pass, ELEM_SORT, chip_box(app, 1), p->q.sort == RF_SORT_SUBMITTED ? "SUBMIT" :
              p->q.sort == RF_SORT_UPDATED ? "UPDATED" : "OLDEST");
    rf_button(pass, ELEM_UNREAD, chip_box(app, 2), p->q.unread ? "UNREAD" : "ALL");
    rf_button(pass, ELEM_FIND, chip_box(app, 3), p->search_on ? "CLOSE" : "FIND");
    if (p->search_on)
      rf_control(pass, (RFControl){ .id = ELEM_SEARCH, .frame = search_box(app),
        .style = RF_SEARCH, .placeholder = !p->search[0],
        .title = p->search[0] ? p->search : "Search sessions" });
  } else if (service_filter_on(app)) {
    for (int i = 0; i < 4; ++i)
      rf_control(pass, (RFControl){ .id = ELEM_SERVICE0 + i, .frame = chip_box(app, i),
        .title = service_labels[i], .style = RF_COMPACT,
        .selected = !strcmp(p->service, service_values[i]) });
  }
  if (app->writable && p->module == RF_FLOOR)
    rf_button(pass, ELEM_GOAL, (SDL_Rect){ 17, app->height - FOOT + 25, 125, 34 }, "New goal");
}

static void composer_controls(App *app, RFControls *pass, RFModule module, int live)
{
  Pane *p = app->pane;
  const char *prompt = module == RF_MESS ? "Write a message" :
    app->networked && !p->thread[0] ? "Write a goal" :
    p->steer ? "Steer instruction" : p->session_managed ? "Write a reply" : "Write a follow-up";
  char preview[RF_TEXT_SIZE];
  if (live && p->artwork[0]) prompt = "Sticker attached";
  else if (live && p->writing) {
    SDL_Rect box = composer_box(app);
    size_t caret = edit_preview(&p->edit, p->draft, box.w, p->composition, preview);
#ifdef __EMSCRIPTEN__
    if (pass->paint && app->text_pane == p)
      rf_web_ime_rect(preview, caret, pane_x(app, DETAIL) + box.x, box.y,
                      box.w, app->viewport_w, app->height);
#else
    (void)caret;
#endif
    prompt = preview;
  } else if (live && p->draft[0]) prompt = p->draft;
  rf_control(pass, (RFControl){ .id = ELEM_COMPOSER, .frame = composer_box(app),
    .title = prompt, .style = RF_FIELD, .disabled = !!p->artwork[0] });
  rf_control(pass, (RFControl){ .id = ELEM_QUEUE, .frame = queue_box(app),
    .title = module == RF_MESS ? "Send" : "Queue", .disabled = !live || !compose_ready(app) });
}

static void screen_controls(App *app, RFControls *pass, Screen screen, RFModule module, int live)
{
  Pane *p = app->pane;
  if (screen == HOME) {
    if (live) rf_button(pass, ELEM_FINISH, finish_box(app), "Switch finish");
    return;
  }
  rf_control(pass, (RFControl){ .id = ELEM_BACK, .frame = back_box(),
    .title = "< Back", .style = RF_NAVIGATION });
  if (!live) {
    if (screen == DETAIL && !app->networked && !p->view_root[0])
      composer_controls(app, pass, module, 0);
    return;
  }
  if (screen == LIST) {
    list_controls(app, pass);
    return;
  }
  if (tools_visible(app)) {
    if (!p->request_only) {
      int w = (app->width - 28) / 4;
      char tier[32];
      snprintf(tier, sizeof tier, p->tier_pending ? "Tier %d…" : "Tier %d", p->tier_pending ? p->tier_pending : p->tier);
      rf_control(pass, (RFControl){ .id = ELEM_TIER, .frame = {16, 96, w - 4, 34},
        .style = RF_COMPACT, .title = tier, .disabled = !!p->tier_pending });
      rf_button(pass, ELEM_ORDER, (SDL_Rect){16 + w, 96, 2*w - 4, 34}, p->newest ? "Newest first" : "Oldest first");
      rf_button(pass, ELEM_TOOL0 + 3, (SDL_Rect){16 + 3*w, 96, w - 4, 34}, "Stats");
    }
    static const char *const names[] = { "READ", "WRAP", "CANCEL", "STATS", "STEER" };
    for (int i = 0; app->writable && i < 5; ++i) {
      if (i == 3 || (p->request_only && i != 1 && i != 2)) continue;
      if ((i == 1 && !p->can_wrap) || (i == 2 && !p->can_cancel) ||
          (i == 4 && !p->steer && (!p->can_queue || !p->can_cancel ||
                                   strncmp(p->agent_id, "agent-", 6)))) continue;
      rf_control(pass, (RFControl){ .id = ELEM_TOOL0 + i, .frame = tool_box(app, i),
        .title = i == 2 && p->cancel_armed ? "CONFIRM" : names[i],
        .style = RF_TOOL, .selected = i == 4 && p->steer });
    }
  }
  if (p->view_root[0]) return;
  if (!app->networked || (app->writable && p->can_queue))
    composer_controls(app, pass, module, 1);
  if (app->writable && p->can_queue && module == RF_MESS && !p->picker_view)
    rf_button(pass, p->artwork[0] ? ELEM_PICKERCLEAR : ELEM_PICKER,
              picker_open_box(app), p->artwork[0] ? "CLEAR" : "PACKS");
}

static int modal_controls(App *app, RFControls *pass)
{
  Pane *p = app->pane;
  if (p->reader.text) {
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
    SDL_Rect close = stats_close_box(app);
    rf_button(pass, ELEM_STATCLOSE, close, "CLOSE");
    if (p->stats_first) rf_button(pass, ELEM_PREV, (SDL_Rect){24, close.y, 72, 30}, "Prev");
    if (p->stats_first + stats_capacity(app) < (int)p->stats_n)
      rf_button(pass, ELEM_NEXT, (SDL_Rect){app->width - 96, close.y, 72, 30}, "Next");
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
