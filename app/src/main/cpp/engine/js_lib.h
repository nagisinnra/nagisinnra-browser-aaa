/* js_lib.h - built-in library, Promise / async / generators (included by js.c) */
static V dom_get(Obj *o,const char *k,int *f); static int dom_set(Obj *o,const char *k,V v);
static V dom_method(Obj *o,const char *k,V *a,int ac,int *f); static int dom_has(Obj *o,const char *k);
static void report(const char *what);
#define ARG(i) ((i)<ac?a[i]:UNDEF)
enum{NF_METHOD=1,NF_BOUND,NF_LOG,NF_WRITE,NF_WRITELN,NF_PARSEINT,NF_PARSEFLOAT,NF_STRING,NF_NUMBER,NF_BOOLEAN,NF_ISNAN,NF_ISFINITE,NF_NISNAN,NF_NISFINITE,NF_NISSAFE,NF_ISINT,
     NF_ABS,NF_MIN,NF_MAX,NF_POW,NF_SIGN,NF_RANDOM,NF_HYPOT,NF_IMUL,NF_CLZ32,NF_MATH1,
     NF_KEYS,NF_VALUES,NF_ENTRIES,NF_FROMENTRIES,NF_ASSIGN,NF_FREEZE,NF_ISFROZEN,NF_CREATE,NF_GETPROTO,NF_SETPROTO,NF_DEFPROP,NF_OWNNAMES,NF_OBJECT,
     NF_ARRAY,NF_ISARR,NF_ARRFROM,NF_ARROF,NF_STRINGIFY,NF_PARSEJSON,NF_SETTIMEOUT,NF_CLEARTIMER,NF_NOP,NF_NOW,NF_PERFNOW,NF_ALERT,NF_CONFIRM,NF_PROMPT,
     NF_ERROR,NF_DATE,NF_DATEUTC,NF_DATEPARSE,NF_FROMCHAR,NF_MAP,NF_SET,NF_REGEXP,NF_PROMISE,NF_RESOLVER,NF_REJECTER,NF_PRESOLVE,NF_PREJECT,NF_ALL,NF_ALLSETTLED,NF_RACE,NF_ANY,NF_ALLSTEP,
     NF_SETINTERVAL,NF_PREVENT,NF_STOPPROP,NF_STORE,NF_QMICRO,NF_ENCURIC,NF_ENCURI,NF_DECURI,NF_FETCH,NF_CLONE,NF_FUNCTION,NF_EVAL,NF_PROXY,NF_PROXYFN,NF_GOPD,NF_UPGRADE,NF_SETHREF,NF_WS,NF_RECT,NF_CANVAS,NF_RAF,NF_OBJTOSTR,NF_ARRNEXT};
static Obj *mkiter(Obj *a);
static Node *parse_code(const char *src); static void sethref(const char *u);
static Obj *mknat(int id){ Obj *o=newobj(K_NAT); o->nat=id; o->inh=protos[P_FUNCTION]; return o; }
static V natdata(int id,void *d){ Obj *o=mknat(id); o->data=d; return vobj(o); }
static V obj_tostring_fn(void){ return vobj(mknat(NF_OBJTOSTR)); }
/* arrays returned by keys()/values()/entries()/matchAll() also answer next() */
static Obj *mkiter(Obj *a){ pset(a,"next",vobj(mknat(NF_ARRNEXT))); pfindp(a,"next")->hide=1; pset(a,"\x01i",vnum(0)); return a; }

/* ---------- Promise and the event loop ---------- */
typedef struct Coro Coro;
static int page_mode; static char alert_buf[160];
typedef struct FReq { int id,sent; const char *url,*method,*body,*hdr; Obj *prom; struct FReq *next; } FReq;
static FReq *freqs; static int freq_seq;
typedef struct { char k[96],v[384]; u8 used; } Store;
static Store store[64];
typedef struct React { V onf,onr; Obj *next; Coro *co; struct React *n; int fin; } React;
typedef struct { int state,locked,handled; V val; React *head,*tail; } Prom;
typedef struct Task { React r; int state; V val; struct Task *n; } Task;
static Task *mq,*mqt;
static void co_resume(Coro *c,V v,int isthrow);
static Obj *newprom(void){ Obj *o=newobj(K_PROMISE); o->data=amalloc(sizeof(Prom)); o->inh=protos[P_PROMISE]; return o; }
static void enqueue(React *r,int state,V val){ Task *t=amalloc(sizeof *t); t->r=*r; t->state=state; t->val=val; if(mq)mqt->n=t; else mq=t; mqt=t; }
static void settle(Obj *p,int state,V v){
    Prom *q=p->data; if(q->state)return; q->state=state; q->val=v;
    for(React *r=q->head;r;r=r->n)enqueue(r,state,v);
    q->head=q->tail=NULL;
}
static void addreact(Obj *p,React *r){
    Prom *q=p->data; q->handled=1;
    if(q->state){enqueue(r,q->state,q->val);return;}
    React *c=amalloc(sizeof *c); *c=*r; c->n=NULL; if(q->head)q->tail->n=c; else q->head=c; q->tail=c;
}
static V then(Obj *p,V onf,V onr){ Obj *nx=newprom(); React r={onf,onr,nx,NULL,NULL,0}; addreact(p,&r); return vobj(nx); }
static void resolve(Obj *p,V v){
    Prom *q=p->data; if(q->state||q->locked)return;
    if(v.t==T_OBJ&&v.u.o->kind==K_PROMISE){ q->locked=1; React r={UNDEF,UNDEF,p,NULL,NULL,0}; addreact(v.u.o,&r); return; }
    if(v.t==T_OBJ&&v.u.o->kind==K_OBJ){ V t=getp(v,vstr("then")); if(is_fn(t)){ V ca[2]={natdata(NF_RESOLVER,p),natdata(NF_REJECTER,p)}; callfn(t,v,ca,2); return; } }
    settle(p,1,v);
}
static Obj *to_promise(V v){ if(v.t==T_OBJ&&v.u.o->kind==K_PROMISE)return v.u.o; Obj *p=newprom(); resolve(p,v); return p; }
static void run_micro(void){
    for(int guard=0;mq&&guard<100000&&jx!=2;guard++){
        Task *t=mq; mq=t->n;
        if(t->r.co){ co_resume(t->r.co,t->val,t->state==2); }
        else{
            V h=t->state==1?t->r.onf:t->r.onr;
            if(t->r.fin){ if(is_fn(t->r.onf)){ callfn(t->r.onf,UNDEF,NULL,0); if(jx==1){ jx=0; settle(t->r.next,2,exv); continue; } }
                Prom *q=t->r.next->data; q->locked=0; settle(t->r.next,t->state,t->val); continue; }
            if(is_fn(h)){ V a[1]={t->val}; V x=callfn(h,UNDEF,a,1);
                if(jx==1){ jx=0; if(t->r.next)settle(t->r.next,2,exv); else report("uncaught"); }
                else if(!jx&&t->r.next){ Prom *q=t->r.next->data; if(!q->locked)resolve(t->r.next,x); } }
            else if(t->r.next){ Prom *q=t->r.next->data; q->locked=0; settle(t->r.next,t->state,t->val); }
        }
        if(jx==1){ report("uncaught"); jx=0; }
    }
}
typedef struct { V fn; V *args; int argc,delay,seq,done,iv; } Tm;
static Tm tms[128]; static int ntm,tmseq,vnow;
static V addtimer(V *a,int ac,int repeat){
    if(ac<1||!is_fn(a[0]))return vnum(0);
    int slot=0; while(slot<ntm&&!tms[slot].done)slot++;
    if(slot>=128)return vnum(0); if(slot==ntm)ntm++;
    Tm *t=&tms[slot]; t->fn=a[0]; t->delay=vnow+(ac>1?tonum(a[1]):0); if(t->delay<vnow)t->delay=vnow; t->seq=++tmseq; t->done=0; t->iv=0;
    if(repeat&&page_mode){ t->iv=ac>1?tonum(a[1]):0; if(t->iv<16)t->iv=16; }
    t->argc=ac>2?ac-2:0; t->args=amalloc((u32)(t->argc+1)*sizeof(V)); if(t->argc)memcpy(t->args,a+2,(u32)t->argc*sizeof(V));
    return vnum(t->seq);
}
static int run_one_timer(void){
    int best=-1; for(int i=0;i<ntm;i++)if(!tms[i].done&&(best<0||tms[i].delay<tms[best].delay||(tms[i].delay==tms[best].delay&&tms[i].seq<tms[best].seq)))best=i;
    if(best<0)return 0;
    tms[best].done=1; vnow=tms[best].delay;
    callfn(tms[best].fn,vobj(winobj),tms[best].args,tms[best].argc);
    if(jx==1){ report("uncaught"); jx=0; }
    return 1;
}

/* ---------- coroutines: generators and async functions run on their own stacks ---------- */
#define CO_STACK (128*1024)
struct Coro { void *sp,*caller; char *stk; int done,running,isgen,depth,throwin; V in,out; Obj *fo,*prom; V thisv; V *args; int argc; };
typedef struct StkFree { struct StkFree *n; } StkFree;
static StkFree *stkfree; static Coro *co;
void js_co_switch(void **save,void *load);
#if defined(__x86_64__)
__asm__(".text\n.globl js_co_switch\njs_co_switch:\n pushq %rbp\n pushq %rbx\n pushq %r12\n pushq %r13\n pushq %r14\n pushq %r15\n movq %rsp,(%rdi)\n movq %rsi,%rsp\n popq %r15\n popq %r14\n popq %r13\n popq %r12\n popq %rbx\n popq %rbp\n ret\n");
#elif defined(__aarch64__)
__asm__(".text\n.globl js_co_switch\n.hidden js_co_switch\njs_co_switch:\n sub sp,sp,#160\n stp x19,x20,[sp,#0]\n stp x21,x22,[sp,#16]\n stp x23,x24,[sp,#32]\n stp x25,x26,[sp,#48]\n stp x27,x28,[sp,#64]\n stp x29,x30,[sp,#80]\n stp d8,d9,[sp,#96]\n stp d10,d11,[sp,#112]\n stp d12,d13,[sp,#128]\n stp d14,d15,[sp,#144]\n mov x2,sp\n str x2,[x0]\n mov sp,x1\n ldp x19,x20,[sp,#0]\n ldp x21,x22,[sp,#16]\n ldp x23,x24,[sp,#32]\n ldp x25,x26,[sp,#48]\n ldp x27,x28,[sp,#64]\n ldp x29,x30,[sp,#80]\n ldp d8,d9,[sp,#96]\n ldp d10,d11,[sp,#112]\n ldp d12,d13,[sp,#128]\n ldp d14,d15,[sp,#144]\n add sp,sp,#160\n ret\n");
#elif defined(__arm__)
__asm__(".text\n.syntax unified\n.arm\n.globl js_co_switch\n.hidden js_co_switch\n.type js_co_switch,%function\njs_co_switch:\n push {r4-r11,lr}\n vpush {d8-d15}\n str sp,[r0]\n mov sp,r1\n vpop {d8-d15}\n pop {r4-r11,pc}\n");
#else
__asm__(".text\n.globl js_co_switch\njs_co_switch:\n pushl %ebp\n pushl %ebx\n pushl %esi\n pushl %edi\n movl 20(%esp),%eax\n movl 24(%esp),%edx\n movl %esp,(%eax)\n movl %edx,%esp\n popl %edi\n popl %esi\n popl %ebx\n popl %ebp\n ret\n");
#endif
static void co_entry(void){
    Coro *c=co;
    V r=run_body(c->fo,c->thisv,c->args,c->argc);
    c->done=1;
    if(c->prom){ if(jx==1){jx=0; settle(c->prom,2,exv);} else if(!jx)resolve(c->prom,r); }
    else c->out=r;
    js_co_switch(&c->sp,c->caller);
    for(;;){}
}
static void co_resume(Coro *c,V v,int isthrow){
    if(c->done||c->running)return;
    Coro *prev=co; char *lo=stack_lo; int d=depth;
    c->in=v; c->throwin=isthrow; c->running=1; co=c; stack_lo=c->stk+24*1024; depth=c->depth;
    js_co_switch(&c->caller,c->sp);
    c->running=0; c->depth=depth; co=prev; stack_lo=lo; depth=d;
    if(c->done&&c->stk){ StkFree *f=(StkFree*)c->stk; f->n=stkfree; stkfree=f; c->stk=NULL; }
}
static V co_suspend(V out){
    Coro *c=co; c->out=out;
    js_co_switch(&c->sp,c->caller);
    if(c->throwin){ exv=c->in; jx=1; return UNDEF; }
    return c->in;
}
static Coro *co_new(Obj *fo,V thisv,V *a,int ac){
    char *s=(char*)stkfree; if(s)stkfree=stkfree->n; else { if(!bigok(CO_STACK+64))return NULL; s=amalloc(CO_STACK); }
    Coro *c=amalloc(sizeof *c); c->stk=s; c->fo=fo; c->thisv=thisv; c->argc=ac; c->args=amalloc((u32)(ac+1)*sizeof(V)); if(ac)memcpy(c->args,a,(u32)ac*sizeof(V));
    char *top=(char*)(((unsigned long)(s+CO_STACK))&~15ul);
    void **sp2;
#if defined(__x86_64__)
    sp2=(void**)(top-64); for(int i=0;i<6;i++)sp2[i]=0; sp2[6]=(void*)co_entry; sp2[7]=0;
#elif defined(__aarch64__)
    sp2=(void**)(top-160); memset(sp2,0,160); sp2[11]=(void*)co_entry;
#elif defined(__arm__)
    sp2=(void**)(top-108); memset(sp2,0,108);   /* co_entry starts with sp 8-byte aligned */ sp2[24]=(void*)co_entry;   /* d8-d15 (16 words), r4-r11, pc */
#else
    sp2=(void**)(top-40); for(int i=0;i<4;i++)sp2[i]=0; sp2[4]=(void*)co_entry; sp2[5]=0;
#endif
    c->sp=sp2; return c;
}
static V start_coroutine(Obj *fo,V thisv,V *a,int ac,int isgen){
    Coro *c=co_new(fo,thisv,a,ac); if(!c)return UNDEF;
    if(isgen){ Obj *g=newobj(K_GEN); g->data=c; c->isgen=1; return vobj(g); }
    c->prom=newprom(); V p=vobj(c->prom); co_resume(c,UNDEF,0); return p;
}
static V js_await(V v){
    Obj *p=to_promise(v); CK;
    Prom *q=p->data;
    if(co&&!co->isgen){ React r={UNDEF,UNDEF,NULL,co,NULL}; addreact(p,&r); return co_suspend(UNDEF); }
    q->handled=1;                         /* top level: drive the event loop until it settles */
    for(int g=0;!q->state&&!jx&&g<1000;g++){ run_micro(); if(!q->state&&!run_one_timer())break; }
    if(q->state==2){ exv=q->val; jx=1; return UNDEF; }
    return q->val;
}
static V iter_result(V v,int done){ Obj *r=mkobj(); pset(r,"value",v); pset(r,"done",vbool(done)); return vobj(r); }
/* returns 1 with *out = next value, 0 when the generator is finished */
static int gen_step(Obj *g,V in,int isthrow,V *out){
    Coro *c=g->data; *out=UNDEF;
    if(c->done){ if(isthrow){exv=in;jx=1;} return 0; }
    if(c->running){ thr("TypeError: Generator is already running"); return 0; }
    co_resume(c,in,isthrow);
    if(c->done){ *out=c->out; c->out=UNDEF; return 0; }
    *out=c->out; return !jx;
}
static V js_yield(V v,int delegate){
    if(!co||!co->isgen)return thr("SyntaxError: yield outside generator");
    if(!delegate)return co_suspend(v);
    if(v.t==T_OBJ&&v.u.o->kind==K_GEN){ V x,in=UNDEF; while(gen_step(v.u.o,in,0,&x)){ in=co_suspend(x); CK; } return x; }
    V *it; int n=to_list(v,&it); for(int i=0;i<n&&!jx;i++)co_suspend(it[i]);
    return UNDEF;
}

