/* js_run.h - the evaluator (included by js.c) */
static Env *genv; static V retv; static const char *blabel; static Obj *winobj,*docobj;
static char *wbuf; static int wlen; static const int WCAP=262144;
static char *cbuf; static int cbn,ccap;                 /* js_eval console capture */
static char *stack_lo;                                  /* lowest usable C stack address */
static V ev(Node *n,Env *e); static int ex(Node *n,Env *e); static int exec_list(Node *l,Env *e);
static V callfn(V f,V thisv,V *args,int argc); static V callnat(Obj *fo,V thisv,V *a,int ac);
static V construct(V f,V *a,int ac); static V init_on(Obj *F,V thisv,V *a,int ac);
static V builtin_method(V b,const char *k,V *a,int ac,int *f);
static int has_method(V b,const char *k);
static V getp(V b,V k); static V setp(V b,V k,V v);
static const char *tostr(V v);
static V special_get(Obj *o,const char *k,int *f);      /* DOM, Map, RegExp ... (js_lib.h) */
static int special_set(Obj *o,const char *k,V v);
static V re_new(const char *src,const char *flags,Node *cache);
static V js_await(V v); static V js_yield(V v,int delegate);
static V start_coroutine(Obj *fo,V thisv,V *a,int ac,int isgen);
static int gen_step(Obj *g,V in,int isthrow,V *out);
static int same_key(V a,V b);
static u32 rnd(void);
static int to_list(V v,V **out);                        /* any iterable -> array of values */
static const char *date_str(Obj *o,int what); static const char *re_str(Obj *o);
static V mod_import(const char *spec,Env *e); static V mod_dynimport(V spec,Env *e); static V mod_meta(Env *e);
static V px_get(Obj *o,V k,V recv); static void px_set(Obj *o,V k,V v,V recv); static int px_has(Obj *o,V k); static V px_del(Obj *o,V k); static V own_list(V v,int what);

static int stk(void){ char probe=0; if(&probe<stack_lo){ if(jx!=2){jx=2; exv=vstr("RangeError: Maximum call stack size exceeded");} return 0; } return 1; }
static V mkerror(int which,const char *name,const char *msg){
    Obj *o=newobj(K_OBJ); o->inh=protos[which]; o->frozen=2;   /* 2 = error object */
    pset(o,"name",vstr(name)); pset(o,"message",vstr(msg)); return vobj(o);
}
static V thr(const char *msg){
    static const struct{const char *p;int w;} t[]={{"TypeError",P_TYPEERR},{"RangeError",P_RANGEERR},{"SyntaxError",P_SYNTAXERR},{"ReferenceError",P_REFERR},{0,0}};
    if(jx)return UNDEF;
    for(int i=0;t[i].p;i++){ int l=(int)strlen(t[i].p); if(!strncmp(msg,t[i].p,(u32)l)&&msg[l]==':'){ exv=mkerror(t[i].w,t[i].p,msg+l+2); jx=1; return UNDEF; } }
    exv=mkerror(P_ERROR,"Error",msg); jx=1; return UNDEF;
}
static Obj *get_proto(Obj *f){
    if(!f->proto){ f->proto=newobj(K_OBJ); f->proto->parent=f; }
    return f->proto;
}
static V pget(V self,Prop *p){ if(!p->acc)return p->v; return p->get?callfn(vobj(p->get),self,NULL,0):UNDEF; }
static void defacc(Obj *o,const char *k,V fn,int isset){
    Prop *p=pfindp(o,k); if(!p)p=paddp(o,k); if(!p->acc){p->acc=1;p->get=p->set=NULL;p->v=UNDEF;}
    if(isset)p->set=fn.u.o; else p->get=fn.u.o;
}

/* ---------- conversions ---------- */
static const char *arr_join(Obj *o,const char *sep){
    static int nest; if(nest>8)return "";
    SB b={0}; nest++;
    for(int i=0;i<o->len&&!jx;i++){ if(i)sbs(&b,sep); if(o->a[i].t!=T_UND&&o->a[i].t!=T_NUL)sbs(&b,tostr(o->a[i])); }
    nest--; return sbstr(&b);
}
static V user_call(Obj *o,const char *name,int *f){
    static int nest; *f=0; if(nest>6)return UNDEF;
    Prop *p=lookup(o,name); if(!p)return UNDEF;
    V m=pget(vobj(o),p); if(!is_fn(m))return UNDEF;
    nest++; V r=callfn(m,vobj(o),NULL,0); nest--; *f=1; return r;
}
static const char *tostr(V v){
    switch(v.t){
    case T_UND:return "undefined"; case T_NUL:return "null"; case T_BOOL:return v.u.n?"true":"false";
    case T_NUM:return itos(v.u.n); case T_STR:return v.u.s; case T_DBL:{ char b[48]; int l=d_tostr(v.u.d,b); return sdup(b,l); }
    default:{ Obj *o=v.u.o; int f; V r=user_call(o,"toString",&f); if(f&&r.t!=T_OBJ)return tostr(r);
        switch(o->kind){
        case K_ARR:return arr_join(o,",");
        case K_FUN: return o->cls?"class { }":"function () { }";
        case K_NAT:return "function () { [native code] }";
        case K_ELEM:return "[object HTMLElement]";
        case K_MAP:return "[object Map]"; case K_SET:return "[object Set]"; case K_PROMISE:return "[object Promise]"; case K_GEN:return "[object Generator]";
        case K_DATE:return date_str(o,0);
        case K_RE:return re_str(o);
        }
        if(o->frozen==2){ Prop *m=lookup(o,"message"),*nm=lookup(o,"name"); const char *n=nm?tostr(nm->v):"Error",*ms=m?tostr(m->v):""; return ms[0]?scat(n,scat(": ",ms)):n; }
        return "[object Object]"; } }
}
/* object -> primitive (for + == < and Number()) */
static V toprim(V v){
    if(v.t!=T_OBJ)return v;
    int f; V r=user_call(v.u.o,"valueOf",&f); if(f&&r.t!=T_OBJ)return r;
    if(v.u.o->kind==K_DATE)return vdbl(*(double*)v.u.o->data);
    return vstr(tostr(v));
}
static double tod(V v){
    switch(v.t){
    case T_NUM:case T_BOOL:return (double)v.u.n; case T_DBL:return v.u.d; case T_NUL:return 0.0;
    case T_STR:{ const char *p=v.u.s; while(*p==' '||*p=='\t'||*p=='\n'||*p=='\r')p++; if(!*p)return 0.0;
        if(p[0]=='0'&&(p[1]=='x'||p[1]=='X')){ double r=0; for(p+=2;hexv(*p)>=0;p++)r=r*16+hexv(*p); return *p?d_nan():r; }
        const char *e; double d=d_strtod(p,&e); if(e==p)return d_nan(); while(*e==' '||*e=='\t'||*e=='\n'||*e=='\r')e++; return *e?d_nan():d; }
    case T_OBJ:{ V p=toprim(v); return p.t==T_OBJ?d_nan():tod(p); }
    default:return d_nan(); }
}
static s32 tonum(V v){ if(v.t==T_NUM||v.t==T_BOOL)return v.u.n; return satd(tod(v)); }
static V tonumv(V v){ if(v.t==T_NUM||v.t==T_DBL)return v; return vdbl(tod(v)); }
static s32 toint32v(V v){ if(v.t==T_NUM||v.t==T_BOOL)return v.u.n; return d_toint32(tod(v)); }
static int truthy(V v){
    switch(v.t){ case T_UND:case T_NUL:return 0; case T_BOOL:case T_NUM:return v.u.n!=0; case T_DBL:return v.u.d!=0.0&&!d_isnan(v.u.d); case T_STR:return v.u.s[0]!=0; default:return 1; }
}
static int seq(V a,V b){
    if(a.t!=b.t)return 0;
    switch(a.t){ case T_UND:case T_NUL:return 1; case T_BOOL:case T_NUM:return a.u.n==b.u.n; case T_DBL:return a.u.d==b.u.d; case T_STR:return a.u.s==b.u.s||!strcmp(a.u.s,b.u.s); default:return a.u.o==b.u.o; }
}
static int same_key(V a,V b){ return seq(a,b)||(a.t==T_DBL&&b.t==T_DBL&&d_isnan(a.u.d)&&d_isnan(b.u.d)); }
static int leq(V a,V b){
    if(a.t==b.t)return seq(a,b);
    int an=a.t==T_UND||a.t==T_NUL,bn=b.t==T_UND||b.t==T_NUL;
    if(an||bn)return an&&bn;
    if(a.t==T_OBJ)return leq(toprim(a),b);
    if(b.t==T_OBJ)return leq(a,toprim(b));
    return tod(a)==tod(b);
}
static const char *tyof(V v){
    switch(v.t){case T_UND:return "undefined";case T_BOOL:return "boolean";case T_NUM:case T_DBL:return "number";case T_STR:return v.u.s[0]==1&&v.u.s[1]=='@'?"symbol":"string";default:return is_fn(v)?"function":"object";}
}

