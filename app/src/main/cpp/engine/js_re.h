/* js_re.h - backtracking regular expressions over UTF-8 (included by js.c) */
#define RE_CAPS 24
enum{R_CHAR,R_ANY,R_SET,R_BOL,R_EOL,R_WORDB,R_NWORDB,R_GROUP,R_LOOK,R_NLOOK,R_BACK,R_REP,R_END,R_REPBACK,R_BEHIND,R_NBEHIND};
typedef struct RN RN; typedef struct Rng { u32 lo,hi; struct Rng *next; } Rng;
struct RN { u8 t,neg,greedy; int cap,min,max; u32 ch; Rng *set; RN *sub,*alt,*next; };
typedef struct { RN *root; int ncap; u8 g,i,m,s,y; const char *src,*flags; const char *names[24]; } Re;
static const char *rp; static int re_bad,re_depth;
static RN *rn(int t){ RN *n=amalloc(sizeof(RN)); n->t=(u8)t; return n; }
static void rset(RN *n,u32 lo,u32 hi){ Rng *r=amalloc(sizeof *r); r->lo=lo; r->hi=hi; r->next=n->set; n->set=r; }
static int rclass(RN *n,char c){   /* \d \w \s inside or outside [] */
    if(c=='d')rset(n,'0','9');
    else if(c=='w'){ rset(n,'0','9'); rset(n,'a','z'); rset(n,'A','Z'); rset(n,'_','_'); }
    else if(c=='s'){ rset(n,9,13); rset(n,32,32); rset(n,160,160); rset(n,0x3000,0x3000); }
    else return 0;
    return 1;
}
/* \p{L} \p{N} ... : approximate tables, enough for Latin, Greek, Cyrillic, kana and CJK */
static int uprop(RN *n){
    if(*rp!='{')return 0; const char *s=++rp; while(*rp&&*rp!='}')rp++; int l=(int)(rp-s); if(*rp)rp++; else return 0;
    const char *eq=s; while(eq<s+l&&*eq!='=')eq++; if(eq<s+l){ l-=(int)(eq+1-s); s=eq+1; }
    if(*s=='N'){ rset(n,'0','9'); rset(n,0xFF10,0xFF19); }
    else if(!strncmp(s,"Hira",4))rset(n,0x3041,0x309F);
    else if(!strncmp(s,"Kata",4))rset(n,0x30A0,0x30FF);
    else if(!strncmp(s,"Han",3)){ rset(n,0x3400,0x9FFF); rset(n,0xF900,0xFAFF); }
    else if(*s=='P'){ rset(n,33,47); rset(n,58,64); rset(n,91,96); rset(n,123,126); rset(n,0x2010,0x205E); rset(n,0x3001,0x303F); }
    else if(!strncmp(s,"Emoji",5)||!strncmp(s,"Extended_Pic",12)){ rset(n,0x2600,0x27BF); rset(n,0x1F000,0x1FAFF); }
    else if(*s=='M'){ rset(n,0x300,0x36F); rset(n,0x3099,0x309A); }
    else { int up=l>1&&s[1]=='u',low=l>1&&s[1]=='l';
        if(!low){ rset(n,'A','Z'); } if(!up){ rset(n,'a','z'); }
        rset(n,0xC0,0xD6); rset(n,0xD8,0xF6); rset(n,0xF8,0x2AF);
        if(!up&&!low){ rset(n,0x370,0x3FF); rset(n,0x400,0x52F); rset(n,0x3041,0x30FF); rset(n,0x3400,0x9FFF); rset(n,0xAC00,0xD7AF); rset(n,0xF900,0xFAFF); rset(n,0xFF21,0xFF9F); } }
    return 1;
}
/* [\S] [\W] [\D]: add the complement of the lower-case class */
static int rnclass(RN *n,char c){
    if(c=='D'){ rset(n,0,'0'-1); rset(n,'9'+1,0x10FFFF); }
    else if(c=='W'){ rset(n,0,'0'-1); rset(n,'9'+1,'A'-1); rset(n,'Z'+1,'_'-1); rset(n,'_'+1,'a'-1); rset(n,'z'+1,0x10FFFF); }
    else if(c=='S'){ rset(n,0,8); rset(n,14,31); rset(n,33,159); rset(n,161,0x2FFF); rset(n,0x3001,0x10FFFF); }
    else return 0;
    return 1;
}
static u32 resc(void){   /* one escaped character; rp is after the backslash */
    char c=*rp; if(!c){re_bad=1;return 0;}
    if(c=='x'||c=='u'){ char b[8]; int l=0; rp+=esc(rp,b,&l); int k; b[l]=0; return udec(b,&k); }
    rp++;
    switch(c){ case 'n':return '\n'; case 't':return '\t'; case 'r':return '\r'; case 'f':return '\f'; case 'v':return '\v'; case '0':return 0; }
    if((u8)c>=0x80){ int k; u32 u=udec(rp-1,&k); rp+=k-1; return u; }
    return (u8)c;
}
static RN *ralt(Re *re);
static int strchr_(const char *s,char c){ while(*s)if(*s++==c)return 1; return 0; }
static RN *ratom(Re *re){
    char c=*rp;
    if(c=='^'){rp++;return rn(R_BOL);} if(c=='$'){rp++;return rn(R_EOL);} if(c=='.'){rp++;return rn(R_ANY);}
    if(c=='('){
        rp++; RN *g=rn(R_GROUP); g->cap=-1;
        if(rp[0]=='?'){
            if(rp[1]==':')rp+=2;
            else if(rp[1]=='='){g->t=R_LOOK;rp+=2;}
            else if(rp[1]=='!'){g->t=R_NLOOK;rp+=2;}
            else if(rp[1]=='<'&&rp[2]!='='&&rp[2]!='!'){ rp+=2; const char *st=rp; while(*rp&&*rp!='>')rp++; if(re->ncap<RE_CAPS-1){g->cap=++re->ncap; re->names[g->cap]=sdup(st,(int)(rp-st));} if(*rp)rp++; }
            else if(rp[1]=='<'){ g->t=rp[2]=='='?R_BEHIND:R_NBEHIND; rp+=3; }
            else re_bad=1;
        } else if(re->ncap<RE_CAPS-1)g->cap=++re->ncap;
        g->sub=ralt(re); if(*rp==')')rp++; else re_bad=1; return g;
    }
    if(c=='['){
        rp++; RN *n=rn(R_SET); if(*rp=='^'){n->neg=1;rp++;}
        while(*rp&&*rp!=']'&&!re_bad){
            u32 lo; int k;
            if(*rp=='\\'){ rp++; if(rclass(n,*rp)||rnclass(n,*rp)){rp++;continue;} if(*rp=='p'&&rp[1]=='{'){rp++;uprop(n);continue;} if(*rp=='b'){rp++;lo=8;} else lo=resc(); }
            else { lo=udec(rp,&k); rp+=k; }
            u32 hi=lo;
            if(rp[0]=='-'&&rp[1]&&rp[1]!=']'){ rp++; if(*rp=='\\'){rp++;hi=resc();} else { hi=udec(rp,&k); rp+=k; } }
            rset(n,lo,hi);
        }
        if(*rp==']')rp++; else re_bad=1; return n;
    }
    if(c=='\\'){
        rp++; char d=*rp;
        if(d=='b'){rp++;return rn(R_WORDB);} if(d=='B'){rp++;return rn(R_NWORDB);}
        if((d=='p'||d=='P')&&rp[1]=='{'){ RN *n=rn(R_SET); n->neg=d=='P'; rp++; uprop(n); return n; }
        if(d>='1'&&d<='9'){ rp++; RN *n=rn(R_BACK); n->cap=d-'0'; return n; }
        if(strchr_("dwsDWS",d)){ RN *n=rn(R_SET); n->neg=d<'a'; rclass(n,(char)(d|32)); rp++; return n; }
        RN *n=rn(R_CHAR); n->ch=resc(); return n;
    }
    if(c=='*'||c=='+'||c=='?'){re_bad=1;return rn(R_END);}
    int k; RN *n=rn(R_CHAR); n->ch=udec(rp,&k); rp+=k; return n;
}
static int rnum(void){ int v=0; while(*rp>='0'&&*rp<='9'){ if(v<100000)v=v*10+*rp-'0'; rp++; } return v; }
static RN *ralt(Re *re){
    if(++re_depth>400||!stk()){re_bad=1;re_depth--;return rn(R_END);}
    RN *head=NULL,*tail=NULL;
    while(*rp&&*rp!='|'&&*rp!=')'&&!re_bad){
        RN *a=ratom(re); int min=-1,max=-1;
        if(*rp=='*'){min=0;rp++;} else if(*rp=='+'){min=1;rp++;} else if(*rp=='?'){min=0;max=1;rp++;}
        else if(*rp=='{'&&rp[1]>='0'&&rp[1]<='9'){ rp++; min=rnum(); max=min; if(*rp==','){rp++; max=*rp=='}'?-1:rnum();} if(*rp=='}')rp++; else re_bad=1; }
        if(min>=0){ RN *q=rn(R_REP); q->min=min; q->max=max; q->sub=a; q->greedy=1; if(*rp=='?'){q->greedy=0;rp++;} a=q; }
        if(!head)head=a; else tail->next=a; tail=a;
    }
    RN *first=head?head:rn(R_END);
    re_depth--;
    if(*rp=='|'){ rp++; first->alt=ralt(re); }
    return first;
}