/* ---------- collections ---------- */
static int to_list(V v,V **out){
    *out=NULL;
    if(v.t==T_STR){ Obj *r=newarr(); const char *s=v.u.s; while(*s&&!jx){ int k=1; while(s[k]&&!ustart(s+k))k++; apush(r,vstr(sdup(s,k))); s+=k; } *out=r->a; return r->len; }
    if(v.t==T_OBJ){
        Obj *o=v.u.o;
        if(o->kind==K_ARR||o->kind==K_SET){ *out=o->a; return o->len; }
        if(o->kind==K_MAP){ Obj *vals=o->data,*r=newarr(); for(int i=0;i<o->len&&!jx;i++){ Obj *p=mkarr(); apush(p,o->a[i]); apush(p,vals->a[i]); apush(r,vobj(p)); } *out=r->a; return r->len; }
        if(o->kind==K_GEN){ Obj *r=newarr(); V x; while(r->len<100000&&gen_step(o,UNDEF,0,&x))apush(r,x); *out=r->a; return r->len; }
        { Prop *it=lookup(o,"\x01@@iterator"); if(it){ V fn=pget(v,it); if(is_fn(fn)){ V g=callfn(fn,v,NULL,0); Obj *r=newarr();
            if(g.t==T_OBJ&&g.u.o->kind==K_GEN){ V x; while(!jx&&r->len<100000&&gen_step(g.u.o,UNDEF,0,&x))apush(r,x); }
            else while(!jx&&r->len<100000){ V step=callm(g,vstr("next"),NULL,0,"next"); if(jx||truthy(getp(step,vstr("done"))))break; apush(r,getp(step,vstr("value"))); }
            *out=r->a; return r->len; } } }
        Prop *p=lookup(o,"length");
        if(p){ int n=tonum(pget(v,p)); if(n<0)n=0; if(n>100000)n=100000; Obj *r=newarr(); for(int i=0;i<n&&!jx;i++)apush(r,getp(v,vnum(i))); *out=r->a; return r->len; }
    }
    thr("TypeError: value is not iterable"); return 0;
}
static Obj *arr_from(V *a,int n){ Obj *r=mkarr(); for(int i=0;i<n;i++)apush(r,a[i]); return r; }
static int find_key(Obj *o,V k){ for(int i=0;i<o->len;i++)if(same_key(o->a[i],k))return i; return -1; }
static void map_set(Obj *o,V k,V v){ int i=find_key(o,k); Obj *vals=o->data; if(i<0){ apush(o,k); if(o->kind==K_MAP)apush(vals,v); } else if(o->kind==K_MAP)vals->a[i]=v; }

/* ---------- Date ---------- */
static int days_from(int y,int m,int d){ y-=m<=2; int era=(y>=0?y:y-399)/400, yoe=y-era*400, doy=(153*(m+(m>2?-3:9))+2)/5+d-1, doe=yoe*365+yoe/4-yoe/100+doy; return era*146097+doe-719468; }
static void civil(int z,int *y,int *m,int *d){ z+=719468; int era=(z>=0?z:z-146096)/146097, doe=z-era*146097, yoe=(doe-doe/1460+doe/36524-doe/146096)/365, doy=doe-(365*yoe+yoe/4-yoe/100), mp=(5*doy+2)/153; *d=doy-(153*mp+2)/5+1; *m=mp<10?mp+3:mp-9; *y=yoe+era*400+(*m<=2); }
static double make_ms(int y,int mo,int d,int h,int mi,int s,int ms){
    while(mo<0){mo+=12;y--;} y+=mo/12; mo%=12;
    return ((double)days_from(y,mo+1,1)+(double)(d-1))*86400000.0+h*3600000.0+mi*60000.0+s*1000.0+ms;
}
static double now_ms(void){ int y,mo,d,h,mi,s; rtc_read(&y,&mo,&d,&h,&mi,&s); return make_ms(y,mo-1,d,h,mi,s,(int)(ms_now()%1000)); }
typedef struct { int y,mo,d,h,mi,s,ms,wd; } Tmv;
static Tmv split_ms(double t){
    Tmv r; double dd=m_floor(t/86400000.0); int days=(int)dd, rem=(int)(t-dd*86400000.0);
    civil(days,&r.y,&r.mo,&r.d); r.mo--; r.h=rem/3600000; r.mi=rem/60000%60; r.s=rem/1000%60; r.ms=rem%1000; r.wd=((days%7)+11)%7; return r;
}
static double parse_date(const char *s){
    int v[7]={0,1,1,0,0,0,0},n=0;
    while(*s&&n<7){ if(*s>='0'&&*s<='9'){ int x=0,k=0; while(*s>='0'&&*s<='9'){ if(k<6)x=x*10+*s-'0'; s++;k++; } v[n++]=x; } else s++; if(*s=='Z'||*s=='+')break; }
    if(!n)return d_nan();
    return make_ms(v[0],v[1]-1,v[2],v[3],v[4],v[5],v[6]);
}
static const char *date_str(Obj *o,int what){
    double t=*(double*)o->data; if(d_isnan(t))return "Invalid Date";
    Tmv v=split_ms(t); char b[48];
    if(what==1)ksnprintf(b,sizeof b,"%d/%d/%d",v.y,v.mo+1,v.d);
    else if(what==2)ksnprintf(b,sizeof b,"%02d:%02d:%02d",v.h,v.mi,v.s);
    else if(what==3)ksnprintf(b,sizeof b,"%d-%02d-%02dT%02d:%02d:%02d.%03dZ",v.y,v.mo+1,v.d,v.h,v.mi,v.s,v.ms);
    else ksnprintf(b,sizeof b,"%d-%02d-%02d %02d:%02d:%02d",v.y,v.mo+1,v.d,v.h,v.mi,v.s);
    return sdups(b);
}
static V date_method(Obj *o,const char *k,V *a,int ac,int *f){
    double *t=o->data; Tmv v=split_ms(d_isnan(*t)?0:*t); *f=1;
    const char *g=k; if(!strncmp(g,"getUTC",6)){ static char n[24]; ksnprintf(n,sizeof n,"get%s",k+6); g=n; }
    static const char *names[]={"getFullYear","getMonth","getDate","getHours","getMinutes","getSeconds","getMilliseconds","getDay",0};
    int vals[]={v.y,v.mo,v.d,v.h,v.mi,v.s,v.ms,v.wd};
    for(int i=0;names[i];i++)if(!strcmp(g,names[i]))return d_isnan(*t)?vdbl(d_nan()):vnum(vals[i]);
    if(!strcmp(k,"getTime")||!strcmp(k,"valueOf"))return vdbl(*t);
    if(!strcmp(k,"getTimezoneOffset"))return vnum(0);
    static const char *sn[]={"setFullYear","setMonth","setDate","setHours","setMinutes","setSeconds","setMilliseconds",0};
    for(int i=0;sn[i];i++)if(!strcmp(k,sn[i])){ int p[7]={v.y,v.mo,v.d,v.h,v.mi,v.s,v.ms}; for(int j=0;j<ac&&i+j<7;j++)p[i+j]=tonum(a[j]); *t=make_ms(p[0],p[1],p[2],p[3],p[4],p[5],p[6]); return vdbl(*t); }
    if(!strcmp(k,"setTime")){ *t=tod(ARG(0)); return vdbl(*t); }
    if(!strcmp(k,"toISOString")||!strcmp(k,"toJSON"))return vstr(date_str(o,3));
    if(!strcmp(k,"toLocaleDateString")||!strcmp(k,"toDateString"))return vstr(date_str(o,1));
    if(!strcmp(k,"toLocaleTimeString")||!strcmp(k,"toTimeString"))return vstr(date_str(o,2));
    if(!strcmp(k,"toString")||!strcmp(k,"toLocaleString")||!strcmp(k,"toUTCString"))return vstr(date_str(o,0));
    *f=0; return UNDEF;
}

