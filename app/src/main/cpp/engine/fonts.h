#ifndef FONTS_H
#define FONTS_H
#include "gfx.h"
/* Typefaces: the bundled ones (SYSTEM\FONTS on the RAM disk) and web fonts downloaded by the browser.
   Advances and x positions are in 1/64 px. */
enum { FAM_SANS=0,FAM_SERIF,FAM_MONO,FAM_CASUAL,FAM_SCRIPT,FAM_DISPLAY,FAM_WEB };
int  font_family_id(const char *css_list,int dflt);          /* "Georgia, 'My Font', serif" -> first usable family */
int  font_face(int fam,int weight,int italic);               /* face handle */
int  font_adv(int face,u32 cp,int px);
void font_draw(int face,int x64,int baseline,u32 cp,int px,u16 color);
void font_vmetrics(int face,int px,int *asc,int *desc);
/* web fonts */
void font_web_reset(void);
int  font_web_add(const char *family,int weight,int italic,const u8 *file,u32 len,const u32 *ranges,int nranges);  /* 1 = usable */
#endif
