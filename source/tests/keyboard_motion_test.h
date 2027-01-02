static SDL_Color composer_texture_ink(App *a,RFIcon icon)
{
  SDL_Color ink={0,0,0,255};
  CHECK(a->ui.icons[icon] && !SDL_GetTextureColorMod(a->ui.icons[icon],&ink.r,&ink.g,&ink.b));
  return ink;
}

/* Replay UIKit notifications on the shared renderer's clock. */
// @relation(RF-SWT-HELM-027, scope=line, role=Test)
static void check_keyboard_motion(void)
{
  App *a=calloc(1,sizeof *a);
  CHECK(a && !rf_store_open(&a->store,":memory:"));
  a->window=SDL_CreateWindow("Keyboard",0,0,320,568,SDL_WINDOW_HIDDEN);
  a->renderer=SDL_CreateRenderer(a->window,-1,SDL_RENDERER_SOFTWARE);
  CHECK(a->window && a->renderer);
  a->theme=&rf_after_hours;
  a->animate_feedback=1;
  a->leaf=CHAT_DEPTH;
  Pane *p=a->pane=&a->panes[a->leaf];
  p->module=RF_MESS; p->screen=DETAIL; p->workspace=CHAT_LIST;
  strcpy(p->thread,"fixture");
  layout_surface(a,320,568,20);
  for (int i=1;i<=20;i++) {
    char id[16]; snprintf(id,sizeof id,"event%d",i);
    CHECK(!rf_store_entry(&a->store,RF_MESS,p->thread,id,i,"Ada","Hello"));
  }
  refresh_visible_detail(a); prepare_rows(a);
  SDL_Rect initial=composer_box(a),button=queue_box(a);
  int bottom=initial.y+initial.h;
  CHECK(p->lv.pos>0 && bottom==button.y+button.h);
  CHECK(a->height-footer_top(a)==44 && initial.x==44 && initial.w==192 && initial.h==36 && button.w==36);
  SDL_Rect stamps,read;
  strcpy(p->read_target,"event20");
  CHECK(box_for(a,ELEM_PICKER,&stamps) && box_for(a,ELEM_MESS_READ,&read));
  CHECK(read.x==4 && stamps.x==240 && stamps.y==read.y && !box_for(a,ELEM_ATTACH,&button));
  p->photo_draft.allowed=1;
  CHECK(composer_box(a).w==164 && box_for(a,ELEM_ATTACH,&button) && button.x==212);
  CHECK(hit(a,243,button.y+8)==ELEM_ATTACH && hit(a,244,button.y+8)==ELEM_PICKER);
  p->photo_draft.key=1;
  CHECK(box_for(a,ELEM_REMOVE_IMAGE,&button) && box_for(a,ELEM_REVIEW_IMAGE,&initial));
  CHECK(!box_for(a,ELEM_PICKER,&stamps) && !box_for(a,ELEM_COMPOSER,&initial));
  p->photo_draft.allowed=0;
  CHECK(!compose_ready(a) && box_for(a,ELEM_REMOVE_IMAGE,&button));
  p->photo_draft.key=0; p->photo_draft.allowed=1;
  for (int i=0;i<=100;++i) {
    p->composer.phase=i/100.;
    ComposerLayout c=composer_layout(a);
    CHECK(!SDL_HasIntersection(&c.send,&c.pair) && !SDL_HasIntersection(&c.pair,&c.field));
    CHECK(c.read.x==4 && !SDL_HasIntersection(&c.photo,&c.stamps));
  }
  p->composer.phase=0;
  for (int light=1;light>=0;--light) {
    const RFTheme *theme=a->theme=light ? &rf_cleanroom : &rf_after_hours;
    draw(a);
    SDL_Color check=composer_texture_ink(a,RF_ICON_CHECK),smile=composer_texture_ink(a,RF_ICON_STAMPS);
    CHECK(!memcmp(&check,&smile,sizeof check) && !memcmp(&check,&theme->ink,sizeof check));
    p->read_target[0]=0;
    draw(a);
    SDL_Color dim=composer_texture_ink(a,RF_ICON_CHECK),still=composer_texture_ink(a,RF_ICON_STAMPS);
    CHECK(!memcmp(&smile,&still,sizeof still) && !box_for(a,ELEM_MESS_READ,&read));
    SDL_Color expected=chat_mix(theme->ink,theme->plate,.60);
    CHECK(!memcmp(&dim,&expected,sizeof dim) && dim.r!=check.r);
    strcpy(p->read_target,"event20");
  }
  activate_control(a,ELEM_COMPOSER);
  CHECK(editor_input(a,"Hello",5,0));
  CHECK(keyboard_target(a,216./568,75./568,1000,400));
  CHECK(animating(a) && a->height==548);
  /* Use a nonlinear native sample rather than half of the elapsed time. */
  keyboard_tick(a,1200,.75);
  SDL_Rect field=editor_frame(a),send=queue_box(a);
  CHECK(a->height==386 && field.h==36 && field.y+field.h==bottom-162);
  CHECK(send.y+send.h==field.y+field.h && hit(a,send.x+5,send.y+5)==ELEM_QUEUE);
  CHECK(rf_list_y(&p->lv,p->count,CHAT_ESTIMATE)-(int)p->lv.pos==area_height(a));
  CHECK(!keyboard_target(a,216./568,75./568,1200,400)); /* WillShow + WillChangeFrame */
  advance_effects(a,1400);
  CHECK(a->height==332 && editor_frame(a).h==36 && !animating(a));
  /* A draft wider than the compact frame but narrower than the expanded
   * field must not repeatedly flip between the two sizes. */
  const char *wrap="Please meet at the station.";
  CHECK(editor_input(a,wrap,strlen(wrap),0));
  advance_effects(a,1410);
  CHECK(animating(a));
  advance_effects(a,1490);
  CHECK(composer_box(a).h>36 && composer_box(a).h<104);
  CHECK(box_for(a,ELEM_PICKER,&stamps) && box_for(a,ELEM_MESS_READ,&read));
  CHECK(hit(a,stamps.x+stamps.w/2,stamps.y+stamps.h/2)==ELEM_PICKER);
  CHECK(hit(a,read.x+read.w/2,read.y+read.h/2)==ELEM_MESS_READ);
  CHECK(editor_input(a,"Hi",2,0));
  int reversing=composer_box(a).h;
  advance_effects(a,1500);
  CHECK(composer_box(a).h==reversing);
  advance_effects(a,1850);
  CHECK(!animating(a) && composer_box(a).h==36);
  CHECK(editor_input(a,wrap,strlen(wrap),0));
  advance_effects(a,1900); advance_effects(a,2250); advance_effects(a,2600);
  SDL_Rect raised=composer_box(a);
  CHECK(!animating(a) && raised.w==232 && raised.h==104 && a->height-footer_top(a)==112);
  CHECK(box_for(a,ELEM_PICKER,&stamps) && box_for(a,ELEM_MESS_READ,&read));
  send=queue_box(a);
  CHECK(box_for(a,ELEM_ATTACH,&button) && button.x==stamps.x && read.x==4);
  CHECK(send.y==raised.y && send.x==stamps.x && read.y==raised.y);
  CHECK(send.y+send.h<=stamps.y && stamps.y+stamps.h<=button.y && button.y+button.h==raised.y+raised.h);
  CHECK(rf_list_y(&p->lv,p->count,CHAT_ESTIMATE)-(int)p->lv.pos==area_height(a));
  CHECK(keyboard_target(a,0,0,2700,400));
  activate_control(a,ELEM_QUEUE); /* Simulate notification during resign. */
  CHECK(p->pending_n==1 && !p->writing && !a->text_pane && !p->draft[0]);
  CHECK(composer_box(a).y==raised.y && composer_box(a).h==raised.h);
  a->motion_sampled=2700;
  prepare_rows(a);
  CHECK(p->motion.entering && p->motion.shift>0);
  int push=p->motion.shift;
  advance_effects(a,2900);
  field=composer_box(a); send=queue_box(a);
  CHECK(a->height==440 && field.h==70 && field.y+field.h==bottom-108);
  CHECK(send.y==field.y && abs(2*p->motion.shift-push)<=1);
  prepare_rows(a); draw(a);
  advance_effects(a,3100);
  CHECK(!animating(a) && a->height==548 && composer_box(a).y==initial.y && !p->motion.shift);
  CHECK(rf_list_y(&p->lv,p->count+1,CHAT_ESTIMATE)-(int)p->lv.pos==area_height(a));

  /* Reversal and dismissal without sending retain a history reader's anchor. */
  p->lv.pos=42;
  activate_control(a,ELEM_COMPOSER);
  CHECK(keyboard_target(a,216./568,75./568,2000,300));
  keyboard_tick(a,2100,.5);
  int halfway=composer_box(a).y;
  CHECK(keyboard_target(a,0,0,2100,200));
  stop_text(a);
  CHECK(composer_box(a).y==halfway);
  advance_effects(a,2300);
  CHECK(!animating(a) && p->lv.pos==42 && p->pending_n==1 && a->height==548);

  /* The SDL frame will be presented after, not at, the native sample.
   * Lead by at most one frame, without extrapolating a long stall. */
  p->module=RF_FLOOR; p->session_detail=1;
  activate_control(a,ELEM_COMPOSER);
  CHECK(keyboard_target(a,216./568,75./568,2400,250));
  keyboard_tick(a,2480,.25);
  keyboard_tick(a,2497,.35);
  CHECK(a->height>=450 && a->height<=453);
  keyboard_tick(a,2610,.90);
  CHECK(a->height>332 && a->height<354);
  /* Core Animation can commit after the notification. Don't snap the
   * remaining distance at the nominal deadline while UIKit is moving. */
  keyboard_tick(a,2650,.95);
  CHECK(animating(a) && a->height>332 && a->height<344);
  advance_effects(a,2680);
  CHECK(!animating(a) && a->height==332 && p->lv.pos==42);
  /* Keyboard switches may resize the editor without a hide/show pair. */
  CHECK(keyboard_target(a,260./568,75./568,2700,200));
  keyboard_tick(a,2800,.5);
  CHECK(a->height==310 && editor_frame(a).h==75);
  CHECK(queue_box(a).w==36 && !box_for(a,ELEM_MESS_READ,&read));
  p->steer=1;
  CHECK(queue_box(a).w==36 && composer_box(a).x+composer_box(a).w<queue_box(a).x);
  CHECK(!keyboard_target(a,0,0,2810,0));
  stop_text(a);
  CHECK(a->height==548 && p->lv.pos==42 && !animating(a));
  /* Collapse even after the successful send invalidates the text measure
   * on desktop, with no keyboard frame notification to finish it. */
  p->module=RF_MESS; p->session_detail=0; p->steer=0;
  activate_control(a,ELEM_COMPOSER);
  CHECK(editor_input(a,"a\nb",3,0));
  advance_effects(a,3200); advance_effects(a,3500);
  CHECK(composer_box(a).h==104 && p->lv.pos==42);
  activate_control(a,ELEM_QUEUE);
  advance_effects(a,3600); advance_effects(a,3900);
  CHECK(composer_box(a).h==36 && p->pending_n==2 && !p->draft[0]);
  RFArtworkOut out;
  rf_artwork_init(&out,p->artwork,sizeof p->artwork);
  CHECK(!rf_artwork_add_sticker(&out,"sticker-42","sticker_heart"));
  RFSendArt art;
  CHECK(compose_stamp(p,&art) && !strcmp(art.pack,"sticker-42") && !strcmp(art.asset,"sticker_heart"));
  CHECK(box_for(a,ELEM_PICKERCLEAR,&stamps) && !box_for(a,ELEM_COMPOSER,&field));
  CHECK(!box_for(a,ELEM_ATTACH,&button));
  activate_control(a,ELEM_PICKERCLEAR);
  CHECK(!p->artwork[0] && box_for(a,ELEM_PICKER,&stamps));

  /* Reopen halfway through a tall dismissal and immediately replace the
   * draft. Neither the interrupted field nor its controls may stick. */
  activate_control(a,ELEM_COMPOSER);
  CHECK(keyboard_target(a,216./568,75./568,4000,250));
  CHECK(editor_input(a,"a\nb",3,0));
  advance_effects(a,4000); advance_effects(a,4250);
  CHECK(composer_box(a).h==104 && keyboard_target(a,0,0,4300,200));
  stop_text(a); advance_effects(a,4400);
  CHECK(composer_box(a).h==70);
  activate_control(a,ELEM_COMPOSER);
  CHECK(keyboard_target(a,216./568,75./568,4400,200));
  CHECK(editor_input(a,"Hi",2,0));
  advance_effects(a,4400); advance_effects(a,4700);
  CHECK(!animating(a) && composer_box(a).h==36);
  stop_text(a);
  // @relation(RF-SWT-HELM-030, scope=range_start, role=Test)
  CHECK(!sqlite3_exec(a->store.db,"CREATE TABLE noc_intents(operation TEXT PRIMARY KEY,provider,account);"
    "INSERT INTO noc_targets VALUES(1,'fixture','line','a',1);"
    "INSERT INTO photo_grants VALUES('fixture','line','a')",NULL,NULL,NULL));
  photo_draft_refresh(a);
  const char *saved="雪\n◆";
  strcpy(p->draft,saved); p->emoji_n=1; p->emoji_tokens[0].marker=5;
  strcpy(p->emoji_tokens[0].pack,"emoji-test"); strcpy(p->emoji_tokens[0].asset,"grin");
  activate_control(a,ELEM_ATTACH);
  unsigned first=p->picking;
  CHECK(first && !compose_ready(a));
  rf_photo_complete(first,RF_PICK_CANCEL,NULL,0,NULL,0,0);
  activate_control(a,ELEM_ATTACH);
  CHECK(p->picking!=first);
  rf_photo_complete(first,RF_PICK_INVALID,NULL,0,NULL,0,0);
  CHECK(p->picking && !p->notice);
  const unsigned char jpg[]={255,216,255,192,0,8,8,0,1,0,1,1,255,218,0,2,1,2,3,4,255,217};
  const unsigned char pixel[]={50,90,140,255};
  for (int i=0;i<2;i++) {
    if (i) activate_control(a,ELEM_ATTACH);
    rf_photo_complete(p->picking,RF_PICK_READY,jpg,sizeof jpg,pixel,1,1);
    CHECK(p->photo_draft.key && photo_available(a) && compose_ready(a));
    CHECK(box_for(a,ELEM_REVIEW_IMAGE,&field) && !box_for(a,ELEM_PICKER,&stamps));
    activate_control(a,ELEM_REVIEW_IMAGE); CHECK(pane_layer(p)==PRESENT_PHOTO);
    draw(a); activate_control(a,ELEM_PHOTO_DONE);
    CHECK(!p->review_image && p->pending_n==2);
    activate_control(a,i ? ELEM_QUEUE : ELEM_REMOVE_IMAGE);
    CHECK(!p->photo_draft.key && !strcmp(p->draft,saved) && p->emoji_n==1 && p->emoji_tokens[0].marker==5);
  }
  activate_control(a,ELEM_QUEUE);
  CHECK(p->pending_n==3 && p->win_pending[0].photo && !strcmp(p->draft,saved));
  const unsigned char heic[]={0,0,0,20,'f','t','y','p','h','e','i','c',0,0,0,0,'m','i','f','1',
    0,0,0,76,'m','e','t','a',0,0,0,0,
    0,0,0,20,'h','d','l','r',0,0,0,0,0,0,0,0,'p','i','c','t',
    0,0,0,14,'p','i','t','m',0,0,0,0,0,1,
    0,0,0,16,'i','l','o','c',0,0,0,0,0,0,0,1,
    0,0,0,14,'i','i','n','f',0,0,0,0,0,1,0,0,0,9,'m','d','a','t',1};
  activate_control(a,ELEM_ATTACH);
  rf_photo_complete(p->picking,RF_PICK_READY,heic,sizeof heic,NULL,0,0);
  CHECK(p->photo_draft.key && !photo_available(a));
  activate_control(a,ELEM_QUEUE);
  CHECK(p->confirm_image && p->pending_n==3);
  activate_control(a,ELEM_IMAGE_CANCEL);
  CHECK(!p->confirm_image && p->photo_draft.key);
  activate_control(a,ELEM_QUEUE); activate_control(a,ELEM_IMAGE_CONFIRM);
  CHECK(!p->photo_draft.key && p->pending_n==4 && !strcmp(p->draft,saved));
  // @relation(RF-SWT-HELM-030, scope=range_end)
  chat_clear(p);
  rf_store_close(&a->store);
  rf_ui_purge(&a->ui);
  SDL_DestroyRenderer(a->renderer);
  SDL_DestroyWindow(a->window);
  free(a);
}
