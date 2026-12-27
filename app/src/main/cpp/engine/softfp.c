/* Android has these in compiler-rt: keep this file's copies private */
#define __adddf3 nagi__adddf3
#define __divdf3 nagi__divdf3
#define __divdi3 nagi__divdi3
#define __eqdf2 nagi__eqdf2
#define __fixdfdi nagi__fixdfdi
#define __fixdfsi nagi__fixdfsi
#define __fixunsdfsi nagi__fixunsdfsi
#define __floatdidf nagi__floatdidf
#define __floatsidf nagi__floatsidf
#define __floatundidf nagi__floatundidf
#define __floatunsidf nagi__floatunsidf
#define __gedf2 nagi__gedf2
#define __gtdf2 nagi__gtdf2
#define __ledf2 nagi__ledf2
#define __ltdf2 nagi__ltdf2
#define __moddi3 nagi__moddi3
#define __muldf3 nagi__muldf3
#define __nedf2 nagi__nedf2
#define __negdf2 nagi__negdf2
#define __subdf3 nagi__subdf3
#define __udivdi3 nagi__udivdi3
#define __udivmoddi4 nagi__udivmoddi4
#define __umoddi3 nagi__umoddi3
#define __unorddf2 nagi__unorddf2
/* Software IEEE-754 binary64 (round-to-nearest-even).  The kernel is built with -msoft-float, so every C `double`
   operation compiles to a call of the __xxxdf* helpers below (arguments/results are passed as 64-bit integers).
   No FPU instruction is ever executed, so it works without FPU initialisation. */
typedef unsigned long long u64; typedef long long s64; typedef unsigned int u32; typedef int s32;
#define SIGNB 0x8000000000000000ULL
#define INF   0x7FF0000000000000ULL
#define QNAN  0x7FF8000000000000ULL
static int is_nan(u64 a){ return (a<<1)>(INF<<1); }
static int is_inf(u64 a){ return (a<<1)==(INF<<1); }
static int is_zero(u64 a){ return (a<<1)==0; }