/* ---------- environments ---------- */
static Env *free_env; static Var *free_var;
static Env *newenv(Env *up){ Env *e=free_env; if(e){free_env=e->up; memset(e,0,sizeof *e);} else e=amalloc(sizeof(Env)); e->up=up; return e; }
static void dropenv(Env *e){   /* only for environments no closure can have captured */
    if(jx==2)return;
    for(Var *v=e->vars;v;){ Var *n=v->next; v->next=free_var; free_var=v; v=n; }
    e->vars=NULL; e->up=free_env; free_env=e;
}
static int with_has(Obj *o,const char *k){ return o->kind==K_PROXY?px_has(o,vstr(k)):lookup(o,k)!=NULL; }
/* inside with(obj) a name may live on the object: hand out a write-through variable (cst==3, next = object) */
static Var *vfind(Env *e,const char *k){
    for(;e;e=e->up){
        for(Var *v=e->vars;v;v=v->next)if(v->k==k||!strcmp(v->k,k))return v;
        if(e->with&&!jx&&with_has(e->with,k)){ Var *t=amalloc(sizeof *t); t->k=k; t->v=getp(vobj(e->with),vstr(k)); t->cst=3; t->next=(Var*)e->with; return t; }
    }
    return NULL;
}
static Var *vlocal(Env *e,const char *k){ for(Var *v=e->vars;v;v=v->next)if(!strcmp(v->k,k))return v; return NULL; }
static Var *vadd(Env *e,const char *k,V v){ Var *x=free_var; if(x)free_var=x->next; else x=amalloc(sizeof(Var)); x->k=k;x->v=v;x->cst=0;x->next=e->vars;e->vars=x; return x; }
static void vdef(Env *e,const char *k,V v){ Var *x=vlocal(e,k); if(x){x->v=v;x->cst=0;} else vadd(e,k,v); }
static V vget(Env *e,const char *k){ Var *v=vfind(e,k); return v?v->v:UNDEF; }
static void declvar(Env *e,const char *k,V v,int kind){
    if(kind==0){ Var *x=vfind(e,k); if(x)x->v=v; else vdef(genv,k,v); return; }
    vdef(e,k,v); if(kind==2)vlocal(e,k)->cst=1;
}
static V lookup_name(const char *s,Env *e){
    Var *v=vfind(e,s); if(v)return v->v;
    if(!strcmp(s,"arguments")){ for(Env *f=e;f;f=f->up)if(f->isfn&&f->argv){ Obj *r=newarr(); r->inh=protos[P_ARRAY]; for(int i=0;i<f->argc;i++)apush(r,f->argv[i]); return vobj(r); } }
    Prop *p=pfindp(winobj,s); if(p)return pget(vobj(winobj),p);
    return thr(scat("ReferenceError: ",scat(s," is not defined")));
}
static Obj *mkarr(void){ Obj *o=newarr(); o->inh=protos[P_ARRAY]; return o; }
static Obj *mkobj(void){ Obj *o=newobj(K_OBJ); o->inh=protos[P_OBJECT]; return o; }

