/* Called only from a decode pthread. Async worker completion owns the
 * mailbox until it signals. No UI waits or SQLite handles cross into JS. */
#include <emscripten.h>
#include <emscripten/threading.h>
int web_image(const unsigned char *bytes,size_t length,size_t pixels,int edge,
                     unsigned char **rgba,int *width,int *height)
{
  if (emscripten_is_main_runtime_thread()) return -1;
  size_t capacity=pixels;
  if ((size_t)edge<=pixels/(size_t)edge) capacity=(size_t)edge*edge;
  unsigned char *out=malloc(capacity*4);
  if (!out) return 0;
  uint32_t box[3]={0};
  MAIN_THREAD_EM_ASM({
    if (Module.imageDecode) Module.imageDecode($0,$1,$2,$3,$4,$5);
    else Atomics.store(Module.HEAP32,$5 >>> 2,3);
  },bytes,length,edge,out,capacity*4,box);
  while (!emscripten_atomic_load_u32(box)) emscripten_futex_wait(box,0,1000);
  if (box[0]!=1 || !box[1] || !box[2] || box[1]>(unsigned)edge || box[2]>(unsigned)edge || box[1]>capacity/box[2]) {
    free(out);
    return box[0]==3 ? -1 : 0;
  }
  *rgba=out; *width=(int)box[1]; *height=(int)box[2];
  return 1;
}
