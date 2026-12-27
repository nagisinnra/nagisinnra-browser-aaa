#ifndef WEB_H
#define WEB_H
#include "nagi.h"
/* The browser's HTML + CSS engine: DOM, cascade, box layout (block, inline, float, position, flex, grid, table)
   in pixels, and painting.  browser.c supplies the network, images and fonts. */
int  web_layout(const u8 *src,int len,int is_html,int charset,int vw,int vh);   /* 1 = ok */
int  web_height(void);
const char *web_title(void);
void web_paint(int ox,int oy,int vw,int vh,int scroll,int hover_link);
int  web_hit(int x,int y,int scroll);                      /* x,y relative to the viewport; link id or 0 */
int  web_hit_node(int x,int y,int scroll);                 /* data-njs id of the element there, or 0 */
const char *web_link(int id);                              /* "\x01F<n>"/"\x01S<n>" = form field / submit button */
int  web_anchor_y(const char *name);                       /* document y of id/name, or -1 */
/* images referenced by the page */
int  web_nimages(void);
const char *web_image_src(int i);                          /* as written; resolve against web_image_base(i) or the page */
extern int (*web_img_info)(const char *src,int *w,int *h); /* 0 unknown, 1 loaded, 2 failed */
extern int (*web_img_draw)(const char *src,int x,int y,int w,int h);   /* 1 = drawn */
extern void (*web_resolve)(const char *base,const char *ref,char *out,int cap);
/* @font-face rules that match text on this page */
typedef struct { char family[48]; char url[300]; int weight,italic; u32 ranges[48]; int nranges; } WebFont;
int  web_nfonts(void);
const WebFont *web_font(int i);
/* 0 sans, 1 serif, ... : the typeface used when a page names none */
extern int web_default_family;
/* <canvas> drawing and element geometry, for scripts (see web_canvas.h) */
int  web_canvas(int nid,int w,int h,int op,const char *path,const char *style,int num);
void web_canvas_reset(void);
int  web_rect(int nid,int *xywh);                            /* document coordinates; 0 = not rendered */
#endif
