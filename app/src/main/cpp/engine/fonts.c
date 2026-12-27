#include "fonts.h"
#include "ttf.h"
#define NLOCAL 54
#define NWEB 20
#define MAXR 24
static const char *const lfile[NLOCAL]={
    "SANS","SANSB","SANSI","SANSZ","SERIF","SERIFB","SERIFI","SERIFZ","MONO","MONOB","MONOI","MONOZ",
    "CASUAL","CASUALB","SCRIPT","DISPLAY","GOTHIC","MINCHO",
    "ROBO","ROBOB","ROBOI","ROBOZ","OPEN","OPENB","OPENI","OPENZ","MONT","MONTB","DMSA","DMSAB","SRCS","SRCSB","BITT","BITTB","GELA","GELAB","FIRA","FIRAB","POPP","POPPB","INTR","INTRB","CARL","CARLB","CALA","CALAB","CRIM","CRIMB","ANON","ANONB","CARD","ANTO","ARCH","CREL"};
enum {L_CASUAL=12,L_SCRIPT=14,L_DISPLAY=15,L_GOTHIC=16,L_MINCHO=17};
static struct { TtFont f; u8 state; } local[NLOCAL];          /* 0 not loaded, 1 ready, 2 missing */
static struct { TtFont f; char fam[48]; int weight; u8 italic; u8 *mem; u32 pages; u32 rg[MAXR*2]; int nr; } web[NWEB];
static int nweb;
static u32 web_bytes;
static struct{u32 k;u32 face;int v;}ac[1024];              /* advance cache */

/* extra bundled families: first slot, number of styles (1: R, 2: R B, 4: R B I Z), generic class */
static const struct{u8 base,n,cls;}extra[]={{18,4,FAM_SANS},{22,4,FAM_SANS},{26,2,FAM_SANS},{28,2,FAM_SANS},{30,2,FAM_SANS},{32,2,FAM_SERIF},{34,2,FAM_SERIF},{36,2,FAM_SANS},{38,2,FAM_SANS},{40,2,FAM_SANS},{42,2,FAM_SANS},{44,2,FAM_SERIF},{46,2,FAM_SERIF},{48,2,FAM_MONO},{50,1,FAM_SERIF},{51,1,FAM_SANS},{52,1,FAM_SANS},{53,1,FAM_SANS}};
#define FAM_EXTRA 1000
static const struct{const char *n;u8 i;}xnames[]={{"google sans",0},{"product sans",0},{"roboto",0},{"open sans",1},{"montserrat",2},{"dm sans",3},{"source sans",4},{"bitter",5},{"georgia",6},{"gelasio",6},{"fira sans",7},{"poppins",8},{"inter",9},{"calibri",10},{"carlito",10},{"lato",10},{"cambria",11},{"caladea",11},{"crimson",12},{"anonymous pro",13},{"cardo",14},{"anton",15},{"oswald",15},{"archivo black",16},{"comic sans",17},{"comic relief",17},{0,0}};
static int slot_bold(int slot){
    for(u32 i=0;i<sizeof extra/sizeof *extra;i++){int d=slot-extra[i].base;if(d>=0&&d<extra[i].n)return d&1;}
    return (slot<12&&(slot&1))||slot==13;
}
static TtFont *local_font(int i){
    if(local[i].state==0){
        local[i].state=2;
        char name[24];ksnprintf(name,sizeof name,"fonts/%s.WOF",lfile[i]);
        u32 n=0;u8 *w=plat_asset(name,&n);
        if(w){
            u32 len,pg;u8 *tt=woff_unpack(w,n,&len,&pg);
            mem_free_pages(w,(n+4095)/4096);
            if(tt){if(tt_open(&local[i].f,tt,len))local[i].state=1;else mem_free_pages(tt,pg);}
        }
    }
    return local[i].state==1?&local[i].f:0;
}

