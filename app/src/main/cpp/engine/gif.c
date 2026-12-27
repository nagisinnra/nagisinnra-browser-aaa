/* GIF decoder (first frame, LZW, interlace, transparency -> white). Integer only. */
#ifdef PNG_HOST
#include <stdlib.h>
#include <string.h>
typedef unsigned char u8;typedef unsigned short u16;typedef unsigned int u32;
#ifndef SHIM_DONE
#define SHIM_DONE
static void *mem_alloc_pages(u32 c){return calloc(c,4096);}
static void mem_free_pages(void *p,u32 c){(void)c;free(p);}
#endif
#else
#include "nagi.h"
#endif
#include "png.h"
int gif_check(const u8 *d,int n){return n>13&&d[0]=='G'&&d[1]=='I'&&d[2]=='F'&&d[3]=='8';}
static u16 c565(const u8 *p){return (u16)(((p[0]>>3)<<11)|((p[1]>>2)<<5)|(p[2]>>3));}
int gif_decode(const u8 *d,int n,u16 **out,int *ow,int *oh){
    *out=0;if(!gif_check(d,n))return -1;
    u32 W=d[6]|(d[7]<<8),H=d[8]|(d[9]<<8);int fl=d[10];
    if(!W||!H||W>4096||H>4096||W*H>2000000u)return -2;
    int p=13;const u8 *gct=0;int gn=0;
    if(fl&0x80){gn=2<<(fl&7);gct=d+p;p+=gn*3;if(p>n)return -1;}
    int tr=-1;
    u16 *px=mem_alloc_pages((W*H*2+4095)/4096);if(!px)return -5;
    for(u32 i=0;i<W*H;i++)px[i]=0xFFFF;
    while(p<n){
        int b=d[p++];
        if(b==0x21){ if(p>=n)break; int lab=d[p++];
            if(lab==0xF9&&p+5<n&&d[p]>=4){ if(d[p+1]&1)tr=d[p+4]; }
            while(p<n&&d[p]){p+=d[p]+1;} p++;
        } else if(b==0x2C){
            if(p+9>n)break;
            u32 ix=d[p]|(d[p+1]<<8),iy=d[p+2]|(d[p+3]<<8),iw=d[p+4]|(d[p+5]<<8),ih=d[p+6]|(d[p+7]<<8);int f=d[p+8];p+=9;
            const u8 *ct=gct;int cn=gn;
            if(f&0x80){cn=2<<(f&7);ct=d+p;p+=cn*3;}
            if(!ct||p>=n){mem_free_pages(px,(W*H*2+4095)/4096);return -4;}
            int il=f&0x40;int mcs=d[p++];
            if(mcs<1||mcs>11){mem_free_pages(px,(W*H*2+4095)/4096);return -4;}
            u16 *pre=mem_alloc_pages(2);u8 *suf=mem_alloc_pages(1),*stk=mem_alloc_pages(1);   /* prefix u16[4096], suffix u8[4096], stack u8[4096] */
            if(!pre||!suf||!stk){mem_free_pages(px,(W*H*2+4095)/4096);return -5;}
            int clr=1<<mcs,eoi=clr+1,nxt=clr+2,sz=mcs+1,prev=-1;u32 acc=0;int nb=0;
            u32 x=0,y=0;int pass=0;
            int blkend=p; /* current sub-block end */
            int bl=d[p++];blkend=p+bl;
            for(;;){
                while(nb<sz){
                    if(p>=blkend){ if(p>=n)goto fin; bl=d[p++]; if(!bl)goto fin; blkend=p+bl; if(blkend>n)goto fin; }
                    acc|=(u32)d[p++]<<nb;nb+=8;
                }
                int code=(int)(acc&((1u<<sz)-1));acc>>=sz;nb-=sz;
                if(code==clr){nxt=clr+2;sz=mcs+1;prev=-1;continue;}
                if(code==eoi)break;
                int sp=0,cur=code;
                if(prev<0){ if(code>=clr)goto fin; stk[sp++]=(u8)code; }
                else{
                    if(code>=nxt){ if(code>nxt)goto fin; cur=prev; }
                    while(cur>=clr&&sp<4095){stk[sp++]=suf[cur];cur=pre[cur];}
                    stk[sp++]=(u8)cur;
                    int first=stk[sp-1];
                    if(code>=nxt){ /* KwKwK: append first char of prev string */
                        for(int i=sp;i>0;i--)stk[i]=stk[i-1];stk[0]=(u8)first;sp++;
                    }
                    if(nxt<4096){pre[nxt]=(u16)prev;suf[nxt]=(u8)first;nxt++;if(nxt==(1<<sz)&&sz<12)sz++;}
                }
                prev=code>=nxt&&0?prev:code;
                while(sp>0){
                    int ci=stk[--sp];
                    u32 yy=y;
                    if(x<iw&&y<ih){
                        u32 X=ix+x,Y=iy+yy;
                        if(X<W&&Y<H&&ci!=tr&&ci<cn)px[Y*W+X]=c565(ct+ci*3);
                    }
                    if(++x>=iw){x=0;
                        if(il){ static const u8 st[4]={8,8,4,2},s0[4]={0,4,2,1}; y+=st[pass]; while(y>=ih&&pass<3){pass++;y=s0[pass];} }
                        else y++;
                        if(y>=ih&&!il)goto fin;
                    }
                }
            }
fin:
            mem_free_pages(pre,2);mem_free_pages(suf,1);mem_free_pages(stk,1);
            *out=px;*ow=(int)W;*oh=(int)H;return 0;
        } else if(b==0x3B)break;
        else break;
    }
    mem_free_pages(px,(W*H*2+4095)/4096);return -4;
}
