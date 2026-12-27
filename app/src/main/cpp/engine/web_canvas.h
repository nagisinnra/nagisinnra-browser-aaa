/* <canvas> surfaces and element geometry for scripts.  Included by web_layout.c after web_svg.h.
   A surface is premultiplied ARGB.  The script side (js_poly.js) applies the current transform itself and
   sends finished paths in canvas pixels.  Not supported: drawImage, patterns, clip(), pixel access. */
#define NCANVAS 16
#define CANVAS_BYTES (24u<<20)
typedef struct { int nid,w,h; u32 *px; } Canvas;
static Canvas cvs[NCANVAS];static u32 cv_bytes;
void web_canvas_reset(void){
    for(int i=0;i<NCANVAS;i++)if(cvs[i].px){mem_free_pages(cvs[i].px,((u32)cvs[i].w*(u32)cvs[i].h*4+4095)/4096);cvs[i].px=0;cvs[i].nid=0;}
    cv_bytes=0;
}
static Canvas *cv_find(int nid){for(int i=0;i<NCANVAS;i++)if(cvs[i].px&&cvs[i].nid==nid)return &cvs[i];return 0;}
static Canvas *cv_get(int nid,int w,int h){
    w=imax_(1,imin_(w,2048));h=imax_(1,imin_(h,2048));
    Canvas *c=cv_find(nid);
    if(c&&c->w==w&&c->h==h)return c;
    if(c){u32 b=(u32)c->w*(u32)c->h*4;mem_free_pages(c->px,(b+4095)/4096);cv_bytes-=b;c->px=0;}
    else for(int i=0;i<NCANVAS&&!c;i++)if(!cvs[i].px)c=&cvs[i];
    u32 b=(u32)w*(u32)h*4;
    if(!c||cv_bytes+b>CANVAS_BYTES)return 0;
    c->px=mem_alloc_pages((b+4095)/4096);if(!c->px)return 0;
    memset(c->px,0,b);c->nid=nid;c->w=w;c->h=h;cv_bytes+=b;return c;
}
static inline void cv_put(u32 *d,u32 col,int a){          /* source over; a 0..255 */
    if(a<=0)return;
    if(a>=255){*d=0xFF000000u|(col&0xFFFFFFu);return;}
    u32 o=*d,inv=255-(u32)a;
    u32 r=(((col>>16)&255)*(u32)a+((o>>16)&255)*inv)/255,g=(((col>>8)&255)*(u32)a+((o>>8)&255)*inv)/255,
        b=((col&255)*(u32)a+(o&255)*inv)/255,al=(u32)a+(o>>24)*inv/255;
    *d=(al<<24)|(r<<16)|(g<<8)|b;
}
/* a style: a CSS colour, or "L x0 y0 x1 y1|offset colour|..." / "R x0 y0 r0 x1 y1 r1|..." */
typedef struct { int kind,x0,y0,dx,dy,r; u32 solid; u32 lut[256]; } CvPaint;
static void cv_paint(CvPaint *p,const char *s){
    p->kind=0;p->solid=0xFF000000u;
    if(!((s[0]=='L'||s[0]=='R')&&s[1]==' ')){css_color(s,&p->solid);return;}
    p->kind=s[0]=='L'?1:2;
    const char *q=s+2;int v[6]={0},n=0;while(n<6&&svg_num(&q,&v[n]))n++;
    if(p->kind==1){p->x0=v[0]/256;p->y0=v[1]/256;p->dx=v[2]/256-p->x0;p->dy=v[3]/256-p->y0;}
    else{p->x0=v[3]/256;p->y0=v[4]/256;p->r=imax_(1,v[5]/256);}
    u32 col[10];int pos[10],ns=0;
    while(*q&&ns<10){
        if(*q!='|'){q++;continue;}
        q++;int o=0;svg_num(&q,&o);while(*q==' ')q++;
        char c[48];int l=0;while(*q&&*q!='|'&&l<47)c[l++]=*q++;c[l]=0;
        u32 u=0xFF000000u;css_color(c,&u);
        int at=ns;while(at>0&&pos[at-1]>o){pos[at]=pos[at-1];col[at]=col[at-1];at--;}
        pos[at]=o;col[at]=u;ns++;
    }
    if(!ns){p->kind=0;return;}
    for(int k=0;k<256;k++){
        u32 u=col[0];
        if(k>=pos[ns-1])u=col[ns-1];
        else for(int i=0;i+1<ns;i++)if(k>=pos[i]&&k<pos[i+1]){u=mixc(col[i],col[i+1],(k-pos[i])*256/(pos[i+1]-pos[i]));break;}
        p->lut[k]=u;
    }
}
static u32 cv_color(const CvPaint *p,int x,int y){
    if(!p->kind)return p->solid;
    int t;
    if(p->kind==1){int len=p->dx*p->dx+p->dy*p->dy;t=len?muldiv((x-p->x0)*p->dx+(y-p->y0)*p->dy,256,len):0;}
    else{int dx=x-p->x0,dy=y-p->y0;t=isqrt_((u32)(dx*dx+dy*dy))*256/p->r;}
    return p->lut[imax_(0,imin_(255,t))];
}
/* op: 0 ensure size, 1 fill, 2 stroke (num = width*256), 3 clear, 4 text ("x y px align baseline\ntext"), 5 measure.
   num is globalAlpha (0..255) for fill and text; for stroke the alpha is in the top byte. */