/* face handle: bits 0-7 slot (local index, or 64+web index), bit 8 synthetic bold, bit 9 synthetic italic, bits 10-13 family class */
#define F_SB 256
#define F_SI 512
static int mkface(int slot,int sb,int si,int fam){return slot|(sb?F_SB:0)|(si?F_SI:0)|(fam<<10);}
int font_face(int fam,int weight,int italic){
    int bold=weight>=600;
    if(fam>=FAM_EXTRA){
        int i=fam-FAM_EXTRA,n=extra[i].n,d=0,sb=0,si=0;
        if(bold){if(n>1)d=1;else sb=1;}
        if(italic){if(n>2)d+=2;else si=1;}
        return mkface(extra[i].base+d,sb,si,extra[i].cls);
    }
    if(fam>=FAM_WEB){
        int base=fam-FAM_WEB,best=-1,score=1<<30;
        if(base<nweb)for(int i=0;i<nweb;i++){
            if(stricmp(web[i].fam,web[base].fam))continue;
            int d=web[i].weight-weight;if(d<0)d=-d;d+=(web[i].italic!=(italic!=0))?2000:0;
            if(d<score){score=d;best=i;}
        }
        if(best>=0)return mkface(64+best,bold&&web[best].weight<600,italic&&!web[best].italic,FAM_SANS);
        fam=FAM_SANS;
    }
    if(fam<=FAM_MONO)return mkface(fam*4+(bold?1:0)+(italic?2:0),0,0,fam);
    if(fam==FAM_CASUAL)return mkface(L_CASUAL+(bold?1:0),0,italic,fam);
    return mkface(fam==FAM_SCRIPT?L_SCRIPT:L_DISPLAY,bold,italic,fam);
}
static const struct{const char *n;u8 fam;}names[]={
    {"monospace",FAM_MONO},{"ui-monospace",FAM_MONO},{"courier",FAM_MONO},{"consolas",FAM_MONO},{"menlo",FAM_MONO},{"monaco",FAM_MONO},{"mono",FAM_MONO},{"code",FAM_MONO},
    {"sans-serif",FAM_SANS},{"sans serif",FAM_SANS},{"system-ui",FAM_SANS},{"arial",FAM_SANS},{"helvetica",FAM_SANS},{"verdana",FAM_SANS},{"segoe",FAM_SANS},{"-apple-system",FAM_SANS},{"tahoma",FAM_SANS},
    {"hiragino kaku",FAM_SANS},{"yu gothic",FAM_SANS},{"meiryo",FAM_SANS},{"gothic",FAM_SANS},{"\xE3\x82\xB4\xE3\x82\xB7\xE3\x83\x83\xE3\x82\xAF",FAM_SANS},{"noto sans",FAM_SANS},
    {"ui-serif",FAM_SERIF},{"serif",FAM_SERIF},{"times",FAM_SERIF},{"georgia",FAM_SERIF},{"garamond",FAM_SERIF},{"cambria",FAM_SERIF},{"palatino",FAM_SERIF},{"mincho",FAM_SERIF},{"\xE6\x98\x8E\xE6\x9C\x9D",FAM_SERIF},
    {"comic",FAM_CASUAL},{"casual",FAM_CASUAL},{"nagi casual",FAM_CASUAL},{"ui-rounded",FAM_CASUAL},
    {"cursive",FAM_SCRIPT},{"script",FAM_SCRIPT},{"dancing",FAM_SCRIPT},{"brush",FAM_SCRIPT},
    {"fantasy",FAM_DISPLAY},{"display",FAM_DISPLAY},{"lobster",FAM_DISPLAY},{"impact",FAM_DISPLAY},{0,0}};
