#ifndef RF_UI_NUMBERS_H
#define RF_UI_NUMBERS_H
// @relation(RF-SW-HELM-038, scope=range_start, role=Implementation)
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Owned text: several values can safely appear in one label. Negative
 * measurements represent missing data, not a signed balance. */
typedef struct { char text[48]; } RFNumber;
static inline RFNumber rf_count(int64_t value)
{
  RFNumber result={"—"};
  if (value<0) return result;
  char digits[24];
  int n=snprintf(digits,sizeof digits,"%lld",(long long)value),j=0;
  for (int i=0;i<n;i++) {
    if (i && (n-i)%3==0) result.text[j++]=',';
    result.text[j++]=digits[i];
  }
  result.text[j]=0;
  return result;
}
static inline RFNumber rf_ratio(double part,double total)
{
  RFNumber r={"—"};
  if (total>0 && part>=0) snprintf(r.text,sizeof r.text,"%.1f%%",100*(part/total));
  return r;
}
static inline void stat_number(char out[48],double n,int cost)
{
  if (!isfinite(n) || n<0 || n>=(double)INT64_MAX) { strcpy(out,"—"); return; }
  if (!cost) { strcpy(out,rf_count((int64_t)round(n)).text); return; }
  if (n>0 && n<0.00000001) { strcpy(out,"<$0.00000001"); return; }
  char amount[48];
  snprintf(amount,sizeof amount,n>0 && n<.01 ? "%.8f" : "%.2f",n);
  char *decimal=strchr(amount,'.');
  if (!decimal) decimal=strchr(amount,',');
  if (!decimal) { strcpy(out,"—"); return; }
  *decimal='.';
  char *end=amount+strlen(amount);
  while (end>decimal+3 && end[-1]=='0') *--end=0;
  snprintf(out,48,"$%s%s",rf_count(strtoll(amount,NULL,10)).text,decimal);
}
static inline void duration_text(char *out,size_t cap,int64_t ms)
{
  long long sec=ms/1000;
  if (ms<0) snprintf(out,cap,"—");
  else if (sec>=3600) snprintf(out,cap,"%sh %lldm %llds",rf_count(sec/3600).text,sec/60%60,sec%60);
  else if (sec>=60) snprintf(out,cap,"%lldm %llds",sec/60,sec%60);
  else if (ms && !sec) snprintf(out,cap,"%lld ms",(long long)ms);
  else snprintf(out,cap,"%llds",sec);
}
// @relation(RF-SW-HELM-038, scope=range_end)
#endif