/* ---------- properties ---------- */
static int key_idx(V k){
    if(k.t==T_NUM)return k.u.n>=0?k.u.n:-1;
    if(k.t==T_STR){const char *s=k.u.s; if(!*s||(s[0]=='0'&&s[1]))return -1; int r=0,i=0; for(;s[i];i++){ if(s[i]<'0'||s[i]>'9'||i>8)return -1; r=r*10+(s[i]-'0'); } return r;}
    return -1;
}
static V mkmethod(const char *name){ Obj *o=newobj(K_NAT); o->nat=1; o->data=(void*)sdups(name); o->inh=protos[P_FUNCTION]; return vobj(o); }
static const char *lsp; static int lsn;
static int strlen_cached(const char *s){ if(s!=lsp){lsp=s;lsn=ulen(s);} return lsn; }
static V obj_tostring_fn(void);
static V getp(V b,V k){
    if(b.t==T_UND||b.t==T_NUL)return thr(scat("TypeError: Cannot read properties of ",scat(tostr(b),scat(" (reading '",scat(tostr(k),"')")))));
    int idx=key_idx(k);
    if(b.t==T_STR){
        if(idx>=0){ int L=strlen_cached(b.u.s); return idx<L?vstr(usub(b.u.s,idx,idx+1)):UNDEF; }
        const char *ks=tostr(k); if(!strcmp(ks,"length"))return vnum(strlen_cached(b.u.s));
        Prop *p=lookup(protos[P_STRING],ks); if(p)return pget(b,p);
        return has_method(b,ks)?mkmethod(ks):UNDEF;
    }
    if(b.t!=T_OBJ){ const char *ks=tostr(k); Prop *p=lookup(protos[P_NUMBER],ks); if(p)return pget(b,p); return has_method(b,ks)?mkmethod(ks):UNDEF; }
    Obj *o=b.u.o;
    if(o->kind==K_ARR&&idx>=0)return idx<o->len?o->a[idx]:UNDEF;
    if(o->kind==K_PROXY)return px_get(o,k,b);
    const char *ks=tostr(k);
    int f=0; V r=special_get(o,ks,&f); if(f)return r;
    Prop *p=o==protos[P_OBJECT]?pfindp(o,ks):lookup(o,ks); if(p)return pget(b,p);
    if(o==protos[P_OBJECT]&&!strcmp(ks,"toString"))return obj_tostring_fn();
    if(o->kind==K_NAT&&o->proto&&!strcmp(ks,"prototype"))return vobj(o->proto);
    if(o->kind==K_FUN||o->kind==K_NAT){
        if(!strcmp(ks,"prototype")&&o->kind==K_FUN)return vobj(get_proto(o));
        if(!strcmp(ks,"name"))return vstr(o->cls&&o->cls->s?o->cls->s:o->fn&&o->fn->s?o->fn->s:o->nat==1&&o->data?(const char*)o->data:"");
        if(!strcmp(ks,"length")){ int c=0; if(o->fn)for(Node *q=o->fn->a;q&&!q->a&&!q->n;q=q->next)c++; return vnum(c); }
    }
    if(!strcmp(ks,"constructor")){ int g=0; for(Obj *c=o;c&&g<32;c=c->inh,g++)if(c->kind==K_OBJ&&c->parent)return vobj(c->parent); }
    return has_method(b,ks)?mkmethod(ks):UNDEF;
}
static V setp(V b,V k,V v){
    if(b.t==T_UND||b.t==T_NUL)return thr("TypeError: Cannot set properties of undefined");
    if(b.t!=T_OBJ)return v;
    Obj *o=b.u.o; int idx=key_idx(k);
    if(o->frozen==1)return v;
    if(o->kind==K_PROXY){ px_set(o,k,v,b); return v; }
    if(o->kind==K_ARR){
        if(idx>=0){ if(idx>200000&&idx>o->len*2)return thr("RangeError: invalid array index"); while(o->len<=idx&&!jx)apush(o,UNDEF); if(idx<o->len)o->a[idx]=v; return v; }
        if(k.t==T_STR&&!strcmp(k.u.s,"length")){ int nl=tonum(v); if(nl<0)nl=0; if(nl>200000)return thr("RangeError: invalid array length"); if(nl<=o->len)o->len=nl; else while(o->len<nl&&!jx)apush(o,UNDEF); return v; }
    }
    const char *ks=tostr(k);
    if(o->kind==K_FUN&&v.t==T_OBJ&&!strcmp(ks,"prototype")){ o->proto=v.u.o; return v; }
    if(special_set(o,ks,v))return v;
    Prop *p=pfindp(o,ks);
    if(!p){ Prop *q=o->inh?lookup(o->inh,ks):NULL; if(q&&q->acc)p=q; }
    if(p&&p->acc){ if(p->set){ V a[1]={v}; callfn(vobj(p->set),b,a,1); } return v; }
    if(p)p->v=v; else paddp(o,ks)->v=v;
    return v;
}
static V delp(V b,V k){
    if(b.t!=T_OBJ||b.u.o->frozen==1)return vbool(1);
    Obj *o=b.u.o; int idx=key_idx(k);
    if(o->kind==K_PROXY)return px_del(o,k);
    if(o->kind==K_ARR&&idx>=0){ if(idx<o->len)o->a[idx]=UNDEF; return vbool(1); }
    pdel(o,tostr(k)); return vbool(1);
}

