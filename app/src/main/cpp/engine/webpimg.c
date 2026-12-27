/* WebP (VP8, VP8L, alpha) through the decoder part of libwebp; see webp/COPYING. */
#include "nagi.h"
#include "webp/src/webp/decode.h"
#include "webpimg.h"
/* libwebp makes a few large allocations: whole pages, with the page count kept in front */
void *wp_malloc(size_t n){
    if(n>0x8000000u)return 0;
    u32 pg=(n+16+4095)/4096;u32 *p=mem_alloc_pages(pg);
    if(!p)return 0;
    p[0]=pg;return p+4;
}
void *wp_calloc(size_t a,size_t b){
    if(b&&a>0x8000000u/b)return 0;
    void *p=wp_malloc(a*b);if(p)memset(p,0,a*b);return p;
}
void wp_free(void *v){if(v){u32 *p=(u32*)v-4;mem_free_pages(p,p[0]);}}
int webp_check(const u8 *d,int n){return n>16&&!memcmp(d,"RIFF",4)&&!memcmp(d+8,"WEBP",4);}
/* to RGB565 (freed with png_free); transparent pixels are blended onto white */
int webp_decode(const u8 *d,int n,u16 **out,int *ow,int *oh){
    int w,h;*out=0;
    if(!webp_check(d,n)||!WebPGetInfo(d,(size_t)n,&w,&h))return -1;
    if(w<1||h<1||w>4096||h>4096)return -2;
    u8 *rgba=WebPDecodeRGBA(d,(size_t)n,&w,&h);
    if(!rgba)return -6;
    u16 *px=mem_alloc_pages(((u32)w*(u32)h*2+4095)/4096);
    if(!px){WebPFree(rgba);return -5;}
    for(u32 i=0;i<(u32)w*(u32)h;i++){
        const u8 *s=rgba+i*4;u32 a=s[3],bg=255*(255-a);
        u32 r=(s[0]*a+bg)/255,g=(s[1]*a+bg)/255,b=(s[2]*a+bg)/255;
        px[i]=(u16)(((r>>3)<<11)|((g>>2)<<5)|(b>>3));
    }
    WebPFree(rgba);*out=px;*ow=w;*oh=h;return 0;
}
/* referenced by shared libwebp files but never used when only decoding (dithering stays off) */
void VP8InitRandom(void *rg,u32 dithering){(void)rg;(void)dithering;}
int GetColorPalette(const void *pic,u32 *palette){(void)pic;(void)palette;return 0;}
