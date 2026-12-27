/* js_dom.h - a real DOM tree for scripts, and HTML integration (included by js.c).
   Nodes remember their source span: anything a script did not touch is copied back byte for byte. */
typedef struct DA { const char *name,*val; struct DA *next; } DA;
typedef struct DN DN;
struct DN { int nid; u8 type,dirty,adirty;           /* type: 0 element, 1 text, 2 comment/other, 3 placeholder, 4 root/fragment */
    const char *tag,*text,*src; int s0,s1,e0,e1; DA *attrs; DN *parent,*first,*last,*next,*prev; Obj *js,*lis; };
static DN **idtab; static int nids,idcap,marking;
static DN *droot,*cur_script,*write_after; static Obj *doclis,*curev;
static int lc(int c){return c>='A'&&c<='Z'?c+32:c;}
static int cimatch(const u8 *p,const u8 *end,const char *lit){ int l=(int)strlen(lit); if(p+l>end)return 0; for(int i=0;i<l;i++)if(lc(p[i])!=lit[i])return 0; return 1; }
static int isws(char c){ return c==' '||(c>=9&&c<=13); }
static const char *lower(const char *s,int n){ char *o=amalloc((u32)n+1); for(int i=0;i<n;i++)o[i]=(char)lc((u8)s[i]); return o; }
static int word_in(const char *list,const char *w){ return inlist(list,w); }
static int is_void(const char *t){ return word_in(" area base br col embed hr img input link meta param source track wbr ",t); }
static const char *html_escape(const char *s,int attr){
    SB b={0}; for(;*s;s++){ if(*s=='&')sbs(&b,"&amp;"); else if(*s=='<')sbs(&b,"&lt;"); else if(*s=='>')sbs(&b,"&gt;"); else if(*s=='"'&&attr)sbs(&b,"&quot;"); else sbc(&b,*s); } return sbstr(&b);
}
static const char *html_decode(const char *s,int n){
    SB b={0};
    for(int i=0;i<n;i++){
        if(s[i]=='&'){
            static const struct{const char *e,*r;} t[]={{"amp;","&"},{"lt;","<"},{"gt;",">"},{"quot;","\""},{"apos;","'"},{"nbsp;"," "},{0,0}};
            int hit=0; for(int k=0;t[k].e;k++){ int l=(int)strlen(t[k].e); if(i+1+l<=n&&!strncmp(s+i+1,t[k].e,(u32)l)){ sbs(&b,t[k].r); i+=l; hit=1; break; } }
            if(!hit&&i+2<n&&s[i+1]=='#'){ int j=i+2,base=10; u32 c=0; if(s[j]=='x'||s[j]=='X'){base=16;j++;} int st=j; while(j<n&&hexv(s[j])>=0&&hexv(s[j])<base&&c<0x110000)c=c*base+hexv(s[j++]); if(j>st&&j<n&&s[j]==';'){ char u[4]; int l=uenc(u,c); sbn(&b,u,l); i=j; hit=1; } }
            if(hit)continue;
        }
        sbc(&b,s[i]);
    }
    return sbstr(&b);
}
static DN *dn_new(int type){ DN *d=amalloc(sizeof(DN)); d->type=(u8)type; d->s0=d->e0=-1; return d; }
static void touch(DN *n){ for(int g=0;n&&g<1000;n=n->parent,g++)n->dirty=1; }
static void dn_remove(DN *c){
    DN *p=c->parent; if(!p)return; touch(p);
    if(c->prev)c->prev->next=c->next; else p->first=c->next;
    if(c->next)c->next->prev=c->prev; else p->last=c->prev;
    c->parent=c->prev=c->next=NULL;
}
static void dn_insert(DN *p,DN *c,DN *before){   /* before==NULL: append */
    if(c->type==4){ while(c->first&&jx!=2){ DN *x=c->first; dn_insert(p,x,before); } return; }
    int g=0; for(DN *a=p;a&&g<1000;a=a->parent,g++)if(a==c){ thr("Error: HierarchyRequestError"); return; }
    if(before==c)return;
    dn_remove(c); c->parent=p;
    if(before&&before->parent==p){ c->next=before; c->prev=before->prev; if(before->prev)before->prev->next=c; else p->first=c; before->prev=c; }
    else { c->prev=p->last; if(p->last)p->last->next=c; else p->first=c; p->last=c; }
    touch(p);
}
static const char *dn_attr(const DN *n,const char *name){ for(DA *a=n->attrs;a;a=a->next)if(!strcmp(a->name,name))return a->val; return NULL; }
static void dn_setattr(DN *n,const char *name,const char *val){
    DA **pp=&n->attrs; while(*pp&&strcmp((*pp)->name,name))pp=&(*pp)->next;
    if(!val){ if(!*pp)return; *pp=(*pp)->next; }
    else { if(!*pp){ *pp=amalloc(sizeof(DA)); (*pp)->name=sdups(name); } (*pp)->val=val; }
    n->adirty=1; touch(n);
}
/* ---------- parser ---------- */
static void dn_add(DN *p,DN *c){ c->parent=p; c->prev=p->last; if(p->last)p->last->next=c; else p->first=c; p->last=c; }
static void dn_leaf(DN *p,int type,const char *s,int a,int b){
    if(b<=a)return; DN *t=dn_new(type); t->src=s; t->s0=a; t->e1=b; if(type==1)t->text=sdup(s+a,b-a); dn_add(p,t);
}
static int implied_close(const char *open,const char *tag){
    if(!strcmp(open,"p"))return word_in(" p div ul ol li table h1 h2 h3 h4 h5 h6 pre blockquote section article header footer nav form hr ",tag);
    if(!strcmp(open,"li"))return !strcmp(tag,"li");
    if(!strcmp(open,"option"))return !strcmp(tag,"option");
    if(!strcmp(open,"td")||!strcmp(open,"th"))return word_in(" td th tr tbody ",tag);
    if(!strcmp(open,"tr"))return word_in(" tr tbody ",tag);
    if(!strcmp(open,"dt")||!strcmp(open,"dd"))return word_in(" dt dd ",tag);
    return 0;
}
static DN *dom_parse_js(const char *s,int n){
    DN *root=dn_new(4); root->src=s; root->s0=0; root->s1=0; root->e1=n;
    DN *cur=root; int depth_=0,i=0,text=0;
    const u8 *end=(const u8*)s+n;
    while(i<n&&jx!=2){
        if(s[i]!='<'){i++;continue;}
        char c=i+1<n?s[i+1]:0;
        if(c=='!'||c=='?'){
            dn_leaf(cur,1,s,text,i); int j=i+2;
            if(c=='!'&&i+3<n&&s[i+2]=='-'&&s[i+3]=='-'){ j=i+4; while(j+2<n&&!(s[j]=='-'&&s[j+1]=='-'&&s[j+2]=='>'))j++; j+=3; } else { while(j<n&&s[j]!='>')j++; j++; }
            if(j>n)j=n; dn_leaf(cur,2,s,i,j); i=text=j; continue;
        }
        int close=c=='/'; int j=i+1+close;
        if(j>=n||!((s[j]|32)>='a'&&(s[j]|32)<='z')){i++;continue;}
        int ns=j; while(j<n&&!isws(s[j])&&s[j]!='>'&&s[j]!='/')j++;
        const char *tag=lower(s+ns,j-ns);
        dn_leaf(cur,1,s,text,i);
        if(close){
            while(j<n&&s[j]!='>')j++; if(j<n)j++;
            DN *m=cur; int k=0; while(m!=root&&strcmp(m->tag,tag)){m=m->parent;k++;}
            if(m==root)dn_leaf(cur,2,s,i,j);
            else { while(cur!=m){ cur->e1=i; cur=cur->parent; depth_--; } m->e0=i; m->e1=j; cur=m->parent; depth_--; }
            i=text=j; continue;
        }
        while(cur!=root&&implied_close(cur->tag,tag)){ cur->e1=i; cur=cur->parent; depth_--; }
        DN *el=dn_new(0); el->tag=tag; el->src=s; el->s0=i; int self=0; DA *tail=NULL;
        while(j<n&&s[j]!='>'){
            if(isws(s[j])){j++;continue;}
            if(s[j]=='/'){ if(j+1<n&&s[j+1]=='>')self=1; j++; continue; }
            int a0=j++; while(j<n&&!isws(s[j])&&s[j]!='='&&s[j]!='>'&&s[j]!='/')j++;
            DA *a=amalloc(sizeof(DA)); a->name=lower(s+a0,j-a0); a->val="";
            int k=j; while(k<n&&isws(s[k]))k++;
            if(k<n&&s[k]=='='){ k++; while(k<n&&isws(s[k]))k++;
                if(k<n&&(s[k]=='"'||s[k]=='\'')){ char q=s[k++]; int v0=k; while(k<n&&s[k]!=q)k++; a->val=html_decode(s+v0,k-v0); if(k<n)k++; }
                else { int v0=k; while(k<n&&!isws(s[k])&&s[k]!='>')k++; a->val=html_decode(s+v0,k-v0); }
                j=k; }
            if(tail)tail->next=a; else el->attrs=a; tail=a;
        }
        if(j<n)j++;
        el->s1=el->e1=j; dn_add(cur,el); i=text=j;
        if(is_void(tag)||self)continue;
        if(word_in(" script style textarea title ",tag)){
            char et[16]="</"; int l=(int)strlen(tag); memcpy(et+2,tag,(u32)l+1);
            int k=j; while(k<n&&!(s[k]=='<'&&cimatch((const u8*)s+k,end,et)))k++;
            dn_leaf(el,1,s,j,k); el->e0=k; int m=k; while(m<n&&s[m]!='>')m++; if(m<n)m++; el->e1=m; i=text=m; continue;
        }
        if(depth_<100){ cur=el; depth_++; }
    }
    dn_leaf(cur,1,s,text,n);
    for(;cur!=root;cur=cur->parent)cur->e1=n;
    return root;
}
/* ---------- serialiser ---------- */
typedef struct { u8 *d; int n,cap,budget; SB *sb; } Out;
static void oput(Out *o,const char *s,int l){
    if(l<=0)return;
    if(o->sb){ sbn(o->sb,s,l); return; }
    if(l>o->cap-1-o->n)l=o->cap-1-o->n; if(l>0){ memcpy(o->d+o->n,s,(u32)l); o->n+=l; }
}
static void ostr(Out *o,const char *s){ oput(o,s,(int)strlen(s)); }
static void emit(Out *o,DN *n,int d);
static int nid_of(DN *n){
    if(n->nid)return n->nid;
    if(nids+1>=idcap){ int nc=idcap?idcap*2:256; DN **t=amalloc((u32)nc*sizeof *t); if(jx==2)return 0; if(idcap)memcpy(t,idtab,(u32)idcap*sizeof *t); idtab=t; idcap=nc; }
    n->nid=++nids; idtab[n->nid]=n; return n->nid;
}
static void oattr(Out *o,const char *s){ for(;*s;s++){ if(*s=='&')ostr(o,"&amp;"); else if(*s=='<')ostr(o,"&lt;"); else if(*s=='>')ostr(o,"&gt;"); else if(*s=='"')ostr(o,"&quot;"); else oput(o,s,1); } }
static void emit_kids(Out *o,DN *n,int d){ for(DN *c=n->first;c&&o->budget>0;c=c->next)emit(o,c,d+1); }
static void emit(Out *o,DN *n,int d){
    if(--o->budget<0||d>200||!stk())return;
    if(n->type==3)return;
    if(n->s0>=0&&!n->dirty&&!(marking&&(n->type==0||n->type==4))){ oput(o,n->src+n->s0,n->e1-n->s0); return; }
    if(n->type==1){ ostr(o,n->text); return; }
    if(n->type==4){ emit_kids(o,n,d); return; }
    if(n->type!=0)return;
    if(marking){
        ostr(o,"<"); ostr(o,n->tag); for(DA *a=n->attrs;a;a=a->next){ ostr(o," "); ostr(o,a->name); ostr(o,"=\""); oattr(o,a->val); ostr(o,"\""); }
        char num[12]; int v=nid_of(n),l=0; char r[12]; do{r[l++]=(char)('0'+v%10);v/=10;}while(v); for(int i=0;i<l;i++)num[i]=r[l-1-i]; num[l]=0;
        ostr(o," data-njs=\""); ostr(o,num); ostr(o,"\">");
    }
    else if(n->s0>=0&&!n->adirty)oput(o,n->src+n->s0,n->s1-n->s0);
    else { ostr(o,"<"); ostr(o,n->tag); for(DA *a=n->attrs;a;a=a->next){ ostr(o," "); ostr(o,a->name); ostr(o,"=\""); ostr(o,html_escape(a->val,1)); ostr(o,"\""); } ostr(o,">"); }
    if(is_void(n->tag))return;
    emit_kids(o,n,d);
    if(n->s0>=0&&n->e0>=0)oput(o,n->src+n->e0,n->e1-n->e0); else { ostr(o,"</"); ostr(o,n->tag); ostr(o,">"); }
}
static const char *serialize(DN *n,int inner){
    SB b={0}; Out o={0}; o.sb=&b; o.budget=100000;
    if(inner)emit_kids(&o,n,0); else emit(&o,n,0);
    return sbstr(&b);
}
/* ---------- tree queries ---------- */
static DN *dn_next(DN *n,DN *top){   /* document order */
    if(n->first)return n->first;
    while(n&&n!=top){ if(n->next)return n->next; n=n->parent; }
    return NULL;
}
static int has_class(const DN *n,const char *c,int l){
    const char *s=dn_attr(n,"class"); if(!s)return 0;
    while(*s){ while(isws(*s))s++; const char *e=s; while(*e&&!isws(*e))e++; if(e-s==l&&!strncmp(s,c,(u32)l))return 1; s=e; }
    return 0;
}
static int selname(char c){ return rword((u8)c)||c=='-'||c=='\\'||(u8)c>=0x80; }
static int matches(DN *n,const char *sel); static DN *elprev(DN *n); static DN *elnext(DN *n);
static const char *unesc(const char *s,int l){ char *o=amalloc((u32)l+1); int k=0; for(int i=0;i<l;i++){ if(s[i]=='\\'&&i+1<l)i++; o[k++]=s[i]; } o[k]=0; return o; }
static int sib_index(DN *n,int same,int back){
    int i=1; for(DN *x=back?elnext(n):elprev(n);x;x=back?elnext(x):elprev(x))if(!same||!strcmp(x->tag,n->tag))i++; return i;
}
static int nth_match(const char *a,int i){
    while(isws(*a))a++; if(!strncmp(a,"odd",3))return i&1; if(!strncmp(a,"even",4))return !(i&1);
    int sg=1,v=0,any=0; if(*a=='-'){sg=-1;a++;}else if(*a=='+')a++; while(*a>='0'&&*a<='9'){v=v*10+*a++-'0';any=1;}
    if(*a!='n')return i==sg*v;
    int A=sg*(any?v:1),B=0,bs=1; a++; while(isws(*a)||*a=='+'||*a=='-'){ if(*a=='-')bs=-1; a++; } while(*a>='0'&&*a<='9')B=B*10+*a++-'0'; B*=bs;
    if(!A)return i==B; return (i-B)%A==0&&(i-B)/A>=0;
}
static DN *elprev(DN *n){ for(n=n->prev;n&&n->type!=0;n=n->prev); return n; }
static DN *elnext(DN *n){ for(n=n->next;n&&n->type!=0;n=n->next); return n; }
/* one compound selector [s,e) */
static int match1(DN *n,const char *s,const char *e){
    if(!n||n->type!=0)return 0;
    while(s<e){
        if(*s=='*'){s++;continue;}
        char c=*s; if(c=='#'||c=='.')s++;
        if(c=='['){
            s++; const char *a=s; while(s<e&&selname(*s))s++; const char *v=dn_attr(n,sdup(a,(int)(s-a))); if(!v)return 0;
            char op=0; if(s<e&&*s!=']'){ if(*s!='=')op=*s++; if(*s=='=')s++; if(!op)op='='; char q=*s=='"'||*s=='\''?*s++:0; const char *x=s; while(s<e&&(q?*s!=q:*s!=']'))s++; const char *w=sdup(x,(int)(s-x)); if(q&&s<e)s++;
                int vl=(int)strlen(v),wl=(int)strlen(w);
                if(op=='='&&strcmp(v,w))return 0; if(op=='^'&&strncmp(v,w,(u32)wl))return 0; if(op=='$'&&(wl>vl||strcmp(v+vl-wl,w)))return 0; if(op=='*'&&sfind(v,w,0)<0)return 0; }
            while(s<e&&*s!=']')s++; if(s<e)s++; continue;
        }
        if(c==':'){
            s++; const char *a=s; while(s<e&&selname(*s))s++; const char *nm=sdup(a,(int)(s-a)); const char *arg="";
            if(s<e&&*s=='('){ const char *x=++s; int d=1; while(s<e){ if(*s=='(')d++; else if(*s==')'&&!--d)break; s++; } arg=sdup(x,(int)(s-x)); if(s<e)s++; }
            if(!strcmp(nm,"first-child")){ if(elprev(n))return 0; }
            else if(!strcmp(nm,"last-child")){ if(elnext(n))return 0; }
            else if(!strcmp(nm,"only-child")){ if(elprev(n)||elnext(n))return 0; }
            else if(!strcmp(nm,"first-of-type")){ if(sib_index(n,1,0)!=1)return 0; }
            else if(!strcmp(nm,"last-of-type")){ if(sib_index(n,1,1)!=1)return 0; }
            else if(!strcmp(nm,"only-of-type")){ if(sib_index(n,1,0)!=1||sib_index(n,1,1)!=1)return 0; }
            else if(!strcmp(nm,"nth-child")){ if(!nth_match(arg,sib_index(n,0,0)))return 0; }
            else if(!strcmp(nm,"nth-last-child")){ if(!nth_match(arg,sib_index(n,0,1)))return 0; }
            else if(!strcmp(nm,"nth-of-type")){ if(!nth_match(arg,sib_index(n,1,0)))return 0; }
            else if(!strcmp(nm,"checked")){ if(!dn_attr(n,"checked"))return 0; }
            else if(!strcmp(nm,"disabled")){ if(!dn_attr(n,"disabled"))return 0; }
            else if(!strcmp(nm,"enabled")){ if(dn_attr(n,"disabled"))return 0; }
            else if(!strcmp(nm,"empty")){ if(n->first)return 0; }
            else if(!strcmp(nm,"root")){ if(strcmp(n->tag,"html"))return 0; }
            else if(!strcmp(nm,"scope")||!strcmp(nm,"defined")){ }
            else if(!strcmp(nm,"link")){ if(!dn_attr(n,"href"))return 0; }
            else if(!strcmp(nm,"not")){ if(matches(n,arg))return 0; }
            else if(!strcmp(nm,"is")||!strcmp(nm,"where")){ if(!matches(n,arg))return 0; }
            else if(!strcmp(nm,"has")){ int child=0,hit=0; while(isws(*arg))arg++; if(*arg=='>'){child=1;arg++;}
                if(child){ for(DN *x=n->first;x&&!hit;x=x->next)hit=x->type==0&&matches(x,arg); }
                else for(DN *x=dn_next(n,n);x&&!hit&&jx!=2;x=dn_next(x,n))hit=x->type==0&&matches(x,arg);
                if(!hit)return 0; }
            else return 0;
            continue;
        }
        const char *a=s; while(s<e&&selname(*s))s++; int l=(int)(s-a); if(!l)return 0;
        if(c=='#'){ const char *id=dn_attr(n,"id"); if(!id||strcmp(id,unesc(a,l)))return 0; }
        else if(c=='.'){ const char *u=unesc(a,l); if(!has_class(n,u,(int)strlen(u)))return 0; }
        else { if((int)strlen(n->tag)!=l)return 0; for(int i=0;i<l;i++)if(n->tag[i]!=lc((u8)a[i]))return 0; }
    }
    return 1;
}
/* a complex selector [s,e), matched right to left */
static int matchx(DN *n,const char *s,const char *e){
    if(!stk())return 0;
    while(e>s&&isws(e[-1]))e--; while(s<e&&isws(*s))s++;
    const char *p=e; int br=0;
    while(p>s){ char c=p[-1]; if(c==']'||c==')')br++; else if(c=='['||c=='(')br--; else if(!br&&(isws(c)||c=='>'||c=='+'||c=='~'))break; p--; }
    if(!match1(n,p,e))return 0;
    if(p==s)return 1;
    const char *q=p; while(q>s&&isws(q[-1]))q--; char comb=' '; if(q>s&&(q[-1]=='>'||q[-1]=='+'||q[-1]=='~'))comb=*--q;
    if(comb=='>')return n->parent&&matchx(n->parent,s,q);
    if(comb=='+'){ DN *x=elprev(n); return x&&matchx(x,s,q); }
    for(DN *x=comb=='~'?elprev(n):n->parent;x;x=comb=='~'?elprev(x):x->parent)if(x->type==0&&matchx(x,s,q))return 1;
    return 0;
}
static int matches(DN *n,const char *sel){
    if(n->type!=0)return 0;
    const char *s=sel; int br=0;
    for(const char *p=sel;;p++){
        if(*p=='['||*p=='(')br++; else if(*p==']'||*p==')')br--;
        if(!*p||(*p==','&&!br)){ if(p>s&&matchx(n,s,p))return 1; if(!*p)return 0; s=p+1; }
    }
}
static V wrap(DN *d){
    if(!d)return vnull();
    if(!d->js){ d->js=newobj(K_ELEM); d->js->data=d; d->js->inh=protos[P_NODE]; }
    return vobj(d->js);
}
static DN *unwrap(V v){ return v.t==T_OBJ&&v.u.o->kind==K_ELEM?v.u.o->data:NULL; }
static DN *find_id(DN *top,const char *id){ for(DN *n=top;n&&jx!=2;n=dn_next(n,top))if(n->type==0){ const char *x=dn_attr(n,"id"); if(x&&!strcmp(x,id))return n; } return NULL; }
static DN *find_tag(DN *top,const char *t){ for(DN *n=top;n&&jx!=2;n=dn_next(n,top))if(n->type==0&&!strcmp(n->tag,t))return n; return NULL; }
/* mode 0: selector, 1: tag name, 2: class name */
static V find_all(DN *top,const char *q,int mode,int first){
    Obj *r=mkarr(); int ql=(int)strlen(q);
    for(DN *n=dn_next(top,top);n&&!jx;n=dn_next(n,top)){
        if(n->type!=0)continue;
        int m=mode==0?matches(n,q):mode==1?(!strcmp(q,"*")||!strcmp(n->tag,lower(q,ql))):has_class(n,q,ql);
        if(m){ if(first)return wrap(n); apush(r,wrap(n)); }
    }
    return first?vnull():vobj(r);
}
static void text_of(SB *b,DN *n,int d){
    if(n->type==1){ const char *t=html_decode(n->text,(int)strlen(n->text)); sbs(b,t); return; }
    if(d<200&&stk())for(DN *c=n->first;c&&!jx;c=c->next)text_of(b,c,d+1);
}
static void clear_kids(DN *n){ while(n->first&&jx!=2)dn_remove(n->first); touch(n); }
static void set_text(DN *n,const char *s){
    clear_kids(n); if(!*s)return;
    DN *t=dn_new(1); t->text=word_in(" script style ",n->tag?n->tag:"")?s:html_escape(s,0); dn_insert(n,t,NULL);
}
static DN *fragment(const char *html){ const char *c=sdups(html); DN *f=dom_parse_js(c,(int)strlen(c)); f->s0=-1; f->dirty=1; return f; }
static void set_inner(DN *n,const char *h){ clear_kids(n); if(word_in(" script style textarea title ",n->tag)){ set_text(n,h); return; } dn_insert(n,fragment(h),NULL); }
/* document.write output becomes nodes right after the running script */
static void flush_write(void){
    if(!wlen||!cur_script||!cur_script->parent)return;
    DN *f=fragment(wbuf); wlen=0; wbuf[0]=0;
    while(f->first&&jx!=2){ DN *c=f->first; dn_insert(write_after->parent,c,write_after->next); write_after=c; }
}
static DN *body(void){ DN *b=find_tag(droot,"body"); return b?b:droot; }
static DN *new_el(const char *tag){ DN *d=dn_new(0); d->tag=lower(tag,(int)strlen(tag)); d->dirty=1; return d; }
static DN *clone(DN *n,int deep,int d){
    DN *c=dn_new(n->type); c->tag=n->tag; c->text=n->text; c->src=n->src; c->dirty=1; c->adirty=1;
    if(n->type==2||n->type==1){ c->s0=n->s0; c->e1=n->e1; c->dirty=0; }
    DA *tail=NULL; for(DA *a=n->attrs;a;a=a->next){ DA *x=amalloc(sizeof *x); x->name=a->name; x->val=a->val; if(tail)tail->next=x; else c->attrs=x; tail=x; }
    if(deep&&d<100)for(DN *k=n->first;k&&!jx;k=k->next)dn_add(c,clone(k,1,d+1));
    return c;
}
/* ---------- events ---------- */
static void add_listener(Obj **list,V type,V fn){ if(!is_fn(fn))return; if(!*list)*list=newarr(); apush(*list,vstr(tostr(type))); apush(*list,fn); }
static void del_listener(Obj *l,V type,V fn){ if(!l)return; const char *t=tostr(type); for(int i=0;i+1<l->len;i+=2)if(seq(l->a[i+1],fn)&&!strcmp(l->a[i].u.s,t)){ memmove(l->a+i,l->a+i+2,(u32)(l->len-i-2)*sizeof(V)); l->len-=2; return; } }
static void fire(Obj *l,const char *type,V self,V ev){
    if(!l)return; int n=l->len;
    for(int i=0;i+1<n&&i+1<l->len&&jx!=2;i+=2)if(!strcmp(l->a[i].u.s,type)){ V a[1]={ev}; callfn(l->a[i+1],self,a,1); if(jx==1){ report("uncaught"); jx=0; } }
}
static V make_event(const char *type,V detail){
    Obj *e=mkobj(); pset(e,"type",vstr(type)); pset(e,"detail",detail); pset(e,"defaultPrevented",vbool(0)); pset(e,"__stop",vbool(0));
    pset(e,"bubbles",vbool(1)); pset(e,"cancelable",vbool(1)); pset(e,"button",vnum(0)); pset(e,"metaKey",vbool(0)); pset(e,"ctrlKey",vbool(0)); pset(e,"shiftKey",vbool(0)); pset(e,"altKey",vbool(0));
    pset(e,"preventDefault",vobj(mknat(NF_PREVENT))); pset(e,"stopPropagation",vobj(mknat(NF_STOPPROP))); return vobj(e);
}
static void dispatch(DN *n,V ev){
    Obj *e=ev.u.o; const char *type=tostr(getp(ev,vstr("type"))); pset(e,"target",wrap(n));
    for(DN *x=n;x&&x->type==0&&jx!=2;x=x->parent){
        V self=wrap(x); pset(e,"currentTarget",self);
        fire(x->lis,type,self,ev);
        const char *on=scat("on",type); Prop *p=pfindp(self.u.o,on); const char *at;
        if(p&&is_fn(p->v)){ V a[1]={ev}; V rv=callfn(p->v,self,a,1); if(rv.t==T_BOOL&&!rv.u.n)pset(e,"defaultPrevented",vbool(1)); }
        else if(!p&&(at=dn_attr(x,on))){ const char *sv=sp; Tok st=tk; int pf=pfail; pfail=0; sp=at; tk.t=TK_EOF; next(); Node *h=NULL,*t=NULL; while(tk.t!=TK_EOF&&!pfail)plist_tail(&h,&t,pstmt()); int bad=pfail; sp=sv; tk=st; pfail=pf;
            if(!bad){ Env *en=newenv(genv); en->isfn=1; vadd(en,"this",self); vadd(en,"event",ev); if(exec_list(h,en)&&retv.t==T_BOOL&&!retv.u.n)pset(e,"defaultPrevented",vbool(1)); retv=UNDEF; } }
        if(jx==1){ report("uncaught"); jx=0; }
        if(truthy(getp(ev,vstr("__stop"))))break;
        if(!x->parent||x->parent->type!=0){ fire(doclis,type,vobj(docobj),ev); break; }
    }
}
/* ---------- the script-visible API ---------- */
static const char *camel_to_dash(const char *k){ SB b={0}; if(!strcmp(k,"cssFloat"))return "float"; for(;*k;k++){ if(*k>='A'&&*k<='Z'){ sbc(&b,'-'); sbc(&b,(char)lc(*k)); } else sbc(&b,*k); } return sbstr(&b); }
static const char *style_get(DN *n,const char *prop){
    const char *s=dn_attr(n,"style"); const char *r=""; if(!s)return r; int pl=(int)strlen(prop);
    while(*s){ while(isws(*s)||*s==';')s++; const char *a=s; while(*s&&*s!=':'&&*s!=';')s++; const char *ae=s; while(ae>a&&isws(ae[-1]))ae--; if(*s!=':')continue; s++; while(isws(*s))s++; const char *v=s; while(*s&&*s!=';')s++; if(ae-a==pl&&!strncmp(a,prop,(u32)pl))r=sdup(v,(int)(s-v)); }
    return r;
}
static void style_set(DN *n,const char *prop,const char *val){
    const char *s=dn_attr(n,"style"); SB b={0}; int pl=(int)strlen(prop);
    while(s&&*s){ while(isws(*s)||*s==';')s++; const char *a=s; while(*s&&*s!=';')s++; if(s==a)break; const char *c=a; while(c<s&&*c!=':')c++; const char *ae=c; while(ae>a&&isws(ae[-1]))ae--; if(!(ae-a==pl&&!strncmp(a,prop,(u32)pl))){ sbn(&b,a,(int)(s-a)); sbc(&b,';'); } }
    if(*val){ sbs(&b,prop); sbc(&b,':'); sbs(&b,val); sbc(&b,';'); }
    dn_setattr(n,"style",sbstr(&b));
}
static const char *const BOOLATTR=" checked disabled hidden selected readOnly required multiple ";
static const char *const STRATTR=" id value href src alt name type title placeholder rel target action method ";
static V dom_get(Obj *o,const char *k,int *f){
    *f=1; if(!droot){*f=0;return UNDEF;} flush_write();
    if(o->kind==K_DOC){
        if(!strcmp(k,"body"))return wrap(body()); if(!strcmp(k,"head"))return wrap(find_tag(droot,"head"));
        if(!strcmp(k,"documentElement")){ DN *h=find_tag(droot,"html"); return wrap(h?h:body()); }
        if(!strcmp(k,"title")){ DN *t=find_tag(droot,"title"); SB b={0}; if(t)text_of(&b,t,0); return vstr(sbstr(&b)); }
        *f=0; return UNDEF;
    }
    DN *n=o->data;
    if(o->kind==K_STYLE){ if(has_method(vobj(o),k)){*f=0;return UNDEF;} return vstr(style_get(n,camel_to_dash(k))); }
    if(o->kind==K_DATASET){ const char *v=dn_attr(n,scat("data-",camel_to_dash(k))); return v?vstr(v):UNDEF; }
    if(o->kind==K_CLASSLIST){ if(!strcmp(k,"length")||!strcmp(k,"value")){ const char *s=dn_attr(n,"class"); if(!s)s=""; if(k[0]=='v')return vstr(s); int c=0,in=0; for(;*s;s++){ if(isws(*s))in=0; else if(!in){in=1;c++;} } return vnum(c); } *f=0; return UNDEF; }
    Prop *own=pfindp(o,k); if(own)return pget(vobj(o),own);
    if(n->type==0){
        if(!strcmp(k,"tagName")||!strcmp(k,"nodeName"))return vstr(casemap(n->tag,1));
        if(word_in(STRATTR,k)){ const char *v=dn_attr(n,k); if(!v&&!strcmp(n->tag,"textarea")&&!strcmp(k,"value")){ SB b={0}; text_of(&b,n,0); v=sbstr(&b); } return vstr(v?v:""); }
        if(word_in(BOOLATTR,k))return vbool(dn_attr(n,lower(k,(int)strlen(k)))!=NULL);
        if(!strcmp(k,"className")){ const char *v=dn_attr(n,"class"); return vstr(v?v:""); }
        if(!strcmp(k,"innerHTML"))return vstr(serialize(n,1));
        if(!strcmp(k,"outerHTML"))return vstr(serialize(n,0));
        if(!strcmp(k,"style")||!strcmp(k,"classList")||!strcmp(k,"dataset")){ Obj *s=newobj(k[0]=='s'?K_STYLE:k[0]=='c'?K_CLASSLIST:K_DATASET); s->data=n; return vobj(s); }
        if(!strcmp(k,"children")){ Obj *r=mkarr(); for(DN *c=n->first;c&&!jx;c=c->next)if(c->type==0)apush(r,wrap(c)); return vobj(r); }
        if(!strcmp(k,"firstElementChild")){ DN *c=n->first; while(c&&c->type!=0)c=c->next; return wrap(c); }
        if(!strcmp(k,"lastElementChild")){ DN *c=n->last; while(c&&c->type!=0)c=c->prev; return wrap(c); }
        if(!strcmp(k,"nextElementSibling"))return wrap(elnext(n)); if(!strcmp(k,"previousElementSibling"))return wrap(elprev(n));
    }
    if(!strcmp(k,"textContent")||!strcmp(k,"innerText")||!strcmp(k,"nodeValue")||(n->type==1&&!strcmp(k,"data"))){ SB b={0}; text_of(&b,n,0); return vstr(sbstr(&b)); }
    if(!strcmp(k,"nodeType"))return vnum(n->type==0?1:n->type==1?3:n->type==4?11:8);
    if(!strcmp(k,"parentNode")||!strcmp(k,"parentElement"))return wrap(n->parent&&n->parent->type!=4?n->parent:NULL);
    if(!strcmp(k,"childNodes")){ Obj *r=mkarr(); for(DN *c=n->first;c&&!jx;c=c->next)apush(r,wrap(c)); return vobj(r); }
    if(!strcmp(k,"firstChild"))return wrap(n->first); if(!strcmp(k,"lastChild"))return wrap(n->last);
    if(!strcmp(k,"nextSibling"))return wrap(n->next); if(!strcmp(k,"previousSibling"))return wrap(n->prev);
    *f=0; return UNDEF;
}
static int dom_set(Obj *o,const char *k,V v){
    if(!droot)return 0; flush_write();
    if(o->kind==K_DOC){
        if(strcmp(k,"title"))return 0;
        DN *t=find_tag(droot,"title"); if(!t){ DN *h=find_tag(droot,"head"); t=new_el("title"); dn_insert(h?h:droot,t,h?NULL:droot->first); }
        set_text(t,tostr(v)); return 1;
    }
    DN *n=o->data;
    if(o->kind==K_STYLE){ if(!strcmp(k,"cssText"))dn_setattr(n,"style",tostr(v)); else style_set(n,camel_to_dash(k),tostr(v)); return 1; }
    if(o->kind==K_DATASET){ dn_setattr(n,scat("data-",camel_to_dash(k)),tostr(v)); return 1; }
    if(!strcmp(k,"textContent")||!strcmp(k,"innerText")||!strcmp(k,"nodeValue")||(n->type==1&&!strcmp(k,"data"))){ if(n->type==1){ n->text=html_escape(tostr(v),0); n->s0=-1; touch(n); } else set_text(n,tostr(v)); return 1; }
    if(n->type!=0)return 0;
    if(!strcmp(k,"innerHTML")){ set_inner(n,tostr(v)); return 1; }
    if(!strcmp(k,"outerHTML")){ if(n->parent){ DN *p=n->parent; dn_insert(p,fragment(tostr(v)),n); dn_remove(n); } return 1; }
    if(!strcmp(k,"className")){ dn_setattr(n,"class",tostr(v)); return 1; }
    if(!strcmp(k,"value")&&!strcmp(n->tag,"textarea")){ set_text(n,tostr(v)); return 1; }
    if(word_in(STRATTR,k)){ dn_setattr(n,k,tostr(v)); return 1; }
    if(word_in(BOOLATTR,k)){ dn_setattr(n,lower(k,(int)strlen(k)),truthy(v)?"":NULL); return 1; }
    if(!strcmp(k,"style")){ dn_setattr(n,"style",tostr(v)); return 1; }
    return 0;
}
static const char *const DOC_METHODS=" write writeln getElementById querySelector querySelectorAll getElementsByTagName getElementsByClassName createElement createElementNS createTextNode createDocumentFragment addEventListener removeEventListener dispatchEvent ";
static const char *const EL_METHODS=" querySelector querySelectorAll getElementsByTagName getElementsByClassName appendChild append prepend insertBefore removeChild remove replaceChild replaceChildren before after replaceWith cloneNode insertAdjacentHTML insertAdjacentText insertAdjacentElement setAttribute getAttribute hasAttribute removeAttribute toggleAttribute addEventListener removeEventListener dispatchEvent click matches closest contains ";
static int dom_has(Obj *o,const char *k){
    if(o->kind==K_DOC)return word_in(DOC_METHODS,k);
    if(o->kind==K_ELEM)return word_in(EL_METHODS,k);
    if(o->kind==K_CLASSLIST)return word_in(" add remove toggle contains replace ",k);
    if(o->kind==K_STYLE)return word_in(" setProperty getPropertyValue removeProperty ",k);
    return word_in(" addEventListener removeEventListener dispatchEvent ",k);
}
static DN *as_node(V v){ DN *d=unwrap(v); if(d)return d; d=dn_new(1); d->text=html_escape(tostr(v),0); d->dirty=1; return d; }
/* a <script src> put into the page by a script has to be loaded: the prelude's __onscript does that */
static void script_added(DN *c){
    if(!c||c->type||!c->tag||strcmp(c->tag,"script")||!dn_attr(c,"src")||jx)return;
    V f=vget(genv,"__onscript"); if(!is_fn(f))return;
    V a[1]={wrap(c)}; callfn(f,UNDEF,a,1);
}
static V dom_method(Obj *o,const char *k,V *a,int ac,int *f){
    *f=0; if(!droot||!dom_has(o,k))return UNDEF;
    *f=1;
    if(o->kind==K_DOC&&!strncmp(k,"write",5)){ for(int i=0;i<ac;i++)wappend(tostr(a[i])); if(k[5])wappend("\n"); return UNDEF; }
    flush_write();
    if(o->kind==K_WIN){
        if(k[0]=='a')add_listener(&doclis,ARG(0),ARG(1)); else if(k[0]=='r')del_listener(doclis,ARG(0),ARG(1));
        else fire(doclis,tostr(getp(ARG(0),vstr("type"))),vobj(winobj),ARG(0));
        return UNDEF; }
    if(o->kind==K_CLASSLIST){
        DN *n=o->data; const char *cls=dn_attr(n,"class"); if(!cls)cls="";
        if(!strcmp(k,"contains")){ const char *c=tostr(ARG(0)); return vbool(has_class(n,c,(int)strlen(c))); }
        int rep=k[0]=='r'&&k[2]=='p', count=rep?2:!strcmp(k,"toggle")?1:ac; V r=UNDEF;
        for(int i=0;i<count&&!jx;i++){
            const char *c=tostr(ARG(i)); int l=(int)strlen(c),has=has_class(n,c,l),want;
            if(!strcmp(k,"add"))want=1; else if(!strcmp(k,"remove"))want=0; else if(rep)want=i; else { want=ac>1?truthy(a[1]):!has; r=vbool(want); }
            SB b={0}; const char *s=dn_attr(n,"class"); if(!s)s="";
            while(*s){ while(isws(*s))s++; const char *e=s; while(*e&&!isws(*e))e++; if(e>s&&!(e-s==l&&!strncmp(s,c,(u32)l))){ if(b.n)sbc(&b,' '); sbn(&b,s,(int)(e-s)); } s=e; }
            if(want){ if(b.n)sbc(&b,' '); sbs(&b,c); }
            dn_setattr(n,"class",sbstr(&b));
        }
        return r; }
    if(o->kind==K_STYLE){ DN *n=o->data; if(k[0]=='g')return vstr(style_get(n,tostr(ARG(0)))); style_set(n,tostr(ARG(0)),k[0]=='s'?tostr(ARG(1)):""); return UNDEF; }
    DN *n=o->kind==K_DOC?droot:o->data;
    if(!strcmp(k,"getElementById"))return wrap(find_id(n,tostr(ARG(0))));
    if(!strcmp(k,"querySelector"))return find_all(n,tostr(ARG(0)),0,1);
    if(!strcmp(k,"querySelectorAll"))return find_all(n,tostr(ARG(0)),0,0);
    if(!strcmp(k,"getElementsByTagName"))return find_all(n,tostr(ARG(0)),1,0);
    if(!strcmp(k,"getElementsByClassName"))return find_all(n,tostr(ARG(0)),2,0);
    if(!strcmp(k,"createElement"))return wrap(new_el(tostr(ARG(0))));
    if(!strcmp(k,"createElementNS"))return wrap(new_el(tostr(ARG(1))));
    if(!strcmp(k,"createTextNode")){ DN *d=dn_new(1); d->text=html_escape(tostr(ARG(0)),0); d->dirty=1; return wrap(d); }
    if(!strcmp(k,"createDocumentFragment")){ DN *d=dn_new(4); d->dirty=1; return wrap(d); }
    if(!strcmp(k,"addEventListener")){ add_listener(o->kind==K_DOC?&doclis:&n->lis,ARG(0),ARG(1)); return UNDEF; }
    if(!strcmp(k,"removeEventListener")){ del_listener(o->kind==K_DOC?doclis:n->lis,ARG(0),ARG(1)); return UNDEF; }
    if(!strcmp(k,"dispatchEvent")){ if(ARG(0).t==T_OBJ){ if(o->kind==K_ELEM)dispatch(n,a[0]); else fire(doclis,tostr(getp(a[0],vstr("type"))),vobj(docobj),a[0]); } return vbool(1); }
    if(!strcmp(k,"click")){ dispatch(n,make_event("click",UNDEF)); return UNDEF; }
    if(!strcmp(k,"appendChild")){ DN *c=unwrap(ARG(0)); if(!c)return thr("TypeError: parameter is not a Node"); dn_insert(n,c,NULL); script_added(c); return a[0]; }
    if(!strcmp(k,"insertBefore")){ DN *c=unwrap(ARG(0)); if(!c)return thr("TypeError: parameter is not a Node"); dn_insert(n,c,unwrap(ARG(1))); script_added(c); return a[0]; }
    if(!strcmp(k,"removeChild")){ DN *c=unwrap(ARG(0)); if(!c||c->parent!=n)return thr("Error: NotFoundError"); dn_remove(c); return a[0]; }
    if(!strcmp(k,"replaceChild")){ DN *c=unwrap(ARG(0)),*old=unwrap(ARG(1)); if(!c||!old||old->parent!=n)return thr("Error: NotFoundError"); if(c!=old){ dn_insert(n,c,old); dn_remove(old); } return a[1]; }
    if(!strcmp(k,"append")||!strcmp(k,"prepend")||!strcmp(k,"replaceChildren")){ if(k[0]=='r')clear_kids(n); DN *bf=k[0]=='p'?n->first:NULL; for(int i=0;i<ac&&!jx;i++){ DN *c=as_node(a[i]); dn_insert(n,c,bf); script_added(c); } return UNDEF; }
    if(!strcmp(k,"before")||!strcmp(k,"after")||!strcmp(k,"replaceWith")){ DN *p=n->parent; if(!p)return UNDEF; DN *bf=k[0]=='a'?n->next:n; for(int i=0;i<ac&&!jx;i++)dn_insert(p,as_node(a[i]),bf); if(k[0]=='r')dn_remove(n); return UNDEF; }
    if(!strcmp(k,"remove")){ dn_remove(n); return UNDEF; }
    if(!strcmp(k,"cloneNode"))return wrap(clone(n,truthy(ARG(0)),0));
    if(!strncmp(k,"insertAdjacent",14)){
        const char *pos=tostr(ARG(0)); DN *c=k[14]=='H'?fragment(tostr(ARG(1))):as_node(ARG(1));
        if(!stricmp(pos,"beforeend"))dn_insert(n,c,NULL); else if(!stricmp(pos,"afterbegin"))dn_insert(n,c,n->first);
        else if(n->parent){ dn_insert(n->parent,c,!stricmp(pos,"beforebegin")?n:n->next); }
        return UNDEF; }
    if(!strcmp(k,"setAttribute")){ dn_setattr(n,lower(tostr(ARG(0)),(int)strlen(tostr(ARG(0)))),tostr(ARG(1))); return UNDEF; }
    if(!strcmp(k,"getAttribute")){ const char *nm=tostr(ARG(0)); const char *v=dn_attr(n,lower(nm,(int)strlen(nm))); return v?vstr(v):vnull(); }
    if(!strcmp(k,"hasAttribute")){ const char *nm=tostr(ARG(0)); return vbool(dn_attr(n,lower(nm,(int)strlen(nm)))!=NULL); }
    if(!strcmp(k,"removeAttribute")){ dn_setattr(n,tostr(ARG(0)),NULL); return UNDEF; }
    if(!strcmp(k,"toggleAttribute")){ const char *nm=tostr(ARG(0)); int want=ac>1?truthy(a[1]):!dn_attr(n,nm); dn_setattr(n,nm,want?"":NULL); return vbool(want); }
    if(!strcmp(k,"matches"))return vbool(matches(n,tostr(ARG(0))));
    if(!strcmp(k,"closest")){ const char *q=tostr(ARG(0)); for(DN *x=n;x&&x->type==0;x=x->parent)if(matches(x,q))return wrap(x); return vnull(); }
    if(!strcmp(k,"contains")){ for(DN *x=unwrap(ARG(0));x;x=x->parent)if(x==n)return vbool(1); return vbool(0); }
    *f=0; return UNDEF;
}
static void dom_globals(void){
    docobj=newobj(K_DOC); docobj->inh=protos[P_NODE]; vdef(genv,"document",vobj(docobj));
    pset(docobj,"readyState",vstr("complete"));
    /* terminal mode: document.write still collects output */
    defn(docobj,"write",NF_WRITE); defn(docobj,"writeln",NF_WRITELN);
    Obj *ec=defclass("Element",NF_NOP,P_NODE); vdef(genv,"Node",vobj(ec)); vdef(genv,"HTMLElement",vobj(ec));
    Obj *nav=mkobj(); pset(nav,"userAgent",vstr("Mozilla/5.0 (NagisinnraOS) NagisinnraBrowser")); pset(nav,"language",vstr("ja")); vdef(genv,"navigator",vobj(nav));
    Obj *loc=mkobj(); pset(loc,"href",vstr("")); pset(loc,"search",vstr("")); pset(loc,"hash",vstr("")); pset(loc,"pathname",vstr("/")); vdef(genv,"location",vobj(loc));
    defn(loc,"__setHref",NF_SETHREF); pfindp(loc,"__setHref")->hide=1;
    pset(winobj,"innerWidth",vnum(800)); pset(winobj,"innerHeight",vnum(600));
    defn(winobj,"__rect",NF_RECT); defn(winobj,"__canvas",NF_CANVAS);
}