/* ---------- operators ---------- */
static V arith(int op,V a,V b){
    V x=tonumv(a),y=tonumv(b);
    if(x.t==T_NUM&&y.t==T_NUM){
        s32 p=x.u.n,q=y.u.n; long long r;
        switch(op){
        case O_ADD:r=(long long)p+q; goto fit;
        case O_SUB:r=(long long)p-q; goto fit;
        case O_MUL:r=(long long)p*q; goto fit;
        case O_DIV:if(q!=0&&!(p==(s32)0x80000000&&q==-1)&&p%q==0&&!(p==0&&q<0))return vnum(p/q); break;
        case O_MOD:if(q!=0){ if(q==-1)return vnum(0); s32 m=p%q; if(m==0&&p<0)break; return vnum(m); } break;
        }
        goto dbl;
        fit: if(r>=-2147483648LL&&r<=2147483647LL)return vnum((s32)r); return vdbl((double)r);
    }
dbl:;
    double dx=tod(x),dy=tod(y),dr;
    switch(op){
    case O_ADD:dr=dx+dy; break; case O_SUB:dr=dx-dy; break; case O_MUL:dr=dx*dy; break; case O_DIV:dr=dx/dy; break;
    case O_MOD:dr=m_fmod(dx,dy); break; default:dr=m_pow(dx,dy); break; }
    return vdbl(dr);
}
static int instance_of(V a,V b){
    if(!is_fn(b)){ thr("TypeError: Right-hand side of 'instanceof' is not callable"); return 0; }
    if(a.t!=T_OBJ)return 0;
    Obj *pr=b.u.o->proto; if(!pr)return 0;
    if(pr==protos[P_OBJECT])return 1;
    int g=0; for(Obj *o=a.u.o->inh;o&&g<64;o=o->inh,g++)if(o==pr)return 1;
    return 0;
}
static V binop(int op,V a,V b){
    switch(op){
    case O_ADD: if(a.t==T_OBJ)a=toprim(a); if(b.t==T_OBJ)b=toprim(b); if(a.t==T_STR||b.t==T_STR)return vstr(scat(tostr(a),tostr(b))); return arith(op,a,b);
    case O_SUB: case O_MUL: case O_DIV: case O_MOD: case O_POW: return arith(op,a,b);
    case O_BAND: return vnum(toint32v(a)&toint32v(b));
    case O_BOR: return vnum(toint32v(a)|toint32v(b));
    case O_XOR: return vnum(toint32v(a)^toint32v(b));
    case O_SHL: return vnum((s32)((u32)toint32v(a)<<(toint32v(b)&31)));
    case O_SHR: return vnum(toint32v(a)>>(toint32v(b)&31));
    case O_USHR: return vdbl((double)((u32)toint32v(a)>>(toint32v(b)&31)));
    case O_EQ: return vbool(leq(a,b)); case O_NE: return vbool(!leq(a,b));
    case O_SEQ: return vbool(seq(a,b)); case O_SNE: return vbool(!seq(a,b));
    case O_LT: case O_GT: case O_LE: case O_GE:{
        if(a.t==T_OBJ)a=toprim(a); if(b.t==T_OBJ)b=toprim(b);
        int c; if(a.t==T_STR&&b.t==T_STR)c=strcmp(a.u.s,b.u.s);
        else if(a.t==T_NUM&&b.t==T_NUM){ c=a.u.n<b.u.n?-1:a.u.n>b.u.n?1:0; }
        else{ double x=tod(a),y=tod(b); if(d_isnan(x)||d_isnan(y))return vbool(0); c=x<y?-1:x>y?1:0; }
        return vbool(op==O_LT?c<0:op==O_GT?c>0:op==O_LE?c<=0:c>=0);}
    case O_IN:{
        if(b.t!=T_OBJ)return thr("TypeError: cannot use 'in' operator");
        Obj *o=b.u.o; int idx=key_idx(a);
        if(o->kind==K_PROXY)return vbool(px_has(o,a));
        if(o->kind==K_ARR&&idx>=0)return vbool(idx<o->len);
        const char *k=tostr(a); if(lookup(o,k)||(o->kind==K_FUN&&!strcmp(k,"prototype")))return vbool(1);
        int f=0; V r=special_get(o,k,&f); return vbool(f&&r.t!=T_UND); }
    case O_INSTOF: return vbool(instance_of(a,b));
    }
    return UNDEF;
}

/* ---------- calls ---------- */
static V *grow(V *arr,int cnt,int *cap){ V *na=amalloc((u32)*cap*2*sizeof(V)); memcpy(na,arr,(u32)cnt*sizeof(V)); *cap*=2; return na; }
/* argument list -> array; uses the caller's buffer of 6 when it fits */
static int evargs(Node *l,Env *e,V **out,V *buf){
    int cnt=0,cap=6; V *arr=buf;
    for(;l;l=l->next){
        if(l->t==N_SPREAD){
            V s=ev(l->a,e); if(jx)return 0;
            V *it; int n=to_list(s,&it); if(jx)return 0;
            for(int i=0;i<n&&!jx;i++){ if(cnt>=cap){ if(!bigok((u32)cap*2*sizeof(V)))break; arr=grow(arr,cnt,&cap); } arr[cnt++]=it[i]; }
            continue;
        }
        V v=ev(l,e); if(jx)return 0;
        if(cnt>=cap)arr=grow(arr,cnt,&cap);
        arr[cnt++]=v;
    }
    *out=arr; return cnt;
}
static V run_body(Obj *o,V thisv,V *args,int argc){
    Node *fn=o->fn; Env *e=newenv(o->env); e->isfn=1;
    int closures=fn->fl&F_CLOSURES;
    if(fn->n==0){
        vadd(e,"this",thisv);
        if(o->home)vadd(e,"%home",vobj(o->home));
        if(o->cls)vadd(e,"%class",vobj(o));
        if(fn->s&&!(fn->fl&F_METHOD)&&!o->cls)vadd(e,fn->s,vobj(o));    /* named function expression */
        if(closures&&argc){ V *c=amalloc((u32)argc*sizeof(V)); memcpy(c,args,(u32)argc*sizeof(V)); e->argv=c; } else e->argv=args;
        e->argc=argc;
    }
    int i=0;
    for(Node *p=fn->a;p;p=p->next,i++){
        V v;
        if(p->n==1){ Obj *r=mkarr(); for(int j=i;j<argc;j++)apush(r,args[j]); v=vobj(r); }
        else { v=i<argc?args[i]:UNDEF; if(v.t==T_UND&&p->a){ v=ev(p->a,e); if(jx)return UNDEF; } }
        vdef(e,p->s,v);
        for(Node *d=p->b;d;d=d->next){ V x=d->a?ev(d->a,e):UNDEF; if(jx)return UNDEF; vdef(e,d->s,x); }
    }
    for(Node *h=fn->hoist;h;h=h->next)if(!vlocal(e,h->s))vadd(e,h->s,UNDEF);
    V r=UNDEF;
    if(fn->n==2)r=ev(fn->b,e);
    else{ int c=exec_list(fn->b->a,e); if(c==3){ r=retv; retv=UNDEF; } }
    if(!closures&&!jx)dropenv(e);
    return r;
}
static V callfn(V f,V thisv,V *args,int argc){
    if(jx)return UNDEF;
    if(!is_fn(f))return thr("TypeError: not a function");
    Obj *o=f.u.o;
    if(o->kind==K_NAT)return callnat(o,thisv,args,argc);
    if(o->cls)return thr("TypeError: Class constructor cannot be invoked without 'new'");
    if(depth>=MAXDEPTH||!stk()){ jx=2; exv=vstr("RangeError: Maximum call stack size exceeded"); return UNDEF; }
    if(o->fn->fl&(F_ASYNC|F_GEN))return start_coroutine(o,thisv,args,argc,o->fn->fl&F_GEN);
    depth++; V r=run_body(o,thisv,args,argc); depth--; return r;
}

