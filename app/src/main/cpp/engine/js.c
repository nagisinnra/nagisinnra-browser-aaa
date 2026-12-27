/* js.c - JavaScript interpreter for the Nagisinnra browser.
   This file: arena, values, lexer, parser.  js_run.h: evaluator.  js_re.h: RegExp.
   js_lib.h: built-in library, Promise / async / generators.  js_dom.h: DOM and HTML integration.
   Numbers: int32 fast path + IEEE-754 doubles in software (softfp.c / jsmath.c; no FPU needed), byte strings, tree-walking evaluator, bump arena (freed after each page).
   Supported: var/let/const, functions/closures/arrows, if/for/for-in/for-of/while/do/switch/try/throw, objects, arrays,
   template literals, spread, strings/arrays/Math/JSON/Date basics, document.write, getElementById().innerHTML, setTimeout. */
#include "js.h"
#ifdef JS_HOST
#include <stdio.h>
#include <strings.h>
#define ksnprintf snprintf
#define stricmp strcasecmp
#define scpy(d,s,n) snprintf(d,n,"%s",s)
static void dbg(const char *s){fputs(s,stderr);}
static u32 ms_now(void){return 12345;}
static void rtc_read(int *y,int *mo,int *d,int *h,int *mi,int *s){*y=2026;*mo=11;*d=23;*h=12;*mi=0;*s=0;}
static void *pg_alloc(u32 n){return calloc(n,4096);}
static void pg_free(void *p,u32 n){(void)n;free(p);}
#else
static void *pg_alloc(u32 n){return mem_alloc_pages(n);}
static void pg_free(void *p,u32 n){mem_free_pages(p,n);}
#endif

#define ARENA_PAGES 256
#define PAGE_HEAP 32768          /* 128 MB for a live page if the machine has it (halves until it fits) */
#define TRASH (1024u*1024u)   /* slack that absorbs writes made while unwinding from out-of-memory */
#define MAXSTEPS 200000000u
#define MAXDEPTH 500
#define MAXSTACK (256*1024)         /* C stack the interpreter may use on the main stack */

/* ---------- arena ---------- */
static char *ar; static u32 ar_off,ar_cap;
static int jx;                       /* 0 ok, 1 exception, 2 fatal */
static u32 steps; static int depth;
static void *amalloc(u32 n);
static int oom;                       /* heap exhausted: nothing more may be parsed or run */
static int bigok(u32 n){ if(n<TRASH/2)return 1; if(n<ar_cap&&ar_off+n+8<=ar_cap)return 1; oom=1; if(!jx)jx=2; return 0; }
static void *amalloc(u32 n){
    n=(n+7u)&~7u;
    if(ar_off+n>ar_cap){ oom=1; if(!jx)jx=2; memset(ar+ar_cap,0,TRASH<n?TRASH:n); return ar+ar_cap; }
    void *p=ar+ar_off; ar_off+=n; memset(p,0,n); return p;
}
static const char *sdup(const char *s,int n){ if(n<0||!bigok((u32)n+1))return ""; char *p=amalloc((u32)n+1); memcpy(p,s,(u32)n); p[n]=0; return p; }
static const char *sdups(const char *s){ return sdup(s,(int)strlen(s)); }
static const char *scat(const char *a,const char *b){ int la=(int)strlen(a),lb=(int)strlen(b); if(!bigok((u32)(la+lb)+1))return ""; char *p=amalloc((u32)(la+lb)+1); memcpy(p,a,(u32)la); memcpy(p+la,b,(u32)lb); p[la+lb]=0; return p; }

/* ---------- values ---------- */
enum{T_UND,T_NUL,T_BOOL,T_NUM,T_STR,T_OBJ,T_DBL};   /* T_DBL: a non-int32 number; integral int32 values are always T_NUM */
typedef struct Obj Obj; typedef struct Node Node; typedef struct Env Env;
typedef struct { int t; union { s32 n; const char *s; Obj *o; double d; } u; } V;
typedef struct Prop { const char *k; V v; struct Prop *next,*hn; Obj *get,*set; u8 acc,hide; } Prop;
enum{K_OBJ,K_ARR,K_FUN,K_NAT,K_ELEM,K_WIN,K_DOC,K_DATE,K_MAP,K_SET,K_RE,K_PROMISE,K_GEN,K_STYLE,K_CLASSLIST,K_DATASET,K_PROXY};
#define HBUCKETS 64
struct Obj { int kind,len,cap,nat,np; u8 frozen; Prop *props,*tail,**hash; V *a; Node *fn; Env *env;
    Obj *inh;       /* prototype chain */
    Obj *proto;     /* functions / classes: the .prototype object */
    Obj *home;      /* methods: the object they were defined on (for super) */
    Obj *parent;    /* class: the class it extends */
    Node *cls;      /* class: its AST node */
    void *data; };  /* per-kind payload */
typedef struct Var { const char *k; V v; u8 cst; struct Var *next; } Var;
struct Env { Var *vars; struct Env *up; u8 isfn; V *argv; int argc; Obj *with; };
static const V UNDEF={T_UND,{0}};
double d_nan(void),d_inf(void),m_floor(double),m_ceil(double),m_trunc(double),m_round(double),m_sqrt(double),m_fmod(double,double),m_exp(double),m_log(double),
       m_sin(double),m_cos(double),m_tan(double),m_atan(double),m_atan2(double,double),m_asin(double),m_acos(double),m_pow(double,double),m_log2(double),m_log10(double),
       m_cbrt(double),m_sinh(double),m_cosh(double),m_tanh(double),d_strtod(const char *,const char **);
int d_isnan(double),d_isinf(double),d_neg(double),d_tostr(double,char *),d_tofixed(double,int,char *); s32 d_toint32(double);
static V vnum(s32 n){V v;v.t=T_NUM;v.u.n=n;return v;}
static V vdbl(double d){ V v; if(!d_isnan(d)&&d>=-2147483648.0&&d<=2147483647.0){ s32 i=(s32)d; if((double)i==d)return vnum(i); } v.t=T_DBL; v.u.d=d; return v; }
static s32 satd(double d){ if(d_isnan(d))return 0; if(d>=2147483647.0)return 0x7fffffff; if(d<=-2147483648.0)return (s32)0x80000000; return (s32)d; }
static V vbool(int b){V v;v.t=T_BOOL;v.u.n=b?1:0;return v;}
static V vstr(const char *s){V v;v.t=T_STR;v.u.s=s;return v;}
static V vobj(Obj *o){V v;v.t=T_OBJ;v.u.o=o;return v;}
static V vnull(void){V v;v.t=T_NUL;v.u.n=0;return v;}
static Obj *newobj(int kind){Obj *o=amalloc(sizeof(Obj));o->kind=kind;return o;}
static V exv;
static V thr(const char *msg);
#define CK do{if(jx)return UNDEF;}while(0)

