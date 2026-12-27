#include "ttf.h"
#include "png.h"
static u32 g8(const TtFont *f,u32 o){return o<f->len?f->d[o]:0;}
static u32 g16(const TtFont *f,u32 o){return o+2<=f->len&&o<f->len?((u32)f->d[o]<<8)|f->d[o+1]:0;}
static int s16at(const TtFont *f,u32 o){return (short)g16(f,o);}
static u32 g32(const TtFont *f,u32 o){return (g16(f,o)<<16)|g16(f,o+2);}

int tt_open(TtFont *f,const u8 *data,u32 len){
    static u16 next_id=1;
    memset(f,0,sizeof *f);f->d=data;f->len=len;
    if(len<12)return 0;
    u32 ver=g32(f,0);if(ver!=0x00010000u&&ver!=0x74727565u)return 0;        /* 'OTTO' (CFF outlines) is not supported */
    u32 head=0,hhea=0,maxp=0,cmap=0;int n=(int)g16(f,4);
    for(int i=0;i<n&&i<64;i++){
        u32 r=12+(u32)i*16,tag=g32(f,r),off=g32(f,r+8),l=g32(f,r+12);
        if(off>=len)continue;
        if(tag==0x68656164)head=off;else if(tag==0x68686561)hhea=off;else if(tag==0x6D617870)maxp=off;
        else if(tag==0x636D6170)cmap=off;else if(tag==0x676C7966){f->glyf=off;f->glyf_len=l>len-off?len-off:l;}
        else if(tag==0x6C6F6361)f->loca=off;else if(tag==0x686D7478)f->hmtx=off;
    }
    if(!head||!hhea||!maxp||!cmap||!f->glyf||!f->loca||!f->hmtx)return 0;
    f->upem=(int)g16(f,head+18);f->long_loca=(int)g16(f,head+50);
    f->asc=s16at(f,hhea+4);f->desc=-s16at(f,hhea+6);f->nhm=(int)g16(f,hhea+34);f->nglyphs=(int)g16(f,maxp+4);
    if(f->upem<16||f->upem>16384||!f->nhm)return 0;
    if(f->asc<=0||f->asc>f->upem*3)f->asc=f->upem*9/10;
    if(f->desc<0||f->desc>f->upem*2)f->desc=f->upem/4;
    int best=0;
    for(int i=0,m=(int)g16(f,cmap+2);i<m&&i<32;i++){
        u32 pl=g16(f,cmap+4+(u32)i*8),enc=g16(f,cmap+6+(u32)i*8),off=cmap+g32(f,cmap+8+(u32)i*8),fmt=g16(f,off);
        if(!(pl==0||(pl==3&&(enc==1||enc==10))))continue;
        int q=fmt==12?2:fmt==4?1:0;
        if(q>best){best=q;f->cmap=off;f->cmap_fmt=(int)fmt;}
    }
    if(!best)return 0;
    f->id=next_id++;
    return 1;
}
int tt_gid(const TtFont *f,u32 cp){
    if(f->cmap_fmt==12){
        u32 n=g32(f,f->cmap+12);if(n>f->len/12)n=f->len/12;
        u32 lo=0,hi=n;
        while(lo<hi){
            u32 m=(lo+hi)/2,r=f->cmap+16+m*12,a=g32(f,r),b=g32(f,r+4);
            if(cp<a)hi=m;else if(cp>b)lo=m+1;else{u32 g=g32(f,r+8)+cp-a;return g<(u32)f->nglyphs?(int)g:0;}
        }
        return 0;
    }
    if(cp>0xFFFF)return 0;
    u32 sc=g16(f,f->cmap+6)/2;
    u32 ends=f->cmap+14,starts=ends+sc*2+2,deltas=starts+sc*2,ranges=deltas+sc*2;
    u32 lo=0,hi=sc;
    while(lo<hi){u32 m=(lo+hi)/2;if(g16(f,ends+m*2)<cp)lo=m+1;else hi=m;}
    if(lo>=sc)return 0;
    u32 st=g16(f,starts+lo*2);if(cp<st)return 0;
    u32 dl=g16(f,deltas+lo*2),ro=g16(f,ranges+lo*2),g;
    if(!ro)g=(cp+dl)&0xFFFF;
    else{g=g16(f,ranges+lo*2+ro+(cp-st)*2);if(g)g=(g+dl)&0xFFFF;}
    return g<(u32)f->nglyphs?(int)g:0;
}
int tt_advance(const TtFont *f,int gid,int px){
    int i=gid<f->nhm?gid:f->nhm-1;
    int a=(int)g16(f,f->hmtx+(u32)i*4);
    return (a*px*64+f->upem/2)/f->upem;
}