/* ---------- JSON ---------- */
static void jquote(SB *b,const char *s){
    sbc(b,'"');
    for(;*s;s++){ u8 c=(u8)*s;
        if(c=='"'||c=='\\'){sbc(b,'\\');sbc(b,(char)c);} else if(c=='\n')sbs(b,"\\n"); else if(c=='\t')sbs(b,"\\t"); else if(c=='\r')sbs(b,"\\r");
        else if(c<32){ char t[8]={'\\','u','0','0',"0123456789abcdef"[c>>4],"0123456789abcdef"[c&15],0}; sbs(b,t); } else sbc(b,(char)c); }
    sbc(b,'"');
}
typedef struct { SB b; const char *ind; V rep; Obj *seen[48]; } JS;
static void jnl(JS *j,int d){ if(!j->ind[0])return; sbc(&j->b,'\n'); for(int i=0;i<d;i++)sbs(&j->b,j->ind); }
static int jput(JS *j,V v,V holder,V key,int d){   /* 0 = value is not representable */
    if(v.t==T_OBJ&&!jx){ V tj=getp(v,vstr("toJSON")); if(is_fn(tj)||v.u.o->kind==K_DATE){ int f=0; V a[1]={key}; v=is_fn(tj)?callfn(tj,v,a,1):date_method(v.u.o,"toJSON",0,0,&f); } }
    if(is_fn(j->rep)){ V a[2]={key,v}; v=callfn(j->rep,holder,a,2); }
    if(jx)return 0;
    switch(v.t){
    case T_UND:return 0; case T_NUL:sbs(&j->b,"null");return 1; case T_BOOL:case T_NUM:sbs(&j->b,tostr(v));return 1;
    case T_DBL:sbs(&j->b,(d_isnan(v.u.d)||d_isinf(v.u.d))?"null":tostr(v));return 1; case T_STR:jquote(&j->b,v.u.s);return 1;
    }
    if(is_fn(v))return 0;
    Obj *o=v.u.o;
    if(d>=48){ thr("TypeError: Converting circular structure to JSON"); return 0; }
    for(int i=0;i<d;i++)if(j->seen[i]==o){ thr("TypeError: Converting circular structure to JSON"); return 0; }
    j->seen[d]=o;
    if(o->kind==K_ARR){
        sbc(&j->b,'['); for(int i=0;i<o->len&&!jx;i++){ if(i)sbc(&j->b,','); jnl(j,d+1); if(!jput(j,o->a[i],v,vstr(itos(i)),d+1))sbs(&j->b,"null"); }
        if(o->len)jnl(j,d); sbc(&j->b,']'); return 1; }
    sbc(&j->b,'{'); int any=0;
    for(Prop *p=o->props;p&&!jx;p=p->next){
        if(j->rep.t==T_OBJ&&!is_fn(j->rep)){ int ok=0; for(int i=0;i<j->rep.u.o->len;i++)if(!strcmp(tostr(j->rep.u.o->a[i]),p->k))ok=1; if(!ok)continue; }
        int mark=j->b.n; if(any)sbc(&j->b,','); jnl(j,d+1); jquote(&j->b,p->k); sbc(&j->b,':'); if(j->ind[0])sbc(&j->b,' ');
        if(jput(j,pget(v,p),v,vstr(p->k),d+1))any=1; else if(j->b.p){ j->b.n=mark; j->b.p[mark]=0; }
    }
    if(any)jnl(j,d); sbc(&j->b,'}'); return 1;
}
static V stringify(V v,V rep,V ind){
    JS *j=amalloc(sizeof(JS)); j->rep=rep; j->ind="";
    if(ind.t==T_NUM){ int n=ind.u.n>10?10:ind.u.n<0?0:ind.u.n; char *s=amalloc(12); for(int i=0;i<n;i++)s[i]=' '; j->ind=s; } else if(ind.t==T_STR)j->ind=ind.u.s;
    int ok=jput(j,v,UNDEF,vstr(""),0); return ok&&!jx?vstr(sbstr(&j->b)):UNDEF;
}
static const char *jp; static int jbad;
static void jws(void){ while(*jp==' '||*jp=='\n'||*jp=='\t'||*jp=='\r')jp++; }
static const char *jstring(void){
    jp++; const char *st=jp; while(*jp&&*jp!='"'){ if(*jp=='\\'&&jp[1])jp++; jp++; }
    if(*jp!='"'){jbad=1;return "";}
    char *o=amalloc((u32)(jp-st)*2+4); int l=0; const char *p=st; while(p<jp){ if(*p=='\\'){p++;p+=esc(p,o,&l);} else o[l++]=*p++; } o[l]=0; jp++; return o;
}
static V jparse(int d){
    jws(); if(d>64||jbad||jx){jbad=1;return UNDEF;}
    if(*jp=='"')return vstr(jstring());
    if(*jp=='['){ jp++; Obj *a=mkarr(); jws(); if(*jp==']'){jp++;return vobj(a);} for(;;){ apush(a,jparse(d+1)); jws(); if(*jp==','){jp++;continue;} if(*jp==']'){jp++;break;} jbad=1;break; } return vobj(a); }
    if(*jp=='{'){ jp++; Obj *o=mkobj(); jws(); if(*jp=='}'){jp++;return vobj(o);} for(;;){ jws(); if(*jp!='"'){jbad=1;break;} const char *k=jstring(); jws(); if(*jp!=':'){jbad=1;break;} jp++; V v=jparse(d+1); if(jbad)break; pset(o,k,v); jws(); if(*jp==','){jp++;continue;} if(*jp=='}'){jp++;break;} jbad=1;break; } return vobj(o); }
    if(!strncmp(jp,"true",4)){jp+=4;return vbool(1);} if(!strncmp(jp,"false",5)){jp+=5;return vbool(0);} if(!strncmp(jp,"null",4)){jp+=4;return vnull();}
    if(*jp=='-'||(*jp>='0'&&*jp<='9')){ const char *e; double x=d_strtod(jp,&e); if(e==jp){jbad=1;return UNDEF;} jp=e; return vdbl(x); }
    jbad=1; return UNDEF;
}

/* ---------- strings ---------- */
static int sfind(const char *h,const char *nd,int from){ int hl=(int)strlen(h),nl=(int)strlen(nd); for(int i=from<0?0:from;i+nl<=hl;i++)if(!strncmp(h+i,nd,(u32)nl))return i; return -1; }
static int clampi(s32 v,int len){ if(v<0){v+=len;if(v<0)v=0;} if(v>len)v=len; return v; }
static int cpos(const char *s,int byteoff){ int n=0; for(int i=0;i<byteoff;i++)n+=ustart(s+i); return n; }
static const char *casemap(const char *s,int up){ int n=(int)strlen(s); char *o=amalloc((u32)n+1); for(int i=0;i<n;i++){char c=s[i]; if(up&&c>='a'&&c<='z')c=(char)(c-32); else if(!up&&c>='A'&&c<='Z')c=(char)(c+32); o[i]=c;} return o; }
/* expand $1, $&, $<name> in a replacement string */
static void expand(SB *b,const char *rep,const char *s,int st,int en,RM *m){
    for(const char *p=rep;*p;p++){
        if(*p!='$'){sbc(b,*p);continue;}
        char c=p[1]; int g=-1;
        if(c=='$'){sbc(b,'$');p++;}
        else if(c=='&'){sbn(b,s+st,en-st);p++;}
        else if(c>='1'&&c<='9'&&m&&c-'0'<=m->re->ncap){g=c-'0';p++;}
        else if(c=='<'&&m){ const char *q=p+2; while(*q&&*q!='>')q++; const char *nm=sdup(p+2,(int)(q-p-2)); for(int i=1;i<=m->re->ncap;i++)if(m->re->names[i]&&!strcmp(m->re->names[i],nm))g=i; if(*q)p=q; }
        else sbc(b,'$');
        if(g>0&&m->c[g*2]>=0)sbn(b,s+m->c[g*2],m->c[g*2+1]-m->c[g*2]);
    }
}
static V str_replace_(const char *s,V pat,V rv,int all){
    SB out={0}; int L=(int)strlen(s),last=0,from=0;
    Re *re=pat.t==T_OBJ&&pat.u.o->kind==K_RE?pat.u.o->data:NULL;
    const char *lit=re?NULL:tostr(pat); if(re&&re->g)all=1;
    while(from<=L&&!jx){
        RM m; int st,en;
        if(re){ if(!re_search(re,s,from,&m))break; st=m.c[0]; en=m.c[1]; }
        else { st=sfind(s,lit,from); if(st<0)break; en=st+(int)strlen(lit); }
        sbn(&out,s+last,st-last);
        if(is_fn(rv)){
            V ca[RE_CAPS+3]; int n=0; ca[n++]=vstr(sdup(s+st,en-st));
            if(re)for(int i=1;i<=re->ncap;i++)ca[n++]=m.c[i*2]>=0?vstr(sdup(s+m.c[i*2],m.c[i*2+1]-m.c[i*2])):UNDEF;
            ca[n++]=vnum(cpos(s,st)); ca[n++]=vstr(s);
            V r=callfn(rv,UNDEF,ca,n); CK; sbs(&out,tostr(r));
        } else expand(&out,tostr(rv),s,st,en,re?&m:NULL);
        last=en;
        if(!all)break;
        if(en==st){ if(en>=L)break; from=en+1; while(from<L&&!ustart(s+from))from++; } else from=en;
    }
    if(last<L)sbn(&out,s+last,L-last);
    return vstr(sbstr(&out));
}
static const char *const STR_METHODS=" charAt at charCodeAt codePointAt indexOf lastIndexOf includes startsWith endsWith slice substring substr toUpperCase toLowerCase toLocaleUpperCase toLocaleLowerCase trim trimStart trimEnd split replace replaceAll match matchAll search repeat padStart padEnd concat localeCompare normalize toString valueOf ";
static V strmeth(const char *s,const char *k,V *a,int ac,int *f){
    int L=ulen(s); *f=1;
    if(!strcmp(k,"charAt")){ int i=tonum(ARG(0)); return vstr(i>=0&&i<L?usub(s,i,i+1):""); }
    if(!strcmp(k,"at")){ int i=tonum(ARG(0)); if(i<0)i+=L; return i>=0&&i<L?vstr(usub(s,i,i+1)):UNDEF; }
    if(!strcmp(k,"charCodeAt")||!strcmp(k,"codePointAt")){ int i=tonum(ARG(0)); if(i<0||i>=L)return vdbl(d_nan()); int n; return vnum((s32)udec(s+uoff(s,i),&n)); }
    if(!strcmp(k,"indexOf")){ int from=ac>1?uoff(s,tonum(a[1])):0; int r=sfind(s,tostr(ARG(0)),from); return vnum(r<0?-1:cpos(s,r)); }
    if(!strcmp(k,"lastIndexOf")){ const char *nd=tostr(ARG(0)); int r=-1,x=0; while((x=sfind(s,nd,x))>=0){ r=x; x++; if(!s[x-1])break; } return vnum(r<0?-1:cpos(s,r)); }
    if(!strcmp(k,"includes"))return vbool(sfind(s,tostr(ARG(0)),ac>1?uoff(s,tonum(a[1])):0)>=0);
    if(!strcmp(k,"startsWith")){ const char *p=tostr(ARG(0)),*q=s+(ac>1?uoff(s,tonum(a[1])):0); return vbool(!strncmp(q,p,strlen(p))); }
    if(!strcmp(k,"endsWith")){ const char *p=tostr(ARG(0)); int pl=(int)strlen(p),bl=(int)strlen(s); return vbool(pl<=bl&&!strcmp(s+bl-pl,p)); }
    if(!strcmp(k,"slice")||!strcmp(k,"substring")){
        int sl=k[1]=='l'; s32 x=tonum(ARG(0)),y=ac>1&&a[1].t!=T_UND?tonum(a[1]):L;
        if(sl){x=clampi(x,L);y=clampi(y,L);} else{ if(x<0)x=0;if(y<0)y=0;if(x>L)x=L;if(y>L)y=L;if(x>y){s32 t=x;x=y;y=t;} }
        return vstr(usub(s,x,y)); }
    if(!strcmp(k,"substr")){ int x=clampi(tonum(ARG(0)),L); int n=ac>1?tonum(a[1]):L-x; if(n<0)n=0; if(n>L-x)n=L-x; return vstr(usub(s,x,x+n)); }
    if(!strcmp(k,"toUpperCase")||!strcmp(k,"toLocaleUpperCase"))return vstr(casemap(s,1));
    if(!strcmp(k,"toLowerCase")||!strcmp(k,"toLocaleLowerCase"))return vstr(casemap(s,0));
    if(!strncmp(k,"trim",4)){
        int x=0,y=(int)strlen(s); if(k[4]!='E')while(x<y&&(s[x]==' '||(s[x]>=9&&s[x]<=13)))x++; if(k[4]!='S')while(y>x&&(s[y-1]==' '||(s[y-1]>=9&&s[y-1]<=13)))y--; return vstr(sdup(s+x,y-x)); }
    if(!strcmp(k,"split")){
        Obj *r=mkarr(); V sep=ARG(0); int lim=ac>1&&a[1].t!=T_UND?tonum(a[1]):0x7fffffff; int bl=(int)strlen(s);
        if(sep.t==T_UND){apush(r,vstr(s));return vobj(r);}
        if(sep.t==T_OBJ&&sep.u.o->kind==K_RE){
            Re *re=sep.u.o->data; RM m; int last=0,from=0;
            while(from<bl&&r->len<lim&&re_search(re,s,from,&m)){
                if(m.c[0]>=bl)break;
                if(m.c[1]==m.c[0]&&m.c[0]==last){ from=m.c[0]+1; while(from<bl&&!ustart(s+from))from++; continue; }
                apush(r,vstr(sdup(s+last,m.c[0]-last))); for(int i=1;i<=re->ncap;i++)apush(r,m.c[i*2]>=0?vstr(sdup(s+m.c[i*2],m.c[i*2+1]-m.c[i*2])):UNDEF);
                last=from=m.c[1];
            }
            if(r->len<lim&&(bl||!re_search(re,s,0,&m)))apush(r,vstr(sdup(s+last,bl-last))); return vobj(r); }
        const char *sp2=tostr(sep); int sl=(int)strlen(sp2);
        if(!sl){ V *it; int n=to_list(vstr(s),&it); for(int i=0;i<n&&i<lim;i++)apush(r,it[i]); return vobj(r); }
        int st=0,x; while((x=sfind(s,sp2,st))>=0&&r->len<lim&&!jx){ apush(r,vstr(sdup(s+st,x-st))); st=x+sl; }
        if(r->len<lim)apush(r,vstr(sdup(s+st,bl-st))); return vobj(r); }
    if(!strcmp(k,"replace")||!strcmp(k,"replaceAll"))return str_replace_(s,ARG(0),ARG(1),k[7]=='A');
    if(!strcmp(k,"match")||!strcmp(k,"matchAll")||!strcmp(k,"search")){
        V p=ARG(0); Re *re=p.t==T_OBJ&&p.u.o->kind==K_RE?p.u.o->data:re_compile(ac?tostr(p):"",k[5]=='A'?"g":""); if(!re)return UNDEF;
        RM m; if(k[0]=='s'){ return vnum(re_search(re,s,0,&m)?cpos(s,m.c[0]):-1); }
        int all=k[5]=='A'; if(!all&&!re->g)return re_search(re,s,0,&m)?re_result(re,&m):vnull();
        Obj *r=mkarr(); int from=0,bl=(int)strlen(s);
        while(from<=bl&&!jx&&re_search(re,s,from,&m)){
            apush(r,all?re_result(re,&m):vstr(sdup(s+m.c[0],m.c[1]-m.c[0])));
            if(m.c[1]==m.c[0]){ from=m.c[1]+1; while(from<bl&&!ustart(s+from))from++; } else from=m.c[1];
        }
        return all?vobj(mkiter(r)):r->len?vobj(r):vnull(); }
    if(!strcmp(k,"repeat")){ int n=tonum(ARG(0)); int bl=(int)strlen(s); if(n<0||(bl&&n>4194304/bl))return thr("RangeError: Invalid count value"); SB b={0}; for(int i=0;i<n&&bl;i++)sbn(&b,s,bl); return vstr(sbstr(&b)); }
    if(!strcmp(k,"padStart")||!strcmp(k,"padEnd")){
        int n=tonum(ARG(0)); const char *p=ac>1?tostr(a[1]):" "; int pl=ulen(p); if(n<=L||!pl||n>100000)return vstr(s);
        SB b={0}; for(int i=0;i<n-L;i++){ int o=uoff(p,i%pl),e=uoff(p,i%pl+1); sbn(&b,p+o,e-o); } return vstr(k[3]=='S'?scat(sbstr(&b),s):scat(s,sbstr(&b))); }
    if(!strcmp(k,"concat")){ const char *r=s; for(int i=0;i<ac;i++)r=scat(r,tostr(a[i])); return vstr(r); }
    if(!strcmp(k,"toString")||!strcmp(k,"valueOf")||!strcmp(k,"normalize"))return vstr(s);
    if(!strcmp(k,"localeCompare")){ int c=strcmp(s,tostr(ARG(0))); return vnum(c<0?-1:c>0?1:0); }
    *f=0; return UNDEF;
}