static u32 shash(const char *s){ u32 h=2166136261u; while(*s)h=(h^(u8)*s++)*16777619u; return h; }
static Prop *pfindp(Obj *o,const char *k){
    if(o->hash){ for(Prop *p=o->hash[shash(k)%HBUCKETS];p;p=p->hn)if(!strcmp(p->k,k))return p; return NULL; }
    for(Prop *p=o->props;p;p=p->next)if(!strcmp(p->k,k))return p; return NULL;
}
/* own property, then the prototype chain */
static Prop *lookup(Obj *o,const char *k){ for(int g=0;o&&g<64;o=o->inh,g++){ Prop *p=pfindp(o,k); if(p)return p; } return NULL; }
static void hadd(Obj *o,Prop *p){ u32 h=shash(p->k)%HBUCKETS; p->hn=o->hash[h]; o->hash[h]=p; }
static Prop *paddp(Obj *o,const char *k){
    Prop *p=amalloc(sizeof(Prop)); p->k=sdups(k);
    if(o->tail)o->tail->next=p; else o->props=p; o->tail=p;
    if(o->hash)hadd(o,p); else if(++o->np>12){ o->hash=amalloc(HBUCKETS*sizeof(Prop*)); for(Prop *q=o->props;q;q=q->next)hadd(o,q); }
    return p;
}
static void pset(Obj *o,const char *k,V v){ Prop *p=pfindp(o,k); if(!p)p=paddp(o,k); p->v=v; p->acc=0; }
static void pdel(Obj *o,const char *k){
    Prop *pr=NULL,*q=o->props; while(q&&strcmp(q->k,k)){pr=q;q=q->next;} if(!q)return;
    if(pr)pr->next=q->next; else o->props=q->next; if(o->tail==q)o->tail=pr;
    if(o->hash){ Prop **pp=&o->hash[shash(k)%HBUCKETS]; while(*pp&&*pp!=q)pp=&(*pp)->hn; if(*pp)*pp=q->hn; }
}
static void apush(Obj *o,V v){
    if(o->len>=o->cap){ int nc=o->cap?o->cap*2:8; if(!bigok((u32)nc*sizeof(V)))return; V *na=amalloc((u32)nc*sizeof(V)); if(o->len)memcpy(na,o->a,(u32)o->len*sizeof(V)); o->a=na;o->cap=nc; }
    o->a[o->len++]=v;
}
static Obj *protos[16];               /* prototype objects of the built-in constructors */
enum{P_OBJECT,P_ARRAY,P_FUNCTION,P_STRING,P_NUMBER,P_ERROR,P_TYPEERR,P_RANGEERR,P_SYNTAXERR,P_REFERR,P_DATE,P_MAP,P_SET,P_PROMISE,P_REGEXP,P_NODE};
static Obj *newarr(void){return newobj(K_ARR);}

static const char *itos(s32 v){
    char t[16]; int i=15; t[i]=0; u32 u=v<0?(u32)(-(v+1))+1u:(u32)v;
    do{t[--i]=(char)('0'+u%10);u/=10;}while(u);
    if(v<0)t[--i]='-';
    return sdups(t+i);
}
static int is_fn(V v){return v.t==T_OBJ&&(v.u.o->kind==K_FUN||v.u.o->kind==K_NAT);}

/* ---- UTF-8: string indexes count characters.  Pages that are not UTF-8 fall back to bytes. ---- */
static int bytemode;
static int ustart(const char *s){ return bytemode||((u8)*s&0xC0)!=0x80; }
static int ulen(const char *s){ int n=0; for(;*s;s++)n+=ustart(s); return n; }
static int uoff(const char *s,int i){ int o=0; if(i<=0)return 0; while(s[o]&&i>0){ o++; while(s[o]&&!ustart(s+o))o++; i--; } return o; }
static const char *usub(const char *s,int from,int to){ if(to<=from)return ""; int a=uoff(s,from); int b=a+uoff(s+a,to-from); return sdup(s+a,b-a); }
static u32 udec(const char *s,int *k){
    const u8 *p=(const u8*)s; u32 c=p[0]; int n=1;
    if(!bytemode&&c>=0xC0){ int need=c>=0xF0?3:c>=0xE0?2:1; u32 r=c&(0x3Fu>>need); int i=1; while(i<=need&&(p[i]&0xC0)==0x80){r=(r<<6)|(p[i]&63);i++;} if(i>need){c=r;n=i;} }
    *k=n; return c;
}
static int uenc(char *o,u32 cp){
    if(cp&&cp<0x80){o[0]=(char)cp;return 1;}
    if(cp<0x800){o[0]=(char)(0xC0|(cp>>6));o[1]=(char)(0x80|(cp&63));return 2;}
    if(cp<0x10000){o[0]=(char)(0xE0|(cp>>12));o[1]=(char)(0x80|((cp>>6)&63));o[2]=(char)(0x80|(cp&63));return 3;}
    o[0]=(char)(0xF0|((cp>>18)&7));o[1]=(char)(0x80|((cp>>12)&63));o[2]=(char)(0x80|((cp>>6)&63));o[3]=(char)(0x80|(cp&63));return 4;
}
/* growable string */
typedef struct { char *p; int n,cap; } SB;
static void sbn(SB *b,const char *s,int l){
    if(b->n+l+1>b->cap){ int nc=b->cap?b->cap*2:64; while(nc<b->n+l+1)nc*=2; if(!bigok((u32)nc))return; char *np=amalloc((u32)nc); if(b->n)memcpy(np,b->p,(u32)b->n); b->p=np; b->cap=nc; }
    memcpy(b->p+b->n,s,(u32)l); b->n+=l; b->p[b->n]=0;
}
static void sbs(SB *b,const char *s){ sbn(b,s,(int)strlen(s)); }
static void sbc(SB *b,char c){ sbn(b,&c,1); }
static const char *sbstr(SB *b){ return b->p?b->p:""; }

/* ---------- AST ---------- */
enum{N_NUM=1,N_STR,N_IDENT,N_TPL,N_ARR,N_OBJ,N_PROP,N_FUNC,N_UN,N_BIN,N_LOGIC,N_ASSIGN,N_COND,N_CALL,N_NEW,N_MEMBER,N_INDEX,N_UPD,N_THIS,N_LIT,N_SPREAD,N_SEQ,N_CLASS,N_SUPER,N_RE,N_AWAIT,N_YIELD,N_OBJREST,N_TOARR,N_DASSIGN,N_TAGGED,N_IMPORT,N_DYNIMPORT,N_META,S_EXPORT,
     S_VAR,S_DECL,S_EXPR,S_IF,S_FOR,S_FORIN,S_WHILE,S_DO,S_RET,S_BRK,S_CONT,S_BLOCK,S_FUNC,S_THROW,S_TRY,S_SWITCH,S_CASE,S_EMPTY,S_LABEL,S_WITH};
#define F_ASYNC 1
#define F_GEN 2
#define F_METHOD 4
enum{O_ADD=1,O_SUB,O_MUL,O_DIV,O_MOD,O_POW,O_BAND,O_BOR,O_XOR,O_SHL,O_SHR,O_USHR,O_EQ,O_NE,O_SEQ,O_SNE,O_LT,O_GT,O_LE,O_GE,O_AND,O_OR,O_NC,O_IN,O_INSTOF,
     U_NOT,U_NEG,U_POS,U_BNOT,U_TYPEOF,U_VOID,U_DELETE};
struct Node { int t,op,fl; s32 n; double dv; const char *s,*lbl; Node *a,*b,*c,*d,*hoist,*next; };
static Node *nn(int t){Node *n=amalloc(sizeof(Node));n->t=t;return n;}

