/* Benchmark only. Each counter has a single writer. Join the decoder before
 * reading its counters. Keep all logging out of the measured loop. */
enum { ART_READ, ART_DECODE, ART_LOCK, ART_CREATE, ART_UPLOAD, ART_EVICT, ART_DRAIN, ART_COSTS };
typedef struct { Uint64 ticks[ART_COSTS-ART_LOCK]; } BenchArtFrame;
static BenchArtFrame art_frame;
static struct { Uint64 total,peak; unsigned count; } art_cost[ART_COSTS];

static void art_elapsed(int op,Uint64 start)
{
  Uint64 ticks=SDL_GetPerformanceCounter()-start;
  art_cost[op].count++;
  art_cost[op].total+=ticks;
  if (ticks>art_cost[op].peak) art_cost[op].peak=ticks;
  if (op>=ART_LOCK) art_frame.ticks[op-ART_LOCK]+=ticks;
}

static void art_report(void)
{
  static const char *const names[]={"read","decode","lock","create","upload","evict","drain"};
  for (int i=0;i<ART_COSTS;i++)
    boot("perf: cost %s %u %llu %llu\n",names[i],art_cost[i].count,
         (unsigned long long)art_cost[i].total,(unsigned long long)art_cost[i].peak);
}

static SDL_Texture *art_create(SDL_Renderer *renderer,Uint32 format,int access,int w,int h)
{
  Uint64 start=SDL_GetPerformanceCounter();
  SDL_Texture *texture=SDL_CreateTexture(renderer,format,access,w,h);
  art_elapsed(ART_CREATE,start);
  return texture;
}

static int art_upload(SDL_Texture *texture,const SDL_Rect *rect,const void *pixels,int pitch)
{
  Uint64 start=SDL_GetPerformanceCounter();
  int result=SDL_UpdateTexture(texture,rect,pixels,pitch);
  art_elapsed(ART_UPLOAD,start);
  return result;
}

static void art_evict(SDL_Texture *texture)
{
  Uint64 start=SDL_GetPerformanceCounter();
  SDL_DestroyTexture(texture);
  art_elapsed(ART_EVICT,start);
}
