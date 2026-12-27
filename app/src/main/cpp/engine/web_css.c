/* HTML -> DOM, CSS parsing, selector matching and computed style. */
#include "webint.h"

/* ================= arena ================= */
static u8 *arena;static u32 asize,aused;int w_oom;
void *w_alloc(u32 n){
    n=(n+7)&~7u;
    if(!arena||aused+n>asize){w_oom=1;return 0;}
    void *p=arena+aused;aused+=n;memset(p,0,n);return p;
}
char *w_strn(const char *s,int n){char *d=w_alloc((u32)n+1);if(!d)return (char*)"";memcpy(d,s,(u32)n);return d;}
static int arena_reset(void){
    if(!arena){
        u32 fp=mem_free_pages_count();u32 pg=fp/4;if(pg>8192)pg=8192;if(pg<768)pg=768;
        arena=mem_alloc_pages(pg);if(!arena){pg=768;arena=mem_alloc_pages(pg);}
        asize=arena?pg*4096:0;
    }
    aused=0;w_oom=0;return arena!=0;
}
static int room(void){return asize-aused>asize/6;}     /* keep space for layout */

static int isws(int c){return c==' '||c=='\t'||c=='\n'||c=='\r'||c=='\f';}
static int isal(int c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z');}
static int isdg(int c){return c>='0'&&c<='9';}
static int isid(int c){return isal(c)||isdg(c)||c=='-'||c=='_'||(u8)c>=0x80;}

/* ================= DOM ================= */
const char *attr(const Node *n,const char *name){
    for(const Attr *a=n->attrs;a;a=a->next)if(!strcmp(a->name,name))return a->val;
    return 0;
}
/* decode source bytes (charset + entities) into UTF-8 */
static const char *decode(const u8 *s,int n,int cs,int entities){
    char *out=w_alloc((u32)n*3+1);if(!out)return "";
    int o=0,i=0;
    while(i<n){
        u32 cp=0;
        if(entities&&s[i]=='&')cp=html_entity(s,n,&i);
        if(!cp)cp=html_decode_char(s,n,&i,cs);
        if(!cp||cp=='\r')continue;
        o+=utf8_encode(cp,out+o);
    }
    out[o]=0;
    u32 used=((u32)o+8)&~7u,had=((u32)n*3+8)&~7u;     /* give back the slack */
    if((u8*)out+had==arena+aused)aused-=had-used;
    return out;
}
static Node *node_new(Node *parent){
    Node *n=w_alloc(sizeof *n);if(!n)return 0;
    n->parent=parent;
    if(parent){n->prev=parent->last;if(parent->last)parent->last->next=n;else parent->first=n;parent->last=n;}
    return n;
}
static int in_list(const char *t,const char *list){          /* list: " a b c " */
    int l=(int)strlen(t);
    for(const char *p=list;(p=strstr(p,t))!=0;p+=l)if(p[-1]==' '&&p[l]==' ')return 1;
    return 0;
}
#define VOIDS " br hr img input meta link area base col embed param source track wbr keygen "
#define CLOSES_P " address article aside blockquote div dl fieldset figure figcaption footer form h1 h2 h3 h4 h5 h6 header hr main nav ol p pre section table ul details summary menu "
Node *dom_parse(const u8 *src,int n,int cs){
    Node *root=node_new(0),*head=node_new(root),*body=node_new(root);
    if(!body)return 0;
    root->tag="html";head->tag="head";body->tag="body";
    root->id=root->cls=head->id=head->cls=body->id=body->cls="";
    static Node *st[64];int sp=0;st[0]=body;
    int i=0,in_body=0;
    while(i<n&&room()){
        if(src[i]=='<'&&i+1<n){
            u8 c=src[i+1];
            if(c=='!'){
                if(i+3<n&&src[i+2]=='-'&&src[i+3]=='-'){int j=i+4;while(j+2<n&&!(src[j]=='-'&&src[j+1]=='-'&&src[j+2]=='>'))j++;i=j+3;continue;}
                while(i<n&&src[i]!='>')i++;
                i++;continue;
            }
            if(c=='?'){while(i<n&&src[i]!='>')i++;
                i++;continue;}
            int closing=c=='/',j=i+1+closing;
            if(j<n&&isal(src[j])){
                char name[24];int k=0;
                while(j<n&&(isal(src[j])||isdg(src[j])||src[j]=='-')){if(k<23)name[k++]=(char)ktolower(src[j]);j++;}
                name[k]=0;
                Node *e=0;
                if(!closing){e=w_alloc(sizeof *e);if(!e)break;e->tag=w_strn(name,k);e->id="";e->cls="";}
                Attr *tail=0;
                while(j<n&&src[j]!='>'){
                    if(isws(src[j])||src[j]=='/'){j++;continue;}
                    int ns=j;while(j<n&&!isws(src[j])&&src[j]!='='&&src[j]!='>'&&(src[j]!='/'||j==ns))j++;
                    int nl=j-ns;while(j<n&&isws(src[j]))j++;
                    int vs=j,vl=0;
                    if(j<n&&src[j]=='='){
                        j++;while(j<n&&isws(src[j]))j++;
                        if(j<n&&(src[j]=='"'||src[j]=='\'')){u8 q=src[j++];vs=j;while(j<n&&src[j]!=q)j++;vl=j-vs;if(j<n)j++;}
                        else{vs=j;while(j<n&&!isws(src[j])&&src[j]!='>')j++;vl=j-vs;}
                    }
                    if(e&&nl>0&&nl<40){
                        Attr *a=w_alloc(sizeof *a);if(!a)break;
                        char nb[40];for(int q=0;q<nl;q++)nb[q]=(char)ktolower(src[ns+q]);
                        a->name=w_strn(nb,nl);if(vl>16000)vl=16000;a->val=decode(src+vs,vl,cs,1);
                        if(tail)tail->next=a;else e->attrs=a;tail=a;
                        if(!strcmp(a->name,"id"))e->id=a->val;else if(!strcmp(a->name,"class"))e->cls=a->val;
                    }
                }
                i=j<n?j+1:n;
                if(!strcmp(name,"html")){if(e&&e->attrs){root->attrs=e->attrs;root->id=e->id;root->cls=e->cls;}continue;}
                if(!strcmp(name,"head"))continue;
                if(!strcmp(name,"body")){in_body=1;if(e){body->attrs=e->attrs;body->id=e->id;body->cls=e->cls;}continue;}
                if(closing){
                    if(!strcmp(name,"p")||!strcmp(name,"br")){if(name[0]=='b'){Node *b=node_new(st[sp]);if(b){b->tag="br";b->id=b->cls="";}}}
                    for(int q=sp;q>0;q--)if(!strcmp(st[q]->tag,name)){sp=q-1;break;}
                    continue;
                }
                /* implied end tags */
                if(in_list(name,CLOSES_P))for(int q=sp;q>0;q--){if(!strcmp(st[q]->tag,"p")){sp=q-1;break;}if(in_list(st[q]->tag," table td th button object "))break;}
                {   const char *same=0,*stop=" ";
                    if(!strcmp(name,"li")){same=" li ";stop=" ul ol menu ";}
                    else if(!strcmp(name,"dt")||!strcmp(name,"dd")){same=" dt dd ";stop=" dl ";}
                    else if(!strcmp(name,"tr")){same=" tr ";stop=" table ";}
                    else if(!strcmp(name,"td")||!strcmp(name,"th")){same=" td th ";stop=" tr table ";}
                    else if(!strcmp(name,"thead")||!strcmp(name,"tbody")||!strcmp(name,"tfoot")){same=" thead tbody tfoot ";stop=" table ";}
                    else if(!strcmp(name,"option")){same=" option ";stop=" select optgroup ";}
                    if(same)for(int q=sp;q>0;q--){if(in_list(st[q]->tag,same)){sp=q-1;break;}if(in_list(st[q]->tag,stop))break;}
                }
                int meta=in_list(name," meta link title style script base noscript template ");
                Node *par=(!in_body&&sp==0&&meta)?head:st[sp];
                if(!meta&&sp==0)in_body=1;
                e->parent=par;e->prev=par->last;if(par->last)par->last->next=e;else par->first=e;par->last=e;
                if(!strcmp(name,"svg")){
                    int b=i,d=1,self=j>0&&j<n&&src[j-1]=='/';
                    if(!self){while(i<n){if(src[i]=='<'){if(!strnicmp((const char*)src+i,"</svg",5)){if(!--d)break;}else if(!strnicmp((const char*)src+i,"<svg",4))d++;}i++;}}
                    int inner=i-b,hl=j-(int)(0);(void)hl;
                    int hs=b-1;while(hs>0&&src[hs]!='<')hs--;          /* the opening tag itself */
                    int total=(b-hs)+(self?0:inner);
                    if(total>0&&total<60000){Attr *a=w_alloc(sizeof *a);if(a){a->name="data-svg";a->val=w_strn((const char*)src+hs,total);a->next=e->attrs;e->attrs=a;}}
                    if(!self){while(i<n&&src[i]!='>')i++;i++;}
                    continue;
                }
                if(in_list(name," script style textarea title noscript template iframe ")){
                    char endt[28];ksnprintf(endt,sizeof endt,"</%s",name);int el=(int)strlen(endt),b=i;
                    while(i<n&&!(src[i]=='<'&&!strnicmp((const char*)src+i,endt,(u32)el)))i++;
                    if(!strcmp(name,"style")||!strcmp(name,"textarea")||!strcmp(name,"title")){
                        Node *t=node_new(e);if(t)t->text=decode(src+b,i-b,cs,name[1]!='t');
                    }
                    while(i<n&&src[i]!='>')i++;
                i++;continue;
                }
                if(!in_list(name,VOIDS)&&sp<63)st[++sp]=e;
                continue;
            }
        }
        int b=i++;
        while(i<n&&!(src[i]=='<'&&i+1<n&&(isal(src[i+1])||src[i+1]=='/'||src[i+1]=='!'||src[i+1]=='?'))&&i-b<20000)i++;
        if(cs==CS_UTF8&&i<n&&i-b>=20000)while(i>b+1&&(src[i]&0xC0)==0x80)i--;
        if(!in_body&&sp==0){int q=b;while(q<i&&isws(src[q]))q++;if(q==i)continue;in_body=1;}
        Node *t=node_new(st[sp]);if(t)t->text=decode(src+b,i-b,cs,1);
    }
    return root;
}

/* ================= CSS rules ================= */
typedef struct AttrSel { const char *name,*val; char op; struct AttrSel *next; } AttrSel;
typedef struct Cmp {
    const char *tag,*id; const char *cls[6]; int ncls; AttrSel *attrs;
    struct Pseudo *ps;
    char comb;                           /* relation to the compound on the left: ' ' > + ~ */
    struct Cmp *left;
} Cmp;
typedef struct Pseudo { u8 kind; short a,b; struct Cmp *arg; struct Pseudo *next; } Pseudo;
enum { PS_FIRST,PS_LAST,PS_ONLY,PS_NTH,PS_NTHLAST,PS_FIRSTT,PS_LASTT,PS_NTHT,PS_ROOT,PS_CHECKED,PS_DISABLED,PS_EMPTY,PS_NOT,PS_IS,PS_LINK,PS_NEVER,PS_HAS,PS_ALWAYS,PS_ENABLED };
typedef struct Dcl { const char *prop,*val; u8 important; struct Dcl *next; } Dcl;
typedef struct Rule { Cmp *sel; Dcl *decls; u32 spec,order; u8 pseudo,origin; const char *base; struct Rule *next; } Rule;
#define NB 256
static Rule *bid[NB],*bcls[NB],*btag[NB],*buni;
static u32 order_no;static int vpw=800,vph=600,root_font=16;
int css_nwf;WebFont *css_wf;
#define MAXWF 40
static u32 *usedcp;                    /* bitmap of the BMP code points in the document (for unicode-range) */

static u32 hashs(const char *s){u32 h=5381;while(*s)h=h*33+(u8)ktolower(*s++);return h&(NB-1);}
static void skip_ws(const char **p,const char *e){
    for(;;){
        while(*p<e&&isws(**p))(*p)++;
        if(*p+1<e&&(*p)[0]=='/'&&(*p)[1]=='*'){*p+=2;while(*p+1<e&&!((*p)[0]=='*'&&(*p)[1]=='/'))(*p)++;*p+=2;if(*p>e)*p=e;continue;}
        return;
    }
}
/* end of a balanced run: stops at any of `stops` outside (), [], {} and strings */
static const char *scan(const char *p,const char *e,const char *stops){
    int d=0;char q=0;
    for(;p<e;p++){
        char c=*p;
        if(q){if(c=='\\')p++;else if(c==q)q=0;continue;}
        if(c=='"'||c=='\'')q=c;
        else if(c=='/'&&p+1<e&&p[1]=='*'){p+=2;while(p+1<e&&!(p[0]=='*'&&p[1]=='/'))p++;p++;}
        else if(c=='\\')p++;
        else if(!d&&strchr(stops,c))return p;
        else if(c=='('||c=='['||c=='{')d++;
        else if((c==')'||c==']'||c=='}')&&d)d--;
    }
    return e;
}
static const char *ident(const char **pp,const char *e){
    char b[96];int n=0;const char *p=*pp;
    while(p<e&&(isid(*p)||*p=='\\')){
        if(*p=='\\'&&p+1<e){
            p++; u32 cp=0; int k=0;
            while(k<6&&p<e){ int c=ktolower(*p); int h=isdg(c)?c-'0':c>='a'&&c<='f'?c-'a'+10:-1; if(h<0)break; cp=cp*16+(u32)h; p++; k++; }
            if(k){ if(p<e&&isws(*p))p++; if(n<91)n+=utf8_encode(cp,b+n); continue; }
        }
        if(n<95)b[n++]=*p;
        p++;
    }
    *pp=p;return n?w_strn(b,n):0;
}
static Cmp *parse_complex(const char *p,const char *e,u32 *spec,int *pseudo,int depth);
static Cmp *parse_list(const char *p,const char *e,u32 *spec,int depth){   /* selector list for :not / :is */
    Cmp *head=0,**tail=&head;u32 best=0;
    while(p<e){
        const char *c=scan(p,e,",");u32 sp=0;int pe=0;
        Cmp *m=parse_complex(p,c,&sp,&pe,depth+1);
        if(m&&!pe){                                   /* chain alternatives through a PS_NEVER pseudo holder */
            Pseudo *h=w_alloc(sizeof *h);if(!h)break;h->arg=m;h->kind=PS_NEVER;
            *tail=(Cmp*)w_alloc(sizeof(Cmp));if(!*tail)break;(*tail)->ps=h;tail=&(*tail)->left;
            if(sp>best)best=sp;
        }
        p=c+1;
    }
    *spec+=best;return head;
}
static void nth_parse(const char *p,const char *e,short *a,short *b){
    char t[24];int n=0;for(;p<e&&n<23;p++)if(!isws(*p))t[n++]=(char)ktolower(*p);t[n]=0;
    if(!strcmp(t,"odd")){*a=2;*b=1;return;}if(!strcmp(t,"even")){*a=2;*b=0;return;}
    char *q=strchr(t,'n');int sg=1;const char *s=t;
    if(!q){*a=0;*b=(short)katoi(t[0]=='+'?t+1:t);return;}
    if(*s=='-'){sg=-1;s++;}else if(*s=='+')s++;
    *a=(short)(s==q?sg:sg*katoi(s));
    q++;*b=(short)(*q=='+'?katoi(q+1):*q=='-'?-katoi(q+1):0);
}
static Cmp *parse_complex(const char *p,const char *e,u32 *spec,int *pseudo,int depth){
    Cmp *cur=0;char comb=0;
    if(depth>3)return 0;
    skip_ws(&p,e);while(e>p&&isws(e[-1]))e--;
    while(p<e){
        Cmp *c=w_alloc(sizeof *c);if(!c)return 0;
        int any=0;
        while(p<e&&!isws(*p)&&*p!='>'&&*p!='+'&&*p!='~'){
            if(*p=='*'){p++;any=1;}
            else if(*p=='#'){p++;c->id=ident(&p,e);if(!c->id)return 0;*spec+=10000;any=1;}
            else if(*p=='.'){p++;const char *k=ident(&p,e);if(!k||c->ncls>=6)return 0;c->cls[c->ncls++]=k;*spec+=100;any=1;}
            else if(*p=='['){
                p++;const char *c2=scan(p,e,"]");AttrSel *a=w_alloc(sizeof *a);if(!a)return 0;
                skip_ws(&p,c2);const char *nm=ident(&p,c2);if(!nm)return 0;
                {char *l=(char*)nm;for(;*l;l++)*l=(char)ktolower(*l);}a->name=nm;
                skip_ws(&p,c2);
                if(p<c2){
                    if(*p=='='){a->op='=';p++;}else if(p+1<c2&&p[1]=='='){a->op=*p;p+=2;}else return 0;
                    skip_ws(&p,c2);char q=0;if(p<c2&&(*p=='"'||*p=='\''))q=*p++;
                    const char *v=p;while(p<c2&&(q?*p!=q:!isws(*p)))p++;a->val=w_strn(v,(int)(p-v));
                }
                a->next=c->attrs;c->attrs=a;p=c2+1;*spec+=100;any=1;
            } else if(*p==':'){
                p++;int dbl=p<e&&*p==':';if(dbl)p++;
                const char *nm=ident(&p,e);if(!nm)return 0;
                const char *as=0,*ae=0;
                if(p<e&&*p=='('){as=p+1;ae=scan(as,e,")");p=ae+1;}
                any=1;
                if(!stricmp(nm,"before")){*pseudo=1;*spec+=1;continue;}
                if(!stricmp(nm,"after")){*pseudo=2;*spec+=1;continue;}
                if(dbl)return 0;
                Pseudo *ps=w_alloc(sizeof *ps);if(!ps)return 0;int k=-1;
                static const struct{const char *n;u8 k;}t[]={{"first-child",PS_FIRST},{"last-child",PS_LAST},{"only-child",PS_ONLY},{"nth-child",PS_NTH},{"nth-last-child",PS_NTHLAST},
                    {"first-of-type",PS_FIRSTT},{"last-of-type",PS_LASTT},{"nth-of-type",PS_NTHT},{"root",PS_ROOT},{"checked",PS_CHECKED},{"disabled",PS_DISABLED},{"empty",PS_EMPTY},
                    {"has",PS_HAS},{"not",PS_NOT},{"is",PS_IS},{"where",PS_IS},{"matches",PS_IS},{"-webkit-any",PS_IS},{"link",PS_LINK},{"any-link",PS_LINK},{"defined",PS_ALWAYS},{"optional",PS_ALWAYS},{"read-write",PS_ALWAYS},{"valid",PS_ALWAYS},{"enabled",PS_ENABLED},
                    {"required",PS_NEVER},{"read-only",PS_NEVER},{"invalid",PS_NEVER},{"user-invalid",PS_NEVER},{"placeholder-shown",PS_NEVER},{"autofill",PS_NEVER},{"-webkit-autofill",PS_NEVER},{"popover-open",PS_NEVER},{"modal",PS_NEVER},{"open",PS_NEVER},{"fullscreen",PS_NEVER},{"indeterminate",PS_NEVER},
                    {"hover",PS_NEVER},{"focus",PS_NEVER},{"active",PS_NEVER},{"visited",PS_NEVER},{"focus-visible",PS_NEVER},{"focus-within",PS_NEVER},{"target",PS_NEVER},{0,0}};
                for(int q=0;t[q].n;q++)if(!stricmp(nm,t[q].n)){k=t[q].k;break;}
                if(k<0)return 0;
                ps->kind=(u8)k;
                if(k==PS_NTH||k==PS_NTHLAST||k==PS_NTHT){if(!as)return 0;nth_parse(as,ae,&ps->a,&ps->b);*spec+=100;}
                else if(k==PS_NOT||k==PS_IS||k==PS_HAS){
                    if(!as)return 0;
                    if(k==PS_HAS){skip_ws(&as,ae);if(as<ae&&(*as=='>'||*as=='+'||*as=='~')){ps->a=*as;as++;}}
                    u32 sp=0;ps->arg=parse_list(as,ae,&sp,depth);
                    if(!ps->arg)return 0;
                    if(stricmp(nm,"where"))*spec+=sp;
                } else *spec+=100;
                ps->next=c->ps;c->ps=ps;
            } else if(isid(*p)){
                const char *k=ident(&p,e);if(!k)return 0;char *l=(char*)k;for(;*l;l++)*l=(char)ktolower(*l);
                c->tag=k;*spec+=1;any=1;
            } else return 0;
        }
        if(!any)return 0;
        c->left=cur;c->comb=comb;cur=c;
        skip_ws(&p,e);comb=' ';
        if(p<e&&(*p=='>'||*p=='+'||*p=='~')){comb=*p++;skip_ws(&p,e);}
    }
    return cur;
}
static Dcl *parse_decls(const char *p,const char *e){
    Dcl *head=0,**tail=&head;
    while(p<e){
        skip_ws(&p,e);
        const char *c=scan(p,e,";");
        const char *col=p;while(col<c&&*col!=':'&&*col!='{')col++;
        if(col<c&&*col=='{'){p=scan(col+1,e,"}")+1;continue;}       /* stray nested block */
        if(col<c){
            const char *ne_=col;while(ne_>p&&isws(ne_[-1]))ne_--;
            const char *v=col+1;skip_ws(&v,c);const char *ve=c;while(ve>v&&isws(ve[-1]))ve--;
            int imp=0;
            for(const char *q=ve-1;q>v;q--)if(*q=='!'){const char *w=q+1;while(w<ve&&isws(*w))w++;if(ve-w>=9&&!strnicmp(w,"important",9)){imp=1;ve=q;while(ve>v&&isws(ve[-1]))ve--;}break;}
            int nl=(int)(ne_-p),vl=(int)(ve-v);
            if(nl>0&&nl<64&&vl>0&&vl<1600){
                Dcl *d=w_alloc(sizeof *d);if(!d)break;
                char *pr=w_strn(p,nl);if(pr[0]!='-'||pr[1]!='-')for(char *q=pr;*q;q++)*q=(char)ktolower(*q);
                d->prop=pr;d->val=w_strn(v,vl);d->important=(u8)imp;*tail=d;tail=&d->next;
            }
        }
        p=c+1;
    }
    return head;
}
static int in_layer;
static void add_rule(const char *s,const char *e,Dcl *d,int origin,const char *base){
    u32 spec=0;int pseudo=0;
    Cmp *c=parse_complex(s,e,&spec,&pseudo,0);if(!c)return;
    Rule *r=w_alloc(sizeof *r);if(!r)return;
    r->sel=c;r->decls=d;r->spec=spec;r->order=order_no++;r->pseudo=(u8)pseudo;r->origin=(u8)(origin?(in_layer?1:2):0);r->base=base;
    Rule **b=c->id?&bid[hashs(c->id)]:c->ncls?&bcls[hashs(c->cls[0])]:c->tag?&btag[hashs(c->tag)]:&buni;
    r->next=*b;*b=r;
}

/* ---- @media / @supports ---- */
static int num100(const char **p){          /* number with decimals, * 100 */
    const char *s=*p;int neg=0;if(*s=='-'){neg=1;s++;}else if(*s=='+')s++;
    int v=0;while(isdg(*s)){if(v<200000)v=v*10+(*s-'0');s++;}
    v*=100;if(*s=='.'){s++;if(isdg(*s)){v+=(*s-'0')*10;s++;if(isdg(*s)){v+=*s-'0';s++;}}while(isdg(*s))s++;}
    *p=s;return neg?-v:v;
}
static int media_len(const char *s){
    while(*s==' ')s++;int v=num100(&s);
    if(!strnicmp(s,"em",2)||!strnicmp(s,"rem",3))v*=16;
    return v/100;
}
static int media_feature(const char *f){
    const char *colon=strchr(f,':');
    if(colon){
        const char *v=colon+1;while(*v==' ')v++;
        if(strstr(f,"min-width")||strstr(f,"min-device-width"))return vpw>=media_len(v);
        if(strstr(f,"max-width")||strstr(f,"max-device-width"))return vpw<=media_len(v);
        if(strstr(f,"min-height"))return vph>=media_len(v);
        if(strstr(f,"max-height"))return vph<=media_len(v);
        if(strstr(f,"orientation"))return !strncmp(v,vpw>=vph?"landscape":"portrait",4);
        if(strstr(f,"prefers-color-scheme"))return !strncmp(v,"light",5);
        if(strstr(f,"prefers-reduced-motion"))return !strncmp(v,"reduce",6);
        if(strstr(f,"hover"))return !strncmp(v,"hover",5);
        if(strstr(f,"pointer"))return !strncmp(v,"fine",4);
        if(strstr(f,"max-resolution")||strstr(f,"max-device-pixel")||strstr(f,"max--moz"))return 1;
        if(strstr(f,"resolution")||strstr(f,"pixel-ratio")){const char *q=v;int r=num100(&q);return r<=100||(strstr(v,"dpi")&&r<=9600);}
        return 0;
    }
    const char *w=strstr(f,"width");int val=vpw;
    if(!w){w=strstr(f,"height");val=vph;if(!w)return 0;}
    const char *a=w+(val==vpw?5:6);while(*a==' ')a++;
    if(*a=='>'||*a=='<'){int gt=*a=='>';a++;int eq=*a=='=';if(eq)a++;int n=media_len(a);return gt?(eq?val>=n:val>n):(eq?val<=n:val<n);}
    const char *b=w;while(b>f&&b[-1]==' ')b--;
    if(b>f){int eq=b[-1]=='=';const char *o=eq?b-2:b-1;if(o>f&&(*o=='<'||*o=='>')){int n=media_len(f);return *o=='<'?(eq?n<=val:n<val):(eq?n>=val:n>val);}}
    return 0;
}
static int media_query(const char *s,const char *e){
    char q[200];int n=0;for(;s<e&&n<199;s++)q[n++]=isws(*s)?' ':(char)ktolower(*s);q[n]=0;
    char *p=q;while(*p==' ')p++;
    int neg=!strncmp(p,"not ",4);
    if(strstr(q,"print")&&!strstr(q,"screen"))return neg;
    if(strstr(q,"speech"))return neg;
    int ok=1;
    for(char *o=p;(o=strchr(o,'('))!=0;o++){
        char *c=strchr(o,')');if(!c)break;
        *c=0;int r=media_feature(o+1);*c=')';
        if(!r)ok=0;
        o=c;
    }
    return neg?!ok:ok;
}
static int media_list(const char *s,const char *e){
    while(s<e&&isws(*s))s++;if(s>=e)return 1;
    while(s<e){const char *c=scan(s,e,",");if(media_query(s,c))return 1;s=c+1;}
    return 0;
}
static int supports_cond(const char *s,const char *e,int depth){
    while(s<e&&isws(*s))s++; while(e>s&&isws(e[-1]))e--;
    if(s>=e||depth>8)return 1;
    int res=-1,op=0;
    while(s<e){
        int neg=0,v=1;
        while(s<e&&isws(*s))s++;
        if(e-s>3&&!strnicmp(s,"not",3)&&(isws(s[3])||s[3]=='(')){neg=1;s+=3;while(s<e&&isws(*s))s++;}
        const char *q=s; while(q<e&&isid(*q))q++;              /* selector( / font-tech( */
        if(q<e&&*q=='('){
            const char *c=scan(q+1,e,")");
            if(q==s){
                const char *in=q+1; while(in<c&&isws(*in))in++;
                if(*in=='('||!strnicmp(in,"not",3))v=supports_cond(in,c,depth+1);
                else{
                    char d[160];int n=0;for(;in<c&&n<159;in++)d[n++]=(char)ktolower(*in);d[n]=0;
                    static const char *const no[]={"-moz-","-webkit-hyphens","-webkit-touch-callout","margin-trim","rgb(from","anchor-name","animation-timeline","-ms-",0};
                    for(int i=0;no[i];i++)if(strstr(d,no[i]))v=0;
                }
            }
            s=c<e?c+1:e;
        } else s=q>s?q:s+1;
        if(neg)v=!v;
        res=res<0?v:op?(res||v):(res&&v);
        while(s<e&&isws(*s))s++;
        if(e-s>=3&&!strnicmp(s,"and",3)){op=0;s+=3;}
        else if(e-s>=2&&!strnicmp(s,"or",2)){op=1;s+=2;}
    }
    return res!=0;
}
static int supports(const char *s,const char *e){ return supports_cond(s,e,0); }
static const char *unquote(const char *s,const char *e){
    while(s<e&&isws(*s))s++;while(e>s&&isws(e[-1]))e--;
    if(e-s>=2&&(*s=='"'||*s=='\'')){s++;e--;}
    return w_strn(s,(int)(e-s));
}
static void font_face_rule(const char *s,const char *e,const char *base){
    Dcl *d=parse_decls(s,e);
    if(css_nwf>=MAXWF||!css_wf)return;
    WebFont *f=&css_wf[css_nwf];memset(f,0,sizeof *f);f->weight=400;
    const char *src=0,*range=0;
    for(;d;d=d->next){
        if(!strcmp(d->prop,"font-family"))scpy(f->family,unquote(d->val,d->val+strlen(d->val)),sizeof f->family);
        else if(!strcmp(d->prop,"font-weight"))f->weight=!strnicmp(d->val,"bold",4)?700:!strnicmp(d->val,"normal",6)?400:katoi(d->val);
        else if(!strcmp(d->prop,"font-style"))f->italic=!strnicmp(d->val,"italic",6)||!strnicmp(d->val,"oblique",7);
        else if(!strcmp(d->prop,"src")){
            /* a list of url(..) format(..): take the first TrueType or WOFF(1) one */
            const char *p=d->val,*pe=p+strlen(p);
            while(p<pe){
                const char *c=scan(p,pe,",");
                const char *u=p;while(u+4<c&&strnicmp(u,"url(",4))u++;
                if(u+4<c){
                    const char *ue=scan(u+4,c,")");const char *url=unquote(u+4,ue);
                    char tail[80];int tl=0;for(const char *q=ue;q<c&&tl<79;q++)tail[tl++]=(char)ktolower(*q);tail[tl]=0;
                    int bad=strstr(tail,"woff2")||strstr(tail,"embedded-opentype")||strstr(tail,"svg")||stristr(url,".woff2")||stristr(url,".eot")||stristr(url,".svg")||stristr(url,".otf")||!strncmp(url,"data:",5);
                    if(!bad){src=url;break;}
                }
                p=c+1;
            }
        }
        else if(!strcmp(d->prop,"unicode-range"))range=d->val;
    }
    if(!f->family[0]||!src||!web_resolve)return;
    web_resolve(base,src,f->url,sizeof f->url);
    if(range){
        const char *p=range;
        while(*p&&f->nranges<24){
            while(*p&&!(*p=='U'||*p=='u'))p++;if(!*p)break;p++;if(*p=='+')p++;
            u32 a=0,b;int wild=0;
            while(1){int c=ktolower(*p);int v=isdg(c)?c-'0':c>='a'&&c<='f'?c-'a'+10:c=='?'?0:-1;if(v<0)break;a=a*16+(u32)v;wild=wild*16+(c=='?'?15:0);p++;}
            b=a+(u32)wild;
            if(*p=='-'){p++;b=0;while(1){int c=ktolower(*p);int v=isdg(c)?c-'0':c>='a'&&c<='f'?c-'a'+10:-1;if(v<0)break;b=b*16+(u32)v;p++;}}
            f->ranges[f->nranges*2]=a;f->ranges[f->nranges*2+1]=b;f->nranges++;
        }
    }
    css_nwf++;
}
static void parse_block(const char *p,const char *e,int origin,const char **base,const char *prefix,int depth);
typedef struct Kf { const char *name; Dcl *last; struct Kf *next; } Kf;
static Kf *kframes;
static void keyframes_rule(const char *n,const char *ne_,const char *p,const char *e){
    while(n<ne_&&isws(*n))n++;while(ne_>n&&isws(ne_[-1]))ne_--;
    Kf *k=w_alloc(sizeof *k);if(!k)return;k->name=w_strn(n,(int)(ne_-n));
    while(p<e){
        skip_ws(&p,e);const char *h=scan(p,e,"{");if(h>=e)break;const char *be=scan(h+1,e,"}");
        for(const char *q=p;q<h;q++)if((!strnicmp(q,"100%",4))||(!strnicmp(q,"to",2)&&(q+2>=h||!isid(q[2])))){k->last=parse_decls(h+1,be);break;}
        p=be+1;
    }
    k->next=kframes;kframes=k;
}
static void style_rule(const char *s,const char *se,const char *b,const char *be,int origin,const char *base,const char *prefix,int depth){
    /* full selector = parent (CSS nesting) + own */
    char sel[600];
    const char *p=s;
    while(p<se){
        const char *c=scan(p,se,",");
        const char *a=p;skip_ws(&a,c);const char *z=c;while(z>a&&isws(z[-1]))z--;
        if(z>a&&z-a<300){
            int n=0;
            if(prefix){
                /* a leading '&' (or none) is the parent selector written out; only a later '&' needs :is() */
                int amp=0;for(const char *q=a;q<z;q++)if(*q=='&')amp=1;
                if(!amp){n=ksnprintf(sel,sizeof sel,"%s ",prefix);}
                for(const char *q=a;q<z&&n<590;q++){if(*q=='&')n+=ksnprintf(sel+n,sizeof sel-n,q==a?"%s":":is(%s)",prefix);else sel[n++]=*q;}
                if(n>590)n=590;
            } else {memcpy(sel,a,(u32)(z-a));n=(int)(z-a);}
            sel[n]=0;
            /* does the block hold nested rules? */
            const char *brace=scan(b,be,"{");
            const char *decl_end=be;
            if(brace<be){const char *q=brace;while(q>b&&q[-1]!=';')q--;decl_end=q;}
            Dcl *d=parse_decls(b,decl_end);
            if(d)add_rule(sel,sel+n,d,origin,base);
            if(brace<be&&depth<8&&n<420){const char *bb=base;parse_block(decl_end,be,origin,&bb,w_strn(sel,n),depth+1);}
        }
        p=c+1;
    }
}
static void style_rule(const char *s,const char *se,const char *b,const char *be,int origin,const char *base,const char *prefix,int depth);
/* the body of @media & co: inside a style rule its bare declarations belong to that rule */
static void group_body(const char *b,const char *be,int origin,const char **base,const char *prefix,int depth){
    static const char amp[]="&";
    if(prefix){ if(depth<8)style_rule(amp,amp+1,b,be,origin,*base,prefix,depth+1); }
    else parse_block(b,be,origin,base,0,depth+1);
}
static void property_rule(const char *n,const char *ne_,const char *b,const char *be){   /* @property: initial-value */
    while(n<ne_&&isws(*n))n++; while(ne_>n&&isws(ne_[-1]))ne_--;
    const char *val=0; int inherits=0;
    for(Dcl *d=parse_decls(b,be);d;d=d->next){ if(!strcmp(d->prop,"initial-value"))val=d->val; else if(!strcmp(d->prop,"inherits"))inherits=!strnicmp(d->val,"true",4); }
    if(!val||ne_-n<3||ne_-n>80)return;
    char t[400]; int l=ksnprintf(t,sizeof t,"%s:%s",w_strn(n,(int)(ne_-n)),val);
    Dcl *d=parse_decls(t,t+l); const char *sel=inherits?":root":"*";
    if(d)add_rule(sel,sel+strlen(sel),d,0,"");
}
static void parse_block(const char *p,const char *e,int origin,const char **base,const char *prefix,int depth){
    while(p<e&&room()){
        skip_ws(&p,e);if(p>=e)break;
        if(e-p>=4&&!strncmp(p,"<!--",4)){p+=4;continue;}
        if(e-p>=3&&!strncmp(p,"-->",3)){p+=3;continue;}
        if(*p=='}'||*p==';'){p++;continue;}
        const char *h=scan(p,e,"{;");
        if(h>=e)break;
        if(*h==';'){
            if(!strnicmp(p,"@-nagi-base ",12))*base=unquote(p+12,h);
            p=h+1;continue;
        }
        const char *b=h+1,*be=scan(b,e,"}");
        if(*p=='@'){
            if(!strnicmp(p,"@media",6)){if(media_list(p+6,h))group_body(b,be,origin,base,prefix,depth);}
            else if(!strnicmp(p,"@supports",9)){if(supports(p+9,h))group_body(b,be,origin,base,prefix,depth);}
            else if(!strnicmp(p,"@layer",6)){in_layer++;group_body(b,be,origin,base,prefix,depth);in_layer--;}
            else if(!strnicmp(p,"@container",10)){const char *q=p+10;while(q<h&&*q!='(')q++;if(media_list(q,h))group_body(b,be,origin,base,prefix,depth);}
            else if(!strnicmp(p,"@property",9))property_rule(p+9,h,b,be);
            else if(!strnicmp(p,"@keyframes",10))keyframes_rule(p+10,h,b,be);
            else if(!strnicmp(p,"@-webkit-keyframes",18))keyframes_rule(p+18,h,b,be);
            else if(!strnicmp(p,"@font-face",10))font_face_rule(b,be,*base);
        } else style_rule(p,h,b,be,origin,*base,prefix,depth);
        p=be+1;
    }
}
void css_add_sheet(const char *s,int n,const char *base,int origin){const char *b=base;parse_block(s,s+n,origin,&b,0,0);}

static const char UA_CSS[]=
"head,meta,title,link,style,script,template,noscript,dialog:not([open]),[hidden],area,base,datalist,source,track,param,colgroup,col,option,iframe{display:none}"
"html,body,div,p,h1,h2,h3,h4,h5,h6,ul,menu,ol,dl,dt,dd,pre,blockquote,figure,figcaption,header,footer,main,nav,section,article,aside,form,fieldset,legend,hr,address,center,details,summary,hgroup,dialog{display:block}"
"body{margin:8px;line-height:normal}"
"h1{font-size:2em;font-weight:bold;margin:.67em 0}h2{font-size:1.5em;font-weight:bold;margin:.83em 0}h3{font-size:1.17em;font-weight:bold;margin:1em 0}"
"h4{font-weight:bold;margin:1.33em 0}h5{font-size:.83em;font-weight:bold;margin:1.67em 0}h6{font-size:.67em;font-weight:bold;margin:2.33em 0}"
"p,dl,pre,figure{margin:1em 0}blockquote{margin:1em 40px}figure{margin:1em 40px}dd{margin-left:40px}"
"ul,menu,ol{margin:1em 0;padding-left:40px}ul ul,ol ol,ul ol,ol ul{margin:0}ul,menu{list-style-type:disc}ol{list-style-type:decimal}ul ul{list-style-type:circle}ul ul ul{list-style-type:square}li{display:list-item}"
"b,strong{font-weight:bold}i,em,cite,var,dfn,address{font-style:italic}u,ins{text-decoration:underline}s,strike,del{text-decoration:line-through}"
"small{font-size:.83em}big{font-size:1.2em}sub{font-size:.75em;vertical-align:sub}sup{font-size:.75em;vertical-align:super}"
"code,kbd,samp,tt,pre{font-family:monospace;font-size:.93em}pre{white-space:pre}pre code{font-size:1em}"
"a:link{color:#0645c8;text-decoration:underline}mark{background:#ffe650;color:#141414}"
"center{text-align:center}hr{border-top:1px solid #b4bac4;margin:.6em 0;height:0}"
"table{display:table;border-spacing:2px}tr{display:table-row}td,th{display:table-cell;padding:2px 5px;vertical-align:middle}th{font-weight:bold;text-align:center}thead,tbody,tfoot{display:table-row-group}caption{display:table-caption;text-align:center}"
"fieldset{border:1px solid #c0c4cc;padding:8px 10px;margin:0 2px 8px}summary{font-weight:bold}"
"img,video,canvas,object,embed{display:inline-block}br{display:inline}"
"input,button,select,textarea{display:inline-block;font-size:14px;color:#16191f;font-family:sans-serif;text-align:left;font-weight:normal;font-style:normal;letter-spacing:0;text-transform:none;line-height:normal;white-space:pre;vertical-align:baseline}"
"input,select,textarea{background:#fff;border:1px solid #9aa2b1;border-radius:4px;padding:3px 6px}textarea{white-space:pre-wrap;vertical-align:bottom}"
"button,input[type=submit],input[type=button],input[type=reset],input[type=image]{background:#eceff4;border:1px solid #9aa2b1;border-radius:4px;padding:3px 12px;text-align:center}"
"input[type=checkbox],input[type=radio]{width:11px;height:11px;padding:0;margin:0 3px}input[type=radio]{border-radius:7px}input[type=hidden]{display:none}";

int css_begin(int vw,int vh){
    if(!arena_reset())return 0;
    vpw=vw;vph=vh;root_font=16;kframes=0;in_layer=0;order_no=0;buni=0;css_nwf=0;
    memset(bid,0,sizeof bid);memset(bcls,0,sizeof bcls);memset(btag,0,sizeof btag);
    css_wf=w_alloc(MAXWF*sizeof(WebFont));usedcp=w_alloc(65536/8);
    css_add_sheet(UA_CSS,(int)sizeof UA_CSS-1,"",0);
    return 1;
}
/* UA sheet + external sheets, parsed once and kept at the bottom of the arena */
static struct {
    int ok,len,vw,vh,nwf,root; u32 hash,mark,order; Kf *kf; WebFont *wf;
    Rule *id[NB],*cls[NB],*tag[NB],*uni;
} snap;
int css_begin_sheets(int vw,int vh,const char *ext,int len){
    u32 h=2166136261u; if(!ext)len=0;
    for(int i=0;i+4<=len;i+=4){u32 w;memcpy(&w,ext+i,4);h=(h^w)*16777619u;}
    for(int i=len&~3;i<len;i++)h=(h^(u8)ext[i])*16777619u;
    if(snap.ok&&snap.len==len&&snap.hash==h&&snap.vw==vw&&snap.vh==vh){
        aused=snap.mark;w_oom=0;order_no=snap.order;root_font=snap.root;kframes=snap.kf;in_layer=0;
        buni=snap.uni;memcpy(bid,snap.id,sizeof bid);memcpy(bcls,snap.cls,sizeof bcls);memcpy(btag,snap.tag,sizeof btag);
        css_nwf=snap.nwf;memcpy(css_wf,snap.wf,(u32)snap.nwf*sizeof(WebFont));memset(usedcp,0,65536/8);
        return 1;
    }
    snap.ok=0;
    if(!css_begin(vw,vh))return 0;
    if(len>0)css_add_sheet(ext,len,"",1);
    snap.wf=w_alloc((u32)css_nwf*sizeof(WebFont)+8);
    if(!w_oom&&snap.wf){
        memcpy(snap.wf,css_wf,(u32)css_nwf*sizeof(WebFont));
        snap.len=len;snap.hash=h;snap.vw=vw;snap.vh=vh;snap.nwf=css_nwf;snap.root=root_font;snap.order=order_no;snap.kf=kframes;
        snap.uni=buni;memcpy(snap.id,bid,sizeof bid);memcpy(snap.cls,bcls,sizeof bcls);memcpy(snap.tag,btag,sizeof btag);
        snap.mark=aused;snap.ok=1;
    }
    return 1;
}
void css_note_text(const char *s){
    if(!usedcp)return;
    while(*s){u32 cp=utf8_next(&s);if(cp<65536)usedcp[cp>>5]|=1u<<(cp&31);}
}
/* drop @font-face rules whose unicode-range matches no character of the page */
void css_font_faces(void){
    int o=0;
    for(int i=0;i<css_nwf;i++){
        WebFont *f=&css_wf[i];int need=!f->nranges;
        for(int r=0;r<f->nranges&&!need;r++)for(u32 c=f->ranges[r*2];c<=f->ranges[r*2+1]&&c<65536;c++)
            if(c>32&&(usedcp[c>>5]>>(c&31)&1)){need=1;break;}
        if(need){if(o!=i)css_wf[o]=*f;o++;}
    }
    css_nwf=o;
}
static void styles_in(Node *e){
    for(Node *c=e->first;c;c=c->next){
        if(!c->tag)continue;
        if(!strcmp(c->tag,"style")){
            const char *m=attr(c,"media");
            if(c->first&&(!m||media_list(m,m+strlen(m))))css_add_sheet(c->first->text,(int)strlen(c->first->text),"",1);
        } else styles_in(c);
    }
}
void css_prepare(Node *root){styles_in(root);}

/* ================= matching ================= */
static int has_class(const char *list,const char *c){
    int l=(int)strlen(c);const char *p=list;
    while(*p){while(isws(*p))p++;const char *q=p;while(*q&&!isws(*q))q++;if(q-p==l&&!strncmp(p,c,(u32)l))return 1;p=q;}
    return 0;
}
static const Node *elem_prev(const Node *n){for(n=n->prev;n&&!n->tag;n=n->prev){}return n;}
static const Node *elem_next(const Node *n){for(n=n->next;n&&!n->tag;n=n->next){}return n;}
static int index_of(const Node *n,int type,int back){
    int i=1;for(const Node *s=back?elem_next(n):elem_prev(n);s;s=back?elem_next(s):elem_prev(s))if(!type||!strcmp(s->tag,n->tag))i++;
    return i;
}
static int nth_ok(int a,int b,int i){if(!a)return i==b;int d=i-b;return d%a==0&&d/a>=0;}
static int match(const Cmp *c,const Node *n);
static int match_any(const Cmp *list,const Node *n){for(;list;list=list->left)if(list->ps&&match(list->ps->arg,n))return 1;return 0;}
static int has_within(const Cmp *list,const Node *n,int depth,int *budget){
    for(const Node *k=n->first;k&&*budget>0;k=k->next){
        if(!k->tag)continue;(*budget)--;
        if(match_any(list,k)||(depth<40&&has_within(list,k,depth+1,budget)))return 1;
    }
    return 0;
}
static int has_match(const Pseudo *p,const Node *n){
    int budget=600;
    if(p->a=='>'){for(const Node *k=n->first;k;k=k->next)if(k->tag&&match_any(p->arg,k))return 1;return 0;}
    if(p->a=='+'||p->a=='~'){for(const Node *k=n->next;k;k=k->next)if(k->tag){if(match_any(p->arg,k))return 1;if(p->a=='+')break;}return 0;}
    return has_within(p->arg,n,0,&budget);
}
static int match_one(const Cmp *c,const Node *n){
    if(c->tag&&strcmp(c->tag,n->tag))return 0;
    if(c->id&&strcmp(c->id,n->id))return 0;
    for(int i=0;i<c->ncls;i++)if(!has_class(n->cls,c->cls[i]))return 0;
    for(const AttrSel *a=c->attrs;a;a=a->next){
        const char *v=attr(n,a->name);if(!v)return 0;
        if(!a->op)continue;
        int al=(int)strlen(a->val),vl=(int)strlen(v);
        switch(a->op){
        case '=':if(stricmp(v,a->val))return 0;break;
        case '~':if(!al||!has_class(v,a->val))return 0;break;
        case '^':if(!al||strncmp(v,a->val,(u32)al))return 0;break;
        case '$':if(!al||vl<al||strcmp(v+vl-al,a->val))return 0;break;
        case '*':if(!al||!strstr(v,a->val))return 0;break;
        case '|':if(strncmp(v,a->val,(u32)al)||(v[al]&&v[al]!='-'))return 0;break;
        default:return 0;
        }
    }
    for(const Pseudo *p=c->ps;p;p=p->next){
        switch(p->kind){
        case PS_FIRST:if(elem_prev(n))return 0;break;
        case PS_LAST:if(elem_next(n))return 0;break;
        case PS_ONLY:if(elem_prev(n)||elem_next(n))return 0;break;
        case PS_NTH:if(!nth_ok(p->a,p->b,index_of(n,0,0)))return 0;break;
        case PS_NTHLAST:if(!nth_ok(p->a,p->b,index_of(n,0,1)))return 0;break;
        case PS_FIRSTT:if(index_of(n,1,0)!=1)return 0;break;
        case PS_LASTT:if(index_of(n,1,1)!=1)return 0;break;
        case PS_NTHT:if(!nth_ok(p->a,p->b,index_of(n,1,0)))return 0;break;
        case PS_ROOT:if(n->parent)return 0;break;
        case PS_CHECKED:if(!attr(n,"checked")&&!attr(n,"selected"))return 0;break;
        case PS_DISABLED:if(!attr(n,"disabled"))return 0;break;
        case PS_ALWAYS:break;
        case PS_ENABLED:if(attr(n,"disabled"))return 0;break;
        case PS_EMPTY:if(n->first)return 0;break;
        case PS_NOT:if(match_any(p->arg,n))return 0;break;
        case PS_IS:if(!match_any(p->arg,n))return 0;break;
        case PS_HAS:if(!has_match(p,n))return 0;break;
        case PS_LINK:if(strcmp(n->tag,"a")||!attr(n,"href"))return 0;break;
        default:return 0;
        }
    }
    return 1;
}
static int match(const Cmp *c,const Node *n){
    if(!match_one(c,n))return 0;
    const Cmp *l=c->left;if(!l)return 1;
    if(c->comb=='>')return n->parent&&match(l,n->parent);
    if(c->comb=='+'){const Node *s=elem_prev(n);return s&&match(l,s);}
    if(c->comb=='~'){for(const Node *s=elem_prev(n);s;s=elem_prev(s))if(match(l,s))return 1;return 0;}
    for(const Node *p=n->parent;p;p=p->parent)if(match(l,p))return 1;
    return 0;
}

/* ================= values ================= */
int len_px(Len l,int base){
    if(!l.set)return 0;
    if(!l.pct)return l.px;
    if(base<0)base=0;
    return l.px+(int)((base/100)*l.pct/100+((base%100)*l.pct)/10000);
}
typedef struct { int v,pct,num; } CV;      /* v = px*100 (or number*100 when num), pct = 1/100 % */
static int cur_em=16;
static CV calc_sum(const char **pp,int *ok,int depth);
static void sp_(const char **p){while(isws(**p))(*p)++;}
static CV calc_atom(const char **pp,int *ok,int depth){
    CV r={0,0,0};sp_(pp);const char *p=*pp;
    if(depth>8){*ok=0;return r;}
    if(*p=='('||!strnicmp(p,"calc(",5)){p+=*p=='('?1:5;*pp=p;r=calc_sum(pp,ok,depth+1);sp_(pp);if(**pp==')')(*pp)++;return r;}
    if(!strnicmp(p,"min(",4)||!strnicmp(p,"max(",4)||!strnicmp(p,"clamp(",6)){
        int kind=(p[0]=='c'||p[0]=='C')?2:(p[1]=='a'||p[1]=='A');
        p+=kind==2?6:4;*pp=p;CV a[4];int n=0;
        do{CV t=calc_sum(pp,ok,depth+1);if(n<4)a[n++]=t;sp_(pp);}while(**pp==','&&((*pp)++,1));
        if(**pp==')')(*pp)++;
        int key[4];for(int i=0;i<n;i++)key[i]=a[i].v+(int)((long)(vpw)*a[i].pct/100);   /* compare as if % were of the viewport */
        if(kind==2&&n>=3){r=a[1];if(key[1]<key[0])r=a[0];if(key[1]>key[2])r=a[2];if(key[0]>key[2])r=a[0];return r;}
        int best=0;for(int i=1;i<n;i++)if(kind==1?key[i]>key[best]:key[i]<key[best])best=i;
        return n?a[best]:r;
    }
    if(!strnicmp(p,"infinity",8)){r.v=100000000;r.num=1;*pp=p+8;return r;}
    if(!strnicmp(p,"pi",2)&&!isid(p[2])){r.v=314;r.num=1;*pp=p+2;return r;}
    if(!(isdg(*p)||*p=='.'||((*p=='-'||*p=='+')&&(isdg(p[1])||p[1]=='.')))){*ok=0;return r;}
    int n=num100(&p);
    if(*p=='%'){r.pct=n;*pp=p+1;return r;}
    static const struct{const char *u;int mul,div;}units[]={{"px",1,1},{"pt",4,3},{"pc",16,1},{"in",96,1},{"cm",378,10},{"mm",378,100},{"q",945,1000},{0,0,0}};
    char u[8];int k=0;while(isal(*p)){if(k<7)u[k++]=(char)ktolower(*p);p++;}u[k]=0;*pp=p;
    if(!k){r.v=n;r.num=1;return r;}
    if(!strcmp(u,"em"))r.v=n*cur_em;
    else if(!strcmp(u,"rem"))r.v=n*root_font;
    else if(!strcmp(u,"ex")||!strcmp(u,"ch"))r.v=n*cur_em/2;
    else if(!strcmp(u,"lh"))r.v=n*cur_em*12/10;
    else if(u[0]=='v'||((u[0]=='s'||u[0]=='d'||u[0]=='l')&&u[1]=='v')){
        const char *t=u[0]=='v'?u+1:u+2;
        int base=!strcmp(t,"w")||!strcmp(t,"i")?vpw:!strcmp(t,"h")||!strcmp(t,"b")?vph:!strcmp(t,"min")?(vpw<vph?vpw:vph):(vpw>vph?vpw:vph);
        r.v=n/10*base/10;
    } else {
        for(int i=0;units[i].u;i++)if(!strcmp(u,units[i].u)){r.v=(int)((long)n*units[i].mul/units[i].div);return r;}
        *ok=0;
    }
    return r;
}
static int mul100(int a,int b){   /* a*b/100 without 64-bit division */
    return (a/100)*b+((a%100)*b)/100;
}
static CV calc_prod(const char **pp,int *ok,int depth){
    CV a=calc_atom(pp,ok,depth);
    for(;;){
        sp_(pp);char c=**pp;if(c!='*'&&c!='/')break;(*pp)++;
        CV b=calc_atom(pp,ok,depth);
        if(c=='*'){
            if(b.num){a.v=mul100(a.v,b.v);a.pct=mul100(a.pct,b.v);}
            else if(a.num){int k=a.v;a=b;a.v=mul100(a.v,k);a.pct=mul100(a.pct,k);}
            else *ok=0;
        } else {
            if(b.num&&b.v){a.v=a.v/b.v*100+(a.v%b.v)*100/b.v;a.pct=a.pct/b.v*100+(a.pct%b.v)*100/b.v;}else *ok=0;
        }
    }
    return a;
}
static CV calc_sum(const char **pp,int *ok,int depth){
    CV a=calc_prod(pp,ok,depth);
    for(;;){
        sp_(pp);char c=**pp;
        if((c!='+'&&c!='-')||!isws((*pp)[1]))break;
        (*pp)++;CV b=calc_prod(pp,ok,depth);
        if(c=='+'){a.v+=b.v;a.pct+=b.pct;}else{a.v-=b.v;a.pct-=b.pct;}
        a.num=a.num&&b.num;
    }
    return a;
}
/* a whole token -> Len; 0 if it is not a length */
static int tlen(const char *s,Len *out){
    const char *p=s;int ok=1;
    if(!*s)return 0;
    CV v=calc_sum(&p,&ok,0);
    sp_(&p);if(!ok||*p)return 0;
    if(v.num){if(v.v){/* unitless non-zero: accepted (quirks) */}v.num=0;}
    out->px=(v.v+(v.v<0?-50:50))/100;out->pct=v.pct;out->set=1;
    if(out->px>32000)out->px=32000;if(out->px<-32000)out->px=-32000;        /* keep layout arithmetic in range */
    if(out->pct>100000)out->pct=100000;if(out->pct<-100000)out->pct=-100000;
    return 1;
}
static int tpx(const char *s,int dflt){Len l;if(!tlen(s,&l)||l.pct)return dflt;return l.px;}

/* split a value at top level on spaces (sep=0) or on `sep` */
static int split(const char *v,char sep,char **out,int max){
    static char pool[6144];static int pu;
    if(pu>(int)sizeof pool-1700)pu=0;
    int n=0;const char *p=v,*e=v+strlen(v);
    while(p<e&&n<max){
        while(p<e&&isws(*p))p++;
        if(p>=e)break;
        const char *c;
        if(sep){char s[2]={sep,0};c=scan(p,e,s);}
        else c=scan(p,e," \t\n\r");
        const char *z=c;while(z>p&&isws(z[-1]))z--;
        int l=(int)(z-p);if(pu+l+1>(int)sizeof pool)break;
        memcpy(pool+pu,p,(u32)l);pool[pu+l]=0;out[n++]=pool+pu;pu+=l+1;
        p=c+1;
    }
    return n;
}

double m_pow(double,double),m_cos(double),m_sin(double);
/* a number inside a colour function; percentages are scaled to `full` */
static int cnum(const char **pp,double *v,double full){
    const char *p=*pp;while(isws(*p)||*p==','||*p=='/')p++;
    if(!strnicmp(p,"none",4)){*v=0;*pp=p+4;return 1;}
    if(!(isdg(*p)||*p=='.'||*p=='-'||*p=='+'))return 0;
    int neg=*p=='-';if(*p=='-'||*p=='+')p++;
    double x=0,k=0.1;while(isdg(*p))x=x*10+(*p++-'0');
    if(*p=='.'){p++;while(isdg(*p)){x+=(*p++-'0')*k;k*=0.1;}}
    if(*p=='%'){x=x*full/100.0;p++;}else while(isal(*p))p++;
    *v=neg?-x:x;*pp=p;return 1;
}
static int srgb8(double c){
    if(c<=0)return 0;if(c>=1)return 255;
    c=c<=0.0031308?12.92*c:1.055*m_pow(c,1.0/2.4)-0.055;
    int v=(int)(c*255+0.5);return v<0?0:v>255?255:v;
}
static int modern_color(const char *s,u32 *out){
    int ok=!strnicmp(s,"oklch(",6),lab=!strnicmp(s,"oklab(",6),hwb=!strnicmp(s,"hwb(",4);
    if(ok||lab||hwb){
        const char *p=strchr(s,'(')+1;double a,b,c,al=1;
        if(hwb){
            if(!cnum(&p,&a,100)||!cnum(&p,&b,100)||!cnum(&p,&c,100))return 0;
            cnum(&p,&al,1);
            int H=((int)a%360+360)%360;double W=b/100,B=c/100,rgb[3];
            for(int i=0;i<3;i++){int n=((i==0?5:i==1?3:1)*60+H)%360;double f=n<60?n/60.0:n<180?1:n<240?(240-n)/60.0:0;double v=1-f;   /* pure hue */
                if(W+B>=1)v=W/(W+B);else v=v*(1-W-B)+W;rgb[i]=v;}
            if(al>1)al=1;if(al<0)al=0;
            *out=((u32)(al*255)<<24)|((u32)(rgb[0]*255)<<16)|((u32)(rgb[1]*255)<<8)|(u32)(rgb[2]*255);return 1;
        }
        if(!cnum(&p,&a,1)||!cnum(&p,&b,0.4)||!cnum(&p,&c,ok?360:0.4))return 0;
        cnum(&p,&al,1);
        double A=b,Bv=c;if(ok){double h=c*3.141592653589793/180;A=b*m_cos(h);Bv=b*m_sin(h);}
        double l=a+0.3963377774*A+0.2158037573*Bv,m=a-0.1055613458*A-0.0638541728*Bv,n=a-0.0894841775*A-1.2914855480*Bv;
        l=l*l*l;m=m*m*m;n=n*n*n;
        if(al>1)al=1;if(al<0)al=0;
        *out=((u32)(al*255)<<24)|((u32)srgb8(4.0767416621*l-3.3077115913*m+0.2309699292*n)<<16)
            |((u32)srgb8(-1.2684380046*l+2.6097574011*m-0.3413193965*n)<<8)|(u32)srgb8(-0.0041960863*l-0.7034186147*m+1.7076147010*n);
        return 1;
    }
    int isl=!strnicmp(s,"lab(",4),isc=!strnicmp(s,"lch(",4);
    if(isl||isc){
        const char *p=s+4;double L,a,b,al=1;
        if(!cnum(&p,&L,100)||!cnum(&p,&a,isc?150:125)||!cnum(&p,&b,isc?360:125))return 0;
        cnum(&p,&al,1);
        if(isc){double h=b*3.141592653589793/180;b=a*m_sin(h);a=a*m_cos(h);}
        double fy=(L+16)/116,fx=fy+a/500,fz=fy-b/200,x,y,z;
        x=fx>0.206893?fx*fx*fx:(fx-0.137931)/7.787; y=fy>0.206893?fy*fy*fy:(fy-0.137931)/7.787; z=fz>0.206893?fz*fz*fz:(fz-0.137931)/7.787;
        x*=0.95047;z*=1.08883;
        if(al>1)al=1;if(al<0)al=0;
        *out=((u32)(al*255)<<24)|((u32)srgb8(3.2404542*x-1.5371385*y-0.4985314*z)<<16)|((u32)srgb8(-0.969266*x+1.8760108*y+0.041556*z)<<8)|(u32)srgb8(0.0556434*x-0.2040259*y+1.0572252*z);
        return 1;
    }
    if(!strnicmp(s,"light-dark(",11)||!strnicmp(s,"color-mix(",10)){
        const char *a=strchr(s,'(')+1,*e=scan(a,a+strlen(a),")");
        char *part[3];int n=split(w_strn(a,(int)(e-a)),',',part,3);
        if(*s=='l'||*s=='L')return n>0&&css_color(part[0],out);
        if(n<3)return 0;
        u32 c[2];int pc[2]={-1,-1};
        for(int i=0;i<2;i++){
            char *t[3];int m=split(part[i+1],0,t,3);const char *col=0;
            for(int j=0;j<m;j++){int L=(int)strlen(t[j]);if(L&&t[j][L-1]=='%'&&isdg(t[j][0]))pc[i]=katoi(t[j]);else col=t[j];}
            if(!col||!css_color(col,&c[i]))return 0;
        }
        if(pc[0]<0)pc[0]=pc[1]<0?50:100-pc[1];if(pc[1]<0)pc[1]=100-pc[0];
        int w0=pc[0],w1=pc[1],sum=w0+w1;if(sum<=0)return 0;
        int a0=c[0]>>24,a1=c[1]>>24,aa=(a0*w0+a1*w1)/sum;u32 r=0;
        for(int sh=0;sh<24;sh+=8){int x=(c[0]>>sh)&255,y=(c[1]>>sh)&255,d=a0*w0+a1*w1;r|=(u32)(d?(x*a0*w0+y*a1*w1)/d:0)<<sh;}
        if(sum<100)aa=aa*sum/100;
        *out=r|((u32)aa<<24);return 1;
    }
    return -1;
}
int css_color(const char *s,u32 *out){
    while(isws(*s))s++;
    if(*s=='#'){
        int h[8],n=0;while(n<8){int c=ktolower(s[1+n]);int v=isdg(c)?c-'0':c>='a'&&c<='f'?c-'a'+10:-1;if(v<0)break;h[n++]=v;}
        if(n==3||n==4){*out=((u32)(n==4?h[3]*17:255)<<24)|((u32)h[0]*17<<16)|((u32)h[1]*17<<8)|(u32)h[2]*17;return 1;}
        if(n==6||n==8){*out=((u32)(n==8?h[6]*16+h[7]:255)<<24)|((u32)(h[0]*16+h[1])<<16)|((u32)(h[2]*16+h[3])<<8)|(u32)(h[4]*16+h[5]);return 1;}
        return 0;
    }
    {int r=modern_color(s,out);if(r>=0)return r;}
    int rgbf=!strnicmp(s,"rgb",3),hsl=!strnicmp(s,"hsl",3);
    if(rgbf||hsl){
        const char *p=strchr(s,'(');if(!p)return 0;p++;
        int v[4]={0,0,0,100},pc[4]={0,0,0,0},n=0;
        while(n<4){
            while(isws(*p)||*p==','||*p=='/')p++;
            if(!strnicmp(p,"none",4)){p+=4;v[n++]=0;continue;}
            if(!(isdg(*p)||*p=='.'||*p=='-'))break;
            v[n]=num100(&p);
            if(*p=='%'){pc[n]=1;p++;}else while(isal(*p))p++;
            n++;
        }
        if(n<3)return 0;
        int a=255;if(n==4){a=pc[3]?v[3]*255/10000:v[3]*255/100;if(a>255)a=255;if(a<0)a=0;}
        int c[3];
        if(rgbf){for(int k=0;k<3;k++){c[k]=pc[k]?v[k]*255/10000:v[k]/100;if(c[k]<0)c[k]=0;if(c[k]>255)c[k]=255;}}
        else{
            int H=((v[0]/100)%360+360)%360,S=v[1]/100,L=v[2]/100;if(S>100)S=100;if(L>100)L=100;
            int cc=(100-(2*L>100?2*L-100:100-2*L))*S/100,hh=H*1000/60,md=hh%2000,x=cc*(1000-(md>1000?md-1000:1000-md))/1000,m=L-cc/2,r=0,g=0,b=0;
            switch(hh/1000){case 0:r=cc;g=x;break;case 1:r=x;g=cc;break;case 2:g=cc;b=x;break;case 3:g=x;b=cc;break;case 4:r=x;b=cc;break;default:r=cc;b=x;}
            c[0]=(r+m)*255/100;c[1]=(g+m)*255/100;c[2]=(b+m)*255/100;
        }
        *out=((u32)a<<24)|((u32)c[0]<<16)|((u32)c[1]<<8)|(u32)c[2];return 1;
    }
    if(!strnicmp(s,"transparent",11)){*out=0;return 1;}
    if(!isal(*s))return 0;
    u16 c;if(!html_color(s,&c))return 0;
    if(!c){*out=0;return 1;}
    int r=(c>>11)<<3,g=((c>>5)&63)<<2,b=(c&31)<<3;
    *out=0xFF000000u|((u32)(r|r>>5)<<16)|((u32)(g|g>>6)<<8)|(u32)(b|b>>5);return 1;
}

/* ---- gradients and shadows ---- */
static Grad *parse_gradient(const char *v){
    const char *p=stristr(v,"gradient(");if(!p)return 0;
    Grad *g=w_alloc(sizeof *g);if(!g)return 0;
    g->repeat=p-v>=10&&!strnicmp(v,"repeating-",10);
    g->radial=p-v>=7&&!strnicmp(p-7,"radial-",7);
    int conic=p-v>=6&&!strnicmp(p-6,"conic-",6);
    const char *a=p+9,*e=scan(a,a+strlen(a),")");
    char *in=w_strn(a,(int)(e-a));
    char *part[14];int n=split(in,',',part,14);
    g->dx=0;g->dy=1024;
    for(int i=0;i<n&&g->n<8;i++){
        char *t[5];int m=split(part[i],0,t,5);if(!m)continue;
        u32 c;
        if(css_color(t[0],&c)){
            Stop *s=&g->st[g->n];s->c=c;
            if(m>1&&!conic){Len l;if(tlen(t[1],&l)){s->has_pos=1;s->pct=l.pct!=0||(!l.px);s->pos=s->pct?l.pct:l.px;}}
            g->n++;
        } else if(i==0){
            if(!stricmp(t[0],"to")){
                int x=0,y=0;for(int k=1;k<m;k++){if(!stricmp(t[k],"right"))x=1;else if(!stricmp(t[k],"left"))x=-1;else if(!stricmp(t[k],"top"))y=-1;else if(!stricmp(t[k],"bottom"))y=1;}
                g->dx=x*(y?724:1024);g->dy=y*(x?724:1024);
            } else if(stristr(t[0],"deg")||stristr(t[0],"turn")){
                const char *q=t[0];int ang=num100(&q);if(stristr(t[0],"turn"))ang*=360;
                int d=((ang/100)%360+360)%360;
                static const short sn[25]={0,265,512,724,887,989,1024,989,887,724,512,265,0,-265,-512,-724,-887,-989,-1024,-989,-887,-724,-512,-265,0};
                int k=d/15,f=d%15;
                int s=sn[k]+(sn[k+1]-sn[k])*f/15,kc=(k+6)%24;int c2=sn[kc]+(sn[kc+1]-sn[kc])*f/15;
                g->dx=s;g->dy=-c2;
            }
        }
    }
    return g->n>=2?g:0;
}
static Shadow *parse_shadows(const char *v,int *count){
    char *part[4];int n=split(v,',',part,4),o=0;
    Shadow *s=w_alloc(4*sizeof *s);if(!s)return 0;
    for(int i=0;i<n;i++){
        char *t[7];int m=split(part[i],0,t,7),k=0;int len[4]={0,0,0,0};
        Shadow *h=&s[o];h->c=0x60000000u;h->inset=0;
        for(int j=0;j<m;j++){
            Len l;u32 c;
            if(!stricmp(t[j],"inset"))h->inset=1;
            else if((isdg(t[j][0])||t[j][0]=='-'||t[j][0]=='.'||t[j][0]=='c')&&strnicmp(t[j],"cyan",4)&&tlen(t[j],&l)){if(k<4)len[k++]=l.px;}
            else if(css_color(t[j],&c))h->c=c;
        }
        if(k<2)continue;
        h->x=(short)len[0];h->y=(short)len[1];h->blur=(short)(len[2]>60?60:len[2]);h->spread=(short)len[3];o++;
    }
    *count=o;return o?s:0;
}

/* ================= properties ================= */
static const Style *par_style;
static const char *rule_base="";
static int side_of(const char *s){return !strcmp(s,"top")?0:!strcmp(s,"right")?1:!strcmp(s,"bottom")?2:!strcmp(s,"left")?3:-1;}
static void box4(const char *v,Len *out,int allow_auto){
    char *t[4];int n=split(v,0,t,4);if(!n)return;
    Len l[4];
    for(int i=0;i<n;i++){l[i].set=0;l[i].px=l[i].pct=0;if(!(allow_auto&&!stricmp(t[i],"auto"))&&!tlen(t[i],&l[i]))return;}
    out[0]=l[0];out[1]=l[n>1?1:0];out[2]=l[n>2?2:0];out[3]=l[n>3?3:(n>1?1:0)];
}
static int bstyle(const char *s){
    static const char *const n[]={"none","solid","dashed","dotted","double","hidden","groove","ridge","inset","outset"};
    for(int i=0;i<10;i++)if(!stricmp(s,n[i]))return i==5?0:i>5?1:i;
    return -1;
}
static int bwidth(const char *s){
    if(!stricmp(s,"thin"))return 1;if(!stricmp(s,"medium"))return 3;if(!stricmp(s,"thick"))return 5;
    Len l;if((isdg(*s)||*s=='.'||!strnicmp(s,"calc",4))&&tlen(s,&l)&&!l.pct)return l.px>0?l.px:(*s!='0'?1:0);
    return -1;
}
static void border_side(Style *s,int k,const char *v){
    char *t[4];int n=split(v,0,t,4);
    int w=3,st=0;u32 c=s->color,cc;
    if(n==1&&(!stricmp(t[0],"0")||!stricmp(t[0],"none"))){s->bw[k]=0;s->bs[k]=0;return;}
    for(int i=0;i<n;i++){
        int q=bstyle(t[i]);if(q>=0){st=q;continue;}
        q=bwidth(t[i]);if(q>=0){w=q;continue;}
        if(css_color(t[i],&cc))c=cc;else if(!stricmp(t[i],"currentcolor"))c=s->color;
    }
    s->bw[k]=(short)(w>40?40:w);s->bs[k]=(u8)st;s->bc[k]=c;
}
static int parse_display(const char *v){
    static const struct{const char *n;u8 d;}t[]={{"none",D_NONE},{"inline",D_INLINE},{"block",D_BLOCK},{"inline-block",D_IBLOCK},{"flex",D_FLEX},{"inline-flex",D_IFLEX},
        {"grid",D_GRID},{"inline-grid",D_IGRID},{"list-item",D_LIST},{"table",D_TABLE},{"inline-table",D_TABLE},{"table-row",D_ROW},{"table-cell",D_CELL},{"table-row-group",D_GROUP},
        {"table-header-group",D_GROUP},{"table-footer-group",D_GROUP},{"table-caption",D_CAPTION},{"contents",D_CONTENTS},{"flow-root",D_BLOCK},{"-webkit-box",D_BLOCK},{"-webkit-flex",D_FLEX},{0,0}};
    for(int i=0;t[i].n;i++)if(!stricmp(v,t[i].n))return t[i].d;
    return -1;
}
static int align_word(const char *s){
    if(!stricmp(s,"center"))return J_CENTER;if(!stricmp(s,"flex-end")||!stricmp(s,"end")||!stricmp(s,"right"))return J_END;
    if(!stricmp(s,"space-between"))return J_BETWEEN;if(!stricmp(s,"space-around"))return J_AROUND;if(!stricmp(s,"space-evenly"))return J_EVENLY;
    if(!stricmp(s,"stretch")||!stricmp(s,"normal"))return J_STRETCH;if(!stricmp(s,"baseline"))return J_BASELINE;if(!stricmp(s,"auto"))return J_AUTO;
    return J_START;
}
static void font_size(Style *s,const char *v){
    int par=par_style?par_style->size:16,px=-1;
    static const struct{const char *n;int px;}kw[]={{"xx-small",9},{"x-small",10},{"small",13},{"medium",16},{"large",18},{"x-large",24},{"xx-large",32},{"xxx-large",48},{0,0}};
    for(int i=0;kw[i].n;i++)if(!stricmp(v,kw[i].n))px=kw[i].px;
    if(!stricmp(v,"larger"))px=par*6/5;else if(!stricmp(v,"smaller"))px=par*5/6;
    else if(!stricmp(v,"inherit"))px=par;
    if(px<0){Len l;int keep=cur_em;cur_em=par;if(tlen(v,&l))px=len_px(l,par);cur_em=keep;}
    if(px<0)return;
    if(px>160)px=160;
    s->size=(u16)px;cur_em=px;
}
static void apply(Style *s,const char *pr,const char *v);
static void set_line_height(Style *s,const char *v){
    if(!stricmp(v,"normal")){s->lh=0;return;}
    const char *q=v;
    if(isdg(*q)||*q=='.'){int n=num100(&q);if(!*q){s->lh=-n;return;}}
    Len l;if(tlen(v,&l))s->lh=len_px(l,s->size);
}
static void apply_font(Style *s,const char *v){
    char *t[10];char *fam=0;int n=split(v,0,t,10);
    s->italic=0;s->weight=400;s->lh=0;
    for(int i=0;i<n;i++){
        char *slash=strchr(t[i],'/');
        if(!stricmp(t[i],"italic")||!stricmp(t[i],"oblique"))s->italic=1;
        else if(!stricmp(t[i],"bold")||!stricmp(t[i],"bolder"))s->weight=700;
        else if(!stricmp(t[i],"normal")||!stricmp(t[i],"small-caps"))continue;
        else if(isdg(t[i][0])&&katoi(t[i])>=100&&!slash&&!strchr(t[i],'p')&&!strchr(t[i],'e')&&!strchr(t[i],'%'))s->weight=(u16)katoi(t[i]);
        else{
            /* size[/line-height] family... */
            const char *p=v;for(int k=0;k<i;k++){while(isws(*p))p++;p=scan(p,p+strlen(p)," \t");}
            while(isws(*p))p++;
            const char *e=p+strlen(p),*c=scan(p,e," \t/");
            char sz[32];int l=(int)(c-p);if(l>31)l=31;memcpy(sz,p,(u32)l);sz[l]=0;font_size(s,sz);
            while(isws(*c))c++;
            if(*c=='/'){c++;while(isws(*c))c++;const char *c2=scan(c,e," \t");l=(int)(c2-c);if(l>31)l=31;memcpy(sz,c,(u32)l);sz[l]=0;set_line_height(s,sz);c=c2;}
            while(isws(*c))c++;
            fam=(char*)c;break;
        }
    }
    if(fam&&*fam)s->fam=(short)font_family_id(fam,web_default_family);
}
static void apply(Style *s,const char *pr,const char *v){
    Len l;u32 c;
    if(!stricmp(v,"inherit")){
        const Style *p=par_style;if(!p)return;
#define INH(name,f) if(!strcmp(pr,name)){s->f=p->f;return;}
        INH("color",color)INH("background-color",bg)INH("width",w)INH("height",h)INH("display",display)INH("text-align",align)INH("font-weight",weight)INH("font-size",size)INH("font-family",fam)
        INH("line-height",lh)INH("font-style",italic)INH("box-sizing",box_sizing)INH("text-decoration",deco)INH("visibility",visibility)INH("letter-spacing",letter)
#undef INH
        if(!strcmp(pr,"font")){s->fam=p->fam;s->size=p->size;s->weight=p->weight;s->italic=p->italic;s->lh=p->lh;}
        return;
    }
    {   static const char *const alias[][2]={{"margin-inline-start","margin-left"},{"margin-inline-end","margin-right"},{"margin-block-start","margin-top"},{"margin-block-end","margin-bottom"},
            {"padding-inline-start","padding-left"},{"padding-inline-end","padding-right"},{"padding-block-start","padding-top"},{"padding-block-end","padding-bottom"},
            {"inset-inline-start","left"},{"inset-inline-end","right"},{"inset-block-start","top"},{"inset-block-end","bottom"},
            {"max-inline-size","max-width"},{"min-inline-size","min-width"},{"block-size","height"},{"max-block-size","max-height"},{"min-block-size","min-height"},
            {"border-inline-start","border-left"},{"border-inline-end","border-right"},{"border-block-start","border-top"},{"border-block-end","border-bottom"}};
        if(strstr(pr,"-inline")||strstr(pr,"-block")||strstr(pr,"block-"))for(unsigned i=0;i<sizeof alias/sizeof alias[0];i++)if(!strcmp(pr,alias[i][0])){pr=alias[i][1];break;}
        if(!strcmp(pr,"inset-inline")||!strcmp(pr,"inset-block")){char *t[2];int n=split(v,0,t,2);if(!n)return;int x=pr[6]=='i';apply(s,x?"left":"top",t[0]);apply(s,x?"right":"bottom",t[n-1]);return;}
        if(!strcmp(pr,"animation")){s->anim=stricmp(v,"none")?v:0;s->anim_fill=stristr(v,"forwards")||stristr(v,"both");return;}
        if(!strcmp(pr,"animation-name")){s->anim=stricmp(v,"none")?v:0;return;}
        if(!strcmp(pr,"animation-fill-mode")){s->anim_fill=stristr(v,"forwards")||stristr(v,"both");return;}
        if(!strcmp(pr,"object-fit")){s->fit=!stricmp(v,"contain")||!stricmp(v,"scale-down")?1:!stricmp(v,"cover")?2:0;return;}
        if(!strcmp(pr,"aspect-ratio")){
            const char *q=v;while(*q&&!isdg(*q)&&*q!='.')q++;int a=num100(&q),b=100;while(*q==' '||*q=='/')q++;if(isdg(*q)||*q=='.')b=num100(&q);
            s->ar=a>0&&b>0&&a<1000000&&b<1000000?(int)((long)a*1000/b):0;return;}
        if(!strcmp(pr,"translate")){char *t[3];int n=split(v,0,t,3);Len x;if(n&&tlen(t[0],&x))s->trx=x;if(n>1&&tlen(t[1],&x))s->try_=x;return;}
    }
    if(!strcmp(pr,"-webkit-mask")||!strcmp(pr,"-webkit-mask-image")){s->masked=stristr(v,"url(")!=0;return;}
    if(!strcmp(pr,"-webkit-line-clamp")||!strcmp(pr,"line-clamp")){s->clamp=(u8)(isdg(*v)?katoi(v):0);return;}
    int reset=!stricmp(v,"initial")||!stricmp(v,"unset")||!stricmp(v,"revert");
    if(!strcmp(pr,"-webkit-background-clip")){s->clip_text=stristr(v,"text")!=0;return;}
    if(!strcmp(pr,"rotate")){const char *q=v;int d=num100(&q);if(!strnicmp(q,"turn",4))d*=360;s->rot=(short)((d/100)%360);return;}
    if(!strcmp(pr,"scale")){const char *q=v;int d=num100(&q);if(d>0&&d<1000)s->sx=s->sy=(short)(d*10);return;}
    switch(pr[0]){
    case 'a':
        if(!strcmp(pr,"align-items"))s->aitems=(u8)align_word(v);
        else if(!strcmp(pr,"align-self"))s->aself=(u8)align_word(v);
        else if(!strcmp(pr,"align-content"))s->acontent=(u8)align_word(v);
        return;
    case 'b':
        if(!strcmp(pr,"background-clip")){s->clip_text=stristr(v,"text")!=0;return;}
        if(!strcmp(pr,"background")||!strcmp(pr,"background-image")||!strcmp(pr,"background-color")){
            if(!strcmp(pr,"background-color")){if(css_color(v,&c))s->bg=c;else if(!stricmp(v,"currentcolor"))s->bg=s->color;else if(reset)s->bg=0;return;}
            if(!strcmp(pr,"background")){s->bg=0;s->grad=0;s->bgimg=0;}else{s->grad=0;s->bgimg=0;}
            if(!stricmp(v,"none")||reset)return;
            char *layer[4];int nl=split(v,',',layer,4);
            for(int k=nl-1;k>=0;k--){                     /* later layers are underneath; keep the topmost of each kind */
                char *t[10];int n=split(layer[k],0,t,10);int slash=0;
                for(int i=0;i<n;i++){
                    if(stristr(t[i],"gradient(")){Grad *g=parse_gradient(t[i]);if(g)s->grad=g;}
                    else if(!strnicmp(t[i],"url(",4)){
                        char *e=t[i]+strlen(t[i]);if(e>t[i]+4&&e[-1]==')')e--;
                        const char *u=unquote(t[i]+4,e);
                        if(strncmp(u,"data:",5)&&web_resolve){char abs[300];web_resolve(rule_base,u,abs,sizeof abs);s->bgimg=w_strn(abs,(int)strlen(abs));}
                    } else if(!stricmp(t[i],"no-repeat"))s->bg_repeat=1;
                    else if(!stricmp(t[i],"repeat-x"))s->bg_repeat=2;else if(!stricmp(t[i],"repeat-y"))s->bg_repeat=3;
                    else if(!stricmp(t[i],"cover"))s->bg_size=1;else if(!stricmp(t[i],"contain"))s->bg_size=2;
                    else if(!stricmp(t[i],"center")){s->bg_x.pct=5000;s->bg_x.set=1;s->bg_y=s->bg_x;}
                    else if(!strcmp(t[i],"/"))slash=1;
                    else if(!slash&&css_color(t[i],&c))s->bg=c;
                }
            }
        }
        else if(!strcmp(pr,"background-size")){
            char *t[2];int n=split(v,0,t,2);if(!n)return;
            if(!stricmp(t[0],"cover"))s->bg_size=1;else if(!stricmp(t[0],"contain"))s->bg_size=2;
            else{s->bg_size=3;if(!tlen(t[0],&s->bg_w))s->bg_w.set=0;if(n<2||!tlen(t[1],&s->bg_h))s->bg_h.set=0;}
        }
        else if(!strcmp(pr,"background-repeat"))s->bg_repeat=!stricmp(v,"no-repeat")?1:!stricmp(v,"repeat-x")?2:!stricmp(v,"repeat-y")?3:0;
        else if(!strcmp(pr,"background-position")){
            char *t[2];int n=split(v,0,t,2);Len *d[2]={&s->bg_x,&s->bg_y};
            for(int i=0;i<2;i++){
                const char *w=i<n?t[i]:"center";d[i]->set=1;d[i]->px=0;d[i]->pct=0;
                if(!stricmp(w,"center"))d[i]->pct=5000;else if(!stricmp(w,"right")||!stricmp(w,"bottom"))d[i]->pct=10000;else tlen(w,d[i]);
            }
        }
        else if(!strcmp(pr,"box-sizing"))s->box_sizing=!stricmp(v,"border-box");
        else if(!strcmp(pr,"box-shadow")){s->shadow=0;s->nshadow=0;if(stricmp(v,"none")&&!reset){int n=0;s->shadow=parse_shadows(v,&n);s->nshadow=n;}}
        else if(!strcmp(pr,"border-collapse"))s->collapse=!stricmp(v,"collapse");
        else if(!strcmp(pr,"border-spacing"))s->spacing=(short)tpx(v,2);
        else if(!strncmp(pr,"border",6)){
            const char *r=pr+6;
            if(!*r){for(int k=0;k<4;k++)border_side(s,k,v);return;}
            if(*r!='-')return;r++;
            if(!strcmp(r,"radius")){
                char *t[8];int n=split(v,0,t,8);Len x[4];if(!n)return;
                int m=0;while(m<n&&m<4&&strcmp(t[m],"/")){if(!tlen(t[m],&x[m]))return;m++;}
                if(!m)return;
                s->radius[0]=x[0];s->radius[1]=x[m>1?1:0];s->radius[2]=x[m>2?2:0];s->radius[3]=x[m>3?3:(m>1?1:0)];return;
            }
            if(!strcmp(r,"top-left-radius")||!strcmp(r,"top-right-radius")||!strcmp(r,"bottom-right-radius")||!strcmp(r,"bottom-left-radius")){
                int k=r[0]=='t'?(r[4]=='l'?0:1):(r[7]=='r'?2:3);char *t[2];if(split(v,0,t,2)&&tlen(t[0],&l))s->radius[k]=l;return;
            }
            if(!strcmp(r,"width")||!strcmp(r,"style")||!strcmp(r,"color")){
                char *t[4];int n=split(v,0,t,4);if(!n)return;
                for(int k=0;k<4;k++){
                    const char *w=t[k<n?k:(k==3&&n>1?1:k==2?0:0)];
                    if(r[0]=='w'){int q=bwidth(w);if(q>=0)s->bw[k]=(short)q;}else if(r[0]=='s'){int q=bstyle(w);if(q>=0)s->bs[k]=(u8)q;}else if(css_color(w,&c))s->bc[k]=c;
                }
                return;
            }
            char side[8];int i=0;while(r[i]&&r[i]!='-'&&i<7){side[i]=r[i];i++;}side[i]=0;
            int k=side_of(side);if(k<0)return;
            if(!r[i])border_side(s,k,v);
            else if(!strcmp(r+i+1,"width")){int q=bwidth(v);if(q>=0)s->bw[k]=(short)q;}
            else if(!strcmp(r+i+1,"style")){int q=bstyle(v);if(q>=0)s->bs[k]=(u8)q;}
            else if(!strcmp(r+i+1,"color")){if(css_color(v,&c))s->bc[k]=c;}
        }
        else if(!strcmp(pr,"bottom")){if(tlen(v,&l))s->inset[2]=l;else s->inset[2].set=0;}
        return;
    case 'c':
        if(!strcmp(pr,"column-count")){s->cols=(u8)(isdg(*v)&&katoi(v)<13?katoi(v):0);return;}
        if(!strcmp(pr,"column-width")){s->colw=(short)tpx(v,0);return;}
        if(!strcmp(pr,"columns")){char *t[2];int n=split(v,0,t,2);for(int i=0;i<n;i++){Len x;if(isdg(*t[i])&&!strstr(t[i],"px")&&!strstr(t[i],"em"))s->cols=(u8)(katoi(t[i])<13?katoi(t[i]):0);else if(tlen(t[i],&x))s->colw=(short)x.px;}return;}
        if(!strcmp(pr,"clip")||!strcmp(pr,"clip-path")){ s->clipped=stristr(v,"inset(50%")||stristr(v,"inset(100%")||stristr(v,"rect(0 0 0 0")||stristr(v,"rect(0, 0, 0, 0")||stristr(v,"rect(0,0,0,0")||stristr(v,"rect(1px")||stristr(v,"circle(0"); return; }
        if(!strcmp(pr,"color")){if(css_color(v,&c))s->color=c;}
        else if(!strcmp(pr,"clear"))s->clear=!stricmp(v,"left")?1:!stricmp(v,"right")?2:!stricmp(v,"both")?3:0;
        else if(!strcmp(pr,"column-gap")){if(tlen(v,&l))s->gap_col=l;}
        else if(!strcmp(pr,"content")){
            s->content=0;
            if(*v=='"'||*v=='\''){
                char q=*v;const char *p=v+1;char b[128];int o=0;
                while(*p&&*p!=q&&o<120){
                    if(*p=='\\'){
                        p++;u32 cp=0;int k=0;
                        while(k<6){int d=ktolower(*p);int h=isdg(d)?d-'0':d>='a'&&d<='f'?d-'a'+10:-1;if(h<0)break;cp=cp*16+(u32)h;p++;k++;}
                        if(k){if(*p==' ')p++;o+=utf8_encode(cp,b+o);continue;}
                        if(!*p)break;
                    }
                    b[o++]=*p++;
                }
                s->content=w_strn(b,o);
            }
        }
        return;
    case 'd':
        if(!strcmp(pr,"display")){char *t[2];if(!split(v,0,t,2))return;int d=parse_display(t[0]);if(d>=0)s->display=(u8)d;}
        return;
    case 'f':
        if(!strcmp(pr,"fill")){if(css_color(v,&c))s->fill=c;else if(!stricmp(v,"currentcolor"))s->fill=s->color;}
        else if(!strcmp(pr,"font"))apply_font(s,v);
        else if(!strcmp(pr,"font-size"))font_size(s,v);
        else if(!strcmp(pr,"font-family"))s->fam=(short)font_family_id(v,web_default_family);
        else if(!strcmp(pr,"font-weight")){
            if(!stricmp(v,"bold"))s->weight=700;else if(!stricmp(v,"normal"))s->weight=400;
            else if(!stricmp(v,"bolder"))s->weight=700;else if(!stricmp(v,"lighter"))s->weight=300;else if(isdg(*v))s->weight=(u16)katoi(v);
        }
        else if(!strcmp(pr,"font-style"))s->italic=!strnicmp(v,"italic",6)||!strnicmp(v,"oblique",7);
        else if(!strcmp(pr,"float"))s->floating=!stricmp(v,"left")?1:!stricmp(v,"right")?2:0;
        else if(!strcmp(pr,"flex")){
            char *t[3];int n=split(v,0,t,3);if(!n)return;
            if(!stricmp(v,"none")){s->grow=0;s->shrink=0;s->basis.set=0;return;}
            if(!stricmp(v,"auto")){s->grow=100;s->shrink=100;s->basis.set=0;return;}
            s->grow=100;s->shrink=100;s->basis.set=1;s->basis.px=0;s->basis.pct=0;
            int nums=0;
            for(int i=0;i<n;i++){
                const char *q=t[i];
                if((isdg(*q)||*q=='.')){int x=num100(&q);if(!*q){if(nums==0)s->grow=(u16)x;else if(nums==1)s->shrink=(u16)x;nums++;continue;}}
                if(!stricmp(t[i],"auto"))s->basis.set=0;else if(tlen(t[i],&l))s->basis=l;
            }
        }
        else if(!strcmp(pr,"flex-grow")){const char *q=v;s->grow=(u16)num100(&q);}
        else if(!strcmp(pr,"flex-shrink")){const char *q=v;s->shrink=(u16)num100(&q);}
        else if(!strcmp(pr,"flex-basis")){if(tlen(v,&l))s->basis=l;else s->basis.set=0;}
        else if(!strcmp(pr,"flex-direction"))s->fdir=!stricmp(v,"column")?2:!stricmp(v,"row-reverse")?1:!stricmp(v,"column-reverse")?3:0;
        else if(!strcmp(pr,"flex-wrap"))s->fwrap=!strnicmp(v,"wrap",4);
        else if(!strcmp(pr,"flex-flow")){char *t[2];int n=split(v,0,t,2);for(int i=0;i<n;i++){if(!strnicmp(t[i],"wrap",4)||!stricmp(t[i],"nowrap"))apply(s,"flex-wrap",t[i]);else apply(s,"flex-direction",t[i]);}}
        return;
    case 'g':
        if(!strcmp(pr,"gap")||!strcmp(pr,"grid-gap")){char *t[2];int n=split(v,0,t,2);if(n&&tlen(t[0],&l)){s->gap_row=l;s->gap_col=l;if(n>1&&tlen(t[1],&l))s->gap_col=l;}}
        else if(!strcmp(pr,"grid-row-gap")){if(tlen(v,&l))s->gap_row=l;}
        else if(!strcmp(pr,"grid-column-gap")){if(tlen(v,&l))s->gap_col=l;}
        else if(!strcmp(pr,"grid-template-columns"))s->gcols=stricmp(v,"none")?v:0;
        else if(!strcmp(pr,"grid-template-areas"))s->gareas=stricmp(v,"none")?v:0;
        else if(!strcmp(pr,"grid-template")){
            if(strchr(v,'"')||strchr(v,'\''))s->gareas=v;
            const char *e=v+strlen(v),*sl=scan(v,e,"/");if(sl<e){const char *q=sl+1;while(isws(*q))q++;s->gcols=q;}
        }
        else if(!strcmp(pr,"grid-area")){
            if(isal(*v)&&!strchr(v,'/'))s->garea=v;
            else{char *t[4];int n=split(v,'/',t,4);if(n>1){char *a=t[1];s->gcol_start=(short)katoi(a);if(n>3){if(!strnicmp(t[3],"span",4))s->gcol_span=(short)katoi(t[3]+4);else s->gcol_end=(short)(*t[3]=='-'?-katoi(t[3]+1):katoi(t[3]));}}}
        }
        else if(!strcmp(pr,"grid-column")||!strcmp(pr,"grid-row")){
            int col=pr[5]=='c';char *t[2];int n=split(v,'/',t,2);short a=0,sp=0,e=0;
            if(n){if(!strnicmp(t[0],"span",4))sp=(short)katoi(t[0]+4);else a=(short)(*t[0]=='-'?-katoi(t[0]+1):katoi(t[0]));}
            if(n>1){if(!strnicmp(t[1],"span",4))sp=(short)katoi(t[1]+4);else e=(short)(*t[1]=='-'?-katoi(t[1]+1):katoi(t[1]));}
            if(col){s->gcol_start=a;s->gcol_span=sp;s->gcol_end=e;}else{s->grow_start=a;s->grow_span=sp;s->grow_end=e;}
        }
        else if(!strcmp(pr,"grid-column-start"))s->gcol_start=(short)katoi(v);
        else if(!strcmp(pr,"grid-column-end")){if(!strnicmp(v,"span",4))s->gcol_span=(short)katoi(v+4);else s->gcol_end=(short)(*v=='-'?-katoi(v+1):katoi(v));}
        return;
    case 'h':
        if(!strcmp(pr,"height")){if(tlen(v,&l))s->h=l;else s->h.set=0;}
        return;
    case 'i':
        if(!strcmp(pr,"inset"))box4(v,s->inset,1);
        return;
    case 'j':
        if(!strcmp(pr,"justify-content"))s->justify=(u8)align_word(v);
        else if(!strcmp(pr,"justify-items"))s->jitems=(u8)align_word(v);
        else if(!strcmp(pr,"justify-self"))s->jself=(u8)align_word(v);
        return;
    case 'l':
        if(!strcmp(pr,"left")){if(tlen(v,&l))s->inset[3]=l;else s->inset[3].set=0;}
        else if(!strcmp(pr,"line-height"))set_line_height(s,v);
        else if(!strcmp(pr,"letter-spacing"))s->letter=(short)tpx(v,0);
        else if(!strcmp(pr,"list-style")||!strcmp(pr,"list-style-type")){
            if(stristr(v,"none"))s->list_type=0;else if(stristr(v,"circle"))s->list_type=2;else if(stristr(v,"square"))s->list_type=3;
            else if(stristr(v,"lower-alpha")||stristr(v,"lower-latin"))s->list_type=5;else if(stristr(v,"upper-alpha")||stristr(v,"upper-latin"))s->list_type=6;
            else if(stristr(v,"lower-roman"))s->list_type=7;else if(stristr(v,"upper-roman"))s->list_type=8;
            else if(stristr(v,"decimal"))s->list_type=4;else if(stristr(v,"disc"))s->list_type=1;
            if(stristr(v,"inside"))s->list_inside=1;
        }
        else if(!strcmp(pr,"list-style-position"))s->list_inside=!stricmp(v,"inside");
        return;
    case 'm':
        if(!strcmp(pr,"mask")||!strcmp(pr,"mask-image")){s->masked=stristr(v,"url(")!=0;return;}
        if(!strcmp(pr,"margin")||!strcmp(pr,"margin-block")||!strcmp(pr,"margin-inline")){
            if(pr[6]=='-'){char *t[2];int n=split(v,0,t,2);if(!n)return;int a=pr[7]=='b'?0:3,b=pr[7]=='b'?2:1;
                if(!tlen(t[0],&s->m[a]))s->m[a].set=0;if(!tlen(t[n-1],&s->m[b]))s->m[b].set=0;return;}
            if(reset||!stricmp(v,"0")){memset(s->m,0,sizeof s->m);for(int k=0;k<4;k++)s->m[k].set=1;return;}
            box4(v,s->m,1);
        }
        else if(!strncmp(pr,"margin-",7)){
            const char *r=pr+7;int k=side_of(r);
            if(k<0)k=!strcmp(r,"block-start")?0:!strcmp(r,"block-end")?2:!strcmp(r,"inline-start")?3:!strcmp(r,"inline-end")?1:-1;
            if(k>=0){if(tlen(v,&l))s->m[k]=l;else s->m[k].set=0;}
        }
        else if(!strcmp(pr,"max-width")||!strcmp(pr,"max-inline-size")){if(tlen(v,&l))s->maxw=l;else s->maxw.set=0;}
        else if(!strcmp(pr,"min-width")){if(tlen(v,&l))s->minw=l;else s->minw.set=0;}
        else if(!strcmp(pr,"max-height")){if(tlen(v,&l))s->maxh=l;else s->maxh.set=0;}
        else if(!strcmp(pr,"min-height")){if(tlen(v,&l))s->minh=l;else s->minh.set=0;}
        return;
    case 'o':
        if(!strcmp(pr,"opacity")){const char *q=v;int n=num100(&q);if(*q=='%')n/=100;s->opacity=(u8)(n>=100?255:n<0?0:n*255/100);}
        else if(!strcmp(pr,"overflow")||!strcmp(pr,"overflow-y")||!strcmp(pr,"overflow-x"))s->overflow_hidden=stristr(v,"hidden")||stristr(v,"clip");
        else if(!strcmp(pr,"order"))s->order=(short)(*v=='-'?-katoi(v+1):katoi(v));
        else if(!strcmp(pr,"overflow-wrap")){if(stristr(v,"anywhere")||stristr(v,"break-word"))s->brk=1;}
        return;
    case 'p':
        if(!strcmp(pr,"position"))s->sticky=!stristr(v,"sticky")?0:1,s->position=!stricmp(v,"relative")||!stricmp(v,"sticky")?P_RELATIVE:!stricmp(v,"absolute")?P_ABSOLUTE:!stricmp(v,"fixed")?P_FIXED:P_STATIC;
        else if(!strcmp(pr,"padding")){box4(v,s->p,0);}
        else if(!strcmp(pr,"padding-block")||!strcmp(pr,"padding-inline")){char *t[2];int n=split(v,0,t,2);if(!n)return;int a=pr[8]=='b'?0:3,b=pr[8]=='b'?2:1;if(tlen(t[0],&l))s->p[a]=l;if(tlen(t[n-1],&l))s->p[b]=l;}
        else if(!strncmp(pr,"padding-",8)){
            const char *r=pr+8;int k=side_of(r);
            if(k<0)k=!strcmp(r,"block-start")?0:!strcmp(r,"block-end")?2:!strcmp(r,"inline-start")?3:!strcmp(r,"inline-end")?1:-1;
            if(k>=0&&tlen(v,&l))s->p[k]=l;
        }
        else if(!strcmp(pr,"place-items")){char *t[2];int n=split(v,0,t,2);if(n){s->aitems=(u8)align_word(t[0]);s->jitems=(u8)align_word(t[n-1]);}}
        else if(!strcmp(pr,"place-content")){char *t[2];int n=split(v,0,t,2);if(n){s->acontent=(u8)align_word(t[0]);s->justify=(u8)align_word(t[n-1]);}}
        return;
    case 'r':
        if(!strcmp(pr,"right")){if(tlen(v,&l))s->inset[1]=l;else s->inset[1].set=0;}
        else if(!strcmp(pr,"row-gap")){if(tlen(v,&l))s->gap_row=l;}
        return;
    case 't':
        if(!strcmp(pr,"top")){if(tlen(v,&l))s->inset[0]=l;else s->inset[0].set=0;}
        else if(!strcmp(pr,"text-align"))s->align=(u8)(stristr(v,"center")?AL_CENTER:stristr(v,"right")||!stricmp(v,"end")?AL_RIGHT:!stricmp(v,"justify")?AL_JUSTIFY:AL_LEFT);
        else if(!strcmp(pr,"text-decoration")||!strcmp(pr,"text-decoration-line")){
            if(stristr(v,"none"))s->deco=0;
            else{int d=0;if(stristr(v,"underline"))d|=DECO_UL;if(stristr(v,"line-through"))d|=DECO_LINE;if(stristr(v,"overline"))d|=DECO_OVER;if(d)s->deco=(u8)d;}
        }
        else if(!strcmp(pr,"text-transform"))s->transform=!stricmp(v,"uppercase")?1:!stricmp(v,"lowercase")?2:!stricmp(v,"capitalize")?3:0;
        else if(!strcmp(pr,"text-overflow"))s->ellip=stristr(v,"ellipsis")!=0;
        else if(!strcmp(pr,"text-indent")){if(tlen(v,&l))s->indent=l;}
        else if(!strcmp(pr,"text-shadow")){s->tshadow=0;if(stricmp(v,"none")&&!reset){int n=0;s->tshadow=parse_shadows(v,&n);}}
        else if(!strcmp(pr,"transform")){
            s->trx.set=0;s->try_.set=0;s->rot=0;s->sx=s->sy=0;
            const char *r=stristr(v,"rotate(");
            if(r){r+=7;while(*r==' ')r++;int a=num100(&r);if(!strnicmp(r,"turn",4))a*=360;else if(!strnicmp(r,"rad",3))a=a*573/10;s->rot=(short)((a/100)%360);}
            const char *z=stristr(v,"scale");
            if(z){
                int axis=ktolower(z[5]);const char *q=strchr(z,'(');
                if(q){q++;while(*q==' ')q++;int a=num100(&q),b=a;while(*q==' '||*q==',')q++;if(isdg(*q)||*q=='.'||*q=='-')b=num100(&q);
                    if(a>0&&b>0&&a<1000&&b<1000){s->sx=(short)(axis=='y'?0:a*10);s->sy=(short)(axis=='x'?0:(axis=='y'?a:b)*10);}}
            }
            const char *p=stristr(v,"translate");
            if(p){
                int axis=ktolower(p[9]);p=strchr(p,'(');if(!p)return;p++;
                const char *e=scan(p,p+strlen(p),")");char *t[3];int n=split(w_strn(p,(int)(e-p)),',',t,3);
                if(axis=='y'){if(n&&tlen(t[0],&l))s->try_=l;}
                else{if(n&&tlen(t[0],&l))s->trx=l;if(axis!='x'&&n>1&&tlen(t[1],&l))s->try_=l;}
            }
        }
        return;
    case 'v':
        if(!strcmp(pr,"visibility"))s->visibility=!stricmp(v,"hidden")||!stricmp(v,"collapse");
        else if(!strcmp(pr,"vertical-align"))s->valign=!stricmp(v,"top")||!stricmp(v,"text-top")?VA_TOP:!stricmp(v,"middle")?VA_MIDDLE:!stricmp(v,"bottom")||!stricmp(v,"text-bottom")?VA_BOTTOM:!stricmp(v,"sub")?VA_SUB:!stricmp(v,"super")?VA_SUPER:VA_BASE;
        return;
    case 'w':
        if(!strcmp(pr,"width")||!strcmp(pr,"inline-size")){if(tlen(v,&l))s->w=l;else s->w.set=0;}
        else if(!strcmp(pr,"white-space"))s->ws=!stricmp(v,"nowrap")?WS_NOWRAP:!stricmp(v,"pre")?WS_PRE:!stricmp(v,"pre-wrap")||!stricmp(v,"break-spaces")?WS_PREWRAP:!stricmp(v,"pre-line")?WS_PRELINE:WS_NORMAL;
        else if(!strcmp(pr,"word-break")){if(stristr(v,"break"))s->brk=1;}
        else if(!strcmp(pr,"word-wrap")){if(stristr(v,"break-word"))s->brk=1;}
        else if(!strcmp(pr,"word-spacing"))s->word=(short)tpx(v,0);
        return;
    case 'z':
        if(!strcmp(pr,"z-index")){if(!stricmp(v,"auto"))s->zset=0;else{s->z=(short)(*v=='-'?-katoi(v+1):katoi(v));s->zset=1;}}
        return;
    }
}
/* var(--x, fallback) substitution */
static int subst(const Var *vars,const char *v,char *out,int cap,int depth){
    int o=0;
    while(*v){
        if(!strnicmp(v,"env(",4)){
            const char *a=v+4,*e=scan(a,a+strlen(a),")"),*fb=scan(a,e,",");
            if(fb<e){fb++;while(fb<e&&isws(*fb))fb++;while(fb<e&&o<cap-1)out[o++]=*fb++;}
            else if(o<cap-3){out[o++]='0';out[o++]='p';out[o++]='x';}
            v=*e?e+1:e;continue;
        }
        if(!strnicmp(v,"var(",4)){
            const char *a=v+4,*e=scan(a,a+strlen(a),")");
            while(a<e&&isws(*a))a++;
            const char *ne_=a;while(ne_<e&&isid(*ne_))ne_++;
            const char *fb=scan(ne_,e,",");
            const char *val=0;
            for(const Var *x=vars;x;x=x->next)if(!strncmp(x->name,a,(u32)(ne_-a))&&!x->name[ne_-a]){val=x->val;break;}
            if(val&&!strnicmp(val,"initial",7))val=0;
            char *tmp=0;
            if(!val){
                if(fb>=e)return 0;
                fb++;while(fb<e&&isws(*fb))fb++;
                tmp=w_strn(fb,(int)(e-fb));val=tmp;
            }
            if(depth>6)return 0;
            if(!subst(vars,val,out+o,cap-o,depth+1))return 0;
            o+=(int)strlen(out+o);
            v=*e?e+1:e;continue;
        }
        if(o>=cap-1)return 0;
        out[o++]=*v++;
    }
    out[o]=0;return 1;
}
typedef struct { const Dcl *d; const char *base; u32 spec,order; u8 origin; } Match;
#define MAXM 600
static Match *mm;static int nmm;
static void collect(Rule *r,const Node *e,int pseudo){
    for(;r;r=r->next){
        if(r->pseudo!=pseudo||nmm>=MAXM)continue;
        if(match(r->sel,e)){mm[nmm].d=r->decls;mm[nmm].base=r->base;mm[nmm].spec=r->spec;mm[nmm].order=r->order;mm[nmm].origin=r->origin;nmm++;}
    }
}
static int mless(const Match *a,const Match *b){
    if(a->origin!=b->origin)return a->origin<b->origin;
    if(a->spec!=b->spec)return a->spec<b->spec;
    return a->order<b->order;
}
/* presentational attributes of old HTML */
static void hints(Style *s,const Node *e){
    const char *v;u32 c;const char *t=e->tag;
    if((v=attr(e,"bgcolor"))&&css_color(v,&c))s->bg=c;
    if(!strcmp(t,"body")&&(v=attr(e,"text"))&&css_color(v,&c))s->color=c;
    if(!strcmp(t,"font")){
        if((v=attr(e,"color"))&&css_color(v,&c))s->color=c;
        if((v=attr(e,"face")))s->fam=(short)font_family_id(v,s->fam);
        if((v=attr(e,"size"))){static const u8 sz[8]={13,10,13,16,18,24,32,48};int n=katoi(*v=='+'?v+1:v);if(*v=='+')n+=3;else if(*v=='-')n=3-katoi(v+1);if(n<1)n=1;if(n>7)n=7;s->size=sz[n];}
    }
    if((v=attr(e,"align"))&&strcmp(t,"img")){
        if(!strcmp(t,"table")){if(!stricmp(v,"center")){s->m[1].set=0;s->m[3].set=0;}}
        else s->align=(u8)(!stricmp(v,"center")?AL_CENTER:!stricmp(v,"right")?AL_RIGHT:AL_LEFT);
    }
    if(!strcmp(t,"center"))s->align=AL_CENTER;
    if(!strcmp(t,"table")||!strcmp(t,"td")||!strcmp(t,"th")||!strcmp(t,"img")||!strcmp(t,"video")){
        if((v=attr(e,"width"))&&isdg(*v))tlen(v,&s->w);
        if((v=attr(e,"height"))&&isdg(*v)&&!strchr(v,'%'))tlen(v,&s->h);
    }
    if((!strcmp(t,"td")||!strcmp(t,"th"))&&attr(e,"nowrap"))s->ws=WS_NOWRAP;
    if(!strcmp(t,"td")||!strcmp(t,"th")){
        const Node *tb=e->parent;while(tb&&strcmp(tb->tag,"table"))tb=tb->parent;
        if(tb&&(v=attr(tb,"border"))&&katoi(v)>0)for(int k=0;k<4;k++){s->bw[k]=1;s->bs[k]=1;s->bc[k]=0xFF9AA2B1u;}
        if(tb&&(v=attr(tb,"cellpadding")))for(int k=0;k<4;k++){s->p[k].set=1;s->p[k].px=katoi(v);s->p[k].pct=0;}
    }
    if(!strcmp(t,"table")){
        if((v=attr(e,"border"))&&katoi(v)>0)for(int k=0;k<4;k++){s->bw[k]=(short)katoi(v);s->bs[k]=1;s->bc[k]=0xFF9AA2B1u;}
        if((v=attr(e,"cellspacing")))s->spacing=(short)katoi(v);
    }
}
Style *css_compute(Node *e,const Style *par,int pseudo){
    if(!mm){mm=mem_alloc_pages((MAXM*sizeof(Match)+4095)/4096);if(!mm)return 0;}
    nmm=0;
    collect(buni,e,pseudo);collect(btag[hashs(e->tag)],e,pseudo);
    if(e->id[0])collect(bid[hashs(e->id)],e,pseudo);
    {const char *p=e->cls;u32 seen[8]={0};
     while(*p){while(isws(*p))p++;const char *q=p;while(*q&&!isws(*q))q++;
        if(q>p){char k[96];int l=(int)(q-p);if(l>95)l=95;memcpy(k,p,(u32)l);k[l]=0;u32 h=hashs(k);if(!(seen[h>>5]>>(h&31)&1)){seen[h>>5]|=1u<<(h&31);collect(bcls[h],e,pseudo);}}
        p=q;}}
    if(pseudo&&!nmm)return 0;
    Style *s=w_alloc(sizeof *s);if(!s)return 0;
    /* initial values, then inherited ones */
    s->display=D_INLINE;s->opacity=255;s->shrink=100;for(int k=0;k<4;k++)s->m[k].set=1;      /* margin: 0 (unset means auto) */
    s->aitems=J_STRETCH;s->aself=J_AUTO;s->jself=J_AUTO;s->jitems=J_STRETCH;s->justify=J_START;s->acontent=J_STRETCH;
    if(par){
        s->color=par->color;s->fam=par->fam;s->size=par->size;s->weight=par->weight;s->italic=par->italic;s->lh=par->lh;s->align=par->align;s->ws=par->ws;s->transform=par->transform;
        s->letter=par->letter;s->word=par->word;s->indent=par->indent;s->list_type=par->list_type;s->list_inside=par->list_inside;s->visibility=par->visibility;s->tshadow=par->tshadow;
        s->fill=par->fill;s->tgrad=par->tgrad;s->collapse=par->collapse;s->spacing=par->spacing;s->vars=par->vars;s->deco=par->deco;s->brk=par->brk;
    } else {s->color=0xFF14181Eu;s->fam=(short)web_default_family;s->size=16;s->weight=400;s->spacing=2;}
    /* sort: specificity / order */
    for(int i=1;i<nmm;i++){Match m=mm[i];int j=i-1;while(j>=0&&mless(&m,&mm[j])){mm[j+1]=mm[j];j--;}mm[j+1]=m;}
    Dcl *inl=0;
    if(!pseudo){const char *st=attr(e,"style");if(st)inl=parse_decls(st,st+strlen(st));}
    /* custom properties first: normal, inline, then !important */
    for(int pass=0;pass<2;pass++){
        for(int i=0;i<=nmm;i++){
            const Dcl *d=i<nmm?mm[i].d:inl;
            for(;d;d=d->next)if(d->prop[0]=='-'&&d->prop[1]=='-'&&d->important==pass){
                Var *x=w_alloc(sizeof *x);if(!x)break;x->name=d->prop;x->val=d->val;x->next=s->vars;s->vars=x;
            }
        }
    }
    par_style=par;cur_em=s->size;
    static char vb[1700];
    for(int phase=0;phase<3;phase++){          /* 0: font size & family (em depends on it), 1: color, 2: the rest */
        if(phase==2&&!pseudo){hints(s,e);cur_em=s->size;}
        for(int pass=0;pass<2;pass++){
            for(int i=0;i<=nmm;i++){
                const Dcl *d=i<nmm?mm[i].d:inl;
                if(phase==2&&i<nmm)rule_base=mm[i].base;else rule_base="";
                for(;d;d=d->next){
                    if(d->important!=pass||(d->prop[0]=='-'&&d->prop[1]=='-'))continue;
                    const char *pr=d->prop;
                    int ph=(!strcmp(pr,"font-size")||!strcmp(pr,"font"))?0:!strcmp(pr,"color")?1:2;
                    if(ph!=phase)continue;
                    const char *val=d->val;
                    if(strstr(val,"var(")||strstr(val,"env(")){
                        if(!subst(s->vars,val,vb,sizeof vb,0))continue;
                        val=vb;while(isws(*val))val++;
                        val=w_strn(val,(int)strlen(val));
                    }
                    apply(s,pr,val);
                }
            }
        }
    }
    if(s->anim&&(s->anim_fill||!s->opacity))for(const Kf *k=kframes;k;k=k->next)if(stristr(s->anim,k->name)){
        for(const Dcl *d=k->last;d;d=d->next){const char *val=d->val;if(strstr(val,"var(")){if(!subst(s->vars,val,vb,sizeof vb,0))continue;val=w_strn(vb,(int)strlen(vb));}apply(s,d->prop,val);}
        break;
    }
    if(!par){root_font=s->size;}
    for(int k=0;k<4;k++){if(!s->bs[k])s->bw[k]=0;}
    if(s->sticky)for(int k=0;k<4;k++)s->inset[k].set=0;      /* sticky offsets are not relative offsets */
    if(s->clip_text&&s->grad){s->tgrad=s->grad;s->grad=0;s->bg=0;}
    if(s->masked){s->bg=0;s->grad=0;}                          /* masked icons would paint as solid blocks */
    if(s->clipped)s->visibility=1;                             /* visually-hidden helper text */
    if(s->position==P_ABSOLUTE||s->position==P_FIXED)s->floating=0;
    if((s->floating||s->position>=P_ABSOLUTE)&&s->display!=D_NONE){       /* blockification */
        if(s->display==D_INLINE||s->display==D_IBLOCK)s->display=D_BLOCK;else if(s->display==D_IFLEX)s->display=D_FLEX;else if(s->display==D_IGRID)s->display=D_GRID;
    }
    return s;
}
