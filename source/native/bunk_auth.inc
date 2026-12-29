/* Worker-local transport notification. pthread keys also work on the
 * legacy iOS target without compiler TLS. No global worker pointer. */
#include <pthread.h>
static pthread_once_t auth_once=PTHREAD_ONCE_INIT;
static pthread_key_t auth_key;
static int auth_ready;

static void auth_init(void)
{
  auth_ready=pthread_key_create(&auth_key,NULL)==0;
}

int rf_noc_watch_auth(RFNocAuthWatch *watch)
{
  return !pthread_once(&auth_once,auth_init) && auth_ready && !pthread_setspecific(auth_key,watch);
}

static void observe_status(long status)
{
  /* Only 401 is session-wide. BUNK handles its own resource denials. */
  if (status==401 && !pthread_once(&auth_once,auth_init) && auth_ready) {
    RFNocAuthWatch *watch=pthread_getspecific(auth_key);
    if (watch) watch->lost(watch->context);
  }
}
