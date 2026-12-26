#ifndef HELM_TEXT_CLUSTER_H
#define HELM_TEXT_CLUSTER_H

/* Bounded slices also occur inside rich text. Keep kana marks, combining
 * accents, variation selectors, skin tones, flags and ZWJ sequences intact. */
static size_t text_cluster(const char *s, size_t n)
{
  size_t i = 0;
  int join = 0, flag = 0;
  while (i < n && s[i]) {
    size_t j = i;
    unsigned c = (unsigned char)s[j++];
    if (c >= 192) {
      c &= c < 224 ? 31 : c < 240 ? 15 : 7;
      while (j < n && ((unsigned char)s[j] & 192) == 128)
        c = (c << 6) | (s[j++] & 63);
    }
    int regional = c >= 0x1f1e6 && c <= 0x1f1ff;
    int mark = (c >= 0x300 && c <= 0x36f) || c == 0x3099 || c == 0x309a ||
      (c >= 0xfe00 && c <= 0xfe0f) || (c >= 0x1f3fb && c <= 0x1f3ff) || c == 0x20e3;
    if (i && (c == '\n' || (!join && !mark && c != 0x200d && !(flag && regional)))) break;
    join = c == 0x200d;
    flag = !i && regional;
    i = j;
    if (c == '\n') break;
  }
  return i;
}
#endif