/* ---------- outline -> edges ---------- */
#define MAXE 6000
#define MAXPT 2000
typedef struct { int x0,y0,x1,y1; } Edge;               /* 1/64 px, y down, baseline at 0 */
typedef struct { short x,y; u8 on; } Pt;
static Edge *edges;static int ne;
static Pt *pts;
typedef struct { int a,b,c,d,e,f; } Mat;                /* 2x2 in 2.14, offset in font units */
static int R_px,R_upem,R_ital;
static void conv(int fx,int fy,int *x,int *y){
    int X=fx*R_px*64/R_upem,Y=-(fy*R_px*64/R_upem);
    if(R_ital)X+=(-Y*52)/256;
    *x=X;*y=Y;
}
static void edge(int x0,int y0,int x1,int y1){
    if(y0==y1||ne>=MAXE)return;
    edges[ne].x0=x0;edges[ne].y0=y0;edges[ne].x1=x1;edges[ne].y1=y1;ne++;
}
static void quad(int x0,int y0,int cx,int cy,int x1,int y1){
    int dx=x0-2*cx+x1,dy=y0-2*cy+y1;if(dx<0)dx=-dx;if(dy<0)dy=-dy;
    int d=dx+dy,n=1;while(n<12&&d>n*n*24)n++;
    int px=x0,py=y0;
    for(int i=1;i<=n;i++){
        int u=n-i,x=(x0*u*u+2*cx*u*i+x1*i*i)/(n*n),y=(y0*u*u+2*cy*u*i+y1*i*i)/(n*n);
        edge(px,py,x,y);px=x;py=y;
    }
}
static void contour(const Pt *p,int n){
    if(n<2)return;
    int sx,sy,cx=0,cy=0,have=0,lx,ly,x,y,start=0;
    if(p[0].on){conv(p[0].x,p[0].y,&sx,&sy);start=1;}
    else if(p[n-1].on){conv(p[n-1].x,p[n-1].y,&sx,&sy);n--;}
    else{int ax,ay,bx,by;conv(p[0].x,p[0].y,&ax,&ay);conv(p[n-1].x,p[n-1].y,&bx,&by);sx=(ax+bx)/2;sy=(ay+by)/2;}
    lx=sx;ly=sy;
    for(int i=start;i<n;i++){
        conv(p[i].x,p[i].y,&x,&y);
        if(p[i].on){if(have)quad(lx,ly,cx,cy,x,y);else edge(lx,ly,x,y);have=0;lx=x;ly=y;}
        else{
            if(have){int mx_=(cx+x)/2,my_=(cy+y)/2;quad(lx,ly,cx,cy,mx_,my_);lx=mx_;ly=my_;}
            cx=x;cy=y;have=1;
        }
    }
    if(have)quad(lx,ly,cx,cy,sx,sy);else edge(lx,ly,sx,sy);
}
static int glyph_range(const TtFont *f,int gid,u32 *off,u32 *len){
    if(gid<0||gid>=f->nglyphs)return 0;
    u32 a,b;
    if(f->long_loca){a=g32(f,f->loca+(u32)gid*4);b=g32(f,f->loca+(u32)gid*4+4);}
    else{a=g16(f,f->loca+(u32)gid*2)*2;b=g16(f,f->loca+(u32)gid*2+2)*2;}
    if(b<=a||b>f->glyf_len)return 0;
    *off=f->glyf+a;*len=b-a;return 1;
}
static void outline(const TtFont *f,int gid,const Mat *m,int depth,int *budget){
    u32 o,l;if(depth>4||--*budget<0||!glyph_range(f,gid,&o,&l))return;
    u32 end=o+l;int nc=s16at(f,o);
    if(nc<0){
        u32 p=o+10;u32 fl;
        do{
            fl=g16(f,p);int sub=(int)g16(f,p+2);p+=4;int dx=0,dy=0;
            if(fl&1){if(fl&2){dx=s16at(f,p);dy=s16at(f,p+2);}p+=4;}
            else{if(fl&2){dx=(signed char)g8(f,p);dy=(signed char)g8(f,p+1);}p+=2;}
            Mat c={16384,0,0,16384,dx,dy};
            if(fl&8){c.a=c.d=s16at(f,p);p+=2;}
            else if(fl&64){c.a=s16at(f,p);c.d=s16at(f,p+2);p+=4;}
            else if(fl&128){c.a=s16at(f,p);c.b=s16at(f,p+2);c.c=s16at(f,p+4);c.d=s16at(f,p+6);p+=8;}
            Mat r;                                             /* parent * child */
            r.a=(m->a*c.a+m->c*c.b)>>14;r.b=(m->b*c.a+m->d*c.b)>>14;
            r.c=(m->a*c.c+m->c*c.d)>>14;r.d=(m->b*c.c+m->d*c.d)>>14;
            r.e=((m->a*c.e+m->c*c.f)>>14)+m->e;r.f=((m->b*c.e+m->d*c.f)>>14)+m->f;
            outline(f,sub,&r,depth+1,budget);
        }while((fl&32)&&p<end);
        return;
    }
    if(nc==0||nc>400)return;
    u32 p=o+10;int np=(int)g16(f,p+(u32)(nc-1)*2)+1;
    if(np<=0||np>MAXPT)return;
    u32 ends=p;p+=(u32)nc*2;p+=2+g16(f,p);
    static u8 flags[MAXPT];
    for(int i=0;i<np&&p<end;){
        u8 fl=(u8)g8(f,p++);flags[i++]=fl;
        if(fl&8){int r=(int)g8(f,p++);while(r--&&i<np)flags[i++]=fl;}
    }
    int v=0;
    for(int i=0;i<np;i++){
        if(flags[i]&2){int d=(int)g8(f,p++);v+=(flags[i]&16)?d:-d;}
        else if(!(flags[i]&16)){v+=s16at(f,p);p+=2;}
        pts[i].x=(short)v;pts[i].on=flags[i]&1;
    }
    v=0;
    for(int i=0;i<np;i++){
        if(flags[i]&4){int d=(int)g8(f,p++);v+=(flags[i]&32)?d:-d;}
        else if(!(flags[i]&32)){v+=s16at(f,p);p+=2;}
        pts[i].y=(short)v;
    }
    for(int i=0;i<np;i++){
        int x=pts[i].x,y=pts[i].y;
        pts[i].x=(short)(((m->a*x+m->c*y)>>14)+m->e);
        pts[i].y=(short)(((m->b*x+m->d*y)>>14)+m->f);
    }
    int s=0;
    for(int c=0;c<nc;c++){
        int e=(int)g16(f,ends+(u32)c*2);
        if(e<s||e>=np)break;
        contour(pts+s,e-s+1);s=e+1;
    }
}