/* ---------- lexer ---------- */
enum{TK_EOF,TK_NUM,TK_STR,TK_ID,TK_TPL,TK_P,TK_RE};
typedef struct { int t,nl,isd; s32 n; double d; const char *s,*fl; char p[5]; } Tok;
static const char *sp; static Tok tk; static int pfail; static const char *perrmsg;
static char perrbuf[96];
static void perr(const char *m){ if(!pfail){ pfail=1; char near[40]; int i=0; const char *q=sp; while(*q&&i<39){ near[i++]=*q=='\n'?' ':*q; q++; } near[i]=0; ksnprintf(perrbuf,sizeof perrbuf,"%s near '%s'",m,near); perrmsg=perrbuf; } }
static int idstart(int c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||c=='_'||c=='$'||(c&0x80);}
static int idchar(int c){return idstart(c)||(c>='0'&&c<='9');}
static const char *puncts[]={">>>=","===","!==","**=","<<=",">>=",">>>","&&=","||=","\?\?=","...","=>","==","!=","<=",">=","&&","||","??","?.","++","--","+=","-=","*=","/=","%=","&=","|=","^=","<<",">>","**",0};
static int hexv(int c){return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;}
/* decode an escape at s (after backslash); appends to buf, returns chars consumed */
static int esc(const char *s,char *buf,int *bl){
    char c=*s; int k=1;
    switch(c){
    case 'n':buf[(*bl)++]='\n';break; case 't':buf[(*bl)++]='\t';break; case 'r':buf[(*bl)++]='\r';break;
    case 'b':buf[(*bl)++]='\b';break; case 'f':buf[(*bl)++]='\f';break; case 'v':buf[(*bl)++]='\v';break; case '0':buf[(*bl)++]=(char)0xC0;buf[(*bl)++]=(char)0x80;break;
    case 'x':{int h1=hexv(s[1]),h2=h1>=0?hexv(s[2]):-1; if(h2>=0){ if(h1||h2)buf[(*bl)++]=(char)(h1*16+h2); else { buf[(*bl)++]=(char)0xC0; buf[(*bl)++]=(char)0x80; } k=3;}else buf[(*bl)++]='x';break;}
    case 'u':{ u32 cp=0; int n=0; if(s[1]=='{'){k=2;while(hexv(s[k])>=0){cp=cp*16+(u32)hexv(s[k]);k++;}if(s[k]=='}')k++;n=1;}
               else{ int ok=1; for(int i=1;i<=4;i++)if(hexv(s[i])<0)ok=0; if(ok){for(int i=1;i<=4;i++)cp=cp*16+(u32)hexv(s[i]);k=5;n=1;} }
               if(!n){buf[(*bl)++]='u';break;}
               if(!cp){ buf[(*bl)++]=(char)0xC0; buf[(*bl)++]=(char)0x80; }
               else if(cp<0x80)buf[(*bl)++]=(char)cp;
               else if(cp<0x800){buf[(*bl)++]=(char)(0xC0|(cp>>6));buf[(*bl)++]=(char)(0x80|(cp&63));}
               else if(cp<0x10000){buf[(*bl)++]=(char)(0xE0|(cp>>12));buf[(*bl)++]=(char)(0x80|((cp>>6)&63));buf[(*bl)++]=(char)(0x80|(cp&63));}
               else{buf[(*bl)++]=(char)(0xF0|(cp>>18));buf[(*bl)++]=(char)(0x80|((cp>>12)&63));buf[(*bl)++]=(char)(0x80|((cp>>6)&63));buf[(*bl)++]=(char)(0x80|(cp&63));}
               break;}
    case '\r':if(s[1]=='\n')k=2;break; case '\n':break;
    default:buf[(*bl)++]=c;
    }
    return k;
}
static int regex_ok(void){   /* may a '/' here start a regular expression? (tk is still the previous token) */
    switch(tk.t){
    case TK_NUM:case TK_STR:case TK_TPL:case TK_RE:return 0;
    case TK_ID:{ static const char *kw[]={"return","typeof","case","do","else","in","of","new","delete","void","throw","instanceof","yield","await",0}; for(int i=0;kw[i];i++)if(!strcmp(tk.s,kw[i]))return 1; return 0; }
    case TK_P:return strcmp(tk.p,")")&&strcmp(tk.p,"]");
    default:return 1; }
}
static const char *skip_subst(const char *p,int depth);
static const char *skip_tpl(const char *p,int depth){   /* after '`'; returns the closing '`' or the end */
    while(*p&&*p!='`'){
        if(*p=='\\'&&p[1]){p+=2;continue;}
        if(p[0]=='$'&&p[1]=='{'&&depth<24){ p=skip_subst(p+2,depth+1); if(*p)p++; continue; }
        p++;
    }
    return p;
}
static const char *skip_subst(const char *p,int depth){   /* after '${'; returns the matching '}' or the end */
    int d=1; char last='{';
    while(*p){
        char c=*p;
        if(c=='"'||c=='\''){ p++; while(*p&&*p!=c){ if(*p=='\\'&&p[1])p++; p++; } if(*p)p++; last='a'; continue; }
        if(c=='`'){ p=skip_tpl(p+1,depth); if(*p)p++; last='a'; continue; }
        if(c=='/'&&p[1]=='*'){ p+=2; while(*p&&!(p[0]=='*'&&p[1]=='/'))p++; if(*p)p+=2; continue; }
        if(c=='/'&&p[1]=='/'){ while(*p&&*p!='\n')p++; continue; }
        if(c=='/'&&strchr("({[=,;:!&|?+-*%<>~^}",last)){ int cls=0; p++; while(*p&&*p!='\n'&&(cls||*p!='/')){ if(*p=='\\'&&p[1])p++; else if(*p=='[')cls=1; else if(*p==']')cls=0; p++; } if(*p)p++; last='a'; continue; }
        if(c=='{')d++; else if(c=='}'&&!--d)return p;
        if(c!=' '&&c!='\n'&&c!='\t'&&c!='\r')last=c;
        p++;
    }
    return p;
}
static void next(void){ if(oom){ tk.t=TK_EOF; pfail=1; return; }
    int re_ok=regex_ok();
    tk.nl=0; tk.s=""; tk.p[0]=0; tk.n=0; tk.isd=0; tk.d=0;
    if(pfail){tk.t=TK_EOF;return;}
    for(;;){
        while(*sp==' '||*sp=='\t'||*sp=='\r'||*sp=='\n'||*sp=='\f'||*sp=='\v'){ if(*sp=='\n')tk.nl=1; sp++; }
        if((u8)sp[0]==0xC2&&(u8)sp[1]==0xA0){sp+=2;continue;}
        if(sp[0]=='/'&&sp[1]=='/'){ while(*sp&&*sp!='\n')sp++; continue; }
        if(sp[0]=='/'&&sp[1]=='*'){ sp+=2; while(*sp&&!(sp[0]=='*'&&sp[1]=='/')){ if(*sp=='\n')tk.nl=1; sp++; } if(*sp)sp+=2; continue; }
        if(sp[0]=='<'&&sp[1]=='!'&&sp[2]=='-'&&sp[3]=='-'){ while(*sp&&*sp!='\n')sp++; continue; }
        break;
    }
    char c=*sp;
    if(!c){tk.t=TK_EOF;return;}
    if((c>='0'&&c<='9')||(c=='.'&&sp[1]>='0'&&sp[1]<='9')){
        u32 v=0; double dv=0; int isint=1;
        if(c=='0'&&(sp[1]=='x'||sp[1]=='X')){ sp+=2; while(hexv(*sp)>=0){dv=dv*16+(double)hexv(*sp); v=v*16+(u32)hexv(*sp);sp++;} }
        else if(c=='0'&&(sp[1]=='b'||sp[1]=='B')){ sp+=2; while(*sp=='0'||*sp=='1'){dv=dv*2+(double)(*sp-'0');v=v*2+(u32)(*sp-'0');sp++;} }
        else{ const char *e; dv=d_strtod(sp,&e); if(e==sp)e=sp+1; sp=e; }
        (void)isint; (void)v;
        if(*sp=='_'||((*sp=='o'||*sp=='O')&&sp[-1]=='0')){   /* 1_000_000, 0o17 */
            if(*sp=='_'){ const char *q=sp; while(q[-1]>='0'&&q[-1]<='9')q--; char b[64]; int l=0; while((*q>='0'&&*q<='9')||*q=='_'||*q=='.'){ if(*q!='_'&&l<63)b[l++]=*q; q++; } b[l]=0; const char *e; dv=d_strtod(b,&e); sp=q; }
            else { sp++; dv=0; while(*sp>='0'&&*sp<='7')dv=dv*8+(double)(*sp++-'0'); }
        }
        if(*sp=='n')sp++;                                     /* BigInt: treated as a number */
        if(dv<=2147483647.0&&dv==(double)(s32)dv){ tk.t=TK_NUM; tk.n=(s32)dv; tk.d=dv; tk.isd=0; } else { tk.t=TK_NUM; tk.n=satd(dv); tk.d=dv; tk.isd=1; }
        return;
    }
    if(c=='"'||c=='\''){
        char q=c; sp++; const char *st=sp; int cap=0;
        while(*sp&&*sp!=q){ if(*sp=='\\'&&sp[1])sp++; sp++; cap++; if(*sp=='\n'&&0)break; }
        int len=(int)(sp-st); char *buf=amalloc((u32)len*4+4); int bl=0; const char *p=st;
        while(p<st+len){ if(*p=='\\'){ p++; p+=esc(p,buf,&bl); } else buf[bl++]=*p++; }
        buf[bl]=0; if(*sp==q)sp++; else perr("unterminated string");
        (void)cap; tk.t=TK_STR; tk.s=buf; return;
    }
    if(c=='`'){
        const char *st=sp+1; sp=skip_tpl(st,0);
        tk.t=TK_TPL; tk.s=sdup(st,(int)(sp-st)); if(*sp=='`')sp++; else perr("unterminated template"); return;
    }
    if(idstart((u8)c)||(c=='#'&&idstart((u8)sp[1]))){ const char *st=sp; if(c=='#')sp++; while(idchar((u8)*sp))sp++; tk.t=TK_ID; tk.s=sdup(st,(int)(sp-st)); if(*st=='#')tk.s=scat("\x01",tk.s); return; }
    if(c=='/'&&re_ok){
        const char *p=sp+1; int cls=0;
        while(*p&&*p!='\n'&&(cls||*p!='/')){ if(*p=='\\'&&p[1])p++; else if(*p=='[')cls=1; else if(*p==']')cls=0; p++; }
        if(*p=='/'){ tk.t=TK_RE; tk.s=sdup(sp+1,(int)(p-sp-1)); p++; const char *f=p; while(idchar((u8)*p))p++; tk.fl=sdup(f,(int)(p-f)); sp=p; return; }
    }
    tk.t=TK_P;
    for(int i=0;puncts[i];i++){ int l=(int)strlen(puncts[i]); if(!strncmp(sp,puncts[i],(u32)l)&&!(l==2&&puncts[i][0]=='?'&&puncts[i][1]=='.'&&sp[2]>='0'&&sp[2]<='9')){ memcpy(tk.p,puncts[i],(u32)l); tk.p[l]=0; sp+=l; return; } }
    tk.p[0]=c; tk.p[1]=0; sp++;
}
static int isP(const char *s){return tk.t==TK_P&&!strcmp(tk.p,s);}
static int isK(const char *s){return tk.t==TK_ID&&!strcmp(tk.s,s);}
static int eatP(const char *s){if(isP(s)){next();return 1;}return 0;}
static void expP(const char *s){ if(!eatP(s))perr("syntax error: unexpected token"); }