/* unpack a finite non-zero value: m has its leading 1 at bit 62, value = m/2^62 * 2^(e-1023); e may be <=0 for subnormals */
static void unpack(u64 a,u64 *m,int *e){
    u64 f=a&0xFFFFFFFFFFFFFULL; int ex=(int)((a>>52)&0x7FF);
    if(ex){ *m=(f|(1ULL<<52))<<10; *e=ex; }
    else { u64 mm=f<<10; int ee=1; while(!(mm>>62)){ mm<<=1; ee--; } *m=mm; *e=ee; }
}
static u64 pack(int sign,int e,u64 m){      /* m: leading 1 at bit 62, bit 0 = sticky */
    u64 s=sign?SIGNB:0;
    if(e>=0x7FF)return s|INF;
    if(e<=0){ int sh=1-e; if(sh>63)m=(m!=0); else { u64 lost=m&((1ULL<<sh)-1); m=(m>>sh)|(lost!=0); } e=0; }
    u64 rb=m&0x3FF; m>>=10;
    if(rb>0x200||(rb==0x200&&(m&1)))m++;
    return s|(((u64)(e>0?e-1:0)<<52)+m);
}
static u64 norm_pack(int sign,int e,u64 m){ /* m != 0, arbitrary position */
    while(!(m>>62)&&!(m>>63)){ m<<=1; e--; }
    if(m>>63){ m=(m>>1)|(m&1); e++; }
    return pack(sign,e,m);
}
u64 __adddf3(u64 a,u64 b){
    if(is_nan(a)||is_nan(b))return QNAN;
    if(is_inf(a)){ if(is_inf(b)&&((a^b)&SIGNB))return QNAN; return a; }
    if(is_inf(b))return b;
    if(is_zero(a)){ if(is_zero(b))return (a&b&SIGNB); return b; }
    if(is_zero(b))return a;
    u64 ma,mb; int ea,eb; unpack(a,&ma,&ea); unpack(b,&mb,&eb);
    int sa=(int)(a>>63),sb=(int)(b>>63);
    if(ea<eb||(ea==eb&&mb>ma)){ u64 t=ma;ma=mb;mb=t; int u=ea;ea=eb;eb=u; u=sa;sa=sb;sb=u; }
    int d=ea-eb; if(d>0){ if(d>63)mb=(mb!=0); else { u64 lost=mb&((1ULL<<d)-1); mb=(mb>>d)|(lost!=0); } }
    u64 m; if(sa==sb){ m=ma+mb; } else { m=ma-mb; if(!m)return 0; }
    return norm_pack(sa,ea,m);
}
u64 __subdf3(u64 a,u64 b){ return __adddf3(a,b^SIGNB); }
static void mul64(u64 a,u64 b,u64 *hi,u64 *lo){
    u64 a0=a&0xFFFFFFFFu,a1=a>>32,b0=b&0xFFFFFFFFu,b1=b>>32;
    u64 p00=a0*b0,p01=a0*b1,p10=a1*b0,p11=a1*b1;
    u64 mid=(p00>>32)+(p01&0xFFFFFFFFu)+(p10&0xFFFFFFFFu);
    *lo=(p00&0xFFFFFFFFu)|(mid<<32);
    *hi=p11+(p01>>32)+(p10>>32)+(mid>>32);
}
u64 __muldf3(u64 a,u64 b){
    int sign=(int)((a^b)>>63);
    if(is_nan(a)||is_nan(b))return QNAN;
    if(is_inf(a)||is_inf(b)){ if(is_zero(a)||is_zero(b))return QNAN; return INF|(sign?SIGNB:0); }
    if(is_zero(a)||is_zero(b))return sign?SIGNB:0;
    u64 ma,mb; int ea,eb; unpack(a,&ma,&ea); unpack(b,&mb,&eb);
    u64 hi,lo; mul64(ma,mb<<1,&hi,&lo);
    int e=ea+eb-1023;
    if(hi>>62){ e++; } else { hi=(hi<<1)|(lo>>63); lo<<=1; }
    hi|=(lo!=0);
    return pack(sign,e,hi);
}
u64 __divdf3(u64 a,u64 b){
    int sign=(int)((a^b)>>63);
    if(is_nan(a)||is_nan(b))return QNAN;
    if(is_inf(a)){ if(is_inf(b))return QNAN; return INF|(sign?SIGNB:0); }
    if(is_inf(b))return sign?SIGNB:0;
    if(is_zero(b)){ if(is_zero(a))return QNAN; return INF|(sign?SIGNB:0); }
    if(is_zero(a))return sign?SIGNB:0;
    u64 ma,mb; int ea,eb; unpack(a,&ma,&ea); unpack(b,&mb,&eb);
    ma>>=10; mb>>=10;                       /* 53-bit mantissas */
    int e=ea-eb+1023;
    if(ma<mb){ ma<<=1; e--; }
    u64 q=0; for(int i=0;i<63;i++){ q<<=1; if(ma>=mb){ ma-=mb; q|=1; } ma<<=1; }
    q|=(ma!=0);
    return pack(sign,e,q);
}
/* comparison: -1, 0, 1, or 2 = unordered */
int sf_cmp(u64 a,u64 b){
    if(is_nan(a)||is_nan(b))return 2;
    if(is_zero(a)&&is_zero(b))return 0;
    int sa=(int)(a>>63),sb=(int)(b>>63);
    if(sa!=sb)return sa?-1:1;
    if(a==b)return 0;
    int lt=(a<b); if(sa)lt=!lt; return lt?-1:1;
}
int __eqdf2(u64 a,u64 b){ return sf_cmp(a,b)==0?0:1; }
int __nedf2(u64 a,u64 b){ return sf_cmp(a,b)==0?0:1; }
int __ltdf2(u64 a,u64 b){ int c=sf_cmp(a,b); return c==2?1:c; }
int __ledf2(u64 a,u64 b){ int c=sf_cmp(a,b); return c==2?1:c; }
int __gtdf2(u64 a,u64 b){ int c=sf_cmp(a,b); return c==2?-1:c; }
int __gedf2(u64 a,u64 b){ int c=sf_cmp(a,b); return c==2?-1:c; }
int __unorddf2(u64 a,u64 b){ return is_nan(a)||is_nan(b); }
u64 __negdf2(u64 a){ return a^SIGNB; }
/* integer -> double */
u64 sf_from_u64(u64 u,int sign){
    if(!u)return 0;
    int p=63; while(!(u>>p))p--;
    u64 m; if(p<=62)m=u<<(62-p); else m=(u>>(p-62))|((u&((1ULL<<(p-62))-1))!=0);
    return pack(sign,1023+p,m);
}
u64 __floatsidf(s32 i){ return i<0?sf_from_u64((u64)(0u-(u32)i),1):sf_from_u64((u64)(u32)i,0); }
u64 __floatunsidf(u32 i){ return sf_from_u64(i,0); }
u64 __floatdidf(s64 i){ return i<0?sf_from_u64((u64)0-(u64)i,1):sf_from_u64((u64)i,0); }
/* double -> integer, truncating; out-of-range saturates */
s64 __fixdfdi(u64 a){
    if(is_nan(a))return 0;
    int sign=(int)(a>>63); int ex=(int)((a>>52)&0x7FF);
    if(ex<1023)return 0;
    if(ex>=1023+63)return sign?(s64)SIGNB:(s64)0x7FFFFFFFFFFFFFFFULL;
    u64 m=(a&0xFFFFFFFFFFFFFULL)|(1ULL<<52); int sh=ex-1075;
    u64 r=sh>=0?(m<<sh):(m>>(-sh));
    return sign?-(s64)r:(s64)r;
}
s32 __fixdfsi(u64 a){ s64 v=__fixdfdi(a); if(v>0x7FFFFFFF)return 0x7FFFFFFF; if(v<-0x80000000LL)return (s32)0x80000000; return (s32)v; }
u32 __fixunsdfsi(u64 a){ s64 v=__fixdfdi(a); if(v<0)return 0; if(v>0xFFFFFFFFLL)return 0xFFFFFFFFu; return (u32)v; }
/* ECMAScript ToInt32: modulo 2^32 */
s32 sf_toint32(u64 a){
    if(is_nan(a)||is_inf(a))return 0;
    int ex=(int)((a>>52)&0x7FF); if(ex<1023)return 0;
    u64 m=(a&0xFFFFFFFFFFFFFULL)|(1ULL<<52); int sh=ex-1075; u32 r;
    if(sh>=32)r=0; else if(sh>=0)r=(u32)(m<<sh); else r=(u32)(m>>(-sh));
    return (s32)((a>>63)?0u-r:r);
}
u64 sf_sqrt(u64 a){
    if(is_nan(a))return QNAN;
    if(is_zero(a))return a;
    if(a>>63)return QNAN;
    if(is_inf(a))return a;
    u64 m; int e; unpack(a,&m,&e);
    u64 ma=m>>10; int E=e-1075;                 /* value = ma * 2^E, ma in [2^52,2^53) */
    int s=(((E-66)&1)==0)?66:67;
    u64 hi=ma<<(s-64);                          /* N = hi*2^64, N in [2^118,2^120) */
    u64 root=0,rem=0;
    for(int k=0;k<60;k++){
        int b=119-2*k; u64 pair=0;
        if(b>=64){ int j=b-64; pair=((hi>>j)&1)<<1; if(j>=1)pair|=(hi>>(j-1))&1; }
        rem=(rem<<2)|pair;
        u64 trial=(root<<2)|1;
        if(rem>=trial){ rem-=trial; root=(root<<1)|1; } else root<<=1;
    }
    int er=1023+59+((E-s)/2);
    return pack(0,er,(root<<3)|(rem!=0));
}
u64 sf_fmod(u64 a,u64 b){
    if(is_nan(a)||is_nan(b)||is_inf(a)||is_zero(b))return QNAN;
    if(is_inf(b)||is_zero(a))return a;
    int sign=(int)(a>>63);
    u64 ma,mb; int ea,eb; unpack(a,&ma,&ea); unpack(b,&mb,&eb);
    ma>>=10; mb>>=10;
    if(ea<eb)return a;
    for(;ea>eb;ea--){ if(ma>=mb)ma-=mb; ma<<=1; if(!ma)break; }
    if(ea==eb&&ma>=mb)ma-=mb;
    if(!ma)return sign?SIGNB:0;
    return norm_pack(sign,ea,ma<<10);
}