/* matcher: a sequence plus a continuation */
typedef struct Cont { RN *n; struct Cont *up; int cap,start,count; RN *rep; } Cont;
typedef struct { Re *re; const char *s; int len; int c[RE_CAPS*2]; u32 budget; } RM;
static u32 rfold(RM *m,u32 c){ return m->re->i&&c>='A'&&c<='Z'?c+32:c; }
static int rword(u32 c){ return (c>='0'&&c<='9')||(c>='a'&&c<='z')||(c>='A'&&c<='Z')||c=='_'; }
static int rone(RM *m,RN *n,int p){   /* single-character node: bytes consumed or 0 */
    if(p>=m->len)return 0;
    int k; u32 c=udec(m->s+p,&k);
    if(n->t==R_CHAR)return rfold(m,c)==rfold(m,n->ch)?k:0;
    if(n->t==R_ANY)return (m->re->s||(c!='\n'&&c!='\r'))?k:0;
    int hit=0; u32 alt=c; if(m->re->i){ if(c>='a'&&c<='z')alt=c-32; else if(c>='A'&&c<='Z')alt=c+32; }
    for(Rng *r=n->set;r&&!hit;r=r->next)hit=(c>=r->lo&&c<=r->hi)||(alt>=r->lo&&alt<=r->hi);
    return hit!=n->neg?k:0;
}
static int rm(RM *m,RN *n,Cont *k,int p);
static int rrep(RM *m,Cont *k,int p){   /* one more round of a complex repeat, or continue past it */
    RN *q=k->rep; int count=k->count;
    Cont nx=*k; nx.count=count+1; nx.start=p;
    int may=(q->max<0||count<q->max)&&!(count>0&&p==k->start&&count>=q->min);
    if(count<q->min)return rm(m,q->sub,&nx,p);
    if(q->greedy){ if(may){ int r=rm(m,q->sub,&nx,p); if(r>=0)return r; } return rm(m,q->next,k->up,p); }
    { int r=rm(m,q->next,k->up,p); if(r>=0)return r; }
    return may?rm(m,q->sub,&nx,p):-1;
}
/* returns the end offset of a match or -1; alternatives hang off the first node of a sequence */
static int rm(RM *m,RN *n,Cont *k,int p){
    if(!m->budget||!stk())return -1; m->budget--;
    if(!n){
        if(!k)return p;
        if(k->cap==-2)return p==k->start?p:-1;
        if(k->rep)return rrep(m,k,p);
        if(k->cap>0){ int a=m->c[k->cap*2],b=m->c[k->cap*2+1]; m->c[k->cap*2]=k->start; m->c[k->cap*2+1]=p;
            int r=rm(m,k->n,k->up,p); if(r<0){m->c[k->cap*2]=a;m->c[k->cap*2+1]=b;} return r; }
        return rm(m,k->n,k->up,p);
    }
    if(n->alt){ RN *a=n->alt; RN first=*n; first.alt=NULL; int r=rm(m,&first,k,p); return r>=0?r:rm(m,a,k,p); }
    switch(n->t){
    case R_END:return rm(m,n->next,k,p);
    case R_CHAR:case R_ANY:case R_SET:{ int l=rone(m,n,p); return l?rm(m,n->next,k,p+l):-1; }
    case R_BOL:return p==0||(m->re->m&&m->s[p-1]=='\n')?rm(m,n->next,k,p):-1;
    case R_EOL:return p==m->len||(m->re->m&&m->s[p]=='\n')?rm(m,n->next,k,p):-1;
    case R_WORDB:case R_NWORDB:{ int a=p>0&&rword((u8)m->s[p-1]),b=p<m->len&&rword((u8)m->s[p]); return (a!=b)==(n->t==R_WORDB)?rm(m,n->next,k,p):-1; }
    case R_BACK:{ int a=m->c[n->cap*2],b=m->c[n->cap*2+1]; if(a<0||b<0)return rm(m,n->next,k,p); int l=b-a; if(p+l>m->len||strncmp(m->s+p,m->s+a,(u32)l))return -1; return rm(m,n->next,k,p+l); }
    case R_GROUP:{ Cont c={n->next,k,n->cap,p,0,NULL}; return rm(m,n->sub,&c,p); }
    case R_LOOK:case R_NLOOK:{ int r=rm(m,n->sub,NULL,p); return (r>=0)==(n->t==R_LOOK)?rm(m,n->next,k,p):-1; }
    case R_BEHIND:case R_NBEHIND:{ int hit=0; Cont c={NULL,NULL,-2,p,0,NULL};
        for(int j=p;j>=0&&!hit;j--){ if(j<m->len&&j>0&&!ustart(m->s+j))continue; hit=rm(m,n->sub,&c,j)>=0; }
        return hit==(n->t==R_BEHIND)?rm(m,n->next,k,p):-1; }
    case R_REP:{
        RN *a=n->sub;
        if(a->t==R_CHAR||a->t==R_ANY||a->t==R_SET){     /* iterative: no recursion per character */
            int c=0,q=p,l;
            while((n->max<0||c<n->max)&&(c<n->min||n->greedy)&&(l=rone(m,a,q))){q+=l;c++;}
            if(c<n->min)return -1;
            for(;;){
                int r=rm(m,n->next,k,q); if(r>=0||!m->budget)return r;
                if(n->greedy){ if(c<=n->min)return -1; do q--; while(q>p&&!ustart(m->s+q)); c--; }
                else { if((n->max>=0&&c>=n->max)||!(l=rone(m,a,q)))return -1; q+=l; c++; }
            }
        }
        Cont c={NULL,k,0,p,0,n}; return rrep(m,&c,p); }
    }
    return -1;
}
static Re *re_compile(const char *src,const char *flags){
    Re *re=amalloc(sizeof(Re)); re->src=src; re->flags=flags;
    for(const char *f=flags;*f;f++){ if(*f=='g')re->g=1; else if(*f=='i')re->i=1; else if(*f=='m')re->m=1; else if(*f=='s')re->s=1; else if(*f=='y')re->y=1; }
    rp=src; re_bad=0; re_depth=0; re->root=ralt(re);
    if(re_bad||*rp){ thr(scat("SyntaxError: Invalid regular expression: /",scat(src,"/"))); return NULL; }
    return re;
}
/* search from byte offset 'from'; fills m->c */
static int re_search(Re *re,const char *s,int from,RM *m){
    m->re=re; m->s=s; m->len=(int)strlen(s); m->budget=2000000;
    for(int st=from;st<=m->len;st++){
        if(st>from&&st<m->len&&!ustart(s+st))continue;
        for(int i=0;i<RE_CAPS*2;i++)m->c[i]=-1;
        int e=rm(m,re->root,NULL,st);
        if(e>=0){ m->c[0]=st; m->c[1]=e; return 1; }
        if(re->y||!m->budget)break;
    }
    return 0;
}
static const char *re_str(Obj *o){ Re *r=o->data; return scat("/",scat(r->src,scat("/",r->flags))); }
static V re_wrap(Re *re){
    if(!re)return UNDEF;
    Obj *o=newobj(K_RE); o->data=re; o->inh=protos[P_REGEXP]; pset(o,"lastIndex",vnum(0)); return vobj(o);
}
static V re_new(const char *src,const char *flags,Node *cache){
    if(!cache->a)cache->a=(Node*)re_compile(src,flags);
    return re_wrap((Re*)cache->a);
}
/* match array like RegExp.prototype.exec */
static V re_result(Re *re,RM *m){
    Obj *r=mkarr();
    for(int i=0;i<=re->ncap;i++)apush(r,m->c[i*2]>=0?vstr(sdup(m->s+m->c[i*2],m->c[i*2+1]-m->c[i*2])):UNDEF);
    int idx=0; for(int i=0;i<m->c[0];i++)idx+=ustart(m->s+i);
    pset(r,"index",vnum(idx)); pset(r,"input",vstr(m->s));
    Obj *g=NULL; for(int i=1;i<=re->ncap;i++)if(re->names[i]){ if(!g)g=mkobj(); pset(g,re->names[i],r->a[i]); }
    pset(r,"groups",g?vobj(g):UNDEF);
    return vobj(r);
}
/* RegExp.prototype.exec semantics, honouring lastIndex for g / y */
static V re_exec(Obj *o,const char *s){
    Re *re=o->data; RM m; int from=0;
    if(re->g||re->y){ Prop *li=pfindp(o,"lastIndex"); int i=li?tonum(li->v):0; if(i<0||i>ulen(s)){pset(o,"lastIndex",vnum(0));return vnull();} from=uoff(s,i); }
    if(!re_search(re,s,from,&m)){ if(re->g||re->y)pset(o,"lastIndex",vnum(0)); return vnull(); }
    if(re->g||re->y){ int e=0; for(int i=0;i<m.c[1];i++)e+=ustart(s+i); pset(o,"lastIndex",vnum(e)); }
    return re_result(re,&m);
}