/* ---------- parser ---------- */
static Node *pexpr(void); static Node *passign(void); static Node *pstmt(void); static Node *pblock(void);
static const struct{const char *s;int op,prec;} bt[]={
{"??",O_NC,1},{"||",O_OR,2},{"&&",O_AND,3},{"|",O_BOR,4},{"^",O_XOR,5},{"&",O_BAND,6},{"===",O_SEQ,7},{"!==",O_SNE,7},{"==",O_EQ,7},{"!=",O_NE,7},
{"<=",O_LE,8},{">=",O_GE,8},{"<",O_LT,8},{">",O_GT,8},{">>>",O_USHR,9},{"<<",O_SHL,9},{">>",O_SHR,9},{"+",O_ADD,10},{"-",O_SUB,10},
{"*",O_MUL,11},{"/",O_DIV,11},{"%",O_MOD,11},{"**",O_POW,12},{0,0,0}};
static const struct{const char *s;int op;} at[]={{"=",0},{"+=",O_ADD},{"-=",O_SUB},{"*=",O_MUL},{"/=",O_DIV},{"%=",O_MOD},{"&=",O_BAND},{"|=",O_BOR},{"^=",O_XOR},
{"<<=",O_SHL},{">>=",O_SHR},{">>>=",O_USHR},{"**=",O_POW},{"||=",O_OR},{"&&=",O_AND},{"\?\?=",O_NC},{0,0}};
typedef struct { const char *sp; Tok tk; } LS;
static LS lsave(void){LS l;l.sp=sp;l.tk=tk;return l;}
static void lrest(LS l){sp=l.sp;tk=l.tk;}
static void semi(void){ if(isP(";"))next(); }
static Node *plist_tail(Node **head,Node **tail,Node *n){ if(!*head)*head=n; else (*tail)->next=n; *tail=n; return n; }
static int pdepth,in_gen,nfuncs; static Node *hoisted;
#define F_CLOSURES 8
#define PMAXDEPTH 220
static Node *mkdecl(const char *nm,Node *init,int kind){Node *d=nn(S_DECL);d->n=kind;d->s=nm;d->a=init;return d;}
static Node *mkid(const char *nm){Node *i=nn(N_IDENT);i->s=nm;return i;}
static Node *mknum(int v){Node *n=nn(N_NUM);n->n=v;return n;}
static int dtmp;
static const char *tmpname(void){ return scat("%d",itos(dtmp++)); }
static void ppat(Node *src,Node **h,Node **t,int kind);
static Node *pparams(void){   /* after '(' ; consumes ')' */
    Node *h=NULL,*t=NULL;
    while(!isP(")")&&tk.t!=TK_EOF&&!pfail){
        Node *p=nn(N_IDENT);
        if(eatP("...")){p->n=1;}
        if(isP("{")||isP("[")){
            p->s=tmpname(); Node *dh=NULL,*dt=NULL; int arr=isP("["); ppat(mkid(p->s),&dh,&dt,1);
            if(arr){ Node *c=nn(N_TOARR); c->a=mkid(p->s); Node *d=mkdecl(p->s,c,1); d->next=dh; dh=d; }
            p->b=dh;
        } else { if(tk.t!=TK_ID){perr("bad parameter");break;} p->s=tk.s; next(); }
        if(eatP("="))p->a=passign();
        plist_tail(&h,&t,p);
        if(!eatP(","))break;
    }
    expP(")"); return h;
}
/* parse a function body: { ... } or (arrows) a single expression */
static Node *pbody(Node *f,int arrow){
    Node *sh=hoisted; int sg=in_gen; int nf=++nfuncs; hoisted=NULL; in_gen=(f->fl&F_GEN)!=0;
    if(isP("{")){ f->b=pblock(); if(arrow)f->n=1; }
    else if(arrow){ f->b=passign(); f->n=2; }
    else perr("expected {");
    if(nfuncs!=nf)f->fl|=F_CLOSURES; f->hoist=hoisted; hoisted=sh; in_gen=sg; return f;
}
static Node *pfunc(int fl){   /* after 'function' */
    Node *f=nn(N_FUNC); f->fl=fl; if(eatP("*"))f->fl|=F_GEN;
    if(tk.t==TK_ID){f->s=tk.s;next();}
    expP("("); f->a=pparams(); return pbody(f,0);
}
static Node *pmethod(const char *name,int fl){ Node *f=nn(N_FUNC); f->s=name; f->fl=fl|F_METHOD; expP("("); f->a=pparams(); return pbody(f,0); }
static int arrow_ahead(void){   /* tk is '(' : does the matching ')' come before '=>' ? */
    LS s=lsave(); int d=0,ok=0;
    for(;;){
        if(tk.t==TK_EOF)break;
        if(isP("("))d++; else if(isP(")")){ d--; if(d==0){ next(); ok=isP("=>"); break; } }
        next();
    }
    lrest(s); return ok;
}
static Node *parse_sub(const char *s,int n){
    const char *sv=sp; Tok st=tk; sp=sdup(s,n); tk.t=TK_EOF; next(); Node *r=pexpr(); sp=sv; tk=st; return r;
}
static Node *ptemplate(const char *raw){
    Node *h=NULL,*t=NULL,*rh=NULL,*rt=NULL; const char *seg=raw; int len=(int)strlen(raw); char *buf=amalloc((u32)len*4+4); int bl=0; const char *p=raw;
    while(*p){
        if(*p=='\\'){ p++; p+=esc(p,buf,&bl); continue; }
        if(p[0]=='$'&&p[1]=='{'){
            Node *s=nn(N_STR); s->s=sdup(buf,bl); plist_tail(&h,&t,s); bl=0;
            Node *rs=nn(N_STR); rs->s=sdup(seg,(int)(p-seg)); plist_tail(&rh,&rt,rs);
            p+=2; const char *st=p; p=skip_subst(p,0);
            Node *e=parse_sub(st,(int)(p-st)); plist_tail(&h,&t,e); if(*p)p++;
            seg=p;
            continue;
        }
        buf[bl++]=*p++;
    }
    Node *s=nn(N_STR); s->s=sdup(buf,bl); plist_tail(&h,&t,s);
    Node *rs=nn(N_STR); rs->s=sdup(seg,(int)(p-seg)); plist_tail(&rh,&rt,rs);
    Node *r=nn(N_TPL); r->a=h; r->b=rh; return r;
}
static Node *pargs(void){   /* after '(' ; consumes ')' */
    Node *h=NULL,*t=NULL;
    while(!isP(")")&&tk.t!=TK_EOF&&!pfail){
        Node *a; if(eatP("...")){a=nn(N_SPREAD);a->a=passign();}else a=passign();
        plist_tail(&h,&t,a); if(!eatP(","))break;
    }
    expP(")"); return h;
}
static Node *pmember(Node *e,int allow_call);
static Node *pclass(void);
static const char *propname(void){   /* identifier, string or number used as a key; NULL if none */
    const char *r=NULL;
    if(tk.t==TK_ID||tk.t==TK_STR)r=tk.s; else if(tk.t==TK_NUM)r=tk.isd?"":itos(tk.n);
    if(r)next();
    return r;
}
static int key_follows(void){ return tk.t==TK_ID||tk.t==TK_STR||tk.t==TK_NUM||isP("[")||isP("*"); }
static Node *pobject(void){
    next(); Node *h=NULL,*t=NULL;
    while(!isP("}")&&tk.t!=TK_EOF&&!pfail){
        Node *pr=nn(N_PROP); int fl=0;
        if(eatP("...")){ pr->op=9; pr->a=passign(); plist_tail(&h,&t,pr); if(!eatP(","))break; continue; }
        if(isK("async")){ LS sv=lsave(); next(); if(key_follows()&&!tk.nl)fl=F_ASYNC; else lrest(sv); }
        else if(isK("get")||isK("set")){ LS sv=lsave(); int g=isK("get"); next(); if(key_follows())pr->op=g?1:2; else lrest(sv); }
        if(eatP("*"))fl|=F_GEN;
        if(eatP("[")){pr->b=passign();expP("]");}
        else{ pr->s=propname(); if(!pr->s){perr("bad object literal");break;} }
        if(pr->op||isP("("))pr->a=pmethod(pr->s,fl);
        else if(eatP(":"))pr->a=passign();
        else pr->a=mkid(pr->s);
        plist_tail(&h,&t,pr); if(!eatP(","))break;
    }
    expP("}"); Node *n=nn(N_OBJ); n->a=h; return n;
}
static Node *pprimary(void){
    Node *n;
    if(tk.t==TK_NUM){n=nn(N_NUM);n->n=tk.n;n->op=tk.isd;n->dv=tk.d;next();return n;}
    if(tk.t==TK_STR){n=nn(N_STR);n->s=tk.s;next();return n;}
    if(tk.t==TK_TPL){n=ptemplate(tk.s);next();return n;}
    if(tk.t==TK_RE){n=nn(N_RE);n->s=tk.s;n->lbl=tk.fl;next();return n;}
    if(tk.t==TK_ID){
        if(isK("function")){next();return pfunc(0);}
        if(isK("async")){
            LS sv=lsave(); next();
            if(!tk.nl){
                if(isK("function")){next();return pfunc(F_ASYNC);}
                if(isP("(")&&arrow_ahead()){ next(); Node *f=nn(N_FUNC); f->fl=F_ASYNC; f->a=pparams(); expP("=>"); return pbody(f,1); }
                if(tk.t==TK_ID){ Node *f=nn(N_FUNC); f->fl=F_ASYNC; f->a=mkid(tk.s); next(); expP("=>"); return pbody(f,1); }
            }
            lrest(sv);
        }
        if(isK("true")||isK("false")){n=nn(N_LIT);n->n=T_BOOL;n->op=isK("true");next();return n;}
        if(isK("null")){n=nn(N_LIT);n->n=T_NUL;next();return n;}
        if(isK("this")){next();return nn(N_THIS);}
        if(isK("class")){next();return pclass();}
        if(isK("super")){next();return nn(N_SUPER);}
        if(isK("import")){
            next();
            if(eatP(".")){ next(); return nn(N_META); }
            if(eatP("(")){ Node *m=nn(N_DYNIMPORT); m->a=passign(); if(eatP(",")&&!isP(")"))passign(); expP(")"); return m; }
            perr("unexpected import"); return nn(N_LIT);
        }
        const char *name=tk.s; next();
        if(isP("=>")){ next(); Node *f=nn(N_FUNC); f->a=mkid(name); return pbody(f,1); }
        return mkid(name);
    }
    if(isP("(")){
        if(arrow_ahead()){ next(); Node *f=nn(N_FUNC); f->a=pparams(); expP("=>"); return pbody(f,1); }
        next(); n=pexpr(); expP(")"); return n;
    }
    if(isP("[")){
        next(); Node *h=NULL,*t=NULL;
        while(!isP("]")&&tk.t!=TK_EOF&&!pfail){
            Node *e; if(isP(",")){e=nn(N_LIT);e->n=T_UND;} else if(eatP("...")){e=nn(N_SPREAD);e->a=passign();} else e=passign();
            plist_tail(&h,&t,e); if(!eatP(","))break;
        }
        expP("]"); n=nn(N_ARR); n->a=h; return n;
    }
    if(isP("{"))return pobject();
    perr("syntax error"); return nn(N_LIT);
}
static Node *pmember(Node *e,int allow_call){
    int chain=0;
    for(;;){
        if(++chain>2000){perr("expression too long");break;}
        if(isP(".")||isP("?.")){
            int opt=isP("?."); next();
            if(opt&&isP("[")){ next(); Node *m=nn(N_INDEX); m->a=e; m->b=pexpr(); m->n=1; expP("]"); e=m; continue; }
            if(opt&&isP("(")&&allow_call){ next(); Node *c=nn(N_CALL); c->n=1; c->a=e; c->b=pargs(); e=c; continue; }
            if(tk.t!=TK_ID){perr("bad member");return e;}
            Node *m=nn(N_MEMBER); m->a=e; m->s=tk.s; m->n=opt; next(); e=m;
        } else if(isP("[")){ next(); Node *m=nn(N_INDEX); m->a=e; m->b=pexpr(); expP("]"); e=m; }
        else if(isP("(")&&allow_call){ next(); Node *c=nn(N_CALL); c->a=e; c->b=pargs(); e=c; }
        else if(tk.t==TK_TPL){ Node *c=nn(N_TAGGED); c->a=e; c->b=ptemplate(tk.s); next(); e=c; }
        else break;
    }
    return e;
}
static Node *pnew(void){
    Node *callee;
    if(isK("new")){ next(); if(++pdepth>PMAXDEPTH){perr("too deeply nested");return nn(N_LIT);} callee=pnew(); pdepth--; }
    else callee=pmember(pprimary(),0);
    Node *c=nn(N_NEW); c->a=callee; if(eatP("("))c->b=pargs(); return c;
}
static Node *ppostfix(void){
    Node *e;
    if(isK("new")){ next(); e=pnew(); e=pmember(e,1); }
    else e=pmember(pprimary(),1);
    if((isP("++")||isP("--"))&&!tk.nl){ Node *u=nn(N_UPD); u->op=isP("++")?1:-1; u->a=e; next(); return u; }
    return e;
}
static Node *punary(void){
    int op=0; Node *r;
    if(++pdepth>PMAXDEPTH){perr("too deeply nested");pdepth--;return nn(N_LIT);}
    if(isP("!"))op=U_NOT; else if(isP("-"))op=U_NEG; else if(isP("+"))op=U_POS; else if(isP("~"))op=U_BNOT;
    else if(isK("typeof"))op=U_TYPEOF; else if(isK("void"))op=U_VOID; else if(isK("delete"))op=U_DELETE;
    if(op){ next(); r=nn(N_UN); r->op=op; r->a=punary(); }
    else if(isK("await")){ next(); r=nn(N_AWAIT); r->a=punary(); }
    else if(isP("++")||isP("--")){ r=nn(N_UPD); r->op=isP("++")?1:-1; r->n=1; next(); r->a=punary(); }
    else r=ppostfix();
    pdepth--; return r;
}
static Node *pbin(int minp){
    Node *l=punary(); int chain=0;
    for(;;){
        int op=0,prec=0;
        if(tk.t==TK_P){ for(int i=0;bt[i].s;i++)if(!strcmp(tk.p,bt[i].s)){op=bt[i].op;prec=bt[i].prec;break;} }
        else if(isK("in")){op=O_IN;prec=8;}
        else if(isK("instanceof")){op=O_INSTOF;prec=8;}
        if(!op||prec<minp)break;
        if(++chain>3000){perr("expression too long");break;}
        next();
        Node *r=pbin(op==O_POW?prec:prec+1);
        Node *b=nn((op==O_AND||op==O_OR||op==O_NC)?N_LOGIC:N_BIN); b->op=op; b->a=l; b->b=r; l=b;
    }
    return l;
}
static int lvalue(const Node *l){ return l->t==N_IDENT||l->t==N_MEMBER||l->t==N_INDEX; }
static Node *passign1(void){
    if(in_gen&&isK("yield")){
        next(); Node *y=nn(N_YIELD); if(eatP("*"))y->n=1;
        if(!tk.nl&&tk.t!=TK_EOF&&!isP(")")&&!isP("]")&&!isP("}")&&!isP(",")&&!isP(";")&&!isP(":"))y->a=passign();
        return y;
    }
    Node *l=pbin(1);
    if(isP("?")){ next(); Node *c=nn(N_COND); c->a=l; c->b=passign(); expP(":"); c->c=passign(); return c; }
    if(tk.t==TK_P){
        for(int i=0;at[i].s;i++)if(!strcmp(tk.p,at[i].s)){
            if(i==0&&l->t==N_ARR){ next(); Node *a=nn(N_DASSIGN); a->a=l; a->b=passign(); return a; }
            if(!lvalue(l)){perr("invalid assignment target");return l;}
            next(); Node *a=nn(N_ASSIGN); a->op=at[i].op; a->a=l; a->b=passign(); return a;
        }
    }
    return l;
}
static Node *passign(void){
    if(++pdepth>PMAXDEPTH){perr("too deeply nested");pdepth--;return nn(N_LIT);}
    Node *r=passign1(); pdepth--; return r;
}
static Node *pexpr(void){
    Node *e=passign(); int chain=0;
    while(isP(",")&&++chain<3000){ next(); Node *s=nn(N_SEQ); s->a=e; s->b=passign(); e=s; }
    return e;
}
static void hoist(const char *nm){ if(nm[0]=='%')return; Node *h=mkid(nm); h->next=hoisted; hoisted=h; }
static void declare(Node **h,Node **t,const char *nm,Node *init,int kind){ if(!kind)hoist(nm); plist_tail(h,t,mkdecl(nm,init,kind)); }
/* destructuring: tk is '{' or '['. Desugars into plain declarations reading from src (an N_IDENT temp). */
static void ppat(Node *src,Node **h,Node **t,int kind){
    int obj=isP("{"); next(); int idx=0; const char *close=obj?"}":"]"; Node *kh=NULL,*kt=NULL;
    if(++pdepth>PMAXDEPTH){perr("too deeply nested");pdepth--;return;}
    while(!isP(close)&&tk.t!=TK_EOF&&!pfail){
        if(!obj&&isP(",")){next();idx++;continue;}
        int rest=eatP("...");
        const char *key=NULL; Node *val,*comp=NULL;
        if(obj&&!rest){
            if(eatP("[")){comp=passign();expP("]");} else { key=propname(); if(!key){perr("bad destructuring pattern");break;} Node *k=nn(N_STR); k->s=key; plist_tail(&kh,&kt,k); }
        }
        if(rest){
            if(obj){ val=nn(N_OBJREST); val->a=src; val->b=kh; }
            else { Node *m=nn(N_MEMBER);m->a=src;m->s="slice";Node *c=nn(N_CALL);c->a=m;c->b=mknum(idx);val=c; }
        } else if(obj&&comp){ val=nn(N_INDEX);val->a=src;val->b=comp; }
        else if(obj){ val=nn(N_MEMBER);val->a=src;val->s=key; }
        else { val=nn(N_INDEX);val->a=src;val->b=mknum(idx); }
        int colon=!rest&&obj&&eatP(":");
        if(!rest&&(colon||!obj)&&(isP("{")||isP("["))){
            const char *tn=tmpname(); Node *d=mkdecl(tn,val,1); plist_tail(h,t,d);
            Node *dh=NULL,*dt=NULL; int arr=isP("["); ppat(mkid(tn),&dh,&dt,kind);
            if(eatP("=")){ Node *l=nn(N_LOGIC);l->op=O_NC;l->a=d->a;l->b=passign();d->a=l; }
            if(arr){ Node *c=nn(N_TOARR); c->a=d->a; d->a=c; }
            if(dh){ (*t)->next=dh; *t=dt; }
        } else {
            const char *nm=key;
            if(!obj||rest||colon){ if(tk.t!=TK_ID){perr("bad destructuring pattern");break;} nm=tk.s; next(); }
            if(!nm){perr("bad destructuring pattern");break;}
            if(eatP("=")){ Node *l=nn(N_LOGIC);l->op=O_NC;l->a=val;l->b=passign();val=l; }
            declare(h,t,nm,val,kind);
        }
        idx++;
        if(!eatP(","))break;
    }
    pdepth--; expP(close);
}
static Node *pdecls(int kind,const char *first){
    Node *h=NULL,*t=NULL;
    for(;;){
        if(!first&&(isP("{")||isP("["))){
            const char *tn=tmpname(); Node *td=mkdecl(tn,NULL,1); plist_tail(&h,&t,td);
            int arr=isP("["); Node *dh=NULL,*dt=NULL; ppat(mkid(tn),&dh,&dt,kind);
            if(dh){ t->next=dh; t=dt; }
            if(!eatP("=")){perr("destructuring needs an initializer");break;}
            td->a=passign();
            if(arr){ Node *c=nn(N_TOARR); c->a=td->a; td->a=c; }
            if(!eatP(","))break;
            continue;
        }
        const char *nm;
        if(first){nm=first;first=NULL;}
        else{ if(tk.t!=TK_ID){perr("unexpected token in declaration");break;} nm=tk.s; next(); }
        Node *init=eatP("=")?passign():NULL;
        declare(&h,&t,nm,init,kind);
        if(!eatP(","))break;
    }
    Node *v=nn(S_VAR); v->a=h; v->op=kind; return v;
}
static Node *pblock(void){
    expP("{"); Node *h=NULL,*t=NULL; int lex=0,nf=nfuncs;
    while(!isP("}")&&tk.t!=TK_EOF&&!pfail){
        Node *s=pstmt(); plist_tail(&h,&t,s);
        if((s->t==S_VAR&&s->op)||s->t==S_FUNC)lex=1;
    }
    expP("}"); Node *b=nn(S_BLOCK); b->a=h; b->n=lex; if(nfuncs!=nf)b->fl=F_CLOSURES; return b;
}
static Node *pclass(void){   /* after 'class' */
    Node *c=nn(N_CLASS);
    if(tk.t==TK_ID&&!isK("extends")){c->s=tk.s;next();}
    if(isK("extends")){next();c->a=pmember(pprimary(),1);}
    expP("{");
    Node *mh=NULL,*mt=NULL;
    while(!isP("}")&&tk.t!=TK_EOF&&!pfail){
        if(eatP(";"))continue;
        Node *m=nn(N_PROP); int fl=0;
        if(isK("static")){ LS sv=lsave(); next(); if(isP("(")||isP("=")||isP(";")||isP("}"))lrest(sv); else m->n=1; }
        if(m->n&&isP("{")){ Node *f=nn(N_FUNC); f->fl=F_METHOD; pbody(f,0); m->op=4; m->a=f; plist_tail(&mh,&mt,m); continue; }
        if(isK("async")){ LS sv=lsave(); next(); if(key_follows()&&!tk.nl)fl=F_ASYNC; else lrest(sv); }
        else if(isK("get")||isK("set")){ LS sv=lsave(); int g=isK("get"); next(); if(key_follows())m->op=g?1:2; else lrest(sv); }
        if(eatP("*"))fl|=F_GEN;
        if(eatP("[")){m->b=passign();expP("]");}
        else{ m->s=propname(); if(!m->s){perr("bad class member");break;} }
        if(isP("(")){
            m->a=pmethod(m->s,fl);
            if(m->s&&!strcmp(m->s,"constructor")&&!m->n&&!m->op){ c->c=m->a; continue; }
        } else { m->op=3; if(eatP("="))m->a=passign(); semi(); }
        plist_tail(&mh,&mt,m);
    }
    expP("}"); c->b=mh; return c;
}
/* ---- ES modules: import / export are turned into ordinary declarations ---- */
static const char *modname(void){ const char *n=tk.s; if(tk.t!=TK_ID&&tk.t!=TK_STR)perr("bad module binding"); next(); return n; }
static Node *mimport(const char *spec){ Node *n=nn(N_IMPORT); n->s=spec; return n; }
static const char *modfrom(void){
    if(tk.t!=TK_STR){ perr("expected a module name"); return ""; }
    const char *s=tk.s; next();
    if(isK("with")||isK("assert")){ next(); if(isP("{")){ int d=0; do{ if(isP("{"))d++; else if(isP("}"))d--; next(); }while(d&&tk.t!=TK_EOF); } }
    return s;
}
static void expname(Node **h,Node **t,const char *local,const char *as){ Node *p=nn(N_PROP); p->s=local; p->lbl=as; plist_tail(h,t,p); }
static Node *pimport(void){   /* after 'import' */
    Node *h=NULL,*t=NULL; const char *tn=tmpname(); const char *def=NULL,*star=NULL; Node *nh=NULL,*nt=NULL;
    if(tk.t!=TK_STR){
        if(tk.t==TK_ID){ def=tk.s; next(); eatP(","); }
        if(eatP("*")){ if(isK("as"))next(); star=modname(); }
        else if(eatP("{")){
            while(!isP("}")&&tk.t!=TK_EOF&&!pfail){ const char *a=modname(),*b=a; if(isK("as")){next();b=modname();} expname(&nh,&nt,a,b); if(!eatP(","))break; }
            expP("}");
        }
        if(isK("from"))next(); else perr("expected from");
    }
    plist_tail(&h,&t,mkdecl(tn,mimport(modfrom()),1));
    if(def){ Node *m=nn(N_MEMBER); m->a=mkid(tn); m->s="default"; plist_tail(&h,&t,mkdecl(def,m,1)); }
    if(star)plist_tail(&h,&t,mkdecl(star,mkid(tn),1));
    for(Node *p=nh;p;p=p->next){ Node *m=nn(N_MEMBER); m->a=mkid(tn); m->s=p->s; plist_tail(&h,&t,mkdecl(p->lbl,m,1)); }
    semi(); Node *v=nn(S_VAR); v->a=h; v->op=1; return v;
}
static Node *pstmt(void);
static Node *pexport(void){   /* after 'export' */
    Node *n=nn(S_EXPORT); Node *h=NULL,*t=NULL;
    if(isK("default")){
        next(); Node *e=NULL; LS sv=lsave(); int isfn=isK("function"),isas=0;
        if(isK("async")){ next(); isas=isK("function"); lrest(sv); }
        if(isfn||isas||isK("class")){
            Node *s=NULL; int named=0; next(); if(isas)next();
            if(isfn||isas){ Node *f=pfunc(isas?F_ASYNC:0); named=f->s!=NULL; if(named){ s=nn(S_FUNC); s->s=f->s; s->a=f; expname(&h,&t,f->s,"default"); } else e=f; }
            else { Node *c=pclass(); if(c->s){ s=nn(S_VAR); s->op=1; s->a=mkdecl(c->s,c,1); expname(&h,&t,c->s,"default"); } else e=c; }
            n->a=s;
        } else e=passign();
        if(e){ Node *s=nn(S_VAR); s->op=1; s->a=mkdecl("%default",e,1); n->a=s; expname(&h,&t,"%default","default"); }
        semi(); n->b=h; return n;
    }
    if(eatP("*")){
        const char *as=NULL; if(isK("as")){ next(); as=modname(); }
        if(isK("from"))next(); n->c=mimport(modfrom()); semi();
        if(as)expname(&h,&t,NULL,as); else n->n=1;
        n->b=h; return n;
    }
    if(eatP("{")){
        while(!isP("}")&&tk.t!=TK_EOF&&!pfail){ const char *a=modname(),*b=a; if(isK("as")){next();b=modname();} expname(&h,&t,a,b); if(!eatP(","))break; }
        expP("}"); if(isK("from")){ next(); n->c=mimport(modfrom()); } semi(); n->b=h; return n;
    }
    Node *s=pstmt(); n->a=s;
    if(s->t==S_VAR){ for(Node *d=s->a;d;d=d->next)if(d->s&&d->s[0]!='%')expname(&h,&t,d->s,d->s); }
    else if(s->t==S_FUNC)expname(&h,&t,s->s,s->s);
    else perr("unsupported export");
    n->b=h; return n;
}
static Node *pstmt1(void){
    Node *n;
    if(pfail)return nn(S_EMPTY);
    if(isP("{"))return pblock();
    if(isP(";")){next();return nn(S_EMPTY);}
    if(tk.t==TK_ID){
        if(isK("var")||isK("let")||isK("const")){ int k=isK("const")?2:isK("let")?1:0; next(); n=pdecls(k,NULL); semi(); return n; }
        if(isK("function")){ next(); Node *f=pfunc(0); n=nn(S_FUNC); n->s=f->s; n->a=f; return n; }
        if(isK("async")){ LS sv=lsave(); next(); if(isK("function")&&!tk.nl){ next(); Node *f=pfunc(F_ASYNC); n=nn(S_FUNC); n->s=f->s; n->a=f; return n; } lrest(sv); }
        if(isK("if")){ next(); n=nn(S_IF); expP("("); n->a=pexpr(); expP(")"); n->b=pstmt(); if(isK("else")){next();n->c=pstmt();} return n; }
        if(isK("with")){ next(); n=nn(S_WITH); expP("("); n->a=pexpr(); expP(")"); n->d=pstmt(); return n; }
        if(isK("while")){ next(); n=nn(S_WHILE); expP("("); n->a=pexpr(); expP(")"); n->d=pstmt(); return n; }
        if(isK("do")){ next(); n=nn(S_DO); n->d=pstmt(); if(isK("while")){next();expP("(");n->a=pexpr();expP(")");}else perr("expected while"); semi(); return n; }
        if(isK("for")){
            next(); if(isK("await"))next(); expP("("); int nf=nfuncs;
            Node *init=NULL; int kind=0,decl=0;
            if(isK("var")||isK("let")||isK("const")){kind=isK("const")?2:isK("let")?1:0;decl=1;next();}
            if(decl&&(isP("[")||isP("{"))){
                LS s=lsave(); const char *tn=tmpname(); Node *h=NULL,*t=NULL; int arr=isP("["); ppat(mkid(tn),&h,&t,kind);
                if(isK("of")||isK("in")){
                    n=nn(S_FORIN); n->s=tn; n->n=isK("of"); n->op=1; next(); n->a=passign(); expP(")");
                    Node *vv=nn(S_VAR); vv->a=h;
                    if(arr){ Node *c=nn(N_TOARR); c->a=mkid(tn); Node *d=mkdecl(tn,c,1); d->next=h; vv->a=d; }
                    vv->next=pstmt(); Node *blk=nn(S_BLOCK); blk->a=vv; blk->n=kind!=0; n->d=blk; return n;
                }
                lrest(s);
            } else if(tk.t==TK_ID){
                LS s=lsave(); const char *nm=tk.s; next();
                if(isK("of")||isK("in")){
                    if(decl&&!kind)hoist(nm);
                    n=nn(S_FORIN); n->s=nm; n->n=isK("of"); n->op=decl&&kind; next(); n->a=pexpr(); expP(")"); n->d=pstmt(); return n;
                }
                lrest(s);
            }
            if(decl)init=pdecls(kind,NULL); else if(!isP(";")){ init=nn(S_EXPR); init->a=pexpr(); }
            expP(";"); n=nn(S_FOR); n->a=init; n->n=decl&&kind;
            if(!isP(";"))n->b=pexpr(); expP(";");
            if(!isP(")"))n->c=pexpr(); expP(")");
            n->d=pstmt(); if(nfuncs!=nf)n->fl=F_CLOSURES; return n;
        }
        if(isK("return")){ next(); n=nn(S_RET); if(!isP(";")&&!isP("}")&&!tk.nl&&tk.t!=TK_EOF)n->a=pexpr(); semi(); return n; }
        if(isK("break")||isK("continue")){ n=nn(isK("break")?S_BRK:S_CONT); next(); if(tk.t==TK_ID&&!tk.nl){n->s=tk.s;next();} semi(); return n; }
        if(isK("throw")){ next(); n=nn(S_THROW); n->a=pexpr(); semi(); return n; }
        if(isK("try")){
            next(); n=nn(S_TRY); n->a=pblock();
            if(isK("catch")){ next(); Node *dh=NULL,*dt=NULL;
                if(eatP("(")){ if(tk.t==TK_ID){n->s=tk.s;next();} else if(isP("{")){ n->s=tmpname(); ppat(mkid(n->s),&dh,&dt,1); } expP(")"); }
                n->b=pblock(); if(dh){ Node *v=nn(S_VAR); v->a=dh; v->next=n->b->a; n->b->a=v; n->b->n=1; } }
            if(isK("finally")){ next(); n->c=pblock(); }
            return n;
        }
        if(isK("switch")){
            next(); n=nn(S_SWITCH); expP("("); n->a=pexpr(); expP(")"); expP("{");
            Node *h=NULL,*t=NULL;
            while(!isP("}")&&tk.t!=TK_EOF&&!pfail){
                Node *c=nn(S_CASE);
                if(isK("case")){next();c->a=pexpr();} else if(isK("default"))next(); else{perr("bad switch");break;}
                expP(":");
                Node *sh=NULL,*st=NULL;
                while(!isP("}")&&!isK("case")&&!isK("default")&&tk.t!=TK_EOF&&!pfail) plist_tail(&sh,&st,pstmt());
                c->b=sh; plist_tail(&h,&t,c);
            }
            expP("}"); n->b=h; return n;
        }
        if(isK("class")){ next(); Node *c=pclass(); if(!c->s){perr("class name required");return nn(S_EMPTY);} n=nn(S_VAR); n->op=1; n->a=mkdecl(c->s,c,1); return n; }
        if(isK("export")){ next(); return pexport(); }
        if(isK("import")){ LS sv=lsave(); next(); if(!isP("(")&&!isP("."))return pimport(); lrest(sv); }
        { LS sv=lsave(); const char *nm=tk.s; next();
          if(isP(":")){ next(); n=nn(S_LABEL); n->s=nm; n->d=pstmt(); n->d->lbl=nm; return n; }
          lrest(sv); }
    }
    n=nn(S_EXPR); n->a=pexpr(); semi(); return n;
}
static Node *pstmt(void){
    if(++pdepth>PMAXDEPTH){perr("too deeply nested");pdepth--;return nn(S_EMPTY);}
    Node *r=pstmt1(); pdepth--; return r;
}