/* ---------- arrays ---------- */
static const char *const ARR_METHODS=" push pop shift unshift join toString slice splice concat indexOf lastIndexOf includes reverse fill at sort flat flatMap map filter forEach find findIndex findLast findLastIndex some every reduce reduceRight keys values entries toSorted toReversed toSpliced with ";
static int vcmp(V x,V y,V cmp){
    if(x.t==T_UND)return y.t==T_UND?0:1; if(y.t==T_UND)return -1;
    if(is_fn(cmp)){ V ca[2]={x,y}; double r=tod(callfn(cmp,UNDEF,ca,2)); return r<0?-1:r>0?1:0; }
    return strcmp(tostr(x),tostr(y));
}
static void msort(V *a,V *t,int n,V cmp){
    if(n<2||jx)return; int h=n/2; msort(a,t,h,cmp); msort(a+h,t,n-h,cmp); memcpy(t,a,(u32)h*sizeof(V));
    int i=0,j=h,k=0; while(i<h&&j<n&&!jx)a[k++]=vcmp(t[i],a[j],cmp)<=0?t[i++]:a[j++]; while(i<h)a[k++]=t[i++];
}
static void flatten(Obj *r,V v,int d){ if(d>=0&&v.t==T_OBJ&&v.u.o->kind==K_ARR&&stk()){ for(int i=0;i<v.u.o->len&&!jx;i++)flatten(r,v.u.o->a[i],d-1); } else apush(r,v); }
static V arrmeth(Obj *o,const char *k,V *a,int ac,int *f){
    *f=1; V self=vobj(o);
    if(o->frozen==1&&(!strcmp(k,"push")||!strcmp(k,"pop")||!strcmp(k,"sort")||!strcmp(k,"splice")))return thr("TypeError: Cannot modify a frozen array");
    if(!strcmp(k,"push")){ for(int i=0;i<ac&&!jx;i++)apush(o,a[i]); return vnum(o->len); }
    if(!strcmp(k,"pop")){ if(!o->len)return UNDEF; return o->a[--o->len]; }
    if(!strcmp(k,"shift")){ if(!o->len)return UNDEF; V r=o->a[0]; o->a++; o->len--; o->cap--; return r; }
    if(!strcmp(k,"unshift")){ for(int i=0;i<ac;i++)apush(o,UNDEF); if(jx)return UNDEF; memmove(o->a+ac,o->a,(u32)(o->len-ac)*sizeof(V)); for(int i=0;i<ac;i++)o->a[i]=a[i]; return vnum(o->len); }
    if(!strcmp(k,"join"))return vstr(arr_join(o,ac>0&&a[0].t!=T_UND?tostr(a[0]):","));
    if(!strcmp(k,"toString"))return vstr(arr_join(o,","));
    if(!strcmp(k,"slice")){ int x=clampi(tonum(ARG(0)),o->len),y=ac>1&&a[1].t!=T_UND?clampi(tonum(a[1]),o->len):o->len; return vobj(arr_from(o->a+x,y>x?y-x:0)); }
    if(!strcmp(k,"splice")||!strcmp(k,"toSpliced")){
        int copy=k[0]=='t'; Obj *d=copy?arr_from(o->a,o->len):o;
        int x=clampi(tonum(ARG(0)),d->len); int dc=ac>1?tonum(a[1]):ac?d->len-x:0; if(dc<0)dc=0; if(dc>d->len-x)dc=d->len-x;
        Obj *r=arr_from(d->a+x,dc); int ins=ac>2?ac-2:0,nl=d->len-dc+ins; if(!bigok((u32)(nl+1)*sizeof(V)))return UNDEF; V *na=amalloc((u32)(nl+1)*sizeof(V));
        memcpy(na,d->a,(u32)x*sizeof(V)); for(int i=0;i<ins;i++)na[x+i]=a[2+i]; memcpy(na+x+ins,d->a+x+dc,(u32)(d->len-x-dc)*sizeof(V));
        d->a=na;d->len=nl;d->cap=nl+1; return vobj(copy?d:r); }
    if(!strcmp(k,"concat")){ Obj *r=arr_from(o->a,o->len); for(int j=0;j<ac&&!jx;j++){ if(a[j].t==T_OBJ&&a[j].u.o->kind==K_ARR){for(int i=0;i<a[j].u.o->len&&!jx;i++)apush(r,a[j].u.o->a[i]);} else apush(r,a[j]); } return vobj(r); }
    if(!strcmp(k,"indexOf")){ int i=ac>1?clampi(tonum(a[1]),o->len):0; for(;i<o->len;i++)if(seq(o->a[i],ARG(0)))return vnum(i); return vnum(-1); }
    if(!strcmp(k,"includes")){ for(int i=0;i<o->len;i++)if(same_key(o->a[i],ARG(0)))return vbool(1); return vbool(0); }
    if(!strcmp(k,"lastIndexOf")){ for(int i=o->len-1;i>=0;i--)if(seq(o->a[i],ARG(0)))return vnum(i); return vnum(-1); }
    if(!strcmp(k,"reverse")||!strcmp(k,"toReversed")){ Obj *d=k[0]=='t'?arr_from(o->a,o->len):o; for(int i=0,j=d->len-1;i<j;i++,j--){V t=d->a[i];d->a[i]=d->a[j];d->a[j]=t;} return vobj(d); }
    if(!strcmp(k,"fill")){ int x=ac>1?clampi(tonum(a[1]),o->len):0,y=ac>2?clampi(tonum(a[2]),o->len):o->len; for(int i=x;i<y;i++)o->a[i]=ARG(0); return self; }
    if(!strcmp(k,"at")){ int i=tonum(ARG(0)); if(i<0)i+=o->len; return i>=0&&i<o->len?o->a[i]:UNDEF; }
    if(!strcmp(k,"with")){ int i=tonum(ARG(0)); if(i<0)i+=o->len; if(i<0||i>=o->len)return thr("RangeError: Invalid index"); Obj *d=arr_from(o->a,o->len); d->a[i]=ARG(1); return vobj(d); }
    if(!strcmp(k,"sort")||!strcmp(k,"toSorted")){
        Obj *d=k[0]=='t'?arr_from(o->a,o->len):o; int n=d->len; if(n<2)return vobj(d);
        V *w=amalloc((u32)n*sizeof(V)),*t=amalloc((u32)n*sizeof(V)); if(jx)return UNDEF; memcpy(w,d->a,(u32)n*sizeof(V)); msort(w,t,n,ARG(0)); if(!jx&&d->len==n)memcpy(d->a,w,(u32)n*sizeof(V)); return vobj(d); }
    if(!strcmp(k,"flat")){ Obj *r=mkarr(); int d=ac?tonum(a[0]):1; for(int i=0;i<o->len;i++)flatten(r,o->a[i],d); return vobj(r); }
    if(!strcmp(k,"keys")||!strcmp(k,"values")||!strcmp(k,"entries")){
        Obj *r=mkarr(); for(int i=0;i<o->len&&!jx;i++){ if(k[0]=='k')apush(r,vnum(i)); else if(k[0]=='v')apush(r,o->a[i]); else { Obj *p=mkarr(); apush(p,vnum(i)); apush(p,o->a[i]); apush(r,vobj(p)); } } return vobj(mkiter(r)); }
    static const char *const it[]={"map","filter","forEach","find","findIndex","findLast","findLastIndex","some","every","flatMap",0};
    int op=-1; for(int i=0;it[i];i++)if(!strcmp(k,it[i])){op=i;break;}
    if(op>=0){
        V fn=ARG(0); if(!is_fn(fn))return thr("TypeError: callback is not a function");
        Obj *r=mkarr(); int len=o->len,back=op==5||op==6;
        for(int n=0;n<len&&!jx;n++){
            int i=back?len-1-n:n; if(i>=o->len)continue;
            V ca[3]={o->a[i],vnum(i),self}; V rv=callfn(fn,ARG(1),ca,3); if(jx)return UNDEF;
            switch(op){
            case 0:apush(r,rv);break; case 1:if(truthy(rv))apush(r,ca[0]);break; case 3:case 5:if(truthy(rv))return ca[0];break; case 4:case 6:if(truthy(rv))return vnum(i);break;
            case 7:if(truthy(rv))return vbool(1);break; case 8:if(!truthy(rv))return vbool(0);break; case 9:flatten(r,rv,1);break;
            }
        }
        if(op==0||op==1||op==9)return vobj(r); if(op==4||op==6)return vnum(-1); if(op==7)return vbool(0); if(op==8)return vbool(1); return UNDEF; }
    if(!strcmp(k,"reduce")||!strcmp(k,"reduceRight")){
        V fn=ARG(0); if(!is_fn(fn))return thr("TypeError: callback is not a function");
        int back=k[6]=='R',n=0,len=o->len; V acc;
        if(ac>1)acc=a[1]; else{ if(!len)return thr("TypeError: Reduce of empty array with no initial value"); acc=o->a[back?len-1:0]; n=1; }
        for(;n<len&&!jx;n++){ int i=back?len-1-n:n; if(i>=o->len)continue; V ca[4]={acc,o->a[i],vnum(i),self}; acc=callfn(fn,UNDEF,ca,4); }
        return acc; }
    *f=0; return UNDEF;
}

