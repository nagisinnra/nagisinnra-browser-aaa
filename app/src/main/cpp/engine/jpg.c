/* JPEG baseline decoder (sequential Huffman, 8-bit, 1 or 3 components, any 1x1/2x1/1x2/2x2 sampling, restart markers). Integer only. */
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
static const short IT[64]={1448,2009,1892,1703,1448,1138,784,400,1448,1703,784,-400,-1448,-2009,-1892,-1138,1448,1138,-784,-2009,-1448,400,1892,1703,1448,400,-1892,-1138,1448,1703,-784,-2009,1448,-400,-1892,1138,1448,-1703,-784,2009,1448,-1138,-784,2009,-1448,-400,1892,-1703,1448,-1703,784,400,-1448,2009,-1892,1138,1448,-2009,1892,-1703,1448,-1138,784,-400};
static const u8 zz[64]={0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63};
typedef struct { u8 bits[17],val[256]; int mincode[17],maxcode[18],valptr[17]; int ok; } JH;
typedef struct { int id,h,v,tq,td,ta,pred; u8 *plane;int pw,ph; } JC;
typedef struct { const u8 *d;int n,pos;u32 acc;int cnt;int hit; JH hdc[4],hac[4]; u16 q[4][64]; JC c[3]; int nc; } JS;
int jpg_check(const u8 *d,int n){return n>4&&d[0]==0xFF&&d[1]==0xD8&&d[2]==0xFF;}
static void jbuild(JH *h){
    int code=0,k=0;
    for(int l=1;l<=16;l++){
        h->valptr[l]=k;h->mincode[l]=code;
        code+=h->bits[l];k+=h->bits[l];
        h->maxcode[l]=h->bits[l]?code-1:-1;
        code<<=1;
    }
    h->ok=1;
}
static int jbit(JS *s){
    if(!s->cnt){
        int b=0;
        if(s->hit||s->pos>=s->n)s->hit=1;
        else{b=s->d[s->pos];
            if(b==0xFF){int b2=s->pos+1<s->n?s->d[s->pos+1]:0xD9;
                if(b2==0){s->pos+=2;}else{s->hit=1;b=0;}}
            else s->pos++;}
        s->acc=(u32)b;s->cnt=8;
    }
    s->cnt--;return (int)((s->acc>>s->cnt)&1);
}
static int jrecv(JS *s,int n){int v=0;while(n--)v=(v<<1)|jbit(s);return v;}
static int jext(int v,int t){return t&&v<(1<<(t-1))?v-(1<<t)+1:v;}
static int jdec(JS *s,const JH *h){
    int code=0;
    for(int l=1;l<=16;l++){
        code=(code<<1)|jbit(s);
        if(h->maxcode[l]>=0&&code<=h->maxcode[l]&&code>=h->mincode[l])return h->val[h->valptr[l]+code-h->mincode[l]];
    }
    return 0;
}
static u8 clamp8(int v){return (u8)(v<0?0:v>255?255:v);}
static void idct(const int *in,u8 *out,int stride){
    int tmp[64];
    for(int v=0;v<8;v++)for(int x=0;x<8;x++){
        int sum=0;for(int u=0;u<8;u++)sum+=in[v*8+u]*IT[x*8+u];
        tmp[v*8+x]=(sum+2048)>>12;
    }
    for(int x=0;x<8;x++)for(int y=0;y<8;y++){
        int sum=0;for(int v=0;v<8;v++)sum+=tmp[v*8+x]*IT[y*8+v];
        out[y*stride+x]=clamp8(((sum+2048)>>12)+128);
    }
}
static void jblock(JS *s,JC *c,u8 *dst,int stride){
    int co[64];memset(co,0,sizeof co);
    int t=jdec(s,&s->hdc[c->td]);if(t>11)t=11;
    int diff=t?jext(jrecv(s,t),t):0;
    c->pred+=diff;co[0]=c->pred*s->q[c->tq][0];
    for(int k=1;k<64;){
        int rs=jdec(s,&s->hac[c->ta]);int sz=rs&15,r=rs>>4;
        if(!sz){if(r==15){k+=16;continue;}break;}
        k+=r;if(k>63)break;
        co[zz[k]]=jext(jrecv(s,sz),sz)*s->q[c->tq][k];k++;
    }
    idct(co,dst,stride);
}
void jpg_free_dummy(void){}
int jpg_decode(const u8 *d,int n,u16 **out,int *ow,int *oh){
    *out=0;if(!jpg_check(d,n))return -1;
    JS *s=mem_alloc_pages((sizeof(JS)+4095)/4096);if(!s)return -5;
    memset(s,0,sizeof *s);s->d=d;s->n=n;
    int p=2,W=0,H=0,ri=0,rc=-4,sos=0;u16 *px=0;
    int hm=1,vm=1;
    while(p+4<=n){
        if(d[p]!=0xFF){p++;continue;}
        int m=d[p+1];if(m==0xFF){p++;continue;}
        if(m==0xD8||m==0x01||(m>=0xD0&&m<=0xD7)||m==0){p+=2;continue;}
        if(m==0xD9)break;
        int len=(d[p+2]<<8)|d[p+3];const u8 *b=d+p+4;int bl=len-2;if(p+2+len>n)break;
        if(m==0xDB){
            int i=0;while(i<bl){int pq=b[i]>>4,tq=b[i]&3;i++;
                for(int k=0;k<64;k++){if(pq){if(i+1>=bl)break;s->q[tq][k]=(u16)((b[i]<<8)|b[i+1]);i+=2;}else{if(i>=bl)break;s->q[tq][k]=b[i++];}}}
        } else if(m==0xC4){
            int i=0;while(i+17<=bl){int tc=b[i]>>4,th=b[i]&3;i++;JH *h=tc?&s->hac[th]:&s->hdc[th];memset(h,0,sizeof *h);
                int tot=0;for(int l=1;l<=16;l++){h->bits[l]=b[i++];tot+=h->bits[l];}
                if(tot>256||i+tot>bl)break;memcpy(h->val,b+i,(u32)tot);i+=tot;jbuild(h);}
        } else if(m==0xC0||m==0xC1){
            if(b[0]!=8){rc=-4;goto done;}
            H=(b[1]<<8)|b[2];W=(b[3]<<8)|b[4];s->nc=b[5];
            if(s->nc!=1&&s->nc!=3){rc=-4;goto done;}
            for(int i=0;i<s->nc;i++){s->c[i].id=b[6+i*3];s->c[i].h=b[7+i*3]>>4;s->c[i].v=b[7+i*3]&15;s->c[i].tq=b[8+i*3]&3;
                if(s->c[i].h<1||s->c[i].h>2||s->c[i].v<1||s->c[i].v>2){rc=-4;goto done;}
                if(s->c[i].h>hm)hm=s->c[i].h;if(s->c[i].v>vm)vm=s->c[i].v;}
        } else if(m==0xC2||m==0xC3||(m>=0xC5&&m<=0xCF&&m!=0xC8&&m!=0xCC)){rc=-3;goto done;}   /* progressive / lossless / arithmetic */
        else if(m==0xDD){ri=(b[0]<<8)|b[1];}
        else if(m==0xDA){
            int ns=b[0];
            for(int i=0;i<ns;i++){int id=b[1+i*2];for(int k=0;k<s->nc;k++)if(s->c[k].id==id){s->c[k].td=b[2+i*2]>>4&3;s->c[k].ta=b[2+i*2]&3;}}
            p+=2+len;sos=1;break;
        }
        p+=2+len;
    }
    if(!sos||W<=0||H<=0||W>4096||H>4096||(u32)W*(u32)H>2000000u||!s->nc){rc=(W&&H&&((u32)W*(u32)H>2000000u))?-2:-4;goto done;}
    {
        int mw=8*hm,mh=8*vm,mx=(W+mw-1)/mw,my=(H+mh-1)/mh;
        for(int i=0;i<s->nc;i++){
            JC *c=&s->c[i];c->pw=mx*8*c->h;c->ph=my*8*c->v;
            c->plane=mem_alloc_pages(((u32)c->pw*(u32)c->ph+4095)/4096);
            if(!c->plane){rc=-5;goto done;}
        }
        s->pos=p;
        int cnt=0;
        for(int my_=0;my_<my;my_++)for(int mx_=0;mx_<mx;mx_++){
            if(ri&&cnt&&cnt%ri==0){
                s->cnt=0;s->hit=0;
                while(s->pos+1<n&&!(d[s->pos]==0xFF&&d[s->pos+1]>=0xD0&&d[s->pos+1]<=0xD7))s->pos++;
                s->pos+=2;for(int i=0;i<s->nc;i++)s->c[i].pred=0;
            }
            cnt++;
            for(int i=0;i<s->nc;i++){JC *c=&s->c[i];
                for(int by=0;by<c->v;by++)for(int bx=0;bx<c->h;bx++){
                    u8 *dst=c->plane+(my_*8*c->v+by*8)*c->pw+mx_*8*c->h+bx*8;
                    jblock(s,c,dst,c->pw);}}
        }
        px=mem_alloc_pages(((u32)W*(u32)H*2+4095)/4096);if(!px){rc=-5;goto done;}
        for(int y=0;y<H;y++)for(int x=0;x<W;x++){
            int Y=s->c[0].plane[(y*s->c[0].v/vm)*s->c[0].pw+x*s->c[0].h/hm],r,g,bq;
            if(s->nc==3){
                int cb=s->c[1].plane[(y*s->c[1].v/vm)*s->c[1].pw+x*s->c[1].h/hm]-128,cr=s->c[2].plane[(y*s->c[2].v/vm)*s->c[2].pw+x*s->c[2].h/hm]-128;
                r=Y+((91881*cr+32768)>>16);g=Y-((22554*cb+46802*cr+32768)>>16);bq=Y+((116130*cb+32768)>>16);
            } else r=g=bq=Y;
            r=clamp8(r);g=clamp8(g);bq=clamp8(bq);
            px[y*W+x]=(u16)(((r>>3)<<11)|((g>>2)<<5)|(bq>>3));
        }
        *out=px;*ow=W;*oh=H;rc=0;
    }
done:
    for(int i=0;i<s->nc;i++)if(s->c[i].plane)mem_free_pages(s->c[i].plane,((u32)s->c[i].pw*(u32)s->c[i].ph+4095)/4096);
    mem_free_pages(s,(sizeof(JS)+4095)/4096);
    return rc;
}