/* ---------- raster + cache ---------- */
#define NSLOT 4096
#define ARENA (12u*1024*1024)
#define SUB 4
static TtGlyph *slots;static u32 *slotpx;static u8 *arena;static u32 aused,nused;
static void flush_cache(void){memset(slots,0,NSLOT*sizeof *slots);aused=0;nused=0;}
void tt_flush(void){if(slots)flush_cache();}
static int init_mem(void){
    if(arena)return 1;
    edges=mem_alloc_pages((MAXE*sizeof(Edge)+4095)/4096);
    pts=mem_alloc_pages((MAXPT*sizeof(Pt)+4095)/4096);
    slots=mem_alloc_pages((NSLOT*sizeof(TtGlyph)+4095)/4096);
    arena=mem_alloc_pages(ARENA/4096);
    if(!edges||!pts||!slots||!arena){arena=0;return 0;}
    flush_cache();return 1;
}
static void raster(u8 *out,int w,int h,int left64,int top64){
    static int xs[256];static signed char dir[256];static unsigned short acc[260];
    for(int row=0;row<h;row++){
        memset(acc,0,(u32)w*sizeof acc[0]);
        for(int s=0;s<SUB;s++){
            int y=top64+row*64+(64*s+32)/SUB,n=0;
            for(int i=0;i<ne&&n<256;i++){
                const Edge *e=&edges[i];int y0=e->y0,y1=e->y1;signed char d=1;
                if(y0>y1){y0=e->y1;y1=e->y0;d=-1;}
                if(y<y0||y>=y1)continue;
                int x=e->x0+(e->x1-e->x0)*(y-e->y0)/(e->y1-e->y0)-left64,j=n++;
                while(j&&xs[j-1]>x){xs[j]=xs[j-1];dir[j]=dir[j-1];j--;}
                xs[j]=x;dir[j]=d;
            }
            int wind=0;
            for(int i=0;i+1<n;i++){
                wind+=dir[i];if(!wind)continue;
                int a=xs[i],b=xs[i+1];if(a<0)a=0;if(b>w*64)b=w*64;
                if(b<=a)continue;
                int pa=a>>6,pb=(b-1)>>6;
                if(pa==pb)acc[pa]+=(unsigned short)(b-a);
                else{acc[pa]+=(unsigned short)(64-(a&63));for(int p=pa+1;p<pb;p++)acc[p]+=64;acc[pb]+=(unsigned short)(b-pb*64);}
            }
        }
        for(int x=0;x<w;x++){int v=acc[x]*255/(64*SUB);out[row*w+x]=(u8)(v>255?255:v);}
    }
}
const TtGlyph *tt_glyph(const TtFont *f,int gid,int px,int flags,const u8 **alpha){
    if(px<4||!init_mem())return 0;
    if(px>384)px=384;
    u32 key=((u32)f->id<<27)^((u32)(f->id>>5)<<3)^((u32)gid<<11)^((u32)px<<3)^((u32)flags<<1)^1u;
    u32 id=((u32)f->id<<16)|(u32)gid,extra=((u32)px<<2)|(u32)flags;
    static u32 *ids,*exs;
    if(!ids){ids=mem_alloc_pages((NSLOT*4+4095)/4096);exs=mem_alloc_pages((NSLOT*4+4095)/4096);if(!ids||!exs){ids=0;return 0;}}
    u32 h=(key*2654435761u)>>20;
    for(;;h=(h+1)&(NSLOT-1)){
        TtGlyph *g=&slots[h];
        if(!g->key)break;
        if(ids[h]==id&&exs[h]==extra){*alpha=arena+g->off;return g;}
    }
    R_px=px;R_upem=f->upem;R_ital=(flags&TT_ITALIC)!=0;ne=0;
    Mat m={16384,0,0,16384,0,0};int budget=64;
    outline(f,gid,&m,0,&budget);
    int minx=0x7fffffff,miny=0x7fffffff,maxx=-0x7fffffff,maxy=-0x7fffffff;
    for(int i=0;i<ne;i++){
        const Edge *e=&edges[i];
        if(e->x0<minx)minx=e->x0;if(e->x1<minx)minx=e->x1;if(e->x0>maxx)maxx=e->x0;if(e->x1>maxx)maxx=e->x1;
        if(e->y0<miny)miny=e->y0;if(e->y1<miny)miny=e->y1;if(e->y0>maxy)maxy=e->y0;if(e->y1>maxy)maxy=e->y1;
    }
    int w=0,hh=0,left=0,top=0,bold=0;
    if(flags&TT_BOLD){bold=px*64/30;if(bold<32)bold=32;if(bold>128)bold=128;}
    if(ne){
        left=minx>>6;top=miny>>6;w=((maxx+63)>>6)-left+((bold+63)>>6);hh=((maxy+63)>>6)-top;
        if(w>500)w=500;if(hh>500)hh=500;if(w<0)w=0;if(hh<0)hh=0;
    }
    if(aused+(u32)(w*hh)>ARENA||nused>NSLOT*3/4){flush_cache();h=(key*2654435761u)>>20;}
    u8 *bm=arena+aused;
    if(w&&hh){
        raster(bm,w,hh,left*64,top*64);
        for(int left_=bold;left_>0;left_-=64){           /* synthetic bold: smear to the right */
            int k=left_>=64?256:left_*4;
            for(int y=0;y<hh;y++){u8 *r=bm+y*w;for(int x=w-1;x>0;x--){int v=r[x-1]*k>>8,s=r[x]+v*(255-r[x])/255;r[x]=(u8)(s>255?255:s);}}
        }
    }
    TtGlyph *g=&slots[h];
    g->key=key?key:1;g->w=(short)w;g->h=(short)hh;g->left=(short)left;g->top=(short)top;g->off=aused;
    ids[h]=id;exs[h]=extra;aused+=(u32)(w*hh+3)&~3u;nused++;
    *alpha=bm;return g;
}