int font_family_id(const char *v,int dflt){
    while(*v){
        while(*v==' '||*v==','||*v=='"'||*v=='\'')v++;
        char t[48];int n=0;while(*v&&*v!=','){if(n<47&&*v!='"'&&*v!='\'')t[n++]=*v;v++;}
        while(n&&t[n-1]==' ')n--;t[n]=0;
        if(!n)continue;
        for(int i=0;i<nweb;i++)if(!stricmp(web[i].fam,t))return FAM_WEB+i;
        for(int i=0;xnames[i].n;i++)if(!stricmp(xnames[i].n,t))return FAM_EXTRA+xnames[i].i;
        for(int i=0;names[i].n;i++)if(!stricmp(names[i].n,t))return names[i].fam;
        for(int i=0;xnames[i].n;i++)if(!strnicmp(t,xnames[i].n,(u32)strlen(xnames[i].n))&&t[strlen(xnames[i].n)]==' ')return FAM_EXTRA+xnames[i].i;
        /* "Courier New", "Times New Roman", "Source Code Pro" ... */
        for(int i=0;names[i].n;i++)if(stristr(t,names[i].n)&&!(names[i].fam==FAM_SERIF&&stristr(t,"sans")))return names[i].fam;
    }
    return dflt;
}
static const TtFont *slot_font(int slot){return slot>=64?(slot-64<nweb?&web[slot-64].f:0):local_font(slot);}
static int in_range(int w,u32 cp){
    if(!web[w].nr)return 1;
    for(int i=0;i<web[w].nr;i++)if(cp>=web[w].rg[i*2]&&cp<=web[w].rg[i*2+1])return 1;
    return 0;
}
/* font + glyph for cp, with fallback to the Japanese faces; NULL = use the bitmap font */
static const TtFont *resolve(int face,u32 cp,int *gid,int *flags){
    int slot=face&255,fam=(face>>10)&15;
    *flags=((face&F_SB)?TT_BOLD:0)|((face&F_SI)?TT_ITALIC:0);
    const TtFont *f=0;
    if(slot>=64){
        int w=slot-64;
        if(w<nweb&&in_range(w,cp)){f=&web[w].f;*gid=tt_gid(f,cp);if(*gid)return f;}
        if(w<nweb)for(int i=0;i<nweb;i++)         /* another subset of the same family */
            if(i!=w&&web[i].italic==web[w].italic&&web[i].weight==web[w].weight&&!stricmp(web[i].fam,web[w].fam)&&in_range(i,cp)){
                f=&web[i].f;*gid=tt_gid(f,cp);if(*gid)return f;}
        int wt=(w<nweb?web[w].weight:400)>=600||(face&F_SB),it=(w<nweb&&web[w].italic)||(face&F_SI);
        face=font_face(FAM_SANS,wt?700:400,it);slot=face&255;*flags=0;
    }
    f=local_font(slot);
    if(f){*gid=tt_gid(f,cp);if(*gid)return f;}
    int bold=(face&F_SB)||slot_bold(slot);
    int ital=(face&F_SI)||(slot<12&&(slot&2))||(slot>=18&&slot<26&&((slot-18)&2));
    *flags=(bold?TT_BOLD:0)|(ital?TT_ITALIC:0);
    if(cp>=0x2E80||cp>=0x250){
        f=local_font(fam==FAM_SERIF?L_MINCHO:L_GOTHIC);
        if(f){*gid=tt_gid(f,cp);if(*gid)return f;}
    }
    if(slot!=0&&cp<0x2E80){f=local_font(0);if(f){*gid=tt_gid(f,cp);if(*gid)return f;}}
    return 0;
}
static int sys_wide(u32 cp){return cp>=0x2E80&&!(cp>=0xFF61&&cp<=0xFF9F);}
static int invisible_cp(u32 cp){return (cp>=0x200B&&cp<=0x200F)||(cp>=0xFE00&&cp<=0xFE0F)||cp==0xFEFF;}
int font_adv(int face,u32 cp,int px){
    if(cp<32)return 0;
    if(cp==0xA0)cp=32;
    u32 k=cp|((u32)px<<21),h=(cp*31u+(u32)px*7u+(u32)face)&1023;
    if(ac[h].k==k&&ac[h].face==(u32)face+1)return ac[h].v;
    int gid,fl,v;const TtFont *f=resolve(face,cp,&gid,&fl);
    if(f){v=tt_advance(f,gid,px);if(fl&TT_BOLD)v+=px*64/40;}
    else v=invisible_cp(cp)?0:sys_wide(cp)?px*64:px*32;
    ac[h].k=k;ac[h].face=(u32)face+1;ac[h].v=v;
    return v;
}
/* glyphs the bundled fonts do not have (most kanji, emoji) come from the phone's fonts */
#define SYSN 512
#define SYSBOX 128
static struct{u32 key;int box;u8 *a;}sysg[SYSN];
static void sys_draw(int face,int x,int base,u32 cp,int px,u16 color){
    if(invisible_cp(cp)||px<4)return;
    int serif=((face>>10)&15)==FAM_SERIF,bold=(face&F_SB)||slot_bold(face&255);
    int gpx=px>100?100:px,box=gpx*5/4+2;if(box>SYSBOX)box=SYSBOX;
    u32 key=cp^((u32)gpx<<21)^((u32)serif<<29)^((u32)bold<<30),h=(key*2654435761u)>>23;
    if(sysg[h].key!=key||!sysg[h].a){
        if(!sysg[h].a)sysg[h].a=malloc(SYSBOX*SYSBOX);
        if(!sysg[h].a)return;
        if(!plat_glyph(cp,gpx,serif,bold,sysg[h].a,box)){sysg[h].key=0;return;}
        sysg[h].key=key;sysg[h].box=box;
    }
    box=sysg[h].box;
    int adv=sys_wide(cp)?gpx:gpx/2;
    gfx_mask(x-(box-adv)/2,base-gpx,box,box,sysg[h].a,color);
}
void font_draw(int face,int x64,int baseline,u32 cp,int px,u16 color){
    if(cp<=32||cp==0xA0)return;
    /* callers work in CSS px: scale to the screen here, so outlines are rasterised at full resolution */
    x64=(int)(((long long)x64*gfx_sc)>>8);baseline=SC(baseline);px=SC(px);
    int gid,fl;const TtFont *f=resolve(face,cp,&gid,&fl);
    if(f){
        const u8 *a;const TtGlyph *g=tt_glyph(f,gid,px,fl,&a);
        if(g&&g->w)gfx_mask((x64+32)/64+g->left,baseline+g->top,g->w,g->h,a,color);
    }else sys_draw(face,(x64+32)/64,baseline,cp,px,color);
}
void font_vmetrics(int face,int px,int *asc,int *desc){
    const TtFont *f=slot_font(face&255);
    if(f){*asc=(f->asc*px+f->upem/2)/f->upem;*desc=(f->desc*px+f->upem/2)/f->upem;}
    else{*asc=px*13/16;*desc=px*3/16;}
    if(*asc<1)*asc=1;
}
void font_web_reset(void){
    for(int i=0;i<nweb;i++)if(web[i].mem)mem_free_pages(web[i].mem,web[i].pages);
    memset(web,0,sizeof web);nweb=0;web_bytes=0;
    memset(ac,0,sizeof ac);tt_flush();      /* slots get reused by the next page */
}
int font_web_add(const char *family,int weight,int italic,const u8 *file,u32 len,const u32 *ranges,int nranges){
    if(nweb>=NWEB||len<12||len>6u*1024*1024)return 0;
    u32 tl=0,pg=0;u8 *t=woff_unpack(file,len,&tl,&pg);
    if(!t){
        if(!memcmp(file,"wOF",3))return 0;                       /* damaged WOFF, or WOFF2 */
        pg=(len+4095)/4096;t=mem_alloc_pages(pg);if(!t)return 0;
        memcpy(t,file,len);tl=len;
    }
    if(web_bytes+pg*4096>10u*1024*1024||!tt_open(&web[nweb].f,t,tl)){mem_free_pages(t,pg);return 0;}
    scpy(web[nweb].fam,family,sizeof web[nweb].fam);web[nweb].weight=weight;web[nweb].italic=italic!=0;web[nweb].mem=t;web[nweb].pages=pg;
    if(nranges>MAXR)nranges=0;
    web[nweb].nr=nranges;if(nranges)memcpy(web[nweb].rg,ranges,(u32)nranges*8);
    web_bytes+=pg*4096;nweb++;return 1;
}
