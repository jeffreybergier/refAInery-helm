// @relation(RF-SW-HELM-031, scope=line, role=Implementation)
/* Structural checks before handing untrusted input to a downsampling decoder.
 * Decoder failure is fatal except for an unsupported HEIC codec. */
static unsigned photo_u32(const unsigned char *p)
{
  return (unsigned)p[0]<<24 | (unsigned)p[1]<<16 | (unsigned)p[2]<<8 | p[3];
}

/* A browser without a HEIC codec cannot use decoder success as a second
 * check. Require a bounded still-picture item directory, not just a brand. */
static int photo_directory(const unsigned char *p,size_t n)
{
  int primary=0,locations=0,items=0,picture=0;
  for (size_t i=4;i<n;) {
    if (n-i<8) return 0;
    size_t len=photo_u32(p+i);
    if (len<8 || len>n-i) return 0;
    const unsigned char *tag=p+i+4;
    if (!memcmp(tag,"pitm",4) && len>=14) primary=1;
    if (!memcmp(tag,"iloc",4) && len>=16) locations=1;
    if (!memcmp(tag,"iinf",4) && len>=14) items=1;
    if (!memcmp(tag,"hdlr",4) && len>=20 && !memcmp(tag+12,"pict",4)) picture=1;
    i+=len;
  }
  return primary && locations && items && picture;
}

int rf_photo_format(const unsigned char *p,size_t n)
{
  if (!p || n<12 || n>RF_PHOTO_LIMIT) return 0;
  if (!memcmp(p,"\211PNG\r\n\032\n",8)) {
    int data=0;
    for (size_t i=8;i+12<=n;) {
      size_t len=photo_u32(p+i);
      if (len>n-i-12) return 0;
      const unsigned char *tag=p+i+4;
      if (i==8 && (memcmp(tag,"IHDR",4) || len!=13 || !photo_u32(tag+4) || !photo_u32(tag+8) ||
          photo_u32(tag+4)>16384 || photo_u32(tag+8)>16384)) return 0;
      if (!memcmp(tag,"acTL",4) || !memcmp(tag,"fcTL",4) || !memcmp(tag,"fdAT",4)) return 0;
      if (!memcmp(tag,"IDAT",4) && len) data=1;
      if (!memcmp(tag,"IEND",4)) return data && !len ? RF_PNG : 0;
      i+=12+len;
    }
  } else if (p[0]==255 && p[1]==216) {
    int scan=0,frame=0;
    for (size_t i=2;i+1<n;) {
      if (p[i++]!=255) { if (!scan) return 0; continue; }
      unsigned tag=p[i++];
      if (tag==255) { --i; continue; }
      if (scan && (!tag || (tag>=208 && tag<=215))) continue;
      if (tag==217) return frame && scan ? RF_JPEG : 0;
      if (i+2>n) return 0;
      size_t len=256u*p[i]+p[i+1];
      if (len<2 || len>n-i) return 0;
      if (tag>=192 && tag<=195) {
        if (len<8) return 0;
        unsigned h=256u*p[i+3]+p[i+4],w=256u*p[i+5]+p[i+6];
        if (!w || !h || w>16384 || h>16384) return 0;
        frame=1;
      }
      if (tag==218) scan=1;
      i+=len;
    }
  } else if (!memcmp(p+4,"ftyp",4)) {
    int heic=0,meta=0,data=0;
    for (size_t i=0;i<n;) {
      if (n-i<8) return 0;
      size_t len=photo_u32(p+i);
      if (!len) len=n-i;
      if (len<8 || len>n-i) return 0;
      if (!i) {
        if (len<16 || len>4096 || len%4) return 0;
        for (size_t j=8;j+4<=len;j+=4) if (j!=12) {
          if (!memcmp(p+j,"heic",4) || !memcmp(p+j,"heix",4)) heic=1;
          if (!memcmp(p+j,"avif",4) || !memcmp(p+j,"avis",4)) return 0;
          if (!memcmp(p+j,"msf1",4) || !memcmp(p+j,"hevc",4) || !memcmp(p+j,"hevx",4)) return 0;
        }
      } else if (!memcmp(p+i+4,"moov",4)) return 0;
      else if (!memcmp(p+i+4,"meta",4) && len>12) meta=photo_directory(p+i+8,len-8);
      else if (!memcmp(p+i+4,"mdat",4) && len>8) data=1;
      i+=len;
    }
    if (heic && meta && data) return RF_HEIC;
  }
  return 0;
}
