/* Included in noc_media.c. Never infer a decoder from sender-controlled labels. */
#include <string.h>

static unsigned attachment_unit(const unsigned char *s,int le)
{
  return ((unsigned)s[le]<<8) | s[!le];
}

static int attachment_text(const unsigned char *s,size_t n,unsigned char *dest)
{
  int le=n>=2 && s[0]==255 && s[1]==254;
  int wide=le || (n>=2 && s[0]==254 && s[1]==255);
  if (wide && n%2) return 0;
  size_t i=wide ? 2 : n>=3 && !memcmp(s,"\xef\xbb\xbf",3) ? 3 : 0;
  int cr=0;
  while (i<n) {
    unsigned c;
    if (wide) {
      c=attachment_unit(s+i,le); i+=2;
      if (c>=0xd800 && c<=0xdbff) {
        if (i==n) return 0;
        unsigned low=attachment_unit(s+i,le); i+=2;
        if (low<0xdc00 || low>0xdfff) return 0;
        c=0x10000+((c-0xd800)<<10)+(low-0xdc00);
      }
    } else {
      c=s[i++];
      if (c>=128) {
        if (c<194 || c>244) return 0;
        unsigned extra=c<224 ? 1 : c<240 ? 2 : 3;
        if (n-i<extra) return 0;
        c &= 63u>>extra;
        for (unsigned j=0;j<extra;j++) {
          if ((s[i]&192)!=128) return 0;
          c=(c<<6)|(s[i++]&63);
        }
        if ((extra==2 && c<2048) || (extra==3 && c<65536)) return 0;
      }
    }
    if ((c<32 && c!=9 && c!=10 && c!=13) || (c>=127 && c<160) ||
        (c>=0xd800 && c<=0xdfff) || c>0x10ffff) return 0;
    if (cr && c==10) { cr=0; continue; }
    cr=c==13;
    if (cr) c=10;
    if (c<128) *dest++=(unsigned char)c;
    else {
      int shift=c<2048 ? 6 : c<65536 ? 12 : 18;
      *dest++=(unsigned char)((shift==6 ? 192 : shift==12 ? 224 : 240)|(c>>shift));
      while (shift) { shift-=6; *dest++=(unsigned char)(128|((c>>shift)&63)); }
    }
  }
  *dest=0;
  return 1;
}

const char *rf_attachment_decode(const unsigned char *s,size_t n,unsigned char **out,int *w,int *h,int *external)
{
  *out=NULL; *w=*h=*external=0;
  if (n>RF_MAIL_TRANSFER) return "Attachment exceeds 25 MiB";
  int png=n>=8 && !memcmp(s,"\x89PNG\r\n\032\n",8);
  int jpeg=n>=2 && s[0]==255 && s[1]==216;
  if (png || jpeg) {
    /* stb accepts some truncated streams. Require a complete end marker. */
    if ((png && (n<12 || memcmp(s+n-12,"\0\0\0\0IEND\xae\x42\x60\x82",12))) ||
        (jpeg && (s[n-2]!=255 || s[n-1]!=217))) return "Corrupt image";
    if (n>RF_MAIL_IMAGE) { *external=1; return NULL; }
    int width,height,channels;
    if (!stbi_info_from_memory(s,(int)n,&width,&height,&channels) || width<=0 || height<=0)
      return "Corrupt image";
    /* Charge transient planes too, not just the final RGBA texture. */
    RFDecodeBudget budget={112u*1024*1024,0};
    if ((size_t)width>budget.remaining/4/(size_t)height) { *external=1; return NULL; }
#ifdef RF_IOS_JPEG
    if (jpeg && (width>RF_MAIL_EDGE || height>RF_MAIL_EDGE) &&
        ios_jpeg(s,n,RF_MAIL_EDGE*RF_MAIL_EDGE,RF_MAIL_EDGE,out,w,h)) return NULL;
#endif
    if (!budget_set(&budget)) { *external=1; return NULL; }
    int ok=rf_media_decode(s,n,(size_t)width*height,out,w,h);
    budget_set(NULL);
    if (!ok) {
      if (!budget.refused) return "Corrupt image";
      *external=1;
      return NULL;
    }
    if (*w>RF_MAIL_EDGE || *h>RF_MAIL_EDGE) {
      thumbnail(*out,w,h,RF_MAIL_EDGE);
      unsigned char *small=realloc(*out,(size_t)*w * *h * 4);
      if (small) *out=small;
    }
    return NULL;
  }
  if (n>RF_MAIL_TEXT) { *external=1; return NULL; }
  /* At most three UTF-8 bytes per UTF-16 code unit. */
  unsigned char *text=malloc(n+n/2+1);
  if (!text) return "Not enough memory";
  if (!attachment_text(s,n,text) || !strncmp((char *)text,"%PDF-",5) ||
      !strncmp((char *)text,"{\\rtf",5) || !strncmp((char *)text,"%!PS-",5)) {
    free(text);
    *external=1;
    return NULL;
  }
  *out=text;
  return NULL;
}
