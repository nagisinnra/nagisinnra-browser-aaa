/* RGB565 software canvas at the device's own resolution. */
#include "gfx.h"
int SW=1,SH=1,gfx_sc=256,gfx_real_sc=256;
u16 *drawbuf;
u32 gfx_mask_alpha=255;
static int cx0,cy0,cx1,cy1;
u16 mix_a(u16 bg,u16 fg,u32 a){
    u32 b=(bg|((u32)bg<<16))&0x07E0F81Fu,f=(fg|((u32)fg<<16))&0x07E0F81Fu;
    u32 r=((f*a+b*(32-a))>>5)&0x07E0F81Fu;
    return (u16)(r|(r>>16));
}
void set_clip(int x,int y,int w,int h){
    int a=SC(x),b=SC(y),c=SC(x+w),d=SC(y+h);
    cx0=a<0?0:a;cy0=b<0?0:b;cx1=c>SW?SW:c;cy1=d>SH?SH:d;
}
static int un(int v){return (int)((((long long)v<<8)+gfx_sc/2)/gfx_sc);}
void gfx_get_clip(int *x,int *y,int *w,int *h){*x=un(cx0);*y=un(cy0);*w=un(cx1)-un(cx0);*h=un(cy1)-un(cy0);}
void clip_reset(void){cx0=0;cy0=0;cx1=SW;cy1=SH;}
void fill(int x,int y,int w,int h,u16 c){
    int x0=SC(x),y0=SC(y),x1=SC(x+w),y1=SC(y+h);
    if(x0<cx0)x0=cx0;if(y0<cy0)y0=cy0;if(x1>cx1)x1=cx1;if(y1>cy1)y1=cy1;
    if(x0>=x1)return;
    for(int yy=y0;yy<y1;yy++){u16 *d=drawbuf+(size_t)yy*SW+x0;for(int i=0;i<x1-x0;i++)d[i]=c;}
}
void gfx_mask(int x,int y,int w,int h,const u8 *a,u16 c){
    int x0=x<cx0?cx0:x,y0=y<cy0?cy0:y,x1=x+w>cx1?cx1:x+w,y1=y+h>cy1?cy1:y+h;
    for(int yy=y0;yy<y1;yy++){
        const u8 *s=a+(yy-y)*w+(x0-x);u16 *d=drawbuf+(size_t)yy*SW+x0;
        for(int i=0;i<x1-x0;i++){u32 v=s[i];if(gfx_mask_alpha<255)v=v*gfx_mask_alpha/255;
            if(v>=248)d[i]=c;else if(v>7)d[i]=mix_a(d[i],c,(v*32+127)/255);}
    }
}
void blit565(int x,int y,int w,int h,const u16 *px){
    int x0=x<cx0?cx0:x,y0=y<cy0?cy0:y,x1=x+w>cx1?cx1:x+w,y1=y+h>cy1?cy1:y+h;
    if(x0>=x1||y0>=y1)return;
    for(int yy=y0;yy<y1;yy++)memcpy(drawbuf+(size_t)yy*SW+x0,px+(size_t)(yy-y)*w+(x0-x),(size_t)(x1-x0)*2);
}
u32 utf8_next(const char **ps){
    const u8 *s=(const u8*)*ps;u32 c=s[0];
    if(!c)return 0;
    if(c<0x80){*ps+=1;return c;}
    int n=0;u32 cp=0;
    if((c&0xE0)==0xC0){n=1;cp=c&0x1F;}else if((c&0xF0)==0xE0){n=2;cp=c&0x0F;}else if((c&0xF8)==0xF0){n=3;cp=c&0x07;}
    else {*ps+=1;return c;}
    for(int i=1;i<=n;i++){ if((s[i]&0xC0)!=0x80){*ps+=1;return c;} cp=(cp<<6)|(s[i]&0x3F); }
    *ps+=n+1;
    return cp;
}
int utf8_encode(u32 cp,char *o){
    if(cp<0x80){o[0]=(char)cp;return 1;}
    if(cp<0x800){o[0]=(char)(0xC0|(cp>>6));o[1]=(char)(0x80|(cp&0x3F));return 2;}
    if(cp<0x10000){o[0]=(char)(0xE0|(cp>>12));o[1]=(char)(0x80|((cp>>6)&0x3F));o[2]=(char)(0x80|(cp&0x3F));return 3;}
    o[0]=(char)(0xF0|(cp>>18));o[1]=(char)(0x80|((cp>>12)&0x3F));o[2]=(char)(0x80|((cp>>6)&0x3F));o[3]=(char)(0x80|(cp&0x3F));return 4;
}