/* ---------- entry points ---------- */
static void report(const char *what){
    int sj=jx; V x=exv; jx=0; const char *s=oom?"out of memory":sj==2&&x.t!=T_STR?"script aborted":tostr(x); dbg("js: "); dbg(what); dbg(": "); dbg(s); dbg("\n");
    { char m[220]; ksnprintf(m,sizeof m,"%s%s%s: %s",jlog_src,jlog_src[0]?" - ":"",what,s); js_log_add('E',m); } jx=sj; exv=x;
}
#include "js_poly.h"
static Node *parse_program(const char *src); static void run_program(Node *prog);
static int init_pages=16384;
static int init_js(void){
    u32 pages=(u32)init_pages; ar=NULL;                         /* 64 MB heap if the machine has it, halving down to 1 MB */
    while(pages>=ARENA_PAGES&&!(ar=pg_alloc(pages)))pages/=2;
    if(!ar)return 0;
    ar_cap=pages*4096u-TRASH; ar_off=0; oom=0; jx=0; steps=0; depth=0; pfail=0; pdepth=0; in_gen=0; dtmp=0; nfuncs=0; hoisted=NULL; bytemode=0;
    free_env=NULL; free_var=NULL; freqs=NULL; idtab=NULL; nids=idcap=0; marking=0; mq=NULL; co=NULL; stkfree=NULL; blabel=NULL; ntm=0; tmseq=0; vnow=0; retv=UNDEF; exv=UNDEF; cbuf=NULL; cbn=0; ccap=0;
    droot=cur_script=write_after=NULL; doclis=NULL; lsp=NULL;
    rng^=ms_now()*2654435761u; if(!rng)rng=2463534242u;
    wbuf=amalloc((u32)WCAP); wlen=0;
    init_globals();
    { Node *pl=parse_program(PRELUDE); if(pl){ run_program(pl); jx=0; steps=0; } }
    return (int)pages;
}
static Node *parse_program(const char *src){
    sp=src; pfail=0; pdepth=0; in_gen=0; hoisted=NULL; tk.t=TK_EOF; next();
    Node *h=NULL,*t=NULL; while(tk.t!=TK_EOF&&!pfail)plist_tail(&h,&t,pstmt());
    if(pfail||oom)return NULL;
    Node *b=nn(S_BLOCK); b->a=h; b->hoist=hoisted; return oom?NULL:b;
}
static void run_program(Node *prog){
    if(oom)return;
    for(Node *h=prog->hoist;h;h=h->next)if(!vlocal(genv,h->s))vadd(genv,h->s,UNDEF);
    exec_list(prog->a,genv); blabel=NULL;
}
/* parse more source while the interpreter is running (eval, Function, modules) */
static Node *parse_code(const char *src){
    const char *sv=sp; Tok st=tk; int pf=pfail,pd=pdepth,ig=in_gen; Node *ho=hoisted;
    Node *p=parse_program(sdups(src));
    sp=sv; tk=st; pfail=pf; pdepth=pd; in_gen=ig; hoisted=ho; return p;
}
static void run_script(const char *code){
    if(oom)return;
    Node *prog=parse_program(code);
    if(!prog){ dbg("js: syntax error: "); dbg(perrmsg?perrmsg:"?"); dbg("\n");
        char m[220]; ksnprintf(m,sizeof m,"%s%sSyntaxError: %s",jlog_src,jlog_src[0]?" - ":"",perrmsg?perrmsg:"?"); js_log_add('E',m); return; }
    jx=0; depth=0; steps=0;
    run_program(prog);
    if(jx){ report(jx==2?"fatal":"uncaught"); jx=0; }
    run_micro(); if(jx){jx=0;}
}
static void run_deferred(void){
    steps=0; jx=0; run_micro(); jx=0;
    if(doclis){ V e=make_event("DOMContentLoaded",UNDEF); fire(doclis,"DOMContentLoaded",vobj(docobj),e); fire(doclis,"load",vobj(winobj),make_event("load",UNDEF)); }
    Var *ol=vfind(genv,"onload"); if(ol&&is_fn(ol->v)){ callfn(ol->v,vobj(winobj),NULL,0); if(jx==1){report("uncaught");jx=0;} }
    if(!page_mode)for(int guard=0;guard<200&&jx!=2;guard++){ steps=0; run_micro(); if(jx==2||!run_one_timer())break; }
    run_micro();
}
static int script_runnable(DN *n){
    if(dn_attr(n,"src"))return 0;
    const char *t=dn_attr(n,"type");
    return !t||!*t||!stricmp(t,"text/javascript")||!stricmp(t,"application/javascript")||!stricmp(t,"text/ecmascript");
}
static int valid_utf8(const u8 *s,int n){
    for(int i=0;i<n;){ u8 c=s[i++]; if(c<0x80)continue; int k=c>=0xF0?3:c>=0xE0?2:c>=0xC2?1:0; if(!k||c>0xF4)return 0; while(k--){ if(i>=n||(s[i]&0xC0)!=0x80)return 0; i++; } }
    return 1;
}
static void page_free(void);
int js_eval(const char *code,char *out,int cap){
    page_free(); page_mode=0;
    int pages=init_js(); if(!pages){ scpy(out,"js: out of memory",cap); return -1; }
    char base=0; stack_lo=&base-MAXSTACK;
    cbuf=out; cbn=0; ccap=cap; out[0]=0;
    Node *prog=parse_program(sdups(code)); int rc=0;
    if(!prog){ const char *m=scat("SyntaxError: ",perrmsg?perrmsg:"?"); cout_s(m); rc=-1; }
    else{
        jx=0; V last=UNDEF; int single=prog->a&&!prog->a->next&&prog->a->t==S_EXPR;
        if(single){ for(Node *h=prog->hoist;h;h=h->next)vadd(genv,h->s,UNDEF); last=ev(prog->a->a,genv); } else run_program(prog);
        if(!jx)run_deferred();
        if(jx){ V x=exv; jx=0; cout_s(scat("Uncaught ",tostr(x))); rc=-1; }
        else if(single&&last.t!=T_UND)cout_s(inspect(last,0));
        /* strip final newline */ { int l=(int)strlen(out); if(l&&out[l-1]=='\n')out[l-1]=0; }
    }
    cbuf=NULL; pg_free(ar,(u32)pages); ar=NULL; return rc;
}
