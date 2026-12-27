/* js_live.h - a page whose scripts stay alive after loading: events, timers, fetch (included by js.c).
   The browser re-serialises the DOM whenever a script changed it; every element carries data-njs="id". */
static u32 t0; static char page_url[300],nav_buf[300];
static const char *(*ext_loader)(const char *src,int *len);
static void sethref(const char *u){
    scpy(page_url,u,sizeof page_url);
    Var *lv=vfind(genv,"location"); if(lv&&lv->v.t==T_OBJ)pset(lv->v.u.o,"href",vstr(sdups(page_url)));
}
/* ---- ES modules ---- */
static Obj *modules;
static const char *url_join(const char *base,const char *ref){
    if(strstr(ref,"://")||!strncmp(ref,"data:",5))return sdups(ref);
    const char *c=strstr(base,"://"); if(!c)return sdups(ref);
    if(ref[0]=='/'&&ref[1]=='/')return scat(sdup(base,(int)(c-base)+1),ref);
    const char *h=c+3; while(*h&&*h!='/'&&*h!='?'&&*h!='#')h++;
    int org=(int)(h-base);
    if(ref[0]=='/')return scat(sdup(base,org),ref);
    const char *end=h; while(*end&&*end!='?'&&*end!='#')end++;
    while(end>h&&end[-1]!='/')end--;
    SB b={0}; if(end>h)sbn(&b,h,(int)(end-h)); else sbc(&b,'/');
    for(;;){
        if(ref[0]=='.'&&ref[1]=='/'){ ref+=2; continue; }
        if(ref[0]=='.'&&ref[1]=='.'&&ref[2]=='/'){ ref+=3; if(b.n>1){ b.n--; while(b.n>1&&b.p[b.n-1]!='/')b.n--; b.p[b.n]=0; } continue; }
        break;
    }
    sbs(&b,ref); return scat(sdup(base,org),sbstr(&b));
}
/* evaluate one module (once) and return its exports object */
static V mod_run(const char *url,const char *code){
    if(!modules)modules=newobj(K_OBJ);
    Prop *p=pfindp(modules,url); if(p)return p->v;
    Obj *exp=mkobj(); pset(modules,url,vobj(exp));
    Node *prog=parse_code(code);
    if(!prog){ { char m[220]; ksnprintf(m,sizeof m,"%s - SyntaxError: %s",url,perrmsg?perrmsg:"?"); js_log_add('E',m); }
        dbg("js: syntax error in module "); dbg(url); dbg(": "); dbg(perrmsg?perrmsg:"?"); dbg("\n"); return vobj(exp); }
    Env *e=newenv(genv); e->isfn=1; vadd(e,"%url",vstr(sdups(url))); vadd(e,"%exports",vobj(exp)); vadd(e,"this",UNDEF);
    for(Node *h=prog->hoist;h;h=h->next)if(!vlocal(e,h->s))vadd(e,h->s,UNDEF);
    exec_list(prog->a,e); blabel=NULL;
    return vobj(exp);
}
static V mod_import(const char *spec,Env *e){
    Var *u=vfind(e,"%url"); const char *url=url_join(u?u->v.u.s:page_url,spec);
    if(modules){ Prop *p=pfindp(modules,url); if(p)return p->v; }
    int l=0; const char *src=ext_loader&&page_mode?ext_loader(url,&l):NULL;
    if(!src){ { char m[220]; ksnprintf(m,sizeof m,"module not loaded: %s",url); js_log_add('E',m); } dbg("js: module not loaded: "); dbg(url); dbg("\n"); return vobj(mkobj()); }
    if(depth>40)return thr("RangeError: module graph too deep");
    depth++; V r=mod_run(url,sdup(src,l)); depth--; return r;
}
static V mod_dynimport(V spec,Env *e){
    const char *s=tostr(spec); CK; Obj *p=newprom();
    V m=mod_import(s,e);
    if(jx==1){ jx=0; settle(p,2,exv); }
    else if(!jx){ if(m.t==T_OBJ&&m.u.o->props)resolve(p,m); else settle(p,2,mkerror(P_TYPEERR,"TypeError","Failed to fetch dynamically imported module")); }
    return vobj(p);
}
static V mod_meta(Env *e){
    Var *u=vfind(e,"%url"); Obj *m=mkobj(),*env=mkobj(); pset(m,"url",u?u->v:vstr(sdups(page_url)));
    pset(env,"MODE",vstr("production")); pset(env,"PROD",vbool(1)); pset(env,"DEV",vbool(0)); pset(env,"BASE_URL",vstr("/")); pset(m,"env",vobj(env)); return vobj(m);
}
static void page_free(void){
    if(page_mode&&ar){ pg_free(ar,(u32)init_pages); ar=NULL; droot=NULL; idtab=NULL; nids=0; freqs=NULL; mq=NULL; ntm=0; co=NULL; }
    modules=NULL; page_mode=0; jx=0;
}
void js_page_close(void){ page_free(); nav_buf[0]=0; alert_buf[0]=0; }
int js_page_live(void){ return page_mode&&ar&&droot; }
static void enter(void){ char base=0; stack_lo=&base-MAXSTACK; steps=0; depth=0; jx=0; vnow=(int)(ms_now()-t0); }
static void leave(void){
    if(oom){ js_log_add('E',"out of memory: scripts stopped"); page_free(); return; }
    int fatal=jx==2; if(jx)report(jx==2?"fatal":"uncaught"); jx=0; run_micro(); if(jx==2)fatal=1; jx=0;
    flush_write(); jx=0;
    Var *lv=vfind(genv,"location");
    if(lv){ const char *to=NULL;
        if(lv->v.t==T_STR){ to=lv->v.u.s; }
        else if(lv->v.t==T_OBJ){ V h=getp(lv->v,vstr("href")); if(h.t==T_STR&&strcmp(h.u.s,page_url))to=h.u.s;
            V r=getp(lv->v,vstr("__reload")); if(truthy(r)){ to=page_url; pset(lv->v.u.o,"__reload",vbool(0)); } }
        if(to&&to[0]){ scpy(nav_buf,to,sizeof nav_buf); if(lv->v.t==T_OBJ)pset(lv->v.u.o,"href",vstr(sdups(page_url))); else lv->v=UNDEF; }
    }
    jx=0; if(fatal)page_free();            /* out of memory or runaway: stop the page's scripts */
}
static int dom_dirty(void){ return js_page_live()&&(droot->dirty||layout_pending); }
int js_page_serialize(u8 *dst,int cap){
    if(!js_page_live())return -1;
    enter(); if(oom){ page_free(); return -1; } marking=1; Out o={0}; o.d=dst; o.cap=cap; o.budget=2000000; emit(&o,droot,0); dst[o.n]=0; marking=0; droot->dirty=0;
    layout_pending=0;
    if(oom){ page_free(); return -1; }
    if(jx==2){ page_free(); } jx=0; return o.n;
}
int js_page_open(const u8 *src,int n,u8 *dst,int cap,const char *url,const char *(*loader)(const char *,int *),int vw,int vh){
    js_page_close();
    page_dst=dst; page_cap=cap; laid_out=0; forced=0; layout_pending=0;
    int any=0;
    for(int i=0;i+8<n&&!any;i++){
        if(src[i]=='<'&&cimatch(src+i,src+n,"<script"))any=1;
        if(isws((char)src[i])&&lc(src[i+1])=='o'&&lc(src[i+2])=='n'&&(cimatch(src+i+1,src+n,"onclick")||cimatch(src+i+1,src+n,"onchange")||cimatch(src+i+1,src+n,"oninput")||cimatch(src+i+1,src+n,"onsubmit")))any=1;
    }
    if(!any)return -1;
    page_mode=1; init_pages=PAGE_HEAP; int pages=init_js(); init_pages=16384;
    if(!pages){ page_mode=0; return -1; }
    int keep=pages; init_pages=keep;
    t0=ms_now(); scpy(page_url,url,sizeof page_url); ext_loader=loader;
    char base=0; stack_lo=&base-MAXSTACK;
    bytemode=!valid_utf8(src,n);
    droot=dom_parse_js((const char*)sdup((const char*)src,n),n);
    if(jx){ page_free(); return -1; }
    { Var *lv=vfind(genv,"location"); if(lv&&lv->v.t==T_OBJ){ Obj *l=lv->v.u.o; pset(l,"href",vstr(sdups(page_url)));
        const char *p=strchr(page_url,':'); if(p&&p[1]=='/'&&p[2]=='/'){ pset(l,"protocol",vstr(sdup(page_url,(int)(p-page_url)+1)));
            const char *h=p+3,*e=h; while(*e&&*e!='/'&&*e!='?'&&*e!='#')e++; pset(l,"host",vstr(sdup(h,(int)(e-h)))); pset(l,"hostname",vstr(sdup(h,(int)(e-h)))); pset(l,"origin",vstr(sdup(page_url,(int)(e-page_url))));
            const char *q=e; while(*q&&*q!='?'&&*q!='#')q++; pset(l,"pathname",vstr(q>e?sdup(e,(int)(q-e)):"/")); const char *z=q; while(*z&&*z!='#')z++; pset(l,"search",vstr(sdup(q,(int)(z-q)))); pset(l,"hash",vstr(sdups(z))); } } }
    { Var *ls=vfind(genv,"localStorage"); const char *p=strchr(page_url,'/'); int l=(int)strlen(page_url); if(p&&p[1]=='/'){ const char *e=strchr(p+2,'/'); if(e)l=(int)(e-page_url); }
      if(ls&&ls->v.t==T_OBJ)pset(ls->v.u.o,"__p",vstr(scat(sdup(page_url,l),"|"))); }
    pset(winobj,"innerWidth",vnum(vw)); pset(winobj,"innerHeight",vnum(vh));
    { Var *lv=vfind(genv,"location"); if(lv&&lv->v.t==T_OBJ){ Prop *o=pfindp(lv->v.u.o,"origin"); if(o)vdef(genv,"origin",o->v); } }
    modules=NULL;
    Obj *list=newarr(); for(DN *d=droot;d;d=dn_next(d,droot))if(d->type==0&&!strcmp(d->tag,"script")){
        const char *t=dn_attr(d,"type"); if(dn_attr(d,"nomodule"))continue; if(!t||!*t||!stricmp(t,"module")||!stricmp(t,"text/javascript")||!stricmp(t,"application/javascript"))apush(list,wrap(d)); }
    /* classic scripts first, then deferred ones and modules (which may not use import) */
    for(int pass=0;pass<2;pass++)for(int i=0;i<list->len&&jx!=2&&!oom;i++){
        DN *d=unwrap(list->a[i]); if(!d->parent)continue;
        const char *t=dn_attr(d,"type"); int later=dn_attr(d,"defer")!=NULL||(t&&!stricmp(t,"module")); if(later!=pass)continue;
        const char *code=d->first&&d->first->type==1?d->first->text:"";
        const char *sa=dn_attr(d,"src");
        if(sa)ksnprintf(jlog_src,sizeof jlog_src,"%s",sa); else ksnprintf(jlog_src,sizeof jlog_src,"inline script %d",i+1);
        if(sa){ int l=0; const char *x=ext_loader?ext_loader(sa,&l):NULL; code=x?sdup(x,l):""; }
        d->type=3; d->first=d->last=NULL; touch(d);
        cur_script=write_after=d; wlen=0; wbuf[0]=0; stack_lo=&base-MAXSTACK;
        pset(docobj,"currentScript",t&&!stricmp(t,"module")?vnull():wrap(d));
        if(t&&!stricmp(t,"module")){
            const char *mu=sa?url_join(page_url,sa):scat(page_url,scat("#inline",itos(i)));
            depth=0; steps=0; jx=0;
            if(sa){ Env *top=newenv(genv); mod_import(mu,top); } else mod_run(mu,code);
            if(jx){ report(jx==2?"fatal":"uncaught"); if(jx==1)jx=0; }
            if(jx!=2){ run_micro(); jx=0; }
        } else run_script(code);
        flush_write(); cur_script=NULL; pset(docobj,"currentScript",vnull()); jx=0;
    }
    wlen=0; wbuf[0]=0; jlog_src[0]=0;
    if(!oom)run_deferred();
    jx=0;
    if(oom){ js_log_add('E',"out of memory: scripts stopped"); page_free(); return -1; }
    if(wlen){ DN *f=fragment(wbuf); dn_insert(body(),f,NULL); wlen=0; }
    leave();
    if(!js_page_live())return -1;
    return js_page_serialize(dst,cap);
}
static DN *by_nid(int id){ return id>0&&id<=nids?idtab[id]:NULL; }
/* returns 1 if the default action was cancelled */
static int send(DN *n,const char *type,const char *key){
    V ev=make_event(type,UNDEF); if(key)pset(ev.u.o,"key",vstr(key));
    dispatch(n,ev);
    return truthy(getp(ev,vstr("defaultPrevented")));
}
static int on_path(DN *n,const char *tag){ for(;n&&n->type==0;n=n->parent)if(!strcmp(n->tag,tag))return 1; return 0; }
int js_page_click(int nid){
    if(!js_page_live())return 0; DN *n=by_nid(nid); if(!n)return 0; enter();
    DN *box=NULL; for(DN *x=n;x&&x->type==0;x=x->parent)if(!strcmp(x->tag,"input")){ const char *t=dn_attr(x,"type"); if(t&&(!stricmp(t,"checkbox")||!stricmp(t,"radio"))){ box=x; break; } }
    int before=box&&dn_attr(box,"checked");
    if(box)dn_setattr(box,"checked",before&&stricmp(dn_attr(box,"type"),"radio")?NULL:"");
    int pv=send(n,"click",NULL);
    if(box&&!pv){ send(box,"input",NULL); send(box,"change",NULL); }
    if(box&&pv)dn_setattr(box,"checked",before?"":NULL);
    if(!pv&&on_path(n,"a")){ for(DN *x=n;x&&x->type==0;x=x->parent)if(!strcmp(x->tag,"a")){ const char *h=dn_attr(x,"href");
        if(h&&!strncmp(h,"javascript:",11)){ const char *c=h+11; if(*c)run_script(sdups(c)); pv=1; } break; } }
    leave(); return pv;
}
/* the user edited a form control */
void js_page_input(int nid,const char *val,int checked,int committed){
    if(!js_page_live())return; DN *n=by_nid(nid); if(!n)return; enter();
    const char *t=dn_attr(n,"type");
    if(checked>=0&&t&&(!stricmp(t,"checkbox")||!stricmp(t,"radio")))dn_setattr(n,"checked",checked?"":NULL);
    else if(!strcmp(n->tag,"textarea")){ if(val)set_text(n,val); }
    else if(val)dn_setattr(n,"value",sdups(val));
    send(n,committed?"change":"input",NULL); leave();
}
int js_page_key(int nid,const char *key){
    if(!js_page_live())return 0; DN *n=by_nid(nid); if(!n)n=body(); enter();
    int pv=send(n,"keydown",key); if(!pv)send(n,"keyup",key); leave(); return pv;
}
int js_page_submit(int nid){
    if(!js_page_live())return 0; DN *n=by_nid(nid); enter(); while(n&&n->type==0&&strcmp(n->tag,"form"))n=n->parent;
    int pv=n&&n->type==0?send(n,"submit",NULL):0; leave(); return pv;
}
/* run due timers; returns 1 if the document changed */
int js_page_tick(void){
    if(!js_page_live())return 0;
    if(!mq){ int due=0,now=(int)(ms_now()-t0); for(int i=0;i<ntm;i++)if(!tms[i].done&&tms[i].delay<=now){due=1;break;} if(!due)return dom_dirty(); }
    forced=0; enter(); run_micro();
    for(int k=0;k<8&&jx!=2;k++){
        int best=-1; for(int i=0;i<ntm;i++)if(!tms[i].done&&tms[i].delay<=vnow&&(best<0||tms[i].delay<tms[best].delay||(tms[i].delay==tms[best].delay&&tms[i].seq<tms[best].seq)))best=i;
        if(best<0)break;
        Tm cur=tms[best]; if(cur.iv)tms[best].delay=vnow+cur.iv; else tms[best].done=1;
        steps=0; callfn(cur.fn,vobj(winobj),cur.args,cur.argc); if(jx==1){ report("uncaught"); jx=0; } run_micro();
    }
    leave(); return dom_dirty();
}
int js_page_dirty(void){ return dom_dirty(); }
const char *js_page_nav(void){ static char out[300]; if(!nav_buf[0])return NULL; scpy(out,nav_buf,sizeof out); nav_buf[0]=0; return out; }
const char *js_page_alert(void){ static char out[160]; if(!alert_buf[0])return NULL; scpy(out,alert_buf,sizeof out); alert_buf[0]=0; return out; }
int js_page_fetch(const char **url,const char **method,const char **body,const char **hdr){
    if(!js_page_live())return 0;
    for(FReq *q=freqs;q;q=q->next)if(!q->sent){ q->sent=1; *url=q->url; *method=q->method; *body=q->body; *hdr=q->hdr; return q->id; }
    return 0;
}
int (*js_ws_hook)(int op,int id,const u8 *data,int len);
void js_page_ws_event(int id,int type,const u8 *data,int len){
    if(!js_page_live())return;
    V f=vget(genv,"__wsev"); if(!is_fn(f))return;
    enter();
    V a[3]={vnum(id),vnum(type),vnum(len)};
    if(type==1)a[2]=vstr(sdup((const char*)data,len));
    else if(type==2){ Obj *r=mkarr(); for(int i=0;i<len&&!oom;i++)apush(r,vnum(data[i])); a[2]=vobj(r); }
    callfn(f,UNDEF,a,3);
    leave();
}
/* status 0 = network error */
void js_page_fetch_done(int id,int status,const u8 *data,int len,const char *ctype,const char *url){
    if(!js_page_live())return;
    for(FReq **p=&freqs;*p;p=&(*p)->next)if((*p)->id==id){
        FReq *q=*p; *p=q->next; enter();
        if(!status)settle(q->prom,2,mkerror(P_TYPEERR,"TypeError","Failed to fetch"));
        else{ Obj *a=mkarr(); apush(a,vnum(status)); apush(a,vstr(sdup((const char*)data,len))); apush(a,vstr(sdups(ctype))); apush(a,vstr(sdups(url))); resolve(q->prom,vobj(a)); }
        leave(); return;
    }
}
