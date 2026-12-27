/* Inline <svg>: shapes, groups, transforms, <use>, linear / radial gradients and <text>, rendered through a
   coverage mask (also used by <canvas>).  Integer only.  Input coordinates are 1/256 user units, device
   coordinates 1/256 px.  Not supported: masks, clip paths, patterns, filters.  Included by web_layout.c. */
#define SVG_MAXE 12000
#define SVG_MAXDIM 2048
typedef struct { int x0,y0,x1,y1; signed char dir; } SEdge;
typedef struct {
    SEdge *e; int n;
    int ma,mb,mc,md,me,mf;                          /* user -> device: 16.16 factors, 1/256 px offset */
    int stroke_half;                                /* 0: filling; else half stroke width in device 1/256 px */
} Svg;

static int iabs(int v){return v<0?-v:v;}
static int svg_num(const char **pp,int *out){       /* number -> 1/256 */
    const char *p=*pp;while(*p==' '||*p==','||*p=='\n'||*p=='\t'||*p=='\r')p++;
    int neg=0;if(*p=='-'){neg=1;p++;}else if(*p=='+')p++;
    if(!((*p>='0'&&*p<='9')||*p=='.'))return 0;
    int v=0,fr=0,div=1;
    while(*p>='0'&&*p<='9'){if(v<100000)v=v*10+*p-'0';p++;}
    if(*p=='.'){p++;while(*p>='0'&&*p<='9'){if(div<10000){fr=fr*10+*p-'0';div*=10;}p++;}}
    int e=0;if((*p=='e'||*p=='E')&&(p[1]=='-'||(p[1]>='0'&&p[1]<='9'))){int en=0,s=1;p++;if(*p=='-'){s=-1;p++;}while(*p>='0'&&*p<='9')en=en*10+*p++-'0';e=s*en;}
    int r=v*256+fr*256/div;while(e<0){r/=10;e++;}while(e>0&&r<3000000){r*=10;e--;}
    *out=neg?-r:r;*pp=p;return 1;
}
static void svg_dev(const Svg *g,int x,int y,int *X,int *Y){
    *X=muldiv(x,g->ma,65536)+muldiv(y,g->mc,65536)+g->me;*Y=muldiv(x,g->mb,65536)+muldiv(y,g->md,65536)+g->mf;
}
static void svg_edge(Svg *g,int x0,int y0,int x1,int y1){       /* device coordinates */
    if(y0==y1||g->n>=SVG_MAXE)return;
    SEdge *e=&g->e[g->n++];
    if(y0<y1){e->x0=x0;e->y0=y0;e->x1=x1;e->y1=y1;e->dir=1;}else{e->x0=x1;e->y0=y1;e->x1=x0;e->y1=y0;e->dir=-1;}
}
static void svg_seg(Svg *g,int x0,int y0,int x1,int y1){        /* user coordinates */
    int X0,Y0,X1,Y1;svg_dev(g,x0,y0,&X0,&Y0);svg_dev(g,x1,y1,&X1,&Y1);
    if(!g->stroke_half){svg_edge(g,X0,Y0,X1,Y1);return;}
    int dx=X1-X0,dy=Y1-Y0,h=g->stroke_half;
    int sh=0,ax=iabs(dx),ay=iabs(dy);while((ax>>sh)>30000||(ay>>sh)>30000)sh++;
    int len=isqrt_((u32)((ax>>sh)*(ax>>sh))+(u32)((ay>>sh)*(ay>>sh)))<<sh;if(!len)return;
    int nx=muldiv(-dy,h,len),ny=muldiv(dx,h,len),tx=ny,ty=-nx;          /* normal and tangent, length h */
    X0-=tx;Y0-=ty;X1+=tx;Y1+=ty;                                       /* square caps also close the joints */
    svg_edge(g,X0+nx,Y0+ny,X1+nx,Y1+ny);svg_edge(g,X1+nx,Y1+ny,X1-nx,Y1-ny);
    svg_edge(g,X1-nx,Y1-ny,X0-nx,Y0-ny);svg_edge(g,X0-nx,Y0-ny,X0+nx,Y0+ny);
}
static void svg_cubic(Svg *g,int x0,int y0,int x1,int y1,int x2,int y2,int x3,int y3){
    int px=x0,py=y0;
    for(int i=1;i<=12;i++){
        int t=i*256/12,u=256-t;
        int a=(u*u>>8)*u>>8,b=(3*u*u>>8)*t>>8,c=(3*u*t>>8)*t>>8,d=256-a-b-c;
        int x=muldiv(x0,a,256)+muldiv(x1,b,256)+muldiv(x2,c,256)+muldiv(x3,d,256);
        int y=muldiv(y0,a,256)+muldiv(y1,b,256)+muldiv(y2,c,256)+muldiv(y3,d,256);
        svg_seg(g,px,py,x,y);px=x;py=y;
    }
}
static int svg_len(int x,int y){
    int sh=0,ax=iabs(x),ay=iabs(y);while((ax>>sh)>30000||(ay>>sh)>30000)sh++;
    return isqrt_((u32)((ax>>sh)*(ax>>sh))+(u32)((ay>>sh)*(ay>>sh)))<<sh;
}
/* circular arc around (cx,cy) from a to b (relative to the centre), the short way; bisected recursively */
static void svg_arcpart(Svg *g,int cx,int cy,int r,int ax,int ay,int bx,int by,int depth){
    if(!depth){svg_seg(g,cx+ax,cy+ay,cx+bx,cy+by);return;}
    int mx=(ax+bx)/2,my=(ay+by)/2,l=svg_len(mx,my);if(!l){mx=-ay;my=ax;l=svg_len(mx,my);if(!l)return;}
    mx=muldiv(mx,r,l);my=muldiv(my,r,l);
    svg_arcpart(g,cx,cy,r,ax,ay,mx,my,depth-1);svg_arcpart(g,cx,cy,r,mx,my,bx,by,depth-1);
}
/* SVG elliptical arc (x-axis rotation ignored) */
static void svg_arc(Svg *g,int x0,int y0,int rx,int ry,int large,int sweep,int x1,int y1){
    rx=iabs(rx);ry=iabs(ry);
    if(!rx||!ry||(x0==x1&&y0==y1)){svg_seg(g,x0,y0,x1,y1);return;}
    /* work in a space where the ellipse is a circle of radius rx */
    int X0=x0,Y0=muldiv(y0,rx,ry),X1=x1,Y1=muldiv(y1,rx,ry),r=rx;
    int dx=X1-X0,dy=Y1-Y0,d=svg_len(dx,dy);if(!d)return;
    if(d>2*r)r=(d+1)/2;
    int half=d/2,rr=r/16,hh=half/16,h=rr>hh?isqrt_((u32)(rr*rr-hh*hh))*16:0;
    int s=(large!=sweep)?1:-1;
    int cx=(X0+X1)/2+s*muldiv(-dy,h,d),cy=(Y0+Y1)/2+s*muldiv(dx,h,d);
    int ax=X0-cx,ay=Y0-cy,bx=X1-cx,by=Y1-cy;
    /* emit in the scaled space, then squash y back */
    Svg t=*g;t.mc=muldiv(g->mc,ry,rx);t.md=muldiv(g->md,ry,rx);
    int mx=(ax+bx)/2,my=(ay+by)/2,l=svg_len(mx,my);
    if(l<r/64){mx=-ay;my=ax;if(!sweep){mx=-mx;my=-my;}l=svg_len(mx,my);}
    else if(large){mx=-mx;my=-my;}
    if(!l)return;
    mx=muldiv(mx,r,l);my=muldiv(my,r,l);
    svg_arcpart(&t,cx,cy,r,ax,ay,mx,my,4);svg_arcpart(&t,cx,cy,r,mx,my,bx,by,4);
    g->n=t.n;
}
static void svg_path(Svg *g,const char *d){
    int x=0,y=0,sx=0,sy=0,px=0,py=0;char cmd=0,last=0;
    int a[7];
    while(*d&&g->n<SVG_MAXE){
        while(*d==' '||*d==','||*d=='\n'||*d=='\t'||*d=='\r')d++;
        if(!*d)break;
        if((*d>='A'&&*d<='Z')||(*d>='a'&&*d<='z'))cmd=*d++;
        char u=(char)(cmd&~32);int rel=cmd>='a';
        int bx=rel?x:0,by=rel?y:0;
        if(u=='Z'){if(x!=sx||y!=sy)svg_seg(g,x,y,sx,sy);x=sx;y=sy;last='Z';cmd=0;continue;}
        int need=u=='M'||u=='L'||u=='T'?2:u=='H'||u=='V'?1:u=='C'?6:u=='S'||u=='Q'?4:u=='A'?7:0;
        if(!need)break;
        for(int i=0;i<need;i++){
            if(u=='A'&&(i==3||i==4)){while(*d==' '||*d==',')d++;if(*d!='0'&&*d!='1')return;a[i]=*d++-'0';continue;}
            if(!svg_num(&d,&a[i]))return;
        }
        if(u=='M'){
            if(!g->stroke_half&&(x!=sx||y!=sy))svg_seg(g,x,y,sx,sy);          /* open subpaths fill closed */
            x=bx+a[0];y=by+a[1];sx=x;sy=y;cmd=rel?'l':'L';
        } else if(u=='L'){svg_seg(g,x,y,bx+a[0],by+a[1]);x=bx+a[0];y=by+a[1];}
        else if(u=='H'){int nx=(rel?x:0)+a[0];svg_seg(g,x,y,nx,y);x=nx;}
        else if(u=='V'){int ny=(rel?y:0)+a[0];svg_seg(g,x,y,x,ny);y=ny;}
        else if(u=='C'){svg_cubic(g,x,y,bx+a[0],by+a[1],bx+a[2],by+a[3],bx+a[4],by+a[5]);px=bx+a[2];py=by+a[3];x=bx+a[4];y=by+a[5];}
        else if(u=='S'){int c1x=last=='C'?2*x-px:x,c1y=last=='C'?2*y-py:y;svg_cubic(g,x,y,c1x,c1y,bx+a[0],by+a[1],bx+a[2],by+a[3]);px=bx+a[0];py=by+a[1];x=bx+a[2];y=by+a[3];u='C';}
        else if(u=='Q'||u=='T'){
            int qx,qy,ex,ey;
            if(u=='Q'){qx=bx+a[0];qy=by+a[1];ex=bx+a[2];ey=by+a[3];}
            else{qx=last=='Q'?2*x-px:x;qy=last=='Q'?2*y-py:y;ex=bx+a[0];ey=by+a[1];}
            svg_cubic(g,x,y,x+(qx-x)*2/3,y+(qy-y)*2/3,ex+(qx-ex)*2/3,ey+(qy-ey)*2/3,ex,ey);
            px=qx;py=qy;x=ex;y=ey;u='Q';
        } else if(u=='A'){svg_arc(g,x,y,a[0],a[1],a[3],a[4],bx+a[5],by+a[6]);x=bx+a[5];y=by+a[6];}
        last=u;
    }
    if(!g->stroke_half&&(x!=sx||y!=sy))svg_seg(g,x,y,sx,sy);
}
/* attribute of the tag that starts at [p,e) */
static int svg_attr(const char *p,const char *e,const char *name,char *out,int cap){
    int nl=(int)strlen(name);
    for(const char *q=p+1;q+nl<e;q++){
        if((q[-1]==' '||q[-1]=='\n'||q[-1]=='\t'||q[-1]=='\r'||q[-1]=='"'||q[-1]=='\'')&&!strnicmp(q,name,(u32)nl)){
            const char *v=q+nl;while(v<e&&*v==' ')v++;if(v>=e||*v!='=')continue;
            v++;while(v<e&&*v==' ')v++;
            char qc=*v=='"'||*v=='\''?*v++:0;int n=0;
            while(v<e&&(qc?*v!=qc:(*v!=' '&&*v!='>'&&*v!='/'))){if(n<cap-1)out[n++]=*v;v++;}
            out[n]=0;return n;
        }
    }
    out[0]=0;return 0;
}
static int svg_n(const char *p,const char *e,const char *name,int dflt){
    char b[32];const char *q=b;int v;return svg_attr(p,e,name,b,sizeof b)&&svg_num(&q,&v)?v:dflt;
}
static void svg_ellipse(Svg *g,int cx,int cy,int rx,int ry){
    if(rx<=0||ry<=0)return;
    svg_arc(g,cx-rx,cy,rx,ry,0,1,cx+rx,cy);svg_arc(g,cx+rx,cy,rx,ry,0,1,cx-rx,cy);
}
static void svg_shape(Svg *g,const char *tag,const char *p,const char *e){
    static char d[8192];
    if(!strcmp(tag,"path")){if(svg_attr(p,e,"d",d,sizeof d))svg_path(g,d);}
    else if(!strcmp(tag,"circle")){int r=svg_n(p,e,"r",0);svg_ellipse(g,svg_n(p,e,"cx",0),svg_n(p,e,"cy",0),r,r);}
    else if(!strcmp(tag,"ellipse"))svg_ellipse(g,svg_n(p,e,"cx",0),svg_n(p,e,"cy",0),svg_n(p,e,"rx",0),svg_n(p,e,"ry",0));
    else if(!strcmp(tag,"rect")){
        int x=svg_n(p,e,"x",0),y=svg_n(p,e,"y",0),w=svg_n(p,e,"width",0),h=svg_n(p,e,"height",0),r=svg_n(p,e,"rx",0);
        if(w<=0||h<=0)return;
        if(r>w/2)r=w/2;if(r>h/2)r=h/2;
        svg_seg(g,x+r,y,x+w-r,y);if(r)svg_arc(g,x+w-r,y,r,r,0,1,x+w,y+r);
        svg_seg(g,x+w,y+r,x+w,y+h-r);if(r)svg_arc(g,x+w,y+h-r,r,r,0,1,x+w-r,y+h);
        svg_seg(g,x+w-r,y+h,x+r,y+h);if(r)svg_arc(g,x+r,y+h,r,r,0,1,x,y+h-r);
        svg_seg(g,x,y+h-r,x,y+r);if(r)svg_arc(g,x,y+r,r,r,0,1,x+r,y);
    } else if(!strcmp(tag,"line"))svg_seg(g,svg_n(p,e,"x1",0),svg_n(p,e,"y1",0),svg_n(p,e,"x2",0),svg_n(p,e,"y2",0));
    else if(!strcmp(tag,"polygon")||!strcmp(tag,"polyline")){
        if(!svg_attr(p,e,"points",d,sizeof d))return;
        const char *q=d;int fx,fy,x,y,lx,ly;
        if(!svg_num(&q,&fx)||!svg_num(&q,&fy))return;
        lx=fx;ly=fy;
        while(svg_num(&q,&x)&&svg_num(&q,&y)){svg_seg(g,lx,ly,x,y);lx=x;ly=y;}
        if(!strcmp(tag,"polygon")||!g->stroke_half)svg_seg(g,lx,ly,fx,fy);
    }
}
/* nonzero winding, 4 sub-scanlines per row */
static void svg_raster(const Svg *g,u8 *mask,int w,int h){
    static int cov[SVG_MAXDIM+1],xs[256];static signed char ds[256];
    for(int row=0;row<h;row++){
        memset(cov,0,(u32)(w+1)*sizeof(int));
        for(int sub=0;sub<4;sub++){
            int y=row*256+32+sub*64,n=0;
            for(int i=0;i<g->n&&n<256;i++){
                const SEdge *e=&g->e[i];if(y<e->y0||y>=e->y1)continue;
                int x=e->x0+muldiv(e->x1-e->x0,y-e->y0,e->y1-e->y0);
                int j=n++;while(j>0&&xs[j-1]>x){xs[j]=xs[j-1];ds[j]=ds[j-1];j--;}
                xs[j]=x;ds[j]=e->dir;
            }
            int wind=0;
            for(int i=0;i+1<n;i++){
                wind+=ds[i];if(!wind)continue;
                int a=xs[i],b=xs[i+1];if(a<0)a=0;if(b>w*256)b=w*256;if(b<=a)continue;
                int pa=a>>8,pb=b>>8;
                if(pa==pb)cov[pa]+=b-a;
                else{cov[pa]+=256-(a&255);for(int q=pa+1;q<pb;q++)cov[q]+=256;cov[pb]+=b&255;}
            }
        }
        for(int q=0;q<w;q++){int v=cov[q]/4;mask[row*w+q]=(u8)(v>255?255:v);}
    }
}
/* rasterise only the part of a W x H surface that the edges touch; returns the window and its mask */
static SEdge *svg_edges_;static u8 *svg_mask_;
static int svg_buffers(void){
    if(!svg_edges_)svg_edges_=mem_alloc_pages((SVG_MAXE*sizeof(SEdge)+4095)/4096);
    if(!svg_mask_)svg_mask_=mem_alloc_pages((SVG_MAXDIM*SVG_MAXDIM+4095)/4096);
    return svg_edges_&&svg_mask_;
}
static int svg_window(Svg *g,int W,int H,int *bx,int *by,int *bw,int *bh){
    int x0=0x7FFFFFFF,y0=0x7FFFFFFF,x1=-0x7FFFFFFF,y1=-0x7FFFFFFF;
    for(int i=0;i<g->n;i++){const SEdge *e=&g->e[i];
        x0=imin_(x0,imin_(e->x0,e->x1));x1=imax_(x1,imax_(e->x0,e->x1));y0=imin_(y0,e->y0);y1=imax_(y1,e->y1);}
    if(!g->n)return 0;
    x0=imax_(0,x0>>8);y0=imax_(0,y0>>8);x1=imin_(W,(x1+255)>>8);y1=imin_(H,(y1+255)>>8);
    if(x1-x0>SVG_MAXDIM)x1=x0+SVG_MAXDIM;if(y1-y0>SVG_MAXDIM)y1=y0+SVG_MAXDIM;
    if(x1<=x0||y1<=y0)return 0;
    for(int i=0;i<g->n;i++){SEdge *e=&g->e[i];e->x0-=x0*256;e->x1-=x0*256;e->y0-=y0*256;e->y1-=y0*256;}
    *bx=x0;*by=y0;*bw=x1-x0;*bh=y1-y0;
    svg_raster(g,svg_mask_,*bw,*bh);
    return 1;
}

