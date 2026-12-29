#ifndef RF_BENCH_STATE_H
#define RF_BENCH_STATE_H

#include <errno.h>
#include <stdio.h>
#include <unistd.h>

/* Only called with this variant's generated SQLite file inside HELMbench. */
static int bench_reset_database(const char *path)
{
  static const char *suffixes[]={"", "-wal", "-shm", "-journal"};
  char file[2048];
  for (size_t i=0;i<sizeof suffixes/sizeof *suffixes;i++) {
    int n=snprintf(file,sizeof file,"%s%s",path,suffixes[i]);
    if (n<0 || (size_t)n>=sizeof file || (unlink(file)!=0 && errno!=ENOENT)) return 0;
  }
  return 1;
}

#endif
