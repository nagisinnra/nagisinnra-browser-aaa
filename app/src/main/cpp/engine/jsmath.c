/* Math library and number<->text conversion for the JavaScript engine (double precision, built with -msoft-float
   in the kernel, so no FPU is needed).  Accuracy of the transcendental functions: about 1-2 ulp. */
typedef unsigned long long u64; typedef long long s64; typedef unsigned int u32; typedef int s32;
u64 sf_sqrt(u64); u64 sf_fmod(u64,u64); s32 sf_toint32(u64);
typedef union { double d; u64 u; } DU;
static u64 bits(double d){ DU x; x.d=d; return x.u; }
static double frombits(u64 u){ DU x; x.u=u; return x.d; }
double d_nan(void){ return frombits(0x7FF8000000000000ULL); }
double d_inf(void){ return frombits(0x7FF0000000000000ULL); }
int d_isnan(double d){ return (bits(d)<<1)>0xFFE0000000000000ULL; }
int d_isinf(double d){ return (bits(d)<<1)==0xFFE0000000000000ULL; }
int d_neg(double d){ return (int)(bits(d)>>63); }
s32 d_toint32(double d){ return sf_toint32(bits(d)); }
double m_sqrt(double x){ return frombits(sf_sqrt(bits(x))); }
double m_fmod(double x,double y){ return frombits(sf_fmod(bits(x),bits(y))); }
double m_floor(double x){ if(d_isnan(x)||d_isinf(x)||(bits(x)&0x7FFFFFFFFFFFFFFFULL)>=0x4330000000000000ULL)return x; double t=(double)(s64)x; if(t>x)t-=1.0; return t; }
double m_ceil(double x){ return -m_floor(-x); }
double m_trunc(double x){ return x<0?m_ceil(x):m_floor(x); }
double m_round(double x){ if(d_isnan(x)||d_isinf(x))return x; double r=m_floor(x); return (x-r>=0.5)?r+1.0:r; }
static double p2(int k){ return frombits((u64)(k+1023)<<52); }
static double scal(double d,int k){ while(k>1000){ d*=p2(1000); k-=1000; } while(k<-1000){ d*=p2(-1000); k+=1000; } return d*p2(k); }
#define LN2HI 6.93147180369123816490e-01
#define LN2LO 1.90821492927058770002e-10
#define PI 3.141592653589793
double m_exp(double x){
    if(d_isnan(x))return x; if(x>709.78)return d_inf(); if(x<-745.2)return 0.0;
    if(x==1.0)return 2.718281828459045;
    double kf=m_floor(x*1.4426950408889634+0.5); int k=(int)kf;
    double r=(x-kf*LN2HI)-kf*LN2LO, sum=1.0;
    for(int i=22;i>=1;i--)sum=1.0+sum*r/(double)i;       /* Horner: small terms first, keeps rounding error under 1 ulp */
    return scal(sum,k);
}
double m_log(double x){
    if(d_isnan(x)||x<0)return d_nan(); if(x==0)return -d_inf(); if(d_isinf(x))return x;
    if(x==2.718281828459045)return 1.0; if(x==10.0)return 2.302585092994046; if(x==2.0)return 0.6931471805599453;
    int e=0; if((bits(x)>>52)==0){ x*=18014398509481984.0; e=-54; }
    u64 b=bits(x); e+=(int)((b>>52)&0x7FF)-1023; double m=frombits((b&0xFFFFFFFFFFFFFULL)|0x3FF0000000000000ULL);
    if(m>1.4142135623730951){ m*=0.5; e++; }
    double s=(m-1.0)/(m+1.0), s2=s*s, poly=0.0;
    for(int i=35;i>=1;i-=2)poly=1.0/(double)i+s2*poly;
    double lm=2.0*s*poly;
    return ((double)e*LN2HI+lm)+(double)e*LN2LO;
}
static void reduce(double x,int *q,double *r){
    double kf=m_floor(x*0.6366197723675814+0.5);
    *q=(int)m_fmod(kf,4.0);
    *r=(x-kf*1.57079632673412561417e+00)-kf*6.07710050650619224932e-11;
}
static double ksin(double r){ double t=r,s=r,r2=r*r; for(int i=1;i<=11;i++){ t=-t*r2/(double)((2*i)*(2*i+1)); s+=t; } return s; }
static double kcos(double r){ double t=1.0,s=1.0,r2=r*r; for(int i=1;i<=11;i++){ t=-t*r2/(double)((2*i-1)*(2*i)); s+=t; } return s; }
double m_sin(double x){ if(d_isnan(x)||d_isinf(x))return d_nan(); int q; double r; reduce(x,&q,&r); if(q<0)q+=4;
    switch(q){ case 0:return ksin(r); case 1:return kcos(r); case 2:return -ksin(r); default:return -kcos(r); } }
