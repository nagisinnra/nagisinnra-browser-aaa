#ifndef GFX_H
#define GFX_H
#include "nagi.h"
extern int SW,SH;              /* device pixels of the page bitmap */
extern u16 *drawbuf;
extern int gfx_sc;             /* CSS px -> device px, 1/256.  256 while drawing in device space */
extern int gfx_real_sc;
extern u32 gfx_mask_alpha;
static inline int SC(int v){return (int)(((long long)v*gfx_sc+128)>>8);}
static inline u16 rgb(u8 r,u8 g,u8 b){return (u16)(((r>>3)<<11)|((g>>2)<<5)|(b>>3));}
u16 mix_a(u16 bg,u16 fg,u32 a);
void set_clip(int x,int y,int w,int h);
void gfx_get_clip(int *x,int *y,int *w,int *h);
void clip_reset(void);
void fill(int x,int y,int w,int h,u16 c);
void gfx_mask(int x,int y,int w,int h,const u8 *a,u16 c);   /* device px */
void blit565(int x,int y,int w,int h,const u16 *px);        /* device px */
u32 utf8_next(const char **s);
int utf8_encode(u32 cp,char *out);
#endif
