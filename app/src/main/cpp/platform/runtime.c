#include "nagi.h"
#include <sys/mman.h>
#include <time.h>
#include <stdio.h>
int ktolower(int c){return (c>='A'&&c<='Z')?c+32:c;}
int ktoupper(int c){return (c>='a'&&c<='z')?c-32:c;}
int stricmp(const char *a,const char *b){
    while(*a&&ktolower((u8)*a)==ktolower((u8)*b)){a++;b++;}
    return ktolower((u8)*a)-ktolower((u8)*b);
}
int strnicmp(const char *a,const char *b,u32 n){
    while(n&&*a&&ktolower((u8)*a)==ktolower((u8)*b)){a++;b++;n--;}
    return n?ktolower((u8)*a)-ktolower((u8)*b):0;
}
char *scpy(char *d,const char *s,int n){
    int i=0; if(n<=0)return d;
    for(;i<n-1&&s[i];i++)d[i]=s[i];
    if(s[i]) while(i>0&&((u8)s[i]&0xC0)==0x80)i--;          /* never cut a UTF-8 character in half */
    d[i]=0; return d;
}
char *stristr(const char *h,const char *n){
    u32 nl=strlen(n); if(!nl)return (char*)h;
    for(;*h;h++) if(!strnicmp(h,n,nl))return (char*)h;
    return NULL;
}
int katoi(const char *s){
    int v=0,neg=0; while(*s==' ')s++;
    if(*s=='-'){neg=1;s++;}
    while(*s>='0'&&*s<='9'){v=v*10+(*s-'0');s++;}
    return neg?-v:v;
}
/* ---- printf-lite: %d %u %x %X %s %c %% with width, 0 pad, - left ---- */
int kvsnprintf(char *buf,int n,const char *fmt,va_list ap){
    int o=0;
#define PUT(ch) do{ if(o<n-1)buf[o]=(ch); o++; }while(0)
    for(;*fmt;fmt++){
        if(*fmt!='%'){PUT(*fmt);continue;}
        fmt++;
        int left=0,zero=0,width=0;
        if(*fmt=='-'){left=1;fmt++;}
        if(*fmt=='0'){zero=1;fmt++;}
        while(*fmt>='0'&&*fmt<='9'){width=width*10+(*fmt-'0');fmt++;}
        char tmp[16];int tl=0;const char *str=NULL;
        switch(*fmt){
        case 'd':{int v=va_arg(ap,int);u32 u=v<0?(u32)(-v):(u32)v; if(!u)tmp[tl++]='0'; while(u){tmp[tl++]='0'+u%10;u/=10;} if(v<0)tmp[tl++]='-'; break;}
        case 'u':{u32 u=va_arg(ap,u32); if(!u)tmp[tl++]='0'; while(u){tmp[tl++]='0'+u%10;u/=10;} break;}
        case 'x':case 'X':{u32 u=va_arg(ap,u32); const char *dg=(*fmt=='x')?"0123456789abcdef":"0123456789ABCDEF"; if(!u)tmp[tl++]='0'; while(u){tmp[tl++]=dg[u&15];u>>=4;} break;}
        case 'c':{tmp[tl++]=(char)va_arg(ap,int);break;}
        case 's':{str=va_arg(ap,const char*); if(!str)str="(null)"; break;}
        case '%':{PUT('%');continue;}
        default:{PUT('%');PUT(*fmt);continue;}
        }
        int len=str?(int)strlen(str):tl;
        int pad=width>len?width-len:0;
        if(!left)for(int i=0;i<pad;i++)PUT(zero&&!str?'0':' ');
        if(str){for(int i=0;i<len;i++)PUT(str[i]);}
        else{ /* keep '-' in front of zero padding already handled by PUT order */
            for(int i=tl-1;i>=0;i--)PUT(tmp[i]);
        }
        if(left)for(int i=0;i<pad;i++)PUT(' ');
    }
    if(n>0){
        int e=o<n?o:n-1;
        if(o>=n){                                               /* truncated: drop a partial UTF-8 character */
            int k=e;while(k>0&&((u8)buf[k-1]&0xC0)==0x80)k--;
            if(k>0&&(u8)buf[k-1]>=0xC0){u8 l=(u8)buf[k-1];int need=l>=0xF0?4:l>=0xE0?3:2;if(e-(k-1)<need)e=k-1;}
        }
        buf[e]=0;
    }
#undef PUT
    return o;
}
int ksnprintf(char *buf,int n,const char *fmt,...){
    va_list ap;va_start(ap,fmt);int r=kvsnprintf(buf,n,fmt,ap);va_end(ap);return r;
}
void dbg(const char *s){fputs(s,stderr);}
void dbgf(const char *fmt,...){char b[200];va_list ap;va_start(ap,fmt);kvsnprintf(b,sizeof b,fmt,ap);va_end(ap);dbg(b);}
u32 ms_now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (u32)((u64)t.tv_sec*1000+t.tv_nsec/1000000);}
void rtc_read(int *y,int *mo,int *d,int *h,int *mi,int *s){
    time_t t=time(0);struct tm v;localtime_r(&t,&v);
    *y=v.tm_year+1900;*mo=v.tm_mon+1;*d=v.tm_mday;*h=v.tm_hour;*mi=v.tm_min;*s=v.tm_sec;}
void *mem_alloc_pages(u32 n){
    if(!n)n=1;
    void *p=mmap(0,(size_t)n*4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    return p==MAP_FAILED?0:p;}
void mem_free_pages(void *p,u32 n){if(p)munmap(p,(size_t)(n?n:1)*4096);}
u32 mem_free_pages_count(void){return 60000;}