/* ---------- WOFF 1.0 ---------- */
static u32 be32(const u8 *p){return ((u32)p[0]<<24)|((u32)p[1]<<16)|((u32)p[2]<<8)|p[3];}
static void put32(u8 *p,u32 v){p[0]=(u8)(v>>24);p[1]=(u8)(v>>16);p[2]=(u8)(v>>8);p[3]=(u8)v;}
u8 *woff_unpack(const u8 *d,u32 n,u32 *out_len,u32 *pages){
    if(n<44||be32(d)!=0x774F4646u)return 0;
    u32 flavor=be32(d+4),nt=((u32)d[12]<<8)|d[13],total=be32(d+16);
    if(!nt||nt>64||total<12+nt*16||total>12u*1024*1024||44+nt*20>n)return 0;
    u32 np=(total+4095)/4096;u8 *o=mem_alloc_pages(np);if(!o)return 0;
    memset(o,0,np*4096);
    put32(o,flavor);o[4]=(u8)(nt>>8);o[5]=(u8)nt;
    u32 pos=12+nt*16;
    for(u32 i=0;i<nt;i++){
        const u8 *e=d+44+i*20;u32 off=be32(e+4),cl=be32(e+8),ol=be32(e+12);
        if(off>n||cl>n-off||ol>total||pos>total-ol||cl>ol)goto bad;
        u8 *r=o+12+i*16;memcpy(r,e,4);put32(r+4,be32(e+16));put32(r+8,pos);put32(r+12,ol);
        if(cl==ol)memcpy(o+pos,d+off,ol);
        else if(zlib_inflate(d+off,cl,o+pos,ol)!=(int)ol)goto bad;
        pos+=(ol+3)&~3u;if(pos>total)pos=total;
    }
    *out_len=total;*pages=np;return o;
bad:
    mem_free_pages(o,np);return 0;
}