/* ---------- method dispatch ---------- */
static int inlist(const char *list,const char *k){ int l=(int)strlen(k); for(const char *p=list;*p;p++)if(p[0]==' '&&!strncmp(p+1,k,(u32)l)&&p[1+l]==' ')return 1; return 0; }
static const char *const DATE_METHODS=" getTime valueOf getFullYear getMonth getDate getHours getMinutes getSeconds getMilliseconds getDay getTimezoneOffset getUTCFullYear getUTCMonth getUTCDate getUTCHours getUTCMinutes getUTCSeconds getUTCDay setTime setFullYear setMonth setDate setHours setMinutes setSeconds setMilliseconds toISOString toJSON toDateString toTimeString toUTCString ";
static int has_method(V b,const char *k){
    if(!*k)return 0;
    if(b.t==T_STR)return inlist(STR_METHODS,k);
    if(b.t!=T_OBJ)return inlist(" toString toFixed toPrecision toLocaleString valueOf ",k);
    Obj *o=b.u.o;
    if(inlist(" hasOwnProperty toString valueOf isPrototypeOf propertyIsEnumerable toLocaleString ",k))return 1;
    switch(o->kind){
    case K_ARR:return inlist(ARR_METHODS,k);
    case K_FUN:case K_NAT:return inlist(" call apply bind ",k);
    case K_MAP:return inlist(" get set has delete clear forEach keys values entries ",k);
    case K_SET:return inlist(" add has delete clear forEach keys values entries ",k);
    case K_PROMISE:return inlist(" then catch finally ",k);
    case K_GEN:return inlist(" next return throw ",k);
    case K_RE:return inlist(" test exec ",k);
    case K_ELEM:case K_DOC:case K_WIN:case K_STYLE:case K_CLASSLIST:return dom_has(o,k);
    case K_DATE: return inlist(DATE_METHODS,k);
    case K_OBJ:
        if(o==protos[P_ARRAY])return inlist(ARR_METHODS,k); if(o==protos[P_STRING])return inlist(STR_METHODS,k);
        if(o==protos[P_FUNCTION])return inlist(" call apply bind ",k); if(o==protos[P_PROMISE])return inlist(" then catch finally ",k);
        if(o==protos[P_MAP])return inlist(" get set has delete clear forEach keys values entries ",k); if(o==protos[P_SET])return inlist(" add has delete clear forEach keys values entries ",k);
        if(o==protos[P_REGEXP])return inlist(" test exec ",k); if(o==protos[P_DATE])return inlist(DATE_METHODS,k); if(o==protos[P_NUMBER])return inlist(" toFixed toPrecision ",k);
        return 0;
    default:return 0;
    }
}
static V builtin_method(V b,const char *k,V *a,int ac,int *f){
    *f=1;
    if(b.t==T_STR){ V r=strmeth(b.u.s,k,a,ac,f); return r; }
    if(b.t!=T_OBJ){
        if(!strcmp(k,"toString")){ int base=ac>0&&a[0].t!=T_UND?tonum(a[0]):10; if(b.t==T_NUM&&base>=2&&base<=36&&base!=10){ s32 v=b.u.n; u32 u=v<0?-(u32)v:(u32)v; char t[40];int i=39;t[i]=0; do{t[--i]="0123456789abcdefghijklmnopqrstuvwxyz"[u%(u32)base];u/=(u32)base;}while(u); if(v<0)t[--i]='-'; return vstr(sdups(t+i)); } return vstr(tostr(b)); }
        if(!strcmp(k,"toFixed")){ int n=ac>0?tonum(a[0]):0; if(n<0||n>100)return thr("RangeError: toFixed() digits out of range"); char t[512]; d_tofixed(tod(b),n,t); return vstr(sdups(t)); }
        if(!strcmp(k,"toLocaleString")){ const char *s=tostr(b); const char *d=s; if(*d=='-')d++; int n=0; while(d[n]>='0'&&d[n]<='9')n++; SB o={0}; sbn(&o,s,(int)(d-s)); for(int i=0;i<n;i++){ if(i&&(n-i)%3==0)sbc(&o,','); sbc(&o,d[i]); } char frac[8]=""; if(d[n]=='.'){ char t[512]; d_tofixed(tod(b),3,t); const char *q=t; while(*q&&*q!='.')q++; int l=0; while(q[l]&&l<7){frac[l]=q[l];l++;} while(l&&(frac[l-1]=='0'||frac[l-1]=='.'))l--; frac[l]=0; sbs(&o,frac); } else sbs(&o,d+n); return vstr(sbstr(&o)); }
        if(!strcmp(k,"toPrecision")){ double x=tod(b); if(!ac)return vstr(tostr(b)); int pr=tonum(a[0]); if(pr<1)pr=1; if(pr>21)pr=21; double ax=x<0?-x:x; int e10=ax!=0?(int)m_floor(m_log10(ax)):0; int dec=pr-1-e10; if(dec<0)dec=0; if(dec>100)dec=100; char t[512]; d_tofixed(x,dec,t); return vstr(sdups(t)); }
        if(!strcmp(k,"valueOf"))return b;
        *f=0; return UNDEF;
    }
    Obj *o=b.u.o; V r; int h=0;
    if(o->kind==K_PROXY)return builtin_method(vobj(o->parent),k,a,ac,f);
    switch(o->kind){
    case K_ARR: r=arrmeth(o,k,a,ac,&h); if(h)return r; break;
    case K_DATE: r=date_method(o,k,a,ac,&h); if(h)return r; break;
    case K_FUN:case K_NAT:
        if(!strcmp(k,"call"))return callfn(b,ARG(0),a+(ac>0),ac>0?ac-1:0);
        if(!strcmp(k,"apply")){ V *it=NULL; int n=0; if(ac>1&&a[1].t==T_OBJ)n=to_list(a[1],&it); CK; return callfn(b,ARG(0),it,n); }
        if(!strcmp(k,"bind")){ Obj *bd=arr_from(a,ac); if(!ac)apush(bd,UNDEF); Obj *n=mknat(NF_BOUND); n->data=bd; n->parent=o; return vobj(n); }
        break;
    case K_MAP:case K_SET:{
        Obj *vals=o->data; int i=find_key(o,ARG(0));
        if(!strcmp(k,"get"))return i>=0&&o->kind==K_MAP?vals->a[i]:UNDEF;
        if(!strcmp(k,"set")||!strcmp(k,"add")){ map_set(o,ARG(0),ARG(1)); return b; }
        if(!strcmp(k,"has"))return vbool(i>=0);
        if(!strcmp(k,"delete")){ if(i<0)return vbool(0); memmove(o->a+i,o->a+i+1,(u32)(o->len-i-1)*sizeof(V)); o->len--; if(o->kind==K_MAP){ memmove(vals->a+i,vals->a+i+1,(u32)(vals->len-i-1)*sizeof(V)); vals->len--; } return vbool(1); }
        if(!strcmp(k,"clear")){ o->len=0; if(vals)vals->len=0; return UNDEF; }
        if(!strcmp(k,"forEach")){ for(int j=0;j<o->len&&!jx;j++){ V ca[3]={o->kind==K_MAP?vals->a[j]:o->a[j],o->a[j],b}; callfn(ARG(0),UNDEF,ca,3); } return UNDEF; }
        if(!strcmp(k,"keys"))return vobj(arr_from(o->a,o->len));
        if(!strcmp(k,"values"))return vobj(o->kind==K_MAP?arr_from(vals->a,vals->len):arr_from(o->a,o->len));
        if(!strcmp(k,"entries")){ V *it; int n=to_list(b,&it); if(o->kind==K_MAP)return vobj(arr_from(it,n)); Obj *q=mkarr(); for(int j=0;j<n&&!jx;j++){ V p[2]={it[j],it[j]}; apush(q,vobj(arr_from(p,2))); } return vobj(q); }
        break; }
    case K_PROMISE:
        if(!strcmp(k,"then"))return then(o,ARG(0),ARG(1));
        if(!strcmp(k,"catch"))return then(o,UNDEF,ARG(0));
        if(!strcmp(k,"finally")){ V fn=ARG(0); Obj *nx=newprom(); React r={fn,fn,nx,NULL,NULL,1}; addreact(o,&r); return vobj(nx); }
        break;
    case K_GEN:{
        if(!strcmp(k,"next")){ V x; int more=gen_step(o,ARG(0),0,&x); CK; return iter_result(x,!more); }
        if(!strcmp(k,"throw")){ V x; int more=gen_step(o,ARG(0),1,&x); CK; return iter_result(x,!more); }
        if(!strcmp(k,"return")){ ((Coro*)o->data)->done=1; return iter_result(ARG(0),1); }
        break; }
    case K_RE:
        if(!strcmp(k,"test")){ V m=re_exec(o,tostr(ARG(0))); return vbool(m.t==T_OBJ); }
        if(!strcmp(k,"exec"))return re_exec(o,tostr(ARG(0)));
        break;
    case K_ELEM:case K_DOC:case K_WIN:case K_STYLE:case K_CLASSLIST: r=dom_method(o,k,a,ac,&h); if(h)return r; break;
    }
    for(int i=P_ARRAY;i<=P_REGEXP;i++)if(o==protos[i]&&i!=P_ERROR&&!(i>=P_TYPEERR&&i<=P_REFERR)&&has_method(b,k)&&strcmp(k,"toString")&&strcmp(k,"valueOf")){ *f=0; return UNDEF; }
    if(!strcmp(k,"toString")||!strcmp(k,"toLocaleString")){ if(o->kind==K_ARR)return vstr(arr_join(o,",")); return vstr(o->kind==K_OBJ&&o->frozen!=2?"[object Object]":tostr(b)); }
    if(!strcmp(k,"valueOf"))return b;
    if(!strcmp(k,"hasOwnProperty")||!strcmp(k,"propertyIsEnumerable")){ int i=key_idx(ARG(0)); if(o->kind==K_ARR&&i>=0)return vbool(i<o->len); const char *nm=tostr(ARG(0)); return vbool(pfindp(o,nm)!=NULL||(o->parent&&o->kind==K_OBJ&&!strcmp(nm,"constructor"))||(o->kind==K_FUN&&!strcmp(nm,"prototype"))); }
    if(!strcmp(k,"isPrototypeOf")){ V x=ARG(0); int g=0; if(x.t==T_OBJ)for(Obj *p=x.u.o->inh;p&&g<64;p=p->inh,g++)if(p==o)return vbool(1); return vbool(0); }
    *f=0; return UNDEF;
}
static V special_get(Obj *o,const char *k,int *f){
    *f=1;
    switch(o->kind){
    case K_ARR:case K_FUN:case K_NAT: if(o->kind==K_ARR&&!strcmp(k,"length"))return vnum(o->len); break;
    case K_MAP:case K_SET: if(!strcmp(k,"size"))return vnum(o->len); break;
    case K_RE:{ Re *r=o->data; if(!strcmp(k,"source"))return vstr(r->src); if(!strcmp(k,"flags"))return vstr(r->flags); if(!strcmp(k,"global"))return vbool(r->g); break; }
    case K_WIN:{ Var *v=vfind(genv,k); if(v)return v->v; break; }
    case K_ELEM:case K_DOC:case K_STYLE:case K_CLASSLIST:case K_DATASET: return dom_get(o,k,f);
    }
    *f=0; return UNDEF;
}
static int special_set(Obj *o,const char *k,V v){
    if(o->kind==K_WIN){ vdef(genv,sdups(k),v); return 1; }
    if(o->kind==K_ELEM||o->kind==K_DOC||o->kind==K_STYLE||o->kind==K_DATASET)return dom_set(o,k,v);
    return 0;
}