double m_cos(double x){ if(d_isnan(x)||d_isinf(x))return d_nan(); int q; double r; reduce(x,&q,&r); if(q<0)q+=4;
    switch(q){ case 0:return kcos(r); case 1:return -ksin(r); case 2:return -kcos(r); default:return ksin(r); } }
double m_tan(double x){ return m_sin(x)/m_cos(x); }
double m_atan(double x){
    if(d_isnan(x))return x; int neg=x<0; if(neg)x=-x; int inv=0; double add=0.0;
    if(x>1.0){ x=1.0/x; inv=1; }
    if(x>0.4142135623730951){ x=(x-1.0)/(x+1.0); add=PI/4.0; }
    double x2=x*x,t=x,s=0.0; for(int i=1;i<=61;i+=2){ s+=t/(double)i; t=-t*x2; }
    double r=add+s; if(inv)r=PI/2.0-r; return neg?-r:r;
}
double m_atan2(double y,double x){
    if(d_isnan(x)||d_isnan(y))return d_nan();
    if(x>0)return m_atan(y/x);
    if(x<0)return y>=0?m_atan(y/x)+PI:m_atan(y/x)-PI;
    return y>0?PI/2.0:y<0?-PI/2.0:0.0;
}
double m_asin(double x){ if(x>1||x<-1)return d_nan(); if(x==1)return PI/2; if(x==-1)return -PI/2; return m_atan(x/m_sqrt(1.0-x*x)); }
double m_acos(double x){ if(x>1||x<-1)return d_nan(); return PI/2.0-m_asin(x); }
double m_pow(double x,double y){
    if(y==0)return 1.0; if(d_isnan(x)||d_isnan(y))return d_nan();
    if(y==0.5&&x>=0)return m_sqrt(x);
    double fy=m_floor(y);
    if(fy==y&&y>-2048.0&&y<2048.0){ int n=(int)y,neg=n<0; if(neg)n=-n; double r=1.0,b=x; while(n){ if(n&1)r*=b; b*=b; n>>=1; } return neg?1.0/r:r; }
    if(x==0)return y>0?0.0:d_inf();
    if(x<0)return d_nan();
    if(d_isinf(y)){ double ax=x; return (ax>1)==(y>0)?d_inf():0.0; }
    return m_exp(y*m_log(x));
}
double m_log2(double x){ if(x>0&&!d_isinf(x)&&(bits(x)&0xFFFFFFFFFFFFFULL)==0&&(bits(x)>>52)!=0)return (double)((int)((bits(x)>>52)&0x7FF)-1023); return m_log(x)/(LN2HI+LN2LO); }
double m_log10(double x){ double r=m_log(x)/2.302585092994046; double rr=m_round(r); if(rr-r<1e-12&&r-rr<1e-12&&m_pow(10.0,rr)==x)return rr; return r; }
double m_cbrt(double x){ if(x==0||d_isnan(x)||d_isinf(x))return x; int neg=x<0; if(neg)x=-x; double g=m_exp(m_log(x)/3.0); for(int i=0;i<4;i++)g=g-(g*g*g-x)/(3.0*g*g); double r=m_round(g); if(r*r*r==x)g=r; return neg?-g:g; }
double m_sinh(double x){ double a=m_exp(x),b=m_exp(-x); return (a-b)/2.0; }
double m_cosh(double x){ double a=m_exp(x),b=m_exp(-x); return (a+b)/2.0; }
double m_tanh(double x){ if(x>20)return 1.0; if(x<-20)return -1.0; double a=m_exp(2.0*x); return (a-1.0)/(a+1.0); }

