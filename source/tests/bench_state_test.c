#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "bench_state.h"

static void fill(const char *path)
{
  FILE *f=fopen(path,"w");
  assert(f && fputs("stale fixture",f)>=0 && fclose(f)==0);
}

int main(void)
{
  static const char *names[]={"fixture.sqlite","fixture.sqlite-wal","fixture.sqlite-shm",
    "fixture.sqlite-journal","fixture-deep.sqlite"};
  char dir[]="/tmp/helmbench-state.XXXXXX", base[128], paths[5][128];
  assert(mkdtemp(dir));
  for (size_t i=0;i<sizeof names/sizeof *names;i++) {
    assert(snprintf(paths[i],sizeof paths[i],"%s/%s",dir,names[i])>0);
    fill(paths[i]);
  }
  strcpy(base,paths[0]);
  assert(bench_reset_database(base));
  assert(bench_reset_database(base));
  for (int i=0;i<4;i++) assert(access(paths[i],F_OK)==-1 && errno==ENOENT);
  assert(access(paths[4],F_OK)==0);
  assert(mkdir(paths[1],0700)==0);
  assert(!bench_reset_database(base));
  assert(rmdir(paths[1])==0 && unlink(paths[4])==0 && rmdir(dir)==0);
  return 0;
}