int web_canvas(int nid,int w,int h,int op,const char *path,const char *style,int num){
    static CvPaint pt;
    if(op==5){                                        /* text width in pixels; path = "px\ntext" */
        const char *q=path;int px=0,v=0;if(svg_num(&q,&v))px=v/256;while(*q&&*q!='\n')q++;if(*q)q++;
        int face=font_face(FAM_SANS,400,0),wid=0;px=imax_(6,imin_(px,160));
        while(*q){u32 cp=utf8_next(&q);if(!cp)break;wid+=font_adv(face,cp,px);}
        return wid/64;
    }
    Canvas *c=cv_get(nid,w,h);
    if(!c||!svg_buffers())return 0;
    if(op==0)return 1;
    if(op==4){
        const char *q=path;int v[5]={0},n=0;while(n<5&&svg_num(&q,&v[n]))n++;
        while(*q&&*q!='\n')q++;if(*q)q++;
        int x=v[0]/256,y=v[1]/256,px=imax_(6,imin_(v[2]/256,160)),al=v[3]/256,bl=v[4]/256;
        int face=font_face(FAM_SANS,400,0),wid=0;
        for(const char *s=q;*s;){u32 cp=utf8_next(&s);if(!cp)break;wid+=font_adv(face,cp,px);}
        int tw=imin_(SW,wid/64+px),th=imin_(SH,px*2);
        if(al==1)x-=wid/128;else if(al==2)x-=wid/64;
        int asc,desc;font_vmetrics(face,px,&asc,&desc);
        int top=bl==1?y-(asc+desc)/2:bl==2?y-asc+asc:y-asc;       /* alphabetic, middle, top */
        if(bl==2)top=y;
        u16 *tmp=mem_alloc_pages(((u32)SW*SH*2+4095)/4096);if(!tmp)return 0;
        int sx,sy,sw,sh;gfx_get_clip(&sx,&sy,&sw,&sh);
        u16 *screen=drawbuf;drawbuf=tmp;set_clip(0,0,tw,th);fill(0,0,tw,th,0);
        int x64=(px/4)*64;
        for(const char *s=q;*s;){u32 cp=utf8_next(&s);if(!cp)break;font_draw(face,x64,asc,cp,px,0xFFFF);x64+=font_adv(face,cp,px);}
        drawbuf=screen;set_clip(sx,sy,sw,sh);
        cv_paint(&pt,style);
        for(int yy=0;yy<th;yy++)for(int xx=0;xx<tw;xx++){
            int cov=(tmp[yy*SW+xx]>>5)&63;if(!cov)continue;
            int X=x-px/4+xx,Y=top+yy;if(X<0||Y<0||X>=c->w||Y>=c->h)continue;
            u32 col=cv_color(&pt,X,Y);
            cv_put(c->px+Y*c->w+X,col,(int)(col>>24)*cov/63*num/255);
        }
        mem_free_pages(tmp,((u32)SW*SH*2+4095)/4096);
        return 1;
    }
    Svg g={svg_edges_,0,65536,0,0,65536,0,0,0};
    int alpha=num;
    if(op==2){g.stroke_half=imax_(64,(num&0xFFFFFF)/2);alpha=(int)((u32)num>>24);}
    svg_path(&g,path);
    int bx,by,bw,bh;if(!svg_window(&g,c->w,c->h,&bx,&by,&bw,&bh))return 1;
    if(op!=3)cv_paint(&pt,style);
    for(int yy=0;yy<bh;yy++)for(int xx=0;xx<bw;xx++){
        int cov=svg_mask_[yy*bw+xx];if(!cov)continue;
        u32 *d=c->px+(by+yy)*c->w+bx+xx;
        if(op==3){
            if(cov>=250)*d=0;
            else{u32 o=*d,k=255-(u32)cov;*d=(((o>>24)*k/255)<<24)|((((o>>16)&255)*k/255)<<16)|((((o>>8)&255)*k/255)<<8)|((o&255)*k/255);}
            continue;
        }
        u32 col=cv_color(&pt,bx+xx,by+yy);
        if(cov==255&&alpha==255&&col>=0xFF000000u){*d=col;continue;}
        cv_put(d,col,(int)(col>>24)*cov/255*alpha/255);
    }
    return 1;
}
/* show a surface in the box it occupies (colour is stored premultiplied by the source-over steps) */
static void canvas_paint(int nid,int x,int y,int w,int h,int alpha){
    const Canvas *c=cv_find(nid);if(!c||w<1||h<1)return;
    for(int yy=imax_(y,clip_.y0);yy<imin_(y+h,clip_.y1);yy++){
        const u32 *row=c->px+muldiv(yy-y,c->h,h)*c->w;
        if(w==c->w&&alpha==255){          /* shown at its own size: copy opaque pixels directly */
            u16 *out=drawbuf+yy*SW;
            for(int xx=imax_(x,clip_.x0);xx<imin_(x+w,clip_.x1);xx++){
                u32 v=row[xx-x];
                if(v>=0xFF000000u)out[xx]=(u16)(((v>>8)&0xF800)|((v>>5)&0x07E0)|((v>>3)&0x1F));
                else if(v>>24){u32 a=v>>24;px_(xx,yy,rgb((u8)imin_(255,(int)(((v>>16)&255)*255/a)),(u8)imin_(255,(int)(((v>>8)&255)*255/a)),(u8)imin_(255,(int)((v&255)*255/a))),(int)a);}
            }
            continue;
        }
        for(int xx=imax_(x,clip_.x0);xx<imin_(x+w,clip_.x1);xx++){
            u32 v=row[muldiv(xx-x,c->w,w)],a=v>>24;if(!a)continue;
            u32 r=(v>>16)&255,g=(v>>8)&255,b=v&255;
            if(a<255){r=imin_(255,(int)(r*255/a));g=imin_(255,(int)(g*255/a));b=imin_(255,(int)(b*255/a));}
            px_(xx,yy,rgb((u8)r,(u8)g,(u8)b),(int)a*alpha/255);
        }
    }
}