/* ---------- classes ---------- */
static const char *member_key(Node *m,Env *e){ if(!m->b)return m->s; V k=ev(m->b,e); return tostr(k); }
static void init_fields(Obj *F,V thisv){
    if(!F->cls)return;
    for(Node *m=F->cls->b;m&&!jx;m=m->next){
        if(m->op!=3||m->n)continue;
        Env *e=newenv(F->env); e->isfn=1; vadd(e,"this",thisv); vadd(e,"%home",vobj(F->home));
        const char *k=member_key(m,e); V v=m->a?ev(m->a,e):UNDEF; if(jx)return;
        setp(thisv,vstr(k),v);
    }
}
/* run constructor F on an existing object */
static V init_on(Obj *F,V thisv,V *a,int ac){
    if(F->kind==K_NAT){           /* built-in parent (Error, Map, Array ...): adopt its internals */
        V r=callnat(F,vbool(1),a,ac);
        if(!jx&&r.t==T_OBJ&&thisv.t==T_OBJ){ Obj *s=r.u.o,*d=thisv.u.o;
            d->kind=s->kind; d->a=s->a; d->len=s->len; d->cap=s->cap; d->data=s->data; if(s->frozen==2)d->frozen=2;
            for(Prop *p=s->props;p;p=p->next)if(strcmp(p->k,"name"))pset(d,p->k,p->v); }
        return UNDEF;
    }
    if(depth>=MAXDEPTH||!stk()){ jx=2; exv=vstr("RangeError: Maximum call stack size exceeded"); return UNDEF; }
    V r=UNDEF; depth++;
    if(F->cls){
        if(F->parent){ if(F->fn)r=run_body(F,thisv,a,ac); else { init_on(F->parent,thisv,a,ac); if(!jx)init_fields(F,thisv); } }
        else { init_fields(F,thisv); if(F->fn&&!jx)r=run_body(F,thisv,a,ac); }
    } else r=run_body(F,thisv,a,ac);
    depth--; return r;
}
static V construct(V f,V *a,int ac){
    if(!is_fn(f))return thr("TypeError: not a constructor");
    Obj *F=f.u.o;
    if(F->kind==K_NAT)return callnat(F,vbool(1),a,ac);
    if(!F->cls&&(F->fn->n||(F->fn->fl&(F_ASYNC|F_GEN|F_METHOD))))return thr("TypeError: not a constructor");
    Obj *o=newobj(K_OBJ); o->inh=get_proto(F);
    V r=init_on(F,vobj(o),a,ac); CK; return r.t==T_OBJ?r:vobj(o);
}
static V mkfunc(Node *n,Env *e){
    Obj *o=newobj(K_FUN); o->fn=n; o->env=e; o->inh=protos[P_FUNCTION];
    return vobj(o);
}
static V mkclass(Node *n,Env *e){
    Env *ce=newenv(e); V parent=UNDEF;
    if(n->a){ parent=ev(n->a,e);CK; if(!is_fn(parent))return thr("TypeError: Class extends value is not a constructor"); }
    Obj *F=newobj(K_FUN); F->cls=n; F->fn=n->c; F->env=ce; F->inh=protos[P_FUNCTION];
    Obj *pr=get_proto(F); pr->inh=protos[P_OBJECT]; F->home=pr;
    if(n->a){ F->parent=parent.u.o; F->inh=parent.u.o; pr->inh=get_proto(parent.u.o); }
    if(n->s)vadd(ce,n->s,vobj(F));
    for(Node *m=n->b;m&&!jx;m=m->next){
        Obj *t=m->n?F:pr;
        if(m->op==4){ V fv=mkfunc(m->a,ce); fv.u.o->home=F; callfn(fv,vobj(F),NULL,0); continue; }
        if(m->op==3){
            if(!m->n)continue;
            Env *fe=newenv(ce); fe->isfn=1; vadd(fe,"this",vobj(F)); vadd(fe,"%home",vobj(F));
            const char *k=member_key(m,fe); V v=m->a?ev(m->a,fe):UNDEF; CK; pset(F,k,v);
            continue;
        }
        const char *k=member_key(m,ce);CK;
        V fv=mkfunc(m->a,ce); fv.u.o->home=t;
        if(m->op)defacc(t,k,fv,m->op==2); else pset(t,k,fv);
    }
    return vobj(F);
}

