/* Original REC pictograms, drawn on a 24-unit grid, y up. The inner
 * contours wind the other way so the theme shows through the cutouts. */
#define REC_MOVE(x,y) {x,y,0,0,0,0,STBTT_vmove,0}
#define REC_LINE(x,y) {x,y,0,0,0,0,STBTT_vline,0}
#define REC_CURVE(x,y,a,b,c,d) {x,y,a,b,c,d,STBTT_vcubic,0}
static stbtt_vertex rec_news[] = {
  REC_MOVE(5,22), REC_LINE(22,22), REC_CURVE(24,20,23,22,24,21),
  REC_LINE(24,5), REC_CURVE(21,2,24,3,23,2), REC_LINE(3,2),
  REC_CURVE(0,5,1,2,0,3), REC_LINE(0,18), REC_LINE(3,18),
  REC_LINE(3,6), REC_LINE(5,6), REC_LINE(5,22),
  REC_MOVE(8,19), REC_LINE(8,16), REC_LINE(21,16), REC_LINE(21,19), REC_LINE(8,19),
  REC_MOVE(8,13), REC_LINE(8,6), REC_LINE(14,6), REC_LINE(14,13), REC_LINE(8,13),
  REC_MOVE(16,13), REC_LINE(16,11), REC_LINE(21,11), REC_LINE(21,13), REC_LINE(16,13),
  REC_MOVE(16,8), REC_LINE(16,6), REC_LINE(21,6), REC_LINE(21,8), REC_LINE(16,8)
};
static stbtt_vertex rec_clock[] = {
  REC_MOVE(12,24), REC_CURVE(24,12,19,24,24,19), REC_CURVE(12,0,24,5,19,0),
  REC_CURVE(0,12,5,0,0,5), REC_CURVE(12,24,0,19,5,24),
  REC_MOVE(10,20), REC_LINE(10,11), REC_LINE(17,6), REC_LINE(19,9),
  REC_LINE(13,13), REC_LINE(13,20), REC_LINE(10,20)
};
#undef REC_MOVE
#undef REC_LINE
#undef REC_CURVE