static u32 rng=2463534242u;
static u32 rnd(void){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return rng;}
#define JLOG_N 64
static struct{ char kind; int times; char msg[220]; } jlog[JLOG_N]; static int jlog_n,jlog_first,jlog_err;
static char jlog_src[90];                               /* the script that is running, if known */
void js_log_clear(void){ jlog_n=jlog_first=jlog_err=0; jlog_src[0]=0; }
void js_log_add(char kind,const char *msg){
    char m[220]; int n=0; if(!msg)msg="?";
    while(msg[n]&&n<(int)sizeof m-1){ m[n]=msg[n]; n++; }
    while(n&&(m[n-1]=='\n'||(((u8)msg[n]&0xC0)==0x80&&((u8)m[n-1]&0x80))))n--;   /* do not cut a UTF-8 character */
    m[n]=0;
    if(kind=='E')jlog_err++;
    if(jlog_n){ int l=(jlog_first+jlog_n-1)%JLOG_N; if(jlog[l].kind==kind&&!strcmp(jlog[l].msg,m)){ jlog[l].times++; return; } }
    int i=(jlog_first+jlog_n)%JLOG_N; if(jlog_n<JLOG_N)jlog_n++; else jlog_first=(jlog_first+1)%JLOG_N;
    jlog[i].kind=kind; jlog[i].times=1; memcpy(jlog[i].msg,m,(u32)n+1);
}
int js_log_count(void){ return jlog_n; }
int js_log_errors(void){ return jlog_err; }
const char *js_log_get(int i,char *kind,int *times){ int k=(jlog_first+i)%JLOG_N; *kind=jlog[k].kind; *times=jlog[k].times; return jlog[k].msg; }
#include "js_run.h"
#include "js_re.h"
void (*js_host_layout)(int len);
int (*js_host_rect)(int nid,int *xywh);
int (*js_host_canvas)(int nid,int w,int h,int op,const char *path,const char *style,int num);
static u8 *page_dst; static int page_cap,laid_out,forced,layout_pending;
static V host_rect(V el);
static V host_canvas(V *a,int ac);
#include "js_lib.h"
#include "js_dom.h"
#include "js_live.h"
/* geometry needs a layout of the document as it is now: serialise and lay out in the middle of the script */
static V host_rect(V el){
    DN *n=unwrap(el); if(!n||!js_host_rect||!js_host_layout||!page_mode||!page_dst)return vnull();
    if((droot->dirty||!laid_out)&&forced<40){
        forced++;
        marking=1; Out o={0}; o.d=page_dst; o.cap=page_cap; o.budget=2000000; emit(&o,droot,0); page_dst[o.n]=0; marking=0;
        droot->dirty=0; laid_out=1; layout_pending=1; js_host_layout(o.n);
    }
    int r[4]; if(!n->nid||!js_host_rect(n->nid,r))return vnull();
    Obj *l=mkarr(); for(int i=0;i<4;i++)apush(l,vnum(r[i])); return vobj(l);
}
static V host_canvas(V *a,int ac){
    DN *n=ac?unwrap(a[0]):NULL; if(!n||!js_host_canvas)return vnum(0);
    int id=nid_of(n),op=ac>1?tonum(a[1]):0;
    const char *ws=dn_attr(n,"width"),*hs=dn_attr(n,"height");
    int w=ws?katoi(ws):300,h=hs?katoi(hs):150;
    const char *path=ac>2?tostr(a[2]):"",*style=ac>3?tostr(a[3]):"";
    return vnum(js_host_canvas(id,w,h,op,path,style,ac>4?tonum(a[4]):255));
}