/* ---------- expressions ---------- */
static int lv_prep(Node *t,Env *e,V *base,V *key){
    if(t->t==N_IDENT)return 0;
    if(t->a->t==N_SUPER){ *base=vget(e,"this"); }
    else { *base=ev(t->a,e); if(jx)return -1; }
    if(t->t==N_MEMBER)*key=vstr(t->s); else{ *key=ev(t->b,e); if(jx)return -1; }
    return 1;
}
static V lv_get(Node *t,Env *e,int kind,V base,V key){
    if(kind==0)return lookup_name(t->s,e);
    return getp(base,key);
}
static V lv_set(Node *t,Env *e,int kind,V base,V key,V v){
    if(kind==0){
        Var *x=vfind(e,t->s);
        if(x){ if(x->cst==3){ setp(vobj((Obj*)x->next),vstr(t->s),v); return v; } if(x->cst)return thr("TypeError: Assignment to constant variable."); x->v=v; }
        else vdef(genv,t->s,v);
        return v;
    }
    setp(base,key,v); return v;
}
static V super_get(Env *e,V key){
    Var *h=vfind(e,"%home"); if(!h||h->v.t!=T_OBJ)return thr("SyntaxError: 'super' keyword unexpected here");
    Obj *base=h->v.u.o->inh; const char *k=tostr(key);
    Prop *p=base?lookup(base,k):NULL; if(p)return pget(vget(e,"this"),p);
    return has_method(vget(e,"this"),k)?mkmethod(k):UNDEF;
}
static V callm(V b,V key,V *a,int ac,const char *what){
    const char *k=tostr(key);
    if(b.t==T_UND||b.t==T_NUL)return thr(scat("TypeError: Cannot read properties of ",scat(tostr(b),scat(" (reading '",scat(k,"')")))));
    Obj *o=b.t==T_OBJ?b.u.o:NULL;
    if(o&&o->kind==K_ARR){ int i=key_idx(key); if(i>=0&&i<o->len&&is_fn(o->a[i]))return callfn(o->a[i],b,a,ac); }
    Obj *look=o?o:b.t==T_STR?protos[P_STRING]:protos[P_NUMBER];
    Prop *p=lookup(look,k);
    if(p){ V m=pget(b,p);CK; if(is_fn(m))return callfn(m,b,a,ac); }
    if(o&&o->kind==K_WIN){ Var *v=vfind(genv,k); if(v&&is_fn(v->v))return callfn(v->v,b,a,ac); }
    int f=0; V r=builtin_method(b,k,a,ac,&f); if(f||jx)return r;
    if(o&&(o->kind==K_ELEM||o->kind==K_DOC||o->kind==K_WIN||o->kind==K_STYLE))return UNDEF;   /* unknown DOM call: ignore */
    return thr(scat("TypeError: ",scat(k," is not a function")));
}
static V ev(Node *n,Env *e){
    if(jx)return UNDEF;
    if(oom){ jx=2; return UNDEF; }
    if(++steps>MAXSTEPS){ jx=2; exv=vstr("script is too slow (step limit)"); return UNDEF; }
    if(!stk())return UNDEF;
    switch(n->t){
    case N_NUM:return n->op?vdbl(n->dv):vnum(n->n);
    case N_STR:return vstr(n->s);
    case N_LIT:{ if(n->n==T_BOOL)return vbool(n->op); if(n->n==T_NUL)return vnull(); return UNDEF; }
    case N_IDENT:{ Var *v=vfind(e,n->s); if(v)return v->v; return lookup_name(n->s,e); }
    case N_THIS:{ Var *v=vfind(e,"this"); return v?v->v:vobj(winobj); }
    case N_TPL:{ SB b={0}; for(Node *p=n->a;p;p=p->next){ V v=ev(p,e);CK; sbs(&b,tostr(v)); CK; } return vstr(sbstr(&b)); }
    case N_RE:return re_new(n->s,n->lbl,n);
    case N_ARR:{ Obj *o=mkarr(); V buf[6],*av; int c=evargs(n->a,e,&av,buf);CK; for(int i=0;i<c;i++)apush(o,av[i]); return vobj(o); }
    case N_OBJ:{ Obj *o=mkobj();
        for(Node *p=n->a;p;p=p->next){
            if(p->op==9){ V s=ev(p->a,e);CK;
                if(s.t==T_OBJ){ Obj *so=s.u.o; if(so->kind==K_ARR)for(int i=0;i<so->len;i++)pset(o,itos(i),so->a[i]); for(Prop *q=so->props;q;q=q->next){ if(q->hide)continue; V v=pget(s,q);CK; pset(o,q->k,v); } }
                else if(s.t==T_STR){ int L=ulen(s.u.s); for(int i=0;i<L&&!jx;i++)pset(o,itos(i),vstr(usub(s.u.s,i,i+1))); }
                continue; }
            const char *k=member_key(p,e);CK; V v=ev(p->a,e);CK;
            if(p->a->t==N_FUNC&&(p->a->fl&F_METHOD))v.u.o->home=o;
            if(p->op)defacc(o,k,v,p->op==2); else pset(o,k,v);
        }
        return vobj(o); }
    case N_OBJREST:{ V s=ev(n->a,e);CK; Obj *o=mkobj();
        if(s.t==T_OBJ)for(Prop *q=s.u.o->props;q;q=q->next){ int skip=0; for(Node *x=n->b;x;x=x->next)if(!strcmp(x->s,q->k))skip=1; if(!skip){ V v=pget(s,q);CK; pset(o,q->k,v); } }
        return vobj(o); }
    case N_TOARR:{ V s=ev(n->a,e);CK; if(s.t==T_OBJ&&s.u.o->kind==K_ARR)return s; if(s.t==T_UND||s.t==T_NUL)return thr("TypeError: value is not iterable");
        V *it; int c=to_list(s,&it);CK; Obj *o=mkarr(); for(int i=0;i<c;i++)apush(o,it[i]); return vobj(o); }
    case N_DASSIGN:{ V s=ev(n->b,e);CK; V *it; int c=to_list(s,&it);CK;
        V *vals=amalloc((u32)(c+1)*sizeof(V)); memcpy(vals,it,(u32)c*sizeof(V));
        int i=0; for(Node *t=n->a->a;t;t=t->next,i++){
            if(t->t==N_LIT)continue;
            Node *tg=t; V v=i<c?vals[i]:UNDEF;
            if(t->t==N_SPREAD){ tg=t->a; Obj *r=mkarr(); for(int j=i;j<c;j++)apush(r,vals[j]); v=vobj(r); }
            if(!lvalue(tg))return thr("SyntaxError: invalid destructuring target");
            V base=UNDEF,key=UNDEF; int kind=lv_prep(tg,e,&base,&key); if(kind<0)return UNDEF; lv_set(tg,e,kind,base,key,v);CK;
        }
        return s; }
    case N_IMPORT:return mod_import(n->s,e);
    case N_DYNIMPORT:{ V s=ev(n->a,e);CK; return mod_dynimport(s,e); }
    case N_META:return mod_meta(e);
    case N_TAGGED:{
        Node *c=n->a; V thisv=UNDEF,f;
        if(c->t==N_MEMBER||c->t==N_INDEX){ thisv=ev(c->a,e);CK; V k=c->t==N_MEMBER?vstr(c->s):ev(c->b,e);CK; f=getp(thisv,k);CK; } else { f=ev(c,e);CK; }
        Obj *s=mkarr(),*raw=mkarr(); V av[24]; int ac=1,i=0;
        for(Node *p=n->b->a;p;p=p->next,i++){ V v=ev(p,e);CK; if(i&1){ if(ac<24)av[ac++]=v; } else apush(s,v); }
        for(Node *p=n->b->b;p;p=p->next)apush(raw,vstr(p->s));
        pset(s,"raw",vobj(raw)); av[0]=vobj(s); return callfn(f,thisv,av,ac); }
    case N_FUNC:return mkfunc(n,e);
    case N_CLASS:return mkclass(n,e);
    case N_SUPER:return thr("SyntaxError: 'super' keyword unexpected here");
    case N_AWAIT:{ V v=ev(n->a,e);CK; return js_await(v); }
    case N_YIELD:{ V v=n->a?ev(n->a,e):UNDEF;CK; return js_yield(v,n->n); }
    case N_SEQ:{ ev(n->a,e);CK; return ev(n->b,e); }
    case N_UN:{
        if(n->op==U_TYPEOF){ if(n->a->t==N_IDENT&&!vfind(e,n->a->s)&&!pfindp(winobj,n->a->s))return vstr("undefined"); V v=ev(n->a,e);CK; return vstr(tyof(v)); }
        if(n->op==U_DELETE){
            Node *t=n->a; if(t->t==N_MEMBER||t->t==N_INDEX){ V b=ev(t->a,e);CK; V k=t->t==N_MEMBER?vstr(t->s):ev(t->b,e);CK; return delp(b,k); }
            return vbool(1); }
        V v=ev(n->a,e);CK;
        switch(n->op){ case U_NOT:return vbool(!truthy(v)); case U_NEG:{ V nv=tonumv(v); if(nv.t==T_NUM&&nv.u.n!=(s32)0x80000000&&nv.u.n!=0)return vnum(-nv.u.n); return vdbl(-tod(nv)); } case U_POS:return tonumv(v); case U_BNOT:return vnum(~toint32v(v)); case U_VOID:return UNDEF; }
        return UNDEF; }
    case N_BIN:{
        V a=ev(n->a,e);CK; V b=ev(n->b,e);CK; return binop(n->op,a,b); }
    case N_LOGIC:{
        V a=ev(n->a,e);CK;
        if(n->op==O_AND)return truthy(a)?ev(n->b,e):a;
        if(n->op==O_OR)return truthy(a)?a:ev(n->b,e);
        return (a.t==T_UND||a.t==T_NUL)?ev(n->b,e):a; }
    case N_COND:{ V c=ev(n->a,e);CK; return truthy(c)?ev(n->b,e):ev(n->c,e); }
    case N_ASSIGN:{
        Node *t=n->a; V base=UNDEF,key=UNDEF; int kind=lv_prep(t,e,&base,&key); if(kind<0)return UNDEF;
        if(n->op==0){ V r=ev(n->b,e);CK; return lv_set(t,e,kind,base,key,r); }
        V cur=lv_get(t,e,kind,base,key);CK;
        if(n->op==O_AND){ if(!truthy(cur))return cur; V r=ev(n->b,e);CK; return lv_set(t,e,kind,base,key,r); }
        if(n->op==O_OR){ if(truthy(cur))return cur; V r=ev(n->b,e);CK; return lv_set(t,e,kind,base,key,r); }
        if(n->op==O_NC){ if(cur.t!=T_UND&&cur.t!=T_NUL)return cur; V r=ev(n->b,e);CK; return lv_set(t,e,kind,base,key,r); }
        V rhs=ev(n->b,e);CK; V r=binop(n->op,cur,rhs);CK; return lv_set(t,e,kind,base,key,r); }
    case N_UPD:{
        Node *t=n->a; if(!lvalue(t))return thr("SyntaxError: invalid increment target");
        V base=UNDEF,key=UNDEF; int kind=lv_prep(t,e,&base,&key); if(kind<0)return UNDEF;
        V cur=lv_get(t,e,kind,base,key);CK; V old=tonumv(cur); V nv=arith(n->op>0?O_ADD:O_SUB,old,vnum(1));
        lv_set(t,e,kind,base,key,nv); return n->n?nv:old; }
    case N_MEMBER: case N_INDEX:{
        if(n->a->t==N_SUPER){ V k=n->t==N_MEMBER?vstr(n->s):ev(n->b,e);CK; return super_get(e,k); }
        V b=ev(n->a,e);CK; if(n->n&&(b.t==T_UND||b.t==T_NUL))return UNDEF;
        V k=n->t==N_MEMBER?vstr(n->s):ev(n->b,e);CK; return getp(b,k); }
    case N_CALL:{
        Node *c=n->a; V buf[6],*av=buf; int ac;
        if(c->t==N_SUPER){
            Var *cv=vfind(e,"%class"); if(!cv||!cv->v.u.o->parent)return thr("SyntaxError: 'super' keyword unexpected here");
            Obj *F=cv->v.u.o; V self=vget(e,"this"); ac=evargs(n->b,e,&av,buf);CK;
            init_on(F->parent,self,av,ac);CK; init_fields(F,self); return self; }
        if(c->t==N_MEMBER||c->t==N_INDEX){
            if(c->a->t==N_SUPER){ V k=c->t==N_MEMBER?vstr(c->s):ev(c->b,e);CK; V m=super_get(e,k);CK; ac=evargs(n->b,e,&av,buf);CK; return callfn(m,vget(e,"this"),av,ac); }
            V b=ev(c->a,e);CK; if(c->n&&(b.t==T_UND||b.t==T_NUL))return UNDEF;
            V k=c->t==N_MEMBER?vstr(c->s):ev(c->b,e);CK;
            if(n->n&&b.t!=T_UND&&b.t!=T_NUL){ V m=getp(b,k);CK; if(m.t==T_UND||m.t==T_NUL)return UNDEF; }
            ac=evargs(n->b,e,&av,buf);CK; return callm(b,k,av,ac,c->s);
        }
        V f=ev(c,e);CK; if(n->n&&(f.t==T_UND||f.t==T_NUL))return UNDEF; ac=evargs(n->b,e,&av,buf);CK;
        if(!is_fn(f))return thr(scat("TypeError: ",scat(c->t==N_IDENT?c->s:"expression"," is not a function")));
        return callfn(f,UNDEF,av,ac); }
    case N_NEW:{
        V f=ev(n->a,e);CK; V buf[6],*av=buf; int ac=evargs(n->b,e,&av,buf);CK;
        return construct(f,av,ac); }
    case N_SPREAD:return ev(n->a,e);
    }
    return UNDEF;
}

