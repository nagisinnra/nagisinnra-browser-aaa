#ifndef WEBINT_H
#define WEBINT_H
#include "web.h"
#include "html.h"
#include "gfx.h"
#include "fonts.h"

/* ---- arena ---- */
void *w_alloc(u32 n);                       /* zeroed; NULL when the page is too large */
char *w_strn(const char *s,int n);
extern int w_oom;

/* ---- DOM ---- */
typedef struct Attr { const char *name,*val; struct Attr *next; } Attr;
typedef struct Node {
    const char *tag;                        /* lower case; NULL for text */
    const char *text;                       /* text nodes: decoded UTF-8 */
    const char *id,*cls;
    Attr *attrs;
    struct Node *parent,*first,*last,*next,*prev;
} Node;
const char *attr(const Node *n,const char *name);
Node *dom_parse(const u8 *src,int len,int charset);

/* ---- computed style ---- */
typedef struct { int px,pct; u8 set; } Len;          /* value = px + pct*base/10000; set=0 means auto/none */
enum { D_NONE,D_INLINE,D_BLOCK,D_IBLOCK,D_FLEX,D_IFLEX,D_GRID,D_IGRID,D_LIST,D_TABLE,D_ROW,D_CELL,D_GROUP,D_CAPTION,D_CONTENTS };
enum { P_STATIC,P_RELATIVE,P_ABSOLUTE,P_FIXED };
enum { WS_NORMAL,WS_NOWRAP,WS_PRE,WS_PREWRAP,WS_PRELINE };
enum { AL_LEFT,AL_CENTER,AL_RIGHT,AL_JUSTIFY };
enum { VA_BASE,VA_TOP,VA_MIDDLE,VA_BOTTOM,VA_SUB,VA_SUPER };
enum { J_START,J_END,J_CENTER,J_BETWEEN,J_AROUND,J_EVENLY,J_STRETCH,J_BASELINE,J_AUTO };
#define DECO_UL 1
#define DECO_LINE 2
#define DECO_OVER 4
typedef struct { u32 c; int pos; u8 pct,has_pos; } Stop;      /* pos: 1/100 % or px */
typedef struct { int dx,dy,n,repeat,radial; Stop st[8]; } Grad;  /* direction vector (scaled by 1024) */
typedef struct { short x,y,blur,spread; u32 c; u8 inset; } Shadow;
typedef struct Var { const char *name,*val; struct Var *next; } Var;
typedef struct Style {
    u8 display,position,floating,clear,box_sizing,visibility,overflow_hidden,opacity,sticky,masked,clipped;
    Len w,h,minw,maxw,minh,maxh,m[4],p[4],inset[4],basis,trx,try_;
    short bw[4]; u8 bs[4]; u32 bc[4];
    Len radius[4];
    u32 color,bg;
    Grad *grad; const char *bgimg; u8 bg_size,bg_repeat; Len bg_w,bg_h,bg_x,bg_y;
    Shadow *shadow; int nshadow; Shadow *tshadow;
    /* text */
    short fam; u16 size,weight; u8 italic,align,ws,transform,deco,valign,list_type,list_inside,brk;
    int lh;                                     /* >0: px, <0: -(multiplier*100), 0: normal */
    short letter,word; Len indent;
    /* flex / grid / table */
    u8 fdir,fwrap,justify,aitems,aself,acontent,jitems,jself;
    u16 grow,shrink; short order; Len gap_row,gap_col;
    const char *gcols,*grows,*gareas,*garea; short gcol_start,gcol_span,grow_start,grow_span,gcol_end,grow_end;
    short z; u8 zset,collapse; short spacing;
    const char *content;
    Var *vars;
    const char *anim; u8 anim_fill,fit,ellip,clamp; u32 fill; int ar;
    Grad *tgrad; u8 clip_text,cols; short rot,sx,sy,colw;   /* text gradient; columns; rotate (deg), scale (permille, 0 = 1) */          /* ar: width/height * 1000 */
} Style;
int  css_begin(int vw,int vh);
int  css_begin_sheets(int vw,int vh,const char *ext,int len);   /* begin + external sheets, cached */
void css_add_sheet(const char *s,int n,const char *base,int origin);     /* origin 0 = browser defaults */
void css_prepare(Node *root);                                             /* collect <style> elements */
Style *css_compute(Node *e,const Style *parent,int pseudo);               /* pseudo 1 ::before, 2 ::after; NULL if no such pseudo */
void css_font_faces(void);
void css_note_text(const char *s);
extern int css_nwf; extern WebFont *css_wf;
int  len_px(Len l,int base);
int  css_color(const char *s,u32 *out);
#endif