/* ---------- natives ---------- */
static const char *inspect(V v,int d){
    if(v.t!=T_OBJ)return d&&v.t==T_STR?scat("'",scat(v.u.s,"'")):tostr(v);
    Obj *o=v.u.o;
    if(is_fn(v))return "[Function]";
    if(o->frozen==2||o->kind==K_DATE||o->kind==K_RE||o->kind==K_ELEM)return tostr(v);
    if(o->kind==K_MAP||o->kind==K_SET)return tostr(v);
    const char *s=NULL; if(o->kind==K_ARR||o->kind==K_OBJ){ V j=stringify(v,UNDEF,UNDEF); if(jx==1){jx=0; return "[Circular]";} if(j.t==T_STR)s=j.u.s; }
    return s?s:tostr(v);
}
static void cout_s(const char *s){
    if(cbuf){ int l=(int)strlen(s); if(cbn+l>=ccap)l=ccap-cbn-1; if(l>0){memcpy(cbuf+cbn,s,(u32)l);cbn+=l;cbuf[cbn]=0;} }
    else{ dbg("[js] "); dbg(s); }
}
static void wappend(const char *s){ int l=(int)strlen(s); if(wlen+l>=WCAP)l=WCAP-1-wlen; if(l>0){memcpy(wbuf+wlen,s,(u32)l);wlen+=l;wbuf[wlen]=0;} }
static const char *uri_enc(const char *s,const char *safe){
    SB b={0}; for(;*s;s++){ u8 c=(u8)*s; int ok=rword(c); for(const char *p=safe;*p;p++)if(*p==c)ok=1; if(ok)sbc(&b,(char)c); else { char t[4]={'%',"0123456789ABCDEF"[c>>4],"0123456789ABCDEF"[c&15],0}; sbs(&b,t); } } return sbstr(&b);
}
static V own_list(V v,int what){   /* 0 keys, 1 values, 2 entries */
    Obj *r=mkarr(); if(v.t!=T_OBJ)return vobj(r); Obj *s=v.u.o;
    if(s->kind==K_ARR)for(int i=0;i<s->len&&!jx;i++){ V p[2]={vstr(itos(i)),s->a[i]}; apush(r,what==2?vobj(arr_from(p,2)):p[what]); }
    if(s->kind==K_PROXY){
        V h=vobj((Obj*)s->data),t=vobj(s->parent); V trap=getp(h,vstr("ownKeys"));
        if(!is_fn(trap))return own_list(t,what);
        V a[1]={t}; V keys=callfn(trap,h,a,1); if(keys.t!=T_OBJ)return vobj(r);
        for(int i=0;i<keys.u.o->len&&!jx;i++){ V k=keys.u.o->a[i]; if(k.t==T_STR&&k.u.s[0]==1)continue; V p[2]={k,what?px_get(s,k,v):UNDEF}; apush(r,what==2?vobj(arr_from(p,2)):p[what]); }
        return vobj(r);
    }
    for(Prop *q=s->props;q&&!jx;q=q->next){ if(q->hide||q->k[0]==1)continue; V p[2]={vstr(q->k),what?pget(v,q):UNDEF}; apush(r,what==2?vobj(arr_from(p,2)):p[what]); }
    return vobj(r);
}
/* ---- Proxy ---- */
static V px_get(Obj *o,V k,V recv){
    V h=vobj((Obj*)o->data),t=vobj(o->parent); V trap=getp(h,vstr("get"));
    if(!is_fn(trap))return getp(t,k);
    V a[3]={t,k.t==T_STR?k:vstr(tostr(k)),recv}; return callfn(trap,h,a,3);
}
static void px_set(Obj *o,V k,V v,V recv){
    V h=vobj((Obj*)o->data),t=vobj(o->parent); V trap=getp(h,vstr("set"));
    if(!is_fn(trap)){ setp(t,k,v); return; }
    V a[4]={t,k.t==T_STR?k:vstr(tostr(k)),v,recv}; callfn(trap,h,a,4);
}
static int px_has(Obj *o,V k){
    V h=vobj((Obj*)o->data),t=vobj(o->parent); V trap=getp(h,vstr("has"));
    if(!is_fn(trap))return truthy(binop(O_IN,k,t));
    V a[2]={t,k}; return truthy(callfn(trap,h,a,2));
}
static V px_del(Obj *o,V k){
    V h=vobj((Obj*)o->data),t=vobj(o->parent); V trap=getp(h,vstr("deleteProperty"));
    if(!is_fn(trap))return delp(t,k);
    V a[2]={t,k}; callfn(trap,h,a,2); return vbool(1);
}
typedef struct { Obj *p; Obj *res; int left,kind; } All;
static V promise_group(V list,int kind){
    V *it; int n=to_list(list,&it); CK;
    All *g=amalloc(sizeof *g); g->p=newprom(); g->res=mkarr(); g->left=n; g->kind=kind;
    for(int i=0;i<n;i++)apush(g->res,UNDEF);
    if(!n&&kind!=NF_RACE)resolve(g->p,vobj(g->res));
    for(int i=0;i<n&&!jx;i++){
        Obj *p=to_promise(it[i]);
        V d[3]={vnum((s32)0),vnum(i),vnum(0)}; V h[2];
        for(int e=0;e<2;e++){ Obj *st=arr_from(d,3); st->a[0]=vnum(e); st->data=g; h[e]=natdata(NF_ALLSTEP,st); }
        then(p,h[0],h[1]);
    }
    return vobj(g->p);
}
static V callnat(Obj *fo,V thisv,V *a,int ac){
    int id=fo->nat; int isnew=thisv.t==T_BOOL&&thisv.u.n;
    if(!stk())return UNDEF;
    switch(id){
    case NF_METHOD:{ const char *k=fo->data; if(thisv.t==T_UND||thisv.t==T_NUL)return thr("TypeError: method called on undefined"); int f=0; V r=builtin_method(thisv,k,a,ac,&f);
        if(!f&&thisv.t==T_OBJ&&has_method(vobj(newarr()),k)){ V *it; int n=to_list(thisv,&it); CK; Obj *tmp=arr_from(it,n); r=builtin_method(vobj(tmp),k,a,ac,&f);
            if(!jx&&inlist(" push pop shift unshift splice sort reverse fill ",k)){ for(int i=0;i<tmp->len&&!jx;i++)setp(thisv,vnum(i),tmp->a[i]); for(int i=tmp->len;i<n&&!jx;i++)delp(thisv,vnum(i)); setp(thisv,vstr("length"),vnum(tmp->len)); } } return r; }
    case NF_BOUND:{ Obj *bd=fo->data; int n=bd->len-1; V *av=amalloc((u32)(n+ac+1)*sizeof(V)); memcpy(av,bd->a+1,(u32)n*sizeof(V)); if(ac)memcpy(av+n,a,(u32)ac*sizeof(V)); return isnew?construct(vobj(fo->parent),av,n+ac):callfn(vobj(fo->parent),bd->a[0],av,n+ac); }
    case NF_LOG:{ SB b={0}; for(int i=0;i<ac;i++){ if(i)sbc(&b,' '); sbs(&b,inspect(a[i],0)); } sbc(&b,'\n'); cout_s(sbstr(&b)); if(page_mode)js_log_add(fo->data?(char)(long)fo->data:'L',sbstr(&b)); return UNDEF; }
    case NF_WRITE:case NF_WRITELN:{ for(int i=0;i<ac;i++)wappend(tostr(a[i])); if(id==NF_WRITELN)wappend("\n"); return UNDEF; }
    case NF_PARSEINT:{ const char *q=tostr(ARG(0)); while(*q==' '||(*q>=9&&*q<=13))q++; int base=ac>1?tonum(a[1]):0,neg=0; if(*q=='-'){neg=1;q++;}else if(*q=='+')q++;
        if((base==0||base==16)&&q[0]=='0'&&(q[1]=='x'||q[1]=='X')){q+=2;base=16;} if(!base)base=10; if(base<2||base>36)return vdbl(d_nan());
        double r=0; int any=0; for(;;q++){ int d=99; char c=*q; if(c>='0'&&c<='9')d=c-'0'; else if(c>='a'&&c<='z')d=c-'a'+10; else if(c>='A'&&c<='Z')d=c-'A'+10; if(d>=base)break; r=r*base+d; any=1; }
        return any?vdbl(neg?-r:r):vdbl(d_nan()); }
    case NF_PARSEFLOAT:{ const char *q=tostr(ARG(0)); while(*q==' '||(*q>=9&&*q<=13))q++; const char *e; double d=d_strtod(q,&e); if(e==q)return vdbl(d_nan()); return vdbl(d); }
    case NF_STRING:return vstr(ac?tostr(a[0]):"");
    case NF_NUMBER:return ac?vdbl(tod(a[0])):vnum(0);
    case NF_BOOLEAN:return vbool(truthy(ARG(0)));
    case NF_ISNAN:return vbool(d_isnan(tod(ARG(0))));
    case NF_ISFINITE:{ double d=tod(ARG(0)); return vbool(!d_isnan(d)&&!d_isinf(d)); }
    case NF_NISNAN:{ V v=ARG(0); return vbool(v.t==T_DBL&&d_isnan(v.u.d)); }
    case NF_NISFINITE:{ V v=ARG(0); return vbool(v.t==T_NUM||(v.t==T_DBL&&!d_isnan(v.u.d)&&!d_isinf(v.u.d))); }
    case NF_ISINT:case NF_NISSAFE:{ V v=ARG(0); if(v.t==T_NUM)return vbool(1); if(v.t!=T_DBL)return vbool(0); double d=v.u.d; return vbool(!d_isnan(d)&&!d_isinf(d)&&m_floor(d)==d&&(id==NF_ISINT||(d>=-9007199254740991.0&&d<=9007199254740991.0))); }
    case NF_MATH1:{ V v=tonumv(ARG(0)); double (*fn)(double)=(double(*)(double))fo->data;
        if(v.t==T_NUM&&(fn==m_floor||fn==m_ceil||fn==m_round||fn==m_trunc))return v; return vdbl(fn(tod(v))); }
    case NF_ABS:{ V v=tonumv(ARG(0)); if(v.t==T_NUM)return v.u.n<0?arith(O_SUB,vnum(0),v):v; return vdbl(v.u.d<0?-v.u.d:v.u.d); }
    case NF_SIGN:{ double d=tod(ARG(0)); if(d_isnan(d))return vdbl(d); return vnum(d<0?-1:d>0?1:0); }
    case NF_MIN:case NF_MAX:{ double r=id==NF_MIN?d_inf():-d_inf(); for(int i=0;i<ac;i++){ double v=tod(a[i]); if(d_isnan(v))return vdbl(v); if(id==NF_MIN?v<r:v>r)r=v; } return vdbl(r); }
    case NF_POW:return arith(O_POW,ARG(0),ARG(1));
    case NF_IMUL:return vnum((s32)((u32)toint32v(ARG(0))*(u32)toint32v(ARG(1))));
    case NF_CLZ32:{ u32 x=(u32)toint32v(ARG(0)); int n=0; while(n<32&&!(x&(0x80000000u>>n)))n++; return vnum(n); }
    case NF_HYPOT:{ double sum=0; for(int i=0;i<ac;i++){ double v=tod(a[i]); sum+=v*v; } return vdbl(m_sqrt(sum)); }
    case NF_RANDOM:return vdbl((double)rnd()/4294967296.0);
    case NF_KEYS:return own_list(ARG(0),0); case NF_VALUES:return own_list(ARG(0),1); case NF_ENTRIES:return own_list(ARG(0),2);
    case NF_OWNNAMES:{ V v=ARG(0); if(v.t!=T_OBJ||v.u.o->kind==K_PROXY)return own_list(v,0); Obj *r=mkarr(); if(v.u.o->kind==K_ARR)for(int i=0;i<v.u.o->len;i++)apush(r,vstr(itos(i))); for(Prop *q=v.u.o->props;q;q=q->next)if(q->k[0]!=1)apush(r,vstr(q->k)); return vobj(r); }
    case NF_GOPD:{ V v=ARG(0); if(v.t!=T_OBJ)return UNDEF; Obj *s=v.u.o; if(s->kind==K_PROXY)s=s->parent; const char *k=tostr(ARG(1)); Obj *d=mkobj(); int idx=key_idx(ARG(1));
        Prop *p=pfindp(s,k);
        if(!p){ if(s->kind==K_ARR&&idx>=0&&idx<s->len)pset(d,"value",s->a[idx]); else if((s->kind==K_FUN)&&!strcmp(k,"prototype"))pset(d,"value",vobj(get_proto(s))); else return UNDEF; }
        else if(p->acc){ pset(d,"get",p->get?vobj(p->get):UNDEF); pset(d,"set",p->set?vobj(p->set):UNDEF); } else pset(d,"value",p->v);
        int frz=s->frozen==1; pset(d,"writable",vbool(!frz)); pset(d,"enumerable",vbool(!p||!p->hide)); pset(d,"configurable",vbool(!frz)); return vobj(d); }
    case NF_PROXY:{ V t=ARG(0),h=ARG(1); if(t.t!=T_OBJ||h.t!=T_OBJ)return thr("TypeError: Cannot create proxy with a non-object");
        if(is_fn(t)){ Obj *o=mknat(NF_PROXYFN); o->parent=t.u.o; o->data=h.u.o; return vobj(o); }
        if(t.u.o->kind==K_ARR){ return t; }        /* arrays keep their identity (indexing, Array.isArray) */
        Obj *o=newobj(K_PROXY); o->parent=t.u.o; o->data=h.u.o; o->inh=t.u.o->inh; return vobj(o); }
    case NF_PROXYFN:{ V h=vobj((Obj*)fo->data),t=vobj(fo->parent); V trap=getp(h,vstr(isnew?"construct":"apply"));
        if(!is_fn(trap))return isnew?construct(t,a,ac):callfn(t,thisv,a,ac);
        Obj *al=arr_from(a,ac); V ca[3]={t,isnew?vobj(al):thisv,isnew?vobj(fo):vobj(al)}; return callfn(trap,h,ca,3); }
    case NF_UPGRADE:{ V el=ARG(0),C=ARG(1); if(el.t!=T_OBJ||!is_fn(C)||C.u.o->kind!=K_FUN)return UNDEF; el.u.o->inh=get_proto(C.u.o); init_on(C.u.o,el,NULL,0); return el; }
    case NF_SETHREF:sethref(tostr(ARG(0))); return UNDEF;
    case NF_RECT: return host_rect(ARG(0));
    case NF_CANVAS: return host_canvas(a,ac);
    case NF_EVAL:{ V s=ARG(0); if(s.t!=T_STR)return s; Node *p=parse_code(s.u.s); if(!p)return thr("SyntaxError: eval");
        for(Node *h=p->hoist;h;h=h->next)if(!vlocal(genv,h->s))vadd(genv,h->s,UNDEF);
        V last=UNDEF; for(Node *q=p->a;q&&!jx;q=q->next)if(q->t==S_FUNC)vdef(genv,q->s,mkfunc(q->a,genv));
        for(Node *q=p->a;q&&!jx;q=q->next){ if(q->t==S_EXPR)last=ev(q->a,genv); else if(ex(q,genv))break; }
        return jx?UNDEF:last; }
    case NF_FROMENTRIES:{ V *it; int n=to_list(ARG(0),&it); Obj *o=mkobj(); for(int i=0;i<n&&!jx;i++){ V k=getp(it[i],vnum(0)); pset(o,tostr(k),getp(it[i],vnum(1))); } return vobj(o); }
    case NF_ASSIGN:{ V t=ARG(0); if(t.t!=T_OBJ)return t; for(int i=1;i<ac;i++)if(a[i].t==T_OBJ)for(Prop *p=a[i].u.o->props;p&&!jx;p=p->next)if(!p->hide)setp(t,vstr(p->k),pget(a[i],p)); return t; }
    case NF_FREEZE:{ V v=ARG(0); if(v.t==T_OBJ&&v.u.o->frozen!=2)v.u.o->frozen=1; return v; }
    case NF_ISFROZEN:{ V v=ARG(0); return vbool(v.t!=T_OBJ||v.u.o->frozen==1); }
    case NF_CREATE:{ Obj *o=newobj(K_OBJ); V p=ARG(0); if(p.t==T_OBJ)o->inh=p.u.o; return vobj(o); }
    case NF_GETPROTO:{ V v=ARG(0); Obj *p=v.t==T_OBJ?v.u.o->inh:v.t==T_STR?protos[P_STRING]:NULL; return p?vobj(p):vnull(); }
    case NF_SETPROTO:{ V v=ARG(0),p=ARG(1); if(v.t==T_OBJ){ int g=0; for(Obj *q=p.t==T_OBJ?p.u.o:NULL;q&&g<64;q=q->inh,g++)if(q==v.u.o)return thr("TypeError: Cyclic __proto__ value"); v.u.o->inh=p.t==T_OBJ?p.u.o:NULL; } return v; }
    case NF_DEFPROP:{ V o=ARG(0),d=ARG(2); if(o.t!=T_OBJ||d.t!=T_OBJ)return o; const char *k=tostr(ARG(1)); V g=getp(d,vstr("get")),s=getp(d,vstr("set"));
        Obj *t=o.u.o; if(t->kind==K_PROXY)t=t->parent;
        if(t->kind==K_ARR&&key_idx(ARG(1))>=0){ setp(vobj(t),ARG(1),getp(d,vstr("value"))); return o; }
        int fresh=!pfindp(t,k);
        if(is_fn(g))defacc(t,k,g,0); if(is_fn(s))defacc(t,k,s,1); if(!is_fn(g)&&!is_fn(s)&&(fresh||pfindp(d.u.o,"value")))pset(t,k,getp(d,vstr("value")));
        Prop *p=pfindp(t,k); if(p){ if(pfindp(d.u.o,"enumerable"))p->hide=!truthy(getp(d,vstr("enumerable"))); else if(fresh)p->hide=1; }
        return o; }
    case NF_OBJECT:return ac&&a[0].t==T_OBJ?a[0]:vobj(mkobj());
    case NF_ARRAY:{ if(ac==1&&a[0].t==T_NUM){ int n=a[0].u.n; if(n<0||n>200000)return thr("RangeError: Invalid array length"); Obj *r=mkarr(); for(int i=0;i<n&&!jx;i++)apush(r,UNDEF); return vobj(r); } return vobj(arr_from(a,ac)); }
    case NF_ARROF:return vobj(arr_from(a,ac));
    case NF_ISARR:{ V v=ARG(0); return vbool(v.t==T_OBJ&&v.u.o->kind==K_ARR); }
    case NF_ARRFROM:{ V s=ARG(0); V *it=NULL; int n=0; if(s.t!=T_UND&&s.t!=T_NUL&&(s.t==T_STR||s.t==T_OBJ))n=to_list(s,&it); CK; Obj *r=arr_from(it,n);
        if(ac>1&&is_fn(a[1]))for(int i=0;i<r->len&&!jx;i++){ V ca[2]={r->a[i],vnum(i)}; r->a[i]=callfn(a[1],UNDEF,ca,2); } return vobj(r); }
    case NF_STRINGIFY:return stringify(ARG(0),ARG(1),ARG(2));
    case NF_PARSEJSON:{ jp=tostr(ARG(0)); jbad=0; V v=jparse(0); jws(); if(jbad||*jp)return thr("SyntaxError: Unexpected token in JSON"); return v; }
    case NF_CLONE:{ V s=stringify(ARG(0),UNDEF,UNDEF); CK; if(s.t!=T_STR)return ARG(0); jp=s.u.s; jbad=0; return jparse(0); }
    case NF_SETTIMEOUT:return addtimer(a,ac,0);
    /* one call per frame (so the screen is updated in between), with the frame time as argument */
    case NF_RAF:{ V f[3]={ARG(0),vnum(16),vnum(vnow+16)}; return addtimer(f,3,0); }
    case NF_SETINTERVAL:return addtimer(a,ac,1);
    case NF_CLEARTIMER:{ int sq=tonum(ARG(0)); for(int i=0;i<ntm;i++)if(tms[i].seq==sq)tms[i].done=1; return UNDEF; }
    case NF_QMICRO:{ Obj *p=newprom(); settle(p,1,UNDEF); then(p,ARG(0),UNDEF); return UNDEF; }
    case NF_NOP:return UNDEF;
    case NF_OBJTOSTR:{ const char *t="Object";
        switch(thisv.t){ case T_UND:t="Undefined";break; case T_NUL:t="Null";break; case T_BOOL:t="Boolean";break; case T_NUM:case T_DBL:t="Number";break; case T_STR:t="String";break;
        default:{ Obj *o=thisv.u.o; t=o->kind==K_ARR?"Array":is_fn(thisv)?"Function":o->kind==K_DATE?"Date":o->kind==K_RE?"RegExp":o->kind==K_MAP?"Map":o->kind==K_SET?"Set":o->kind==K_PROMISE?"Promise":o->frozen==2?"Error":"Object"; } }
        return vstr(scat("[object ",scat(t,"]"))); }
    case NF_ARRNEXT:{ if(thisv.t!=T_OBJ)return UNDEF; Obj *o=thisv.u.o; Prop *p=pfindp(o,"\x01i"); int i=p?tonum(p->v):0; Obj *r=mkobj();
        pset(r,"value",i<o->len?o->a[i]:UNDEF); pset(r,"done",vbool(i>=o->len)); if(p&&i<o->len)p->v=vnum(i+1); return vobj(r); }
    case NF_NOW:return vdbl(now_ms());
    case NF_PERFNOW:return vnum((s32)ms_now());
    case NF_ALERT:{ const char *m=tostr(ARG(0)); if(page_mode)scpy(alert_buf,m,sizeof alert_buf); cout_s(scat("alert: ",scat(m,"\n"))); return UNDEF; }
    case NF_CONFIRM:return vbool(1);
    case NF_PROMPT:return vnull();
    case NF_ERROR:{ int w=(int)(long)fo->data; static const char *n[]={"Error","TypeError","RangeError","SyntaxError","ReferenceError"};
        V e=mkerror(w,n[w-P_ERROR],ac&&a[0].t!=T_UND?tostr(a[0]):""); if(ac>1&&a[1].t==T_OBJ){ V c=getp(a[1],vstr("cause")); pset(e.u.o,"cause",c); } return e; }
    case NF_DATE:{ if(!isnew){ Obj t={0}; double d=now_ms(); t.data=&d; return vstr(date_str(&t,0)); }
        Obj *o=newobj(K_DATE); o->inh=protos[P_DATE]; double *t=amalloc(sizeof(double)); o->data=t;
        if(!ac)*t=now_ms(); else if(ac==1){ V v=toprim(a[0]); *t=v.t==T_STR?parse_date(v.u.s):tod(v); }
        else { int p[7]={0,0,1,0,0,0,0}; for(int i=0;i<ac&&i<7;i++)p[i]=tonum(a[i]); *t=make_ms(p[0],p[1],p[2],p[3],p[4],p[5],p[6]); }
        return vobj(o); }
    case NF_DATEUTC:{ int p[7]={1970,0,1,0,0,0,0}; for(int i=0;i<ac&&i<7;i++)p[i]=tonum(a[i]); return vdbl(make_ms(p[0],p[1],p[2],p[3],p[4],p[5],p[6])); }
    case NF_DATEPARSE:return vdbl(parse_date(tostr(ARG(0))));
    case NF_FROMCHAR:{ SB b={0}; for(int i=0;i<ac;i++){ char t[4]; int l=uenc(t,(u32)toint32v(a[i])&0x1fffff); sbn(&b,t,l); } return vstr(sbstr(&b)); }
    case NF_MAP:case NF_SET:{ Obj *o=newobj(id==NF_MAP?K_MAP:K_SET); o->inh=protos[id==NF_MAP?P_MAP:P_SET]; if(id==NF_MAP)o->data=newarr();
        if(ac&&a[0].t!=T_UND&&a[0].t!=T_NUL){ V *it; int n=to_list(a[0],&it); for(int i=0;i<n&&!jx;i++){ if(id==NF_MAP)map_set(o,getp(it[i],vnum(0)),getp(it[i],vnum(1))); else map_set(o,it[i],UNDEF); } }
        return vobj(o); }
    case NF_REGEXP:{ V p=ARG(0); const char *src,*fl=ac>1?tostr(a[1]):""; if(p.t==T_OBJ&&p.u.o->kind==K_RE){ Re *r=p.u.o->data; src=r->src; if(ac<2)fl=r->flags; } else src=ac?tostr(p):"(?:)"; return re_wrap(re_compile(src,fl)); }
    case NF_PROMISE:{ if(!isnew)return thr("TypeError: Promise constructor requires 'new'"); Obj *p=newprom(); V ca[2]={natdata(NF_RESOLVER,p),natdata(NF_REJECTER,p)};
        callfn(ARG(0),UNDEF,ca,2); if(jx==1){jx=0; settle(p,2,exv);} return vobj(p); }
    case NF_RESOLVER:resolve(fo->data,ARG(0)); return UNDEF;
    case NF_REJECTER:{ Prom *q=((Obj*)fo->data)->data; q->locked=0; settle(fo->data,2,ARG(0)); return UNDEF; }
    case NF_PRESOLVE:return vobj(to_promise(ARG(0)));
    case NF_PREJECT:{ Obj *p=newprom(); settle(p,2,ARG(0)); return vobj(p); }
    case NF_ALL:case NF_ALLSETTLED:case NF_RACE:case NF_ANY:return promise_group(ARG(0),id);
    case NF_ALLSTEP:{ Obj *st=fo->data; All *g=st->data; int rej=st->a[0].u.n,i=st->a[1].u.n; V v=ARG(0);
        if(g->kind==NF_RACE){ settle(g->p,rej?2:1,v); return UNDEF; }
        if(g->kind==NF_ALL&&rej){ settle(g->p,2,v); return UNDEF; }
        if(g->kind==NF_ANY&&!rej){ settle(g->p,1,v); return UNDEF; }
        if(g->kind==NF_ALLSETTLED){ Obj *r=mkobj(); pset(r,"status",vstr(rej?"rejected":"fulfilled")); pset(r,rej?"reason":"value",v); v=vobj(r); }
        g->res->a[i]=v; if(!--g->left){ if(g->kind==NF_ANY)settle(g->p,2,mkerror(P_ERROR,"AggregateError","All promises were rejected")); else settle(g->p,1,vobj(g->res)); }
        return UNDEF; }
    case NF_WS:{ if(!js_ws_hook||!page_mode)return vnum(0);
        int op=(int)tonum(ARG(0)); V d=ARG(2); int id=(int)tonum(ARG(1));
        if(op==0||op==1){ const char *s=tostr(d); int n=(int)strlen(s); u8 *b=amalloc((u32)n+1); int o=0;
            for(int i=0;i<n;i++){ if((u8)s[i]==0xC0&&(u8)s[i+1]==0x80){ b[o++]=0; i++; } else b[o++]=(u8)s[i]; } b[o]=0; return vnum(js_ws_hook(op,id,b,o)); }
        if(op==2&&d.t==T_OBJ&&d.u.o->kind==K_ARR){ Obj *a2=d.u.o; u8 *b=amalloc((u32)a2->len+1); for(int i=0;i<a2->len;i++)b[i]=(u8)(int)tonum(a2->a[i]); return vnum(js_ws_hook(2,id,b,a2->len)); }
        if(op==3)return vnum(js_ws_hook(3,id,0,(int)tonum(d)));
        return vnum(0); }
    case NF_FETCH:{ Obj *p=newprom();
        if(!page_mode){ settle(p,2,mkerror(P_TYPEERR,"TypeError","Failed to fetch (no page is open)")); return vobj(p); }
        FReq *q=amalloc(sizeof *q); q->id=++freq_seq; q->url=tostr(ARG(0)); q->method=tostr(ARG(1)); q->body=tostr(ARG(2)); q->hdr=tostr(ARG(3)); q->prom=p;
        FReq **t=&freqs; while(*t)t=&(*t)->next; *t=q; return vobj(p); }
    case NF_STORE:{ int op=tonum(ARG(0)); const char *k=tostr(ARG(1));
        if(op==3){ for(int i=0;i<64;i++){ int n=(int)strlen(k); if(store[i].used&&!strncmp(store[i].k,k,(u32)n))store[i].used=0; } return UNDEF; }
        int at=-1,fr=-1; for(int i=0;i<64;i++){ if(store[i].used){ if(!strcmp(store[i].k,k))at=i; } else if(fr<0)fr=i; }
        if(op==0)return at>=0?vstr(sdups(store[at].v)):vnull();
        if(op==2){ if(at>=0)store[at].used=0; return UNDEF; }
        const char *v=tostr(ARG(2)); if(at<0)at=fr;
        if(at<0||strlen(k)>=sizeof store[0].k||strlen(v)>=sizeof store[0].v)return thr("QuotaExceededError: storage is full");
        store[at].used=1; scpy(store[at].k,k,sizeof store[0].k); scpy(store[at].v,v,sizeof store[0].v); return UNDEF; }
    case NF_PREVENT:if(thisv.t==T_OBJ)pset(thisv.u.o,"defaultPrevented",vbool(1)); return UNDEF;
    case NF_STOPPROP:if(thisv.t==T_OBJ)pset(thisv.u.o,"__stop",vbool(1)); return UNDEF;
    case NF_ENCURIC:return vstr(uri_enc(tostr(ARG(0)),"-_.!~*'()"));
    case NF_ENCURI:return vstr(uri_enc(tostr(ARG(0)),"-_.!~*'();/?:@&=+$,#"));
    case NF_DECURI:{ const char *s=tostr(ARG(0)); SB b={0}; for(;*s;s++){ if(*s=='%'&&hexv(s[1])>=0&&hexv(s[2])>=0){ sbc(&b,(char)(hexv(s[1])*16+hexv(s[2]))); s+=2; } else sbc(&b,*s); } return vstr(sbstr(&b)); }
    case NF_FUNCTION:{ SB b={0}; sbs(&b,"(function("); for(int i=0;i+1<ac;i++){ if(i)sbc(&b,','); sbs(&b,tostr(a[i])); } sbs(&b,"\n){"); if(ac)sbs(&b,tostr(a[ac-1])); sbs(&b,"\n})");
        Node *p=parse_code(sbstr(&b)); if(!p||!p->a||p->a->t!=S_EXPR)return thr(scat("SyntaxError: Function: ",p?"not an expression":perrmsg)); return ev(p->a->a,genv); }
    }
    return UNDEF;
}