/* ---------- statements ---------- */
static int exec_list(Node *l,Env *e){
    for(Node *s=l;s;s=s->next){ Node *x=s->t==S_EXPORT&&s->a?s->a:s; if(x->t==S_FUNC)vdef(e,x->s,mkfunc(x->a,e)); }
    for(;l;l=l->next){ int c=ex(l,e); if(c)return c; }
    return 0;
}
/* what a loop does with the result of its body: 0 go on, 1 leave the loop, else return it */
static int loopctl(Node *n,int r){
    if(r==1||r==2){ if(blabel&&(!n->lbl||strcmp(blabel,n->lbl)))return r+10; blabel=NULL; return r==1?1:0; }
    return r;
}
static void copyenv(Env *d,Env *s){ for(Var *v=s->vars;v;v=v->next)vadd(d,v->k,v->v)->cst=v->cst; }
static int ex(Node *n,Env *e){
    if(jx)return 4;
    switch(n->t){
    case S_EMPTY:case S_FUNC:return 0;
    case S_EXPR: ev(n->a,e); return jx?4:0;
    case S_WITH:{ V o=ev(n->a,e); if(jx)return 4; if(o.t!=T_OBJ)return ex(n->d,e); Env *we=newenv(e); we->with=o.u.o; return ex(n->d,we); }
    case S_EXPORT:{
        if(n->a){ int r=ex(n->a,e); if(r)return r; }
        V imp=UNDEF; if(n->c){ imp=ev(n->c,e); if(jx)return 4; }
        V ex_=vget(e,"%exports"); if(ex_.t!=T_OBJ)return 0;
        if(n->n&&imp.t==T_OBJ)for(Prop *q=imp.u.o->props;q;q=q->next)if(strcmp(q->k,"default"))pset(ex_.u.o,q->k,q->v);
        for(Node *p=n->b;p;p=p->next){ V v=!n->c?vget(e,p->s):p->s?getp(imp,vstr(p->s)):imp; if(jx)return 4; pset(ex_.u.o,p->lbl,v); }
        return 0; }
    case S_VAR:
        for(Node *d=n->a;d;d=d->next){
            if(d->a){ V v=ev(d->a,e); if(jx)return 4; if(v.t==T_OBJ&&v.u.o->kind==K_FUN&&d->a->t==N_FUNC&&!d->a->s)d->a->s=d->s; declvar(e,d->s,v,d->n); }
            else if(d->n)declvar(e,d->s,UNDEF,d->n==2?1:d->n);
            else if(!vfind(e,d->s))vdef(genv,d->s,UNDEF);
        }
        return 0;
    case S_BLOCK:{
        if(!n->n)return exec_list(n->a,e);
        Env *be=newenv(e); int r=exec_list(n->a,be); if(!(n->fl&F_CLOSURES)&&!jx)dropenv(be); return r; }
    case S_LABEL:{ int r=ex(n->d,e); if(r==1&&blabel&&!strcmp(blabel,n->s)){blabel=NULL;return 0;} return r; }
    case S_IF:{ V c=ev(n->a,e); if(jx)return 4; if(truthy(c))return ex(n->b,e); if(n->c)return ex(n->c,e); return 0; }
    case S_WHILE:
        for(;;){ V c=ev(n->a,e); if(jx)return 4; if(!truthy(c))break; int r=loopctl(n,ex(n->d,e)); if(r==1)break; if(r)return r>10?r-10:r; }
        return 0;
    case S_DO:
        for(;;){ int r=loopctl(n,ex(n->d,e)); if(r==1)break; if(r)return r>10?r-10:r; V c=ev(n->a,e); if(jx)return 4; if(!truthy(c))break; }
        return 0;
    case S_FOR:{
        Env *le=n->n?newenv(e):e;
        if(n->a){ int r=ex(n->a,le); if(r)return r; }
        int fresh=n->n&&(n->fl&F_CLOSURES);      /* closures see a new binding each iteration */
        Env *ie=le; if(fresh){ ie=newenv(e); copyenv(ie,le); }
        for(;;){
            if(n->b){ V c=ev(n->b,ie); if(jx)return 4; if(!truthy(c))break; }
            int r=loopctl(n,ex(n->d,ie)); if(r==1)break; if(r)return r>10?r-10:r;
            if(fresh){ Env *ne=newenv(e); copyenv(ne,ie); ie=ne; }
            if(n->c){ ev(n->c,ie); if(jx)return 4; }
        }
        if(n->n&&!fresh&&!(n->fl&F_CLOSURES))dropenv(le);
        return 0; }
    case S_FORIN:{
        V it=ev(n->a,e); if(jx)return 4;
        int cnt=0; V *items=NULL;
        if(it.t==T_UND||it.t==T_NUL){ if(n->n){ thr("TypeError: value is not iterable"); return 4; } return 0; }
        Obj *gen=n->n&&it.t==T_OBJ&&it.u.o->kind==K_GEN?it.u.o:NULL;
        if(gen)cnt=0x7fffffff;
        else if(n->n){ cnt=to_list(it,&items); if(jx)return 4; }
        else if(it.t==T_OBJ){ Obj *o=it.u.o; Obj *r=newarr();
            if(o->kind==K_ARR)for(int i=0;i<o->len;i++)apush(r,vstr(itos(i)));
            else if(o->kind==K_PROXY){ V l=own_list(it,0); if(l.t==T_OBJ)for(int i=0;i<l.u.o->len;i++)apush(r,l.u.o->a[i]); }
            for(Prop *p=o->props;p;p=p->next)if(!p->hide&&p->k[0]!=1&&o->kind!=K_PROXY)apush(r,vstr(p->k));
            cnt=r->len; items=r->a; }
        int lexical=n->op&&n->d;
        for(int i=0;i<cnt;i++){
            Env *ie=e; V item;
            if(gen){ if(++steps>MAXSTEPS){jx=2;exv=vstr("script is too slow (step limit)");return 4;} if(!gen_step(gen,UNDEF,0,&item))return jx?4:0; } else item=items[i];
            if(lexical){ ie=newenv(e); vadd(ie,n->s,item); }
            else { Var *x=vfind(e,n->s); if(x)x->v=item; else vdef(genv,n->s,item); }
            int r=loopctl(n,ex(n->d,ie)); if(r==1)break; if(r)return r>10?r-10:r;
        }
        return 0; }
    case S_RET: retv=n->a?ev(n->a,e):UNDEF; return jx?4:3;
    case S_BRK:blabel=n->s;return 1;
    case S_CONT:blabel=n->s;return 2;
    case S_THROW:{ V v=ev(n->a,e); if(jx)return 4; exv=v; jx=1; return 4; }
    case S_TRY:{
        int c=ex(n->a,e);
        if(jx==1&&n->b){ jx=0; Env *ce=e; if(n->s){ ce=newenv(e); vadd(ce,n->s,exv); } c=ex(n->b,ce); }
        if(n->c&&jx!=2){ int sj=jx; V sx=exv,sr=retv; const char *sl=blabel; jx=0; int c2=ex(n->c,e); if(c2)c=c2; else{ jx=sj; exv=sx; retv=sr; blabel=sl; } }
        return jx?4:c; }
    case S_SWITCH:{
        V d=ev(n->a,e); if(jx)return 4;
        Env *se=newenv(e); Node *start=NULL;
        for(Node *c=n->b;c&&!start;c=c->next){ if(c->a){ V t=ev(c->a,se); if(jx)return 4; if(seq(d,t))start=c; } }
        if(!start)for(Node *c=n->b;c;c=c->next)if(!c->a){start=c;break;}
        for(Node *c=start;c;c=c->next){ int r=exec_list(c->b,se); if(r==1&&!blabel)return 0; if(r)return r; }
        return 0; }
    default: ev(n,e); return jx?4:0;
    }
}
