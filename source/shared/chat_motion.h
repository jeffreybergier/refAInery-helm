/* Presentation only: neither measured geometry nor the reading anchor moves.
 * An operation can leave the bounded outbox and become an entry in one poll. */
enum { CHAT_ENTER_MS=250, CHAT_SEND_MS=180, CHAT_DELETE_MS=200, CHAT_GUTTER=28 };
typedef struct {
  RFSendState state;
  Uint32 start;
  double left,red,from_left,from_red;
  int moving;
} ChatDelivery;

typedef struct { char operation[RF_OPERATION_SIZE]; ChatDelivery delivery; } ChatSend;
typedef struct { char id[RF_ID_SIZE]; ChatDelivery delivery; } ChatEcho;

typedef struct {
  int ready,changed,follow,active;
  char newest[RF_ID_SIZE];
  long count,first;
  ChatSend sends[OUTBOX_MAX];
  ChatEcho echoes[OUTBOX_MAX];
  int n,next_echo;
  Uint32 entered,deleted;
  int push,space,shift,gap,entering,with_keyboard;
  RFSend removed;
  int removed_width,removed_height,removed_date,closing;
  long removed_row;
} ChatMotion;

static double chat_remaining(Uint32 now,Uint32 start,unsigned duration)
{
  return rf_ease_in_cubic(1.-SDL_min(1.,(double)(now-start)/duration));
}

static void chat_delivery(ChatDelivery *d,RFSendState state,Uint32 now,int animate)
{
  if (animate && (state==RF_ACCEPTED || d->state==RF_FAILED || state==RF_FAILED)) {
    d->start=now;
    d->from_left=d->left;
    d->from_red=d->red;
    d->moving=1;
  } else if (!animate) {
    d->left=state!=RF_ACCEPTED;
    d->red=state==RF_FAILED;
    d->moving=0;
  }
  d->state=state;
}

static void chat_motion_tick(ChatMotion *m,Uint32 now,double keyboard_phase)
{
  m->active=0;
  if (m->entering) {
    double r=m->with_keyboard ? 1.-keyboard_phase : chat_remaining(now,m->entered,CHAT_ENTER_MS);
    m->shift=(int)round(m->push*r);
    m->gap=(int)round(m->space*r);
    m->active=m->entering=r>0;
  }
  if (m->closing) {
    m->closing=(int)round(m->removed_height*chat_remaining(now,m->deleted,CHAT_DELETE_MS));
    if (m->closing) m->active=1;
    else { m->removed_height=0; m->removed=(RFSend){0}; }
  }
  for (int i=0;i<2*OUTBOX_MAX;i++) {
    ChatDelivery *d=i<OUTBOX_MAX ? &m->sends[i].delivery : &m->echoes[i-OUTBOX_MAX].delivery;
    if (!d->moving) continue;
    double r=chat_remaining(now,d->start,CHAT_SEND_MS);
    d->left=d->state==RF_ACCEPTED ? r*d->from_left : 1.;
    d->red=r*d->from_red+(1.-r)*(d->state==RF_FAILED);
    if (r>0) m->active=1;
    else d->moving=0;
  }
}

/* A scratch list gives drawing and hit testing the same transient offsets.
 * The unmodified list remains authoritative for scrolling and measurement. */
static void chat_present(const ChatMotion *m,RFListView *v,int area)
{
  v->pos=fmax(0.,v->pos-m->shift);
  if (m->closing) {
    int height=rf_list_y(v,v->first+v->measured,CHAT_ESTIMATE);
    if (v->pos>=height-area-2) v->pos=fmax(0,height+m->closing-area);
  }
  for (int i=0;i<=v->measured;i++) {
    if (v->first+i>=m->first) v->offset[i]+=m->gap;
    if (v->first+i>=m->removed_row) v->offset[i]+=m->closing;
  }
}
