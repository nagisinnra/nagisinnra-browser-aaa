#ifndef TTF_H
#define TTF_H
#include "nagi.h"
/* TrueType (glyf outlines) reader and anti-aliased rasteriser, integer only.  The data may come from the network,
   so every access is bounds checked. */
typedef struct {
    const u8 *d; u32 len;
    u32 cmap,glyf,loca,hmtx; u32 glyf_len;
    int upem,asc,desc,nglyphs,nhm,long_loca,cmap_fmt;
    u16 id;                                   /* unique, for the glyph cache */
} TtFont;
typedef struct { u32 key; short w,h,left,top; u32 off; } TtGlyph;
#define TT_BOLD 1
#define TT_ITALIC 2
int  tt_open(TtFont *f,const u8 *data,u32 len);             /* 1 = usable */
int  tt_gid(const TtFont *f,u32 cp);                        /* 0 = not in this font */
int  tt_advance(const TtFont *f,int gid,int px);            /* 1/64 px */
void tt_flush(void);                       /* forget rendered glyphs */
const TtGlyph *tt_glyph(const TtFont *f,int gid,int px,int flags,const u8 **alpha);
/* WOFF 1.0 -> plain TrueType in newly allocated pages (*pages); 0 on failure.  WOFF2 is not supported. */
u8  *woff_unpack(const u8 *d,u32 n,u32 *out_len,u32 *pages);
#endif