/* ---- the document ---- */
/* svg_reg: every inline <svg> of the page, for shared sprites */
static const char *svg_tag_end(const char *p,const char *end){
    const char *q=p+1;while(q<end&&*q!='>'){if(*q=='"'||*q=='\''){char c=*q++;while(q<end&&*q!=c)q++;}if(q<end)q++;}
    return q;
}
static void svg_tag_name(const char *p,const char *q,char *tag){
    int n=0;for(const char *t=p+1;t<q&&n<15&&(((*t|32)>='a'&&(*t|32)<='z')||(*t>='0'&&*t<='9'));t++)tag[n++]=(char)ktolower(*t);
    tag[n]=0;
}
/* the '<' of the close tag matching the element whose open tag ends at q */
static const char *svg_close(const char *q,const char *end,const char *tag){
    if(q>=end||q[-1]=='/')return q;
    int depth=1;char t[16];
    for(const char *p=q;(p=strchr(p,'<'))&&p<end;){
        const char *e=svg_tag_end(p,end);
        if(p[1]=='/'){svg_tag_name(p+1,e,t);if(!strcmp(t,tag)&&!--depth)return p;}
        else{svg_tag_name(p,e,t);if(!strcmp(t,tag)&&e<end&&e[-1]!='/')depth++;}
        p=e;
    }
    return end;
}
/* element with id="id": in this <svg> first, then in the others */
static const char *svg_find(const char *src,const char *id,const char **doc_end){
    int l=(int)strlen(id);
    for(int k=-1;k<svg_nreg;k++){
        const char *d=k<0?src:svg_reg[k],*end=d+strlen(d);
        for(const char *p=d;(p=stristr(p,"id="));p+=3){
            if(p==d||(p[-1]!=' '&&p[-1]!='\n'&&p[-1]!='\t'))continue;
            const char *v=p+3;if(*v=='"'||*v=='\'')v++;
            if(strncmp(v,id,(u32)l)||(v[l]!='"'&&v[l]!='\''&&v[l]!=' '&&v[l]!='>'&&v[l]!='/'))continue;
            const char *o=p;while(o>d&&*o!='<')o--;
            *doc_end=end;return o;
        }
    }
    return 0;
}
/* presentation property: style="name:value" wins over the attribute */
static int svg_prop(const char *p,const char *e,const char *name,char *out,int cap){
    static char st[256];int nl=(int)strlen(name);
    if(svg_attr(p,e,"style",st,sizeof st))for(const char *q=st;*q;){
        while(*q==' '||*q==';')q++;
        if(!strnicmp(q,name,(u32)nl)&&(q[nl]==':'||q[nl]==' ')){
            q+=nl;while(*q==' '||*q==':')q++;int n=0;while(*q&&*q!=';'&&n<cap-1)out[n++]=*q++;
            while(n&&out[n-1]==' ')n--;out[n]=0;return n;
        }
        while(*q&&*q!=';')q++;
    }
    return svg_attr(p,e,name,out,cap);
}
static void svg_mul(Svg *g,int a,int b,int c,int d,int e,int f){      /* g = g * t */
    int na=muldiv(g->ma,a,65536)+muldiv(g->mc,b,65536),nb=muldiv(g->mb,a,65536)+muldiv(g->md,b,65536);
    int nc=muldiv(g->ma,c,65536)+muldiv(g->mc,d,65536),nd=muldiv(g->mb,c,65536)+muldiv(g->md,d,65536);
    g->me+=muldiv(g->ma,e,65536)+muldiv(g->mc,f,65536);g->mf+=muldiv(g->mb,e,65536)+muldiv(g->md,f,65536);
    g->ma=na;g->mb=nb;g->mc=nc;g->md=nd;
}
static void svg_transform(Svg *g,const char *p){
    while(*p){
        while(*p==' '||*p==',')p++;
        const char *name=p;while(*p&&*p!='(')p++;if(!*p)break;p++;
        int v[6],n=0;while(n<6&&svg_num(&p,&v[n]))n++;
        while(*p&&*p!=')')p++;if(*p)p++;
        if(!n)continue;
        if(!strnicmp(name,"translate",9))svg_mul(g,65536,0,0,65536,v[0],n>1?v[1]:0);
        else if(!strnicmp(name,"scale",5))svg_mul(g,v[0]*256,0,0,(n>1?v[1]:v[0])*256,0,0);
        else if(!strnicmp(name,"rotate",6)){
            int s=isin_(v[0]/256)*64,c=isin_(v[0]/256+90)*64;
            if(n>2)svg_mul(g,65536,0,0,65536,v[1],v[2]);
            svg_mul(g,c,s,-s,c,0,0);
            if(n>2)svg_mul(g,65536,0,0,65536,-v[1],-v[2]);
        } else if(!strnicmp(name,"matrix",6)&&n==6)svg_mul(g,v[0]*256,v[1]*256,v[2]*256,v[3]*256,v[4],v[5]);
    }
}
typedef struct { char fill[40],stroke[40],anchor[8]; int sw,fsize,opacity; } SvgSt;
typedef struct { const char *src; int x,y,w,h,alpha; u32 color,cssfill; int budget; } SvgOut;
static void svg_state(SvgSt *st,const char *p,const char *q){
    char b[40];
    if(svg_prop(p,q,"fill",b,sizeof b))scpy(st->fill,b,sizeof st->fill);
    if(svg_prop(p,q,"stroke",b,sizeof b))scpy(st->stroke,b,sizeof st->stroke);
    if(svg_prop(p,q,"text-anchor",b,sizeof b))scpy(st->anchor,b,sizeof st->anchor);
    if(svg_prop(p,q,"stroke-width",b,sizeof b)){const char *v=b;svg_num(&v,&st->sw);}
    if(svg_prop(p,q,"font-size",b,sizeof b)){const char *v=b;svg_num(&v,&st->fsize);}
    if(svg_prop(p,q,"opacity",b,sizeof b)){const char *v=b;int o;if(svg_num(&v,&o)&&o>=0&&o<256)st->opacity=st->opacity*o/256;}
}
/* url(#id) -> gradient; follows one href for the stops */
static int svg_gradient(const SvgOut *o,const char *ref,Grad *gr){
    char id[48];const char *h=strchr(ref,'#');if(!h)return 0;h++;
    int n=0;while(*h&&*h!=')'&&*h!='"'&&*h!='\''&&n<47)id[n++]=*h++;id[n]=0;
    const char *end,*p=svg_find(o->src,id,&end);if(!p)return 0;
    const char *q=svg_tag_end(p,end);char tag[16];svg_tag_name(p,q,tag);
    int radial=!strcmp(tag,"radialgradient");if(!radial&&strcmp(tag,"lineargradient"))return 0;
    memset(gr,0,sizeof *gr);gr->radial=radial;
    int dx=svg_n(p,q,"x2",256)-svg_n(p,q,"x1",0),dy=svg_n(p,q,"y2",0)-svg_n(p,q,"y1",0);
    int l=svg_len(dx,dy);gr->dx=l?muldiv(dx,1024,l):1024;gr->dy=l?muldiv(dy,1024,l):0;
    for(int hop=0;hop<2;hop++){
        const char *close=svg_close(q,end,tag);
        for(const char *c=q;(c=strchr(c,'<'))&&c<close&&gr->n<8;c++){
            if(strnicmp(c,"<stop",5))continue;
            const char *ce=svg_tag_end(c,end);char b[40];u32 col=0xFF000000u;
            if(svg_prop(c,ce,"stop-color",b,sizeof b)){if(!stricmp(b,"currentcolor"))col=o->color;else css_color(b,&col);}
            if(svg_prop(c,ce,"stop-opacity",b,sizeof b)){const char *v=b;int a;if(svg_num(&v,&a)&&a>=0&&a<256)col=(col&0xFFFFFFu)|((col>>24)*(u32)a/256)<<24;}
            Stop *s=&gr->st[gr->n++];s->c=col;s->has_pos=1;s->pct=1;
            int off=0;if(svg_attr(c,ce,"offset",b,sizeof b)){const char *v=b;svg_num(&v,&off);if(strchr(b,'%'))off/=100;}
            s->pos=muldiv(off,10000,256);
        }
        if(gr->n)break;
        char b[48];if(!svg_attr(p,q,"href",b,sizeof b)&&!svg_attr(p,q,"xlink:href",b,sizeof b))break;
        p=svg_find(o->src,b+(b[0]=='#'),&end);if(!p)break;
        q=svg_tag_end(p,end);svg_tag_name(p,q,tag);
    }
    if(gr->n==1){gr->st[1]=gr->st[0];gr->n=2;}
    return gr->n>=2;
}
static void svg_emit(const SvgOut *o,const Svg *base,const SvgSt *st,const char *tag,const char *p,const char *q){
    for(int pass=0;pass<2;pass++){
        const char *v=pass?st->stroke:st->fill;u32 c=0;Grad gr;int grad=0;
        if(!pass&&!v[0])c=o->cssfill?o->cssfill:0xFF000000u;
        else if(!v[0]||!stricmp(v,"none")||!stricmp(v,"transparent"))continue;
        else if(!strnicmp(v,"url(",4)){grad=svg_gradient(o,v,&gr);c=grad?0xFF000000u:o->color;}
        else if(!stricmp(v,"currentcolor"))c=o->color;
        else if(!css_color(v,&c))c=o->color;
        if(!pass&&o->cssfill&&stricmp(v,"none")&&!grad)c=o->cssfill;
        int alpha=o->alpha*st->opacity/256;
        if(!(c>>24)||(pass==0&&!strcmp(tag,"line")))continue;
        Svg g=*base;g.n=0;g.stroke_half=0;
        if(pass){g.stroke_half=muldiv(st->sw,svg_len(g.ma,g.mb),131072);if(g.stroke_half<64)g.stroke_half=64;}
        svg_shape(&g,tag,p,q);
        int bx,by,bw,bh;if(!svg_window(&g,o->w,o->h,&bx,&by,&bw,&bh))continue;
        if(!grad){gfx_mask_alpha=(u32)alpha*(c>>24)/255;gfx_mask(o->x+bx,o->y+by,bw,bh,svg_mask_,c565(c));gfx_mask_alpha=255;continue;}
        Paint pt={0};paint_setup(&pt,&gr,0,bw,bh);
        for(int yy=imax_(0,clip_.y0-o->y-by);yy<bh&&o->y+by+yy<clip_.y1;yy++)
            for(int xx=imax_(0,clip_.x0-o->x-bx);xx<bw&&o->x+bx+xx<clip_.x1;xx++){
                int cov=svg_mask_[yy*bw+xx];if(!cov)continue;
                u16 col;int a;paint_at(&pt,xx,yy,&col,&a);
                px_(o->x+bx+xx,o->y+by+yy,col,a*cov/255*alpha/255);
            }
    }
}
static void svg_text(const SvgOut *o,const Svg *g,const SvgSt *st,const char *p,const char *q,const char *close){
    char buf[128];int n=0,tag=0;
    for(const char *t=q+1;t<close&&n<127;t++){if(*t=='<')tag=1;else if(*t=='>')tag=0;else if(!tag&&!(isws(*t)&&(!n||buf[n-1]==' ')))buf[n++]=isws(*t)?' ':*t;}
    while(n&&buf[n-1]==' ')n--;buf[n]=0;
    if(!n||!stricmp(st->fill,"none"))return;
    int X,Y;svg_dev(g,svg_n(p,q,"x",0),svg_n(p,q,"y",0),&X,&Y);
    int px=imin_(160,muldiv(st->fsize,svg_len(g->ma,g->mb),65536)/256);if(px<6)return;
    u32 c=0xFF000000u;if(!stricmp(st->fill,"currentcolor"))c=o->color;else if(st->fill[0]&&!css_color(st->fill,&c))c=o->color;
    int face=font_face(FAM_SANS,400,0),wid=0;
    for(const char *s=buf;*s;){u32 cp=utf8_next(&s);wid+=font_adv(face,cp,px);}
    int x64=(o->x*256+X)/4;
    if(!stricmp(st->anchor,"middle"))x64-=wid/2;else if(!stricmp(st->anchor,"end"))x64-=wid;
    gfx_mask_alpha=(u32)(o->alpha*st->opacity/256)*(c>>24)/255;
    for(const char *s=buf;*s;){u32 cp=utf8_next(&s);font_draw(face,x64,o->y+Y/256,cp,px,c565(c));x64+=font_adv(face,cp,px);}
    gfx_mask_alpha=255;
}
static void svg_walk(SvgOut *o,const char *p,const char *end,const Svg *g,const SvgSt *st,int depth);
/* one element starting at '<'; returns where to continue */
static const char *svg_element(SvgOut *o,const char *p,const char *end,const Svg *g,const SvgSt *st,int depth,int via_use){
    const char *q=svg_tag_end(p,end);char tag[16];svg_tag_name(p,q,tag);
    if(!tag[0]||o->budget--<=0)return q;
    const char *close=svg_close(q,end,tag);
    if(!strcmp(tag,"defs")||!strcmp(tag,"mask")||!strcmp(tag,"clippath")||!strcmp(tag,"lineargradient")||!strcmp(tag,"radialgradient")||
       !strcmp(tag,"pattern")||!strcmp(tag,"filter")||!strcmp(tag,"style")||!strcmp(tag,"title")||(!strcmp(tag,"symbol")&&!via_use))return close>q?close:q;
    Svg m=*g;SvgSt s=*st;svg_state(&s,p,q);
    char b[160];if(svg_attr(p,q,"transform",b,sizeof b))svg_transform(&m,b);
    if(!strcmp(tag,"g")||!strcmp(tag,"a")||!strcmp(tag,"symbol")||!strcmp(tag,"switch")){svg_walk(o,q,close,&m,&s,depth+1);return close>q?close:q;}
    if(!strcmp(tag,"use")){
        if((svg_attr(p,q,"href",b,sizeof b)||svg_attr(p,q,"xlink:href",b,sizeof b))&&b[0]=='#'&&depth<6){
            const char *dend,*t=svg_find(o->src,b+1,&dend);
            if(t){
                svg_mul(&m,65536,0,0,65536,svg_n(p,q,"x",0),svg_n(p,q,"y",0));
                const char *tq=svg_tag_end(t,dend);char vb[64];
                if(svg_attr(t,tq,"viewbox",vb,sizeof vb)){
                    const char *v=vb;int r[4];
                    if(svg_num(&v,&r[0])&&svg_num(&v,&r[1])&&svg_num(&v,&r[2])&&svg_num(&v,&r[3])&&r[2]>0&&r[3]>0){
                        /* fill the use box, or the whole viewport */
                        int uw=svg_n(p,q,"width",0),uh=svg_n(p,q,"height",0),sc;
                        if(uw>0&&uh>0)sc=imin_(muldiv(uw,65536,r[2]),muldiv(uh,65536,r[3]));
                        else{int k=imax_(1,svg_len(m.ma,m.mb));sc=imin_(muldiv(muldiv(o->w*256,65536,k),65536,r[2]),muldiv(muldiv(o->h*256,65536,k),65536,r[3]));}
                        svg_mul(&m,sc,0,0,sc,0,0);svg_mul(&m,65536,0,0,65536,-r[0],-r[1]);
                    }
                }
                svg_element(o,t,dend,&m,&s,depth+1,1);
            }
        }
        return q;
    }
    if(!strcmp(tag,"text")){svg_text(o,&m,&s,p,q,close);return close>q?close:q;}
    if(!strcmp(tag,"path")||!strcmp(tag,"circle")||!strcmp(tag,"ellipse")||!strcmp(tag,"rect")||!strcmp(tag,"line")||!strcmp(tag,"polygon")||!strcmp(tag,"polyline"))
        svg_emit(o,&m,&s,tag,p,q);
    return q;
}
static void svg_walk(SvgOut *o,const char *p,const char *end,const Svg *g,const SvgSt *st,int depth){
    if(depth>12)return;
    while(p<end&&o->budget>0){
        p=strchr(p,'<');if(!p||p>=end)break;
        const char *n=svg_element(o,p,end,g,st,depth,0);
        p=n>p?n+1:p+1;
    }
}
/* src: "<svg attributes>children".  fill: colour from CSS (or 0 = use attributes), color: currentColor. */
static void svg_draw(const char *src,int x,int y,int w,int h,u32 color,u32 cssfill,int alpha){
    if(w<1||h<1||w>4096||h>4096||!svg_buffers())return;
    const char *end=src+strlen(src),*head=strchr(src,'>');if(!head)return;
    int minx=0,miny=0,vbw=w*256,vbh=h*256,dw=w,dh=h,offx=0,offy=0;
    char b[96];
    if(svg_attr(src,head,"viewbox",b,sizeof b)){
        const char *q=b;int v[4];
        if(svg_num(&q,&v[0])&&svg_num(&q,&v[1])&&svg_num(&q,&v[2])&&svg_num(&q,&v[3])&&v[2]>0&&v[3]>0){minx=v[0];miny=v[1];vbw=v[2];vbh=v[3];}
    }
    /* preserveAspectRatio: meet, centred */
    if(muldiv(vbh,w,vbw)>h){dw=muldiv(vbw,h,vbh);offx=(w-dw)*128;}else{dh=muldiv(vbh,w,vbw);if(dh<1)dh=1;offy=(h-dh)*128;}
    if(dw<1)dw=1;
    Svg g={svg_edges_,0,muldiv(dw*256,65536,vbw),0,0,muldiv(dh*256,65536,vbh),0,0,0};
    g.me=offx-muldiv(minx,g.ma,65536);g.mf=offy-muldiv(miny,g.md,65536);
    SvgSt st={"","","",256,16*256,256};
    svg_state(&st,src,head);
    SvgOut o={src,x,y,w,h,alpha,color,cssfill,600};
    svg_walk(&o,head+1,end,&g,&st,0);
}
