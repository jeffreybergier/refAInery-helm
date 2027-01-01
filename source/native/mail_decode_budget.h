/* stb does not distinguish invalid input from allocation failure when built
 * without failure strings. Limit cumulative allocations during a mail decode
 * and remember refusal, without changing concurrent chat/artwork decodes.
 * ARMv7 iOS 5 lacks compiler TLS; use a pthread key on all targets. */
#include <pthread.h>
#include <stdlib.h>

typedef struct { size_t remaining; int refused; } RFDecodeBudget;
static pthread_key_t budget_key;
static pthread_once_t budget_once=PTHREAD_ONCE_INIT;
static int budget_ready;

static void budget_init(void)
{
  budget_ready=!pthread_key_create(&budget_key,NULL);
}

static int budget_set(RFDecodeBudget *budget)
{
  return !pthread_once(&budget_once,budget_init) && budget_ready && !pthread_setspecific(budget_key,budget);
}

static void *decode_resize(void *old,size_t n)
{
  RFDecodeBudget *budget=!pthread_once(&budget_once,budget_init) && budget_ready ?
    pthread_getspecific(budget_key) : NULL;
  if (!budget) return realloc(old,n);
  if (n>budget->remaining) { budget->refused=1; return NULL; }
  budget->remaining-=n;
  void *p=realloc(old,n);
  if (!p && n) budget->refused=1;
  return p;
}

#define STBI_MALLOC(n) decode_resize(NULL,n)
#define STBI_REALLOC(p,n) decode_resize(p,n)
#define STBI_FREE(p) free(p)