/* ---------- exact decimal expansion of a double (base 1e9 big integer) ---------- */
#define NLIMB 100
static void bigmul(u32 *l,int *n,u32 mul){
    u64 c=0; for(int i=0;i<*n;i++){ u64 t=(u64)l[i]*mul+c; l[i]=(u32)(t%1000000000u); c=t/1000000000u; }
    while(c){ l[(*n)++]=(u32)(c%1000000000u); c/=1000000000u; }
}
/* value = 0.DIG * 10^dp ; returns the number of digits (trailing zeros stripped); v finite, > 0 */
static int exact_me(u64 m,int e2,char *dig,int *dp);
static void split(double v,u64 *m,int *e2){ u64 b=bits(v); int ex=(int)((b>>52)&0x7FF); u64 f=b&0xFFFFFFFFFFFFFULL; if(ex){ *m=f|(1ULL<<52); *e2=ex-1075; } else { *m=f; *e2=-1074; } }
static int exact_digits(double v,char *dig,int *dp){ u64 m; int e2; split(v,&m,&e2); return exact_me(m,e2,dig,dp); }
static int exact_me(u64 m,int e2,char *dig,int *dp){
    u32 l[NLIMB]; int n=0; while(m){ l[n++]=(u32)(m%1000000000u); m/=1000000000u; }
    int pt=0;
    if(e2>0){ int k=e2; while(k>0){ int s=k>29?29:k; bigmul(l,&n,1u<<s); k-=s; } }
    else if(e2<0){ int k=-e2; pt=k; while(k>0){ int s=k>12?12:k; u32 p=1; for(int i=0;i<s;i++)p*=5; bigmul(l,&n,p); k-=s; } }
    int len=0; char tmp[NLIMB*9+2];
    { u32 top=l[n-1]; char t[10]; int tl=0; do{ t[tl++]=(char)('0'+top%10); top/=10; }while(top); while(tl)tmp[len++]=t[--tl]; }
    for(int i=n-2;i>=0;i--){ u32 x=l[i]; for(int j=8;j>=0;j--){ tmp[len+j]=(char)('0'+x%10); x/=10; } len+=9; }
    *dp=len-pt; while(len>1&&tmp[len-1]=='0')len--;
    for(int i=0;i<len;i++)dig[i]=tmp[i]; dig[len]=0; return len;
}
/* round DIG (len digits) to n significant digits (half up); returns new length, adjusts *dp */
static int round_to(char *dig,int len,int n,int *dp){
    if(n>=len)return len;
    if(n<0){ dig[0]='0'; dig[1]=0; return 1; }
    int up=dig[n]>='5'; len=n;
    if(up){ int i=n-1; while(i>=0&&dig[i]=='9'){ dig[i]='0'; i--; }
        if(i<0){ for(int j=n;j>0;j--)dig[j]=dig[j-1]; dig[0]='1'; (*dp)++; len=n+1; } else { dig[i]++; } }
    while(len>1&&dig[len-1]=='0')len--;
    if(len==0){ dig[0]='0'; len=1; }
    dig[len]=0; return len;
}
static double p10(int k){ double r=1.0; while(k-->0)r*=10.0; return r; }
static int cmp_dec(const char *a,int la,int da,const char *b,int lb,int db){   /* 0.A*10^da  vs  0.B*10^db (no leading zeros) */
    if(da!=db)return da<db?-1:1;
    int n=la>lb?la:lb; for(int i=0;i<n;i++){ char x=i<la?a[i]:'0',y=i<lb?b[i]:'0'; if(x!=y)return x<y?-1:1; } return 0;
}
/* correctly rounded value of D * 10^x, D = n decimal digits (no leading zeros) */
static double from_digits(const char *dig,int n,int x){
    u64 u=0; for(int i=0;i<n&&i<19;i++)u=u*10+(u64)(dig[i]-'0');
    double r=(double)u; int ax=x;
    if(n<=15&&x>=-22&&x<=22){ return x>=0?r*p10(x):r/p10(-x); }
    if(n>19){ ax=x+(n-19); }
    if(ax>0){ while(ax>22){ r*=1e22; ax-=22; } r*=p10(ax); } else if(ax<0){ ax=-ax; while(ax>22){ r/=1e22; ax-=22; } r/=p10(ax); }
    if(d_isinf(r)||r==0.0)return r;
    /* exact correction: move to the neighbour whose rounding interval contains the decimal value */
    char mb[NLIMB*9+2]; int dpi=n+x;
    for(int it=0;it<6;it++){
        u64 m; int e2,dm; split(r,&m,&e2);
        int lm=exact_me(2*m+1,e2-1,mb,&dm);                       /* upper midpoint */
        int c=cmp_dec(dig,n,dpi,mb,lm,dm);
        if(c>0||(c==0&&(m&1))){ r=frombits(bits(r)+1); continue; }
        if(m==(1ULL<<52)&&((bits(r)>>52)&0x7FF)>1)lm=exact_me(4*m-1,e2-2,mb,&dm); else lm=exact_me(2*m-1,e2-1,mb,&dm);   /* lower midpoint */
        c=cmp_dec(dig,n,dpi,mb,lm,dm);
        if(c<0||(c==0&&(m&1))){ r=frombits(bits(r)-1); continue; }
        break;
    }
    return r;
}
/* Number::toString(10): shortest digits that round-trip */
int d_tostr(double v,char *out){
    char *o=out;
    if(d_isnan(v)){ for(const char *s="NaN";(*o=*s);s++)o++; return (int)(o-out); }
    if(d_neg(v)&&!(bits(v)<<1==0)){ *o++='-'; v=-v; }
    if(d_isinf(v)){ for(const char *s="Infinity";(*o=*s);s++)o++; return (int)(o-out); }
    if(bits(v)<<1==0){ *o++='0'; *o=0; return (int)(o-out); }
    char dig[NLIMB*9+2]; int dp,len=exact_digits(v,dig,&dp);
    int k;
    int n;
    for(n=1;n<=17;n++){
        int d2=dp;
        char full[NLIMB*9+2]; for(int i=0;i<=len;i++)full[i]=dig[i];
        int l2=round_to(full,len,n,&d2);
        if(n==17||from_digits(full,l2,d2-l2)==v){ for(int i=0;i<=l2;i++)dig[i]=full[i]; len=l2; dp=d2; break; }
    }
    k=len; n=dp;
    if(k<=n&&n<=21){ for(int i=0;i<k;i++)*o++=dig[i]; for(int i=0;i<n-k;i++)*o++='0'; }
    else if(0<n&&n<=21){ for(int i=0;i<n;i++)*o++=dig[i]; *o++='.'; for(int i=n;i<k;i++)*o++=dig[i]; }
    else if(-6<n&&n<=0){ *o++='0'; *o++='.'; for(int i=0;i<-n;i++)*o++='0'; for(int i=0;i<k;i++)*o++=dig[i]; }
    else { int e=n-1; *o++=dig[0]; if(k>1){ *o++='.'; for(int i=1;i<k;i++)*o++=dig[i]; } *o++='e'; *o++=e<0?'-':'+'; if(e<0)e=-e; char t[8];int tl=0; do{t[tl++]=(char)('0'+e%10);e/=10;}while(e); while(tl)*o++=t[--tl]; }
    *o=0; return (int)(o-out);
}
/* Number.prototype.toFixed */
int d_tofixed(double v,int prec,char *out){
    char *o=out; if(prec<0)prec=0; if(prec>100)prec=100;
    if(d_isnan(v)||d_isinf(v)||v>=1e21||v<=-1e21)return d_tostr(v,out);
    int neg=d_neg(v); if(neg)v=-v;
    char dig[NLIMB*9+2]; int dp,len;
    if(bits(v)<<1==0){ dig[0]='0'; dig[1]=0; len=1; dp=1; } else len=exact_digits(v,dig,&dp);
    int n=dp+prec;                                    /* significant digits that survive */
    if(n<0){ dig[0]='0'; dig[1]=0; len=1; dp=1; }
    else if(n==0){ if(dig[0]>='5'){ dig[0]='1'; dig[1]=0; len=1; dp=dp+1; } else { dig[0]='0'; dig[1]=0; len=1; dp=1; } }
    else len=round_to(dig,len,n,&dp);
    if(neg)*o++='-';
    if(dig[0]=='0'&&len==1)dp=1;
    if(dp<=0)*o++='0'; else for(int i=0;i<dp;i++)*o++=i<len?dig[i]:'0';
    if(prec>0){ *o++='.'; for(int i=0;i<prec;i++){ int idx=dp+i; *o++=(idx>=0&&idx<len)?dig[idx]:'0'; } }
    *o=0; return (int)(o-out);
}
/* strtod: [+-] digits [. digits] [e[+-]digits] | Infinity ; *end==s when nothing parsed */
double d_strtod(const char *s,const char **end){
    const char *p=s; int neg=0; if(*p=='-'){neg=1;p++;} else if(*p=='+')p++;
    if(p[0]=='I'&&p[1]=='n'&&p[2]=='f'&&p[3]=='i'&&p[4]=='n'&&p[5]=='i'&&p[6]=='t'&&p[7]=='y'){ *end=p+8; return neg?-d_inf():d_inf(); }
    char dg[72]; int nd=0,any=0,dexp=0,sticky=0;
    for(;*p>='0'&&*p<='9';p++){ any=1; if(nd==0&&*p=='0')continue; if(nd<64)dg[nd++]=*p; else { dexp++; if(*p!='0')sticky=1; } }
    if(*p=='.'){ const char *q=p+1; if(any||(*q>='0'&&*q<='9')){ p=q; for(;*p>='0'&&*p<='9';p++){ any=1; if(nd==0&&*p=='0'){ dexp--; continue; } if(nd<64){ dg[nd++]=*p; dexp--; } else if(*p!='0')sticky=1; } } }
    if(!any){ *end=s; return d_nan(); }
    if(*p=='e'||*p=='E'){ const char *q=p+1; int en=0; if(*q=='-'){en=1;q++;} else if(*q=='+')q++; if(*q>='0'&&*q<='9'){ int ev=0; for(;*q>='0'&&*q<='9';q++){ if(ev<10000)ev=ev*10+(*q-'0'); } dexp+=en?-ev:ev; p=q; } }
    *end=p;
    if(nd==0)return neg?-0.0:0.0;
    if(sticky&&nd<70)dg[nd++]='1';
    while(nd>1&&dg[nd-1]=='0'){ nd--; dexp++; }
    if(nd+dexp>310)return neg?-d_inf():d_inf();
    if(nd+dexp<-326)return neg?-0.0:0.0;
    double r=from_digits(dg,nd,dexp);
    return neg?-r:r;
}