/* 64-bit integer division (the kernel has no libgcc): used by gcc for u64 / and % on 32-bit x86 */
u64 __udivmoddi4(u64 n,u64 d,u64 *rem){
    if(!(n>>32)&&!(d>>32)){ u32 a=(u32)n,b=(u32)d; if(rem)*rem=b?a%b:0; return b?a/b:0; }
    if(!d){ if(rem)*rem=n; return 0; }
    u64 q=0,r=0;
    for(int i=63;i>=0;i--){ r=(r<<1)|((n>>i)&1); if(r>=d){ r-=d; q|=1ULL<<i; } }
    if(rem)*rem=r; return q;
}
u64 __udivdi3(u64 n,u64 d){ return __udivmoddi4(n,d,0); }
u64 __umoddi3(u64 n,u64 d){ u64 r; __udivmoddi4(n,d,&r); return r; }
s64 __divdi3(s64 n,s64 d){ int s=0; u64 a=(u64)n,b=(u64)d; if(n<0){a=0-a;s^=1;} if(d<0){b=0-b;s^=1;} u64 q=__udivmoddi4(a,b,0); return s?-(s64)q:(s64)q; }
s64 __moddi3(s64 n,s64 d){ int s=n<0; u64 a=(u64)n,b=(u64)d; if(n<0)a=0-a; if(d<0)b=0-b; u64 r; __udivmoddi4(a,b,&r); return s?-(s64)r:(s64)r; }
u64 __floatundidf(u64 u){ return sf_from_u64(u,0); }
