#ifndef HELM_TEXT_CLUSTER_H
#define HELM_TEXT_CLUSTER_H
#include <stddef.h>

/* Unicode extended graphemes. Property values match ICU's GCB and InCB
 * enums, with Extended_Pictographic in bit 5. Keep this off platform APIs:
 * the oldest Core Text and canvas do not agree on modern emoji. */
static inline int break_property(unsigned c)
{
  static const struct { unsigned first,last,bits; } ranges[]={
#include "grapheme_data.inc"
  };
  if (c>=32 && c<127) return 0;
  if (c>=0xac00 && c<=0xd7a3) return (c-0xac00)%28 ? 7 : 6;
  size_t lo=0,hi=sizeof ranges/sizeof *ranges;
  while (lo<hi) {
    size_t m=(lo+hi)/2;
    if (ranges[m].last<c) lo=m+1;
    else if (ranges[m].first>c) hi=m;
    else return ranges[m].bits;
  }
  return 0;
}

static inline size_t text_cluster(const char *s,size_t n)
{
  int prev=0,emoji=0,indic=0,flags=0;
  size_t i=0;
  while (i<n && s[i]) {
    size_t j=i;
    unsigned c=(unsigned char)s[j++];
    if (c>=192) {
      c&=c<224 ? 31 : c<240 ? 15 : 7;
      while (j<n && ((unsigned char)s[j]&192)==128) c=(c<<6)|(s[j++]&63);
    }
    int bits=break_property(c),g=bits&31,in=bits>>6;
    if (i) {
      if (prev==2 && g==5) return j;
      if (prev==1 || prev==2 || prev==5 || g==1 || g==2 || g==5) break;
      int hangul=(prev==4 && (g==4 || g==9 || g==6 || g==7)) ||
        ((prev==6 || prev==9) && (g==9 || g==8)) || ((prev==7 || prev==8) && g==8);
      if (!hangul && g!=3 && g!=17 && g!=10 && prev!=11 &&
          !(indic==2 && in==1) && !(emoji==2 && (bits&32)) && !(flags==1 && g==12)) break;
    }
    flags=g==12 ? flags+1 : 0;
    indic=in==1 ? 1 : in==3 && indic ? 2 : in==2 ? indic : 0;
    emoji=bits&32 ? 1 : emoji==1 && g==3 ? 1 : emoji==1 && g==17 ? 2 : 0;
    prev=g;
    i=j;
  }
  return i;
}
#endif
