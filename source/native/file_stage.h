#ifndef RF_FILE_STAGE_H
#define RF_FILE_STAGE_H

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* One private directory per handoff. The OS receives a file, never the
 * original NOC URL. These directories are disposable, not user exports. */
typedef struct { char directory[PATH_MAX],path[PATH_MAX]; } RFFileStage;
#define RF_STAGE_PREFIX "refainery-mail-"

static int rf_stage_path(char *out,const char *root,const char *leaf)
{
  int n=snprintf(out,PATH_MAX,"%s/%s",root,leaf);
  return n>0 && n<PATH_MAX;
}

static void rf_stage_remove(const RFFileStage *stage)
{
  unlink(stage->path);
  rmdir(stage->directory);
}

static int rf_stage_file(RFFileStage *stage,const char *root,const char *name,
                         const unsigned char *data,size_t length)
{
  if (!root || !*name || *name=='.' || strpbrk(name,"/\\:") || !data || !length ||
      !rf_stage_path(stage->directory,root,RF_STAGE_PREFIX "XXXXXX") || !mkdtemp(stage->directory)) return 0;
  int fd=rf_stage_path(stage->path,stage->directory,name) ?
    open(stage->path,O_WRONLY|O_CREAT|O_EXCL,0600) : -1;
  if (fd<0) { rmdir(stage->directory); return 0; }
  while (length) {
    ssize_t n=write(fd,data,length);
    if (n<0 && errno==EINTR) continue;
    if (n<=0) break;
    data+=n; length-=(size_t)n;
  }
  if (close(fd) || length) { rf_stage_remove(stage); return 0; }
  return 1;
}

/* Do not recurse, follow links or remove unrelated cache entries. */
static void rf_stage_prune(const char *root,time_t cutoff)
{
  DIR *entries=root ? opendir(root) : NULL;
  if (!entries) return;
  struct dirent *entry;
  while ((entry=readdir(entries))) {
    char dir[PATH_MAX],path[PATH_MAX];
    struct stat st;
    if (strncmp(entry->d_name,RF_STAGE_PREFIX,sizeof RF_STAGE_PREFIX-1) ||
        strlen(entry->d_name)!=sizeof RF_STAGE_PREFIX-1+6 || !rf_stage_path(dir,root,entry->d_name) ||
        lstat(dir,&st) || !S_ISDIR(st.st_mode) || st.st_uid!=geteuid() || (st.st_mode&077) || st.st_mtime>cutoff) continue;
    DIR *files=opendir(dir);
    if (!files) continue;
    struct dirent *file;
    while ((file=readdir(files))) {
      if (file->d_name[0]!='.' && rf_stage_path(path,dir,file->d_name)) unlink(path);
    }
    closedir(files);
    rmdir(dir);
  }
  closedir(entries);
}
#endif