/* ---------- globals ---------- */
static void defn(Obj *o,const char *k,int id){ pset(o,k,vobj(mknat(id))); }
static void defg(const char *k,int id){ vdef(genv,k,vobj(mknat(id))); }
static Obj *defclass(const char *name,int id,int pi){
    Obj *c=mknat(id); c->proto=protos[pi]; protos[pi]->parent=c; vdef(genv,name,vobj(c)); return c;
}
static void math1(Obj *m,const char *k,double (*fn)(double)){ Obj *o=mknat(NF_MATH1); o->data=(void*)fn; pset(m,k,vobj(o)); }
static void dom_globals(void);
static void init_globals(void){
    genv=newenv(NULL); genv->isfn=1;
    for(int i=0;i<16;i++){ protos[i]=newobj(K_OBJ); if(i)protos[i]->inh=protos[P_OBJECT]; }
    protos[P_ARRAY]->data="Array";
    for(int i=P_TYPEERR;i<=P_REFERR;i++)protos[i]->inh=protos[P_ERROR];
    winobj=newobj(K_WIN); winobj->inh=protos[P_OBJECT];
    Obj *con=mkobj(); static const char *cn[]={"log","info","warn","error","debug","dir","trace","table",0}; for(int i=0;cn[i];i++)defn(con,cn[i],NF_LOG);
    getp(vobj(con),vstr("warn")).u.o->data=(void*)(long)'W'; getp(vobj(con),vstr("error")).u.o->data=(void*)(long)'E';
    static const char *cq[]={"group","groupEnd","groupCollapsed","time","timeEnd",0}; for(int i=0;cq[i];i++)defn(con,cq[i],NF_NOP);
    vdef(genv,"console",vobj(con));
    Obj *m=mkobj(); defn(m,"abs",NF_ABS); defn(m,"min",NF_MIN); defn(m,"max",NF_MAX); defn(m,"random",NF_RANDOM); defn(m,"pow",NF_POW); defn(m,"sign",NF_SIGN); defn(m,"hypot",NF_HYPOT); defn(m,"imul",NF_IMUL); defn(m,"clz32",NF_CLZ32);
    math1(m,"floor",m_floor); math1(m,"ceil",m_ceil); math1(m,"round",m_round); math1(m,"trunc",m_trunc); math1(m,"sqrt",m_sqrt); math1(m,"cbrt",m_cbrt); math1(m,"log2",m_log2); math1(m,"log10",m_log10); math1(m,"log",m_log); math1(m,"exp",m_exp);
    math1(m,"sin",m_sin); math1(m,"cos",m_cos); math1(m,"tan",m_tan); math1(m,"asin",m_asin); math1(m,"acos",m_acos); math1(m,"atan",m_atan); math1(m,"sinh",m_sinh); math1(m,"cosh",m_cosh); math1(m,"tanh",m_tanh);
    { Obj *o=mknat(NF_NOP); o->nat=NF_NOP; (void)o; }
    pset(m,"PI",vdbl(3.141592653589793)); pset(m,"E",vdbl(2.718281828459045)); pset(m,"LN2",vdbl(0.6931471805599453)); pset(m,"LN10",vdbl(2.302585092994046)); pset(m,"LOG2E",vdbl(1.4426950408889634));
    pset(m,"LOG10E",vdbl(0.4342944819032518)); pset(m,"SQRT2",vdbl(1.4142135623730951)); pset(m,"SQRT1_2",vdbl(0.7071067811865476));
    vdef(genv,"Math",vobj(m));
    Obj *js=mkobj(); defn(js,"stringify",NF_STRINGIFY); defn(js,"parse",NF_PARSEJSON); vdef(genv,"JSON",vobj(js));
    Obj *ob=defclass("Object",NF_OBJECT,P_OBJECT);
    defn(ob,"keys",NF_KEYS); defn(ob,"values",NF_VALUES); defn(ob,"entries",NF_ENTRIES); defn(ob,"fromEntries",NF_FROMENTRIES); defn(ob,"assign",NF_ASSIGN); defn(ob,"freeze",NF_FREEZE); defn(ob,"isFrozen",NF_ISFROZEN);
    defn(ob,"create",NF_CREATE); defn(ob,"getPrototypeOf",NF_GETPROTO); defn(ob,"setPrototypeOf",NF_SETPROTO); defn(ob,"defineProperty",NF_DEFPROP); defn(ob,"getOwnPropertyNames",NF_OWNNAMES);
    Obj *ar=defclass("Array",NF_ARRAY,P_ARRAY); defn(ar,"isArray",NF_ISARR); defn(ar,"from",NF_ARRFROM); defn(ar,"of",NF_ARROF);
    defclass("Function",NF_FUNCTION,P_FUNCTION);
    Obj *nu=defclass("Number",NF_NUMBER,P_NUMBER); defn(nu,"isInteger",NF_ISINT); defn(nu,"parseInt",NF_PARSEINT); defn(nu,"parseFloat",NF_PARSEFLOAT); defn(nu,"isNaN",NF_NISNAN); defn(nu,"isFinite",NF_NISFINITE); defn(nu,"isSafeInteger",NF_NISSAFE);
    pset(nu,"MAX_SAFE_INTEGER",vdbl(9007199254740991.0)); pset(nu,"MIN_SAFE_INTEGER",vdbl(-9007199254740991.0)); pset(nu,"EPSILON",vdbl(2.220446049250313e-16));
    pset(nu,"MAX_VALUE",vdbl(1.7976931348623157e308)); pset(nu,"MIN_VALUE",vdbl(5e-324)); pset(nu,"POSITIVE_INFINITY",vdbl(d_inf())); pset(nu,"NEGATIVE_INFINITY",vdbl(-d_inf())); pset(nu,"NaN",vdbl(d_nan()));
    Obj *st=defclass("String",NF_STRING,P_STRING); defn(st,"fromCharCode",NF_FROMCHAR); defn(st,"fromCodePoint",NF_FROMCHAR);
    Obj *da=defclass("Date",NF_DATE,P_DATE); defn(da,"now",NF_NOW); defn(da,"UTC",NF_DATEUTC); defn(da,"parse",NF_DATEPARSE);
    defclass("Map",NF_MAP,P_MAP); defclass("Set",NF_SET,P_SET); vdef(genv,"WeakMap",vget(genv,"Map")); vdef(genv,"WeakSet",vget(genv,"Set"));
    defclass("RegExp",NF_REGEXP,P_REGEXP);
    Obj *pm=defclass("Promise",NF_PROMISE,P_PROMISE); defn(pm,"resolve",NF_PRESOLVE); defn(pm,"reject",NF_PREJECT); defn(pm,"all",NF_ALL); defn(pm,"allSettled",NF_ALLSETTLED); defn(pm,"race",NF_RACE); defn(pm,"any",NF_ANY);
    static const char *en[]={"Error","TypeError","RangeError","SyntaxError","ReferenceError"};
    for(int i=0;i<5;i++){ Obj *c=defclass(en[i],NF_ERROR,P_ERROR+i); c->data=(void*)(long)(P_ERROR+i); pset(protos[P_ERROR+i],"name",vstr(en[i])); }
    defg("Boolean",NF_BOOLEAN); defg("parseInt",NF_PARSEINT); defg("parseFloat",NF_PARSEFLOAT); defg("isNaN",NF_ISNAN); defg("isFinite",NF_ISFINITE); vdef(genv,"NaN",vdbl(d_nan())); vdef(genv,"Infinity",vdbl(d_inf()));
    defg("setTimeout",NF_SETTIMEOUT); defg("setInterval",NF_SETINTERVAL); defg("__fetch",NF_FETCH); defg("__ws",NF_WS); defg("__store",NF_STORE); defg("requestAnimationFrame",NF_RAF); defg("clearTimeout",NF_CLEARTIMER); defg("clearInterval",NF_CLEARTIMER); defg("cancelAnimationFrame",NF_CLEARTIMER);
    defg("queueMicrotask",NF_QMICRO); defg("structuredClone",NF_CLONE);
    defg("eval",NF_EVAL); defg("Proxy",NF_PROXY); defg("__upgrade",NF_UPGRADE);
    defn(ob,"getOwnPropertyDescriptor",NF_GOPD);
    defg("alert",NF_ALERT); defg("confirm",NF_CONFIRM); defg("prompt",NF_PROMPT);
    defg("encodeURIComponent",NF_ENCURIC); defg("encodeURI",NF_ENCURI); defg("decodeURIComponent",NF_DECURI); defg("decodeURI",NF_DECURI);
    Obj *pf=mkobj(); defn(pf,"now",NF_PERFNOW); vdef(genv,"performance",vobj(pf));
    vdef(genv,"window",vobj(winobj)); vdef(genv,"self",vobj(winobj)); vdef(genv,"globalThis",vobj(winobj)); vdef(genv,"undefined",UNDEF);
    dom_globals();
}
