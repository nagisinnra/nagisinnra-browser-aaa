/* PNG decoder: inflate + unfilter, all integer. 1/2/4/8/16-bit, gray/rgb/palette/+alpha, non-interlaced. */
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
typedef struct { short count[16]; short symbol[288]; u16 fast[512]; } Huff;   /* fast: symbol<<4 | length, for codes up to 9 bits */
typedef struct { const u8 *s;u32 n,pos;u32 bb;int bc;u8 *o;u32 olen,ocap;int err; Huff lc,dc; short lens[320]; } Inf;
static int ibits(Inf *s,int need){
    u32 v=s->bb;
    while(s->bc<need){ if(s->pos>=s->n){s->err=1;return 0;} v|=(u32)s->s[s->pos++]<<s->bc;s->bc+=8; }
    s->bb=v>>need;s->bc-=need;return (int)(v&((1u<<need)-1));
}
static int hconstruct(Huff *h,const short *len,int n){
    short offs[16];int left=1;
    for(int i=0;i<16;i++)h->count[i]=0;
    for(int i=0;i<512;i++)h->fast[i]=0;
    for(int i=0;i<n;i++)h->count[len[i]]++;
    if(h->count[0]==n)return 0;
    for(int l=1;l<16;l++){left<<=1;left-=h->count[l];if(left<0)return left;}
    offs[1]=0;for(int l=1;l<15;l++)offs[l+1]=(short)(offs[l]+h->count[l]);
    for(int i=0;i<n;i++)if(len[i])h->symbol[offs[len[i]]++]=(short)i;
    if(left>=0){
        int code=0,idx=0;
        for(int l=1;l<=9;l++){
            for(int k=0;k<h->count[l];k++,code++,idx++){
                int rev=0;for(int b=0;b<l;b++)rev|=((code>>b)&1)<<(l-1-b);
                for(int v=rev;v<512;v+=1<<l)h->fast[v]=(u16)((h->symbol[idx]<<4)|l);
            }
            code<<=1;
        }
    }
    return left;
}
static int hdecode(Inf *s,const Huff *h){
    while(s->bc<9&&s->pos<s->n){s->bb|=(u32)s->s[s->pos++]<<s->bc;s->bc+=8;}
    u32 e=h->fast[s->bb&511];
    if(e&&(int)(e&15)<=s->bc){s->bb>>=e&15;s->bc-=e&15;return (int)(e>>4);}
    int code=0,first=0,index=0;
    for(int l=1;l<16;l++){
        code|=ibits(s,1);if(s->err)return -1;
        int c=h->count[l];
        if(code-c<first)return h->symbol[index+(code-first)];
        index+=c;first+=c;first<<=1;code<<=1;
    }
    return -10;
}
static const short lbase[29]={3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258};
static const short lext[29]={0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0};
static const short dbase[30]={1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
static const short dext[30]={0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13};
static int codes(Inf *s,const Huff *lc,const Huff *dc){
    for(;;){
        int sym=hdecode(s,lc);if(sym<0)return -1;
        if(sym<256){ if(s->olen>=s->ocap)return -2; s->o[s->olen++]=(u8)sym; }
        else if(sym==256)return 0;
        else{
            sym-=257;if(sym>=29)return -3;
            int len=lbase[sym]+ibits(s,lext[sym]);
            int ds=hdecode(s,dc);if(ds<0||ds>=30)return -4;
            u32 dist=(u32)(dbase[ds]+ibits(s,dext[ds]));
            if(s->err)return -1;
            if(dist>s->olen)return -5;
            if(s->olen+(u32)len>s->ocap)return -2;
            for(int i=0;i<len;i++){s->o[s->olen]=s->o[s->olen-dist];s->olen++;}
        }
    }
}
static int inflate_all(Inf *s){
    int last;
    do{
        last=ibits(s,1);int type=ibits(s,2);if(s->err)return -1;
        if(type==0){
            s->pos-=(u32)s->bc>>3;s->bb=0;s->bc=0;
            if(s->pos+4>s->n)return -1;
            u32 len=s->s[s->pos]|((u32)s->s[s->pos+1]<<8);s->pos+=4;
            if(s->pos+len>s->n||s->olen+len>s->ocap)return -1;
            memcpy(s->o+s->olen,s->s+s->pos,len);s->pos+=len;s->olen+=len;
        } else if(type==1){
            int i=0;for(;i<144;i++)s->lens[i]=8;for(;i<256;i++)s->lens[i]=9;for(;i<280;i++)s->lens[i]=7;for(;i<288;i++)s->lens[i]=8;
            hconstruct(&s->lc,s->lens,288);
            for(i=0;i<30;i++)s->lens[i]=5;
            hconstruct(&s->dc,s->lens,30);
            int r=codes(s,&s->lc,&s->dc);if(r)return r;
        } else if(type==2){
            static const u8 ord[19]={16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
            int nlen=ibits(s,5)+257,ndist=ibits(s,5)+1,ncode=ibits(s,4)+4;
            if(nlen>286||ndist>30)return -6;
            int i=0;for(;i<ncode;i++)s->lens[ord[i]]=(short)ibits(s,3);
            for(;i<19;i++)s->lens[ord[i]]=0;
            if(hconstruct(&s->lc,s->lens,19)!=0)return -6;
            int idx=0;
            while(idx<nlen+ndist){
                int sym=hdecode(s,&s->lc);if(sym<0)return -6;
                if(sym<16)s->lens[idx++]=(short)sym;
                else{
                    int rep,val=0;
                    if(sym==16){if(!idx)return -6;val=s->lens[idx-1];rep=3+ibits(s,2);}
                    else if(sym==17)rep=3+ibits(s,3);else rep=11+ibits(s,7);
                    if(idx+rep>nlen+ndist)return -6;
                    while(rep--)s->lens[idx++]=(short)val;
                }
            }
            if(s->lens[256]==0)return -6;
            int e=hconstruct(&s->lc,s->lens,nlen);if(e<0||(e>0&&nlen-s->lc.count[0]!=1))return -6;
            e=hconstruct(&s->dc,s->lens+nlen,ndist);if(e<0||(e>0&&ndist-s->dc.count[0]!=1))return -6;
            int r=codes(s,&s->lc,&s->dc);if(r)return r;
        } else return -7;
        if(s->err)return -1;
    }while(!last);
    return 0;
}
static u32 be32(const u8 *p){return ((u32)p[0]<<24)|((u32)p[1]<<16)|((u32)p[2]<<8)|p[3];}
int png_check(const u8 *d,int n){static const u8 sg[8]={0x89,'P','N','G',13,10,26,10};return n>=8&&!memcmp(d,sg,8);}
const char *png_errstr(int e){
    switch(e){case -1:return "not a valid PNG";case -2:return "image too large for memory";case -3:return "unsupported (interlaced PNG / progressive JPEG)";
    case -4:return "unsupported PNG format";case -5:return "out of memory";case -6:return "corrupt image data (zlib)";default:return "PNG decode error";}
}
static int paeth(int a,int b,int c){int p=a+b-c,pa=p>a?p-a:a-p,pb=p>b?p-b:b-p,pc=p>c?p-c:c-p;return (pa<=pb&&pa<=pc)?a:(pb<=pc?b:c);}
void png_free(u16 *px,int w,int h){if(px)mem_free_pages(px,((u32)w*(u32)h*2+4095)/4096);}
int png_decode(const u8 *d,int n,u16 **out,int *ow,int *oh){
    *out=0;
    if(!png_check(d,n))return -1;
    u32 w=0,h=0;int depth=0,ct=0,il=0;u8 pal[768];int npal=0;
    int pos=8;u32 idat=0;
    /* pass 1: header, palette, total IDAT size */
    int p=pos;
    while(p+12<=n){
        u32 len=be32(d+p);const u8 *t=d+p+4;if(len>(u32)n||p+12+(int)len>n)break;
        if(!memcmp(t,"IHDR",4)&&len>=13){w=be32(d+p+8);h=be32(d+p+12);depth=d[p+16];ct=d[p+17];il=d[p+20];}
        else if(!memcmp(t,"PLTE",4)){npal=(int)(len/3);if(npal>256)npal=256;memcpy(pal,d+p+8,(u32)npal*3);}
        else if(!memcmp(t,"IDAT",4))idat+=len;
        else if(!memcmp(t,"IEND",4))break;
        p+=12+(int)len;
    }
    if(!w||!h||!idat)return -1;
    if(il)return -3;
    if(!(depth==1||depth==2||depth==4||depth==8||depth==16)||!(ct==0||ct==2||ct==3||ct==4||ct==6))return -4;
    if(w>4096||h>4096||w*h>2000000u)return -2;
    int ch=ct==0?1:ct==2?3:ct==3?1:ct==4?2:4;
    u32 bits=(u32)ch*(u32)depth,stride=(w*bits+7)/8,bpp=bits/8?bits/8:1;
    u32 raw=(stride+1)*h;
    if(raw>8u*1024*1024)return -2;
    u8 *z=mem_alloc_pages((idat+4095)/4096);
    Inf *s=mem_alloc_pages((sizeof(Inf)+4095)/4096);
    u8 *buf=mem_alloc_pages((raw+4095)/4096);
    u16 *px=mem_alloc_pages((w*h*2+4095)/4096);
    int rc=0;
    if(!z||!s||!buf||!px){rc=-5;goto done;}
    {   u32 zl=0;p=pos;
        while(p+12<=n){u32 len=be32(d+p);if(len>(u32)n||p+12+(int)len>n)break;
            if(!memcmp(d+p+4,"IDAT",4)){memcpy(z+zl,d+p+8,len);zl+=len;}
            else if(!memcmp(d+p+4,"IEND",4))break;
            p+=12+(int)len;}
        memset(s,0,sizeof *s);s->s=z+2;s->n=zl>2?zl-2:0;s->o=buf;s->ocap=raw;
        rc=inflate_all(s);
        if(rc){rc=-6;goto done;}
        if(s->olen<raw){memset(buf+s->olen,0,raw-s->olen);}
    }
    /* unfilter */
    for(u32 r=0;r<h;r++){
        u8 *row=buf+r*(stride+1);int ft=row[0];row++;
        u8 *prev=r?row-(stride+1):0;
        for(u32 i=0;i<stride;i++){
            int a=i>=bpp?row[i-bpp]:0,b=prev?prev[i]:0,c=(prev&&i>=bpp)?prev[i-bpp]:0,x=row[i];
            switch(ft){case 1:x+=a;break;case 2:x+=b;break;case 3:x+=(a+b)/2;break;case 4:x+=paeth(a,b,c);break;default:break;}
            row[i]=(u8)x;
        }
    }
    for(u32 y=0;y<h;y++){
        const u8 *row=buf+y*(stride+1)+1;
        for(u32 x=0;x<w;x++){
            int v[4];
            for(int c=0;c<ch;c++){
                if(depth==8)v[c]=row[x*(u32)ch+(u32)c];
                else if(depth==16)v[c]=row[(x*(u32)ch+(u32)c)*2];
                else{u32 bp=x*(u32)depth;v[c]=(row[bp>>3]>>(8-depth-(int)(bp&7)))&((1<<depth)-1);}
            }
            int r8,g8,b8,al=255;
            if(ct==3){int k=v[0];if(k>=npal){r8=g8=b8=0;}else{r8=pal[k*3];g8=pal[k*3+1];b8=pal[k*3+2];}}
            else if(ct==0||ct==4){int g=depth<8?v[0]*255/((1<<depth)-1):v[0];r8=g8=b8=g;if(ct==4)al=v[1];}
            else{r8=v[0];g8=v[1];b8=v[2];if(ct==6)al=v[3];}
            if(al<255){r8=(r8*al+255*(255-al))/255;g8=(g8*al+255*(255-al))/255;b8=(b8*al+255*(255-al))/255;}
            px[y*w+x]=(u16)(((r8>>3)<<11)|((g8>>2)<<5)|(b8>>3));
        }
    }
done:
    if(z)mem_free_pages(z,(idat+4095)/4096);
    if(s)mem_free_pages(s,(sizeof(Inf)+4095)/4096);
    if(buf)mem_free_pages(buf,(raw+4095)/4096);
    if(rc){if(px)mem_free_pages(px,(w*h*2+4095)/4096);return rc;}
    *out=px;*ow=(int)w;*oh=(int)h;return 0;
}

/* zlib stream -> out; returns the number of bytes produced, or a negative error */
int zlib_inflate(const u8 *in,u32 n,u8 *out,u32 cap){
    if(n<2)return -1;
    Inf *s=mem_alloc_pages((sizeof(Inf)+4095)/4096);if(!s)return -5;
    memset(s,0,sizeof *s);s->s=in+2;s->n=n-2;s->o=out;s->ocap=cap;
    int rc=inflate_all(s),len=(int)s->olen;
    mem_free_pages(s,(sizeof(Inf)+4095)/4096);
    return rc?-6:len;
}

int deflate_inflate(const u8 *in,u32 n,u8 *out,u32 cap,int *cut){
    Inf *s=mem_alloc_pages((sizeof(Inf)+4095)/4096);if(!s){*cut=1;return 0;}
    memset(s,0,sizeof *s);s->s=in;s->n=n;s->o=out;s->ocap=cap;
    *cut=inflate_all(s)!=0;int len=(int)s->olen;
    mem_free_pages(s,(sizeof(Inf)+4095)/4096);
    return len;
}
