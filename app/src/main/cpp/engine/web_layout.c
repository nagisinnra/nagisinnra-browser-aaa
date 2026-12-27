/* Box tree, layout (block, inline, float, positioned, flex, grid, table), painting and hit testing.
   Every box keeps x,y relative to the border box of its parent. */
#include "webint.h"

enum { K_BOX,K_INLINE,K_TEXT,K_BR,K_IMG,K_CTRL };
typedef struct Box Box;
typedef struct Frag { struct Frag *next; u8 type; int x,y,w,h,base; Box *box; const char *s; int len; Style *st; int link,face; } Frag;
enum { F_TEXT,F_ATOM,F_DECO };
struct Box {
    Style *s; Node *e; u8 kind,queued,isabs,isfix,marker_on;
    Box *parent,*first,*last,*next;
    const char *text;                      /* K_TEXT / K_CTRL content */
    const char *svg;                       /* inline <svg> markup */
    int x,y,w,h;
    int vy0,vy1; u8 cull;                  /* vertical reach of the subtree; set when it may be skipped off screen */
    int mt,mr,mb,ml,pl,pr,pt,pb;
    int imin,imax; u8 intr;
    int link,img,field,ctrl,baseline;
    Frag *frags,*ftail;
    Box *pending,*pnext;                   /* absolutely positioned descendants of this containing block */
    const char *marker;
};
enum { C_NONE,C_TEXT,C_PASS,C_CHECK,C_RADIO,C_SELECT,C_AREA };

int (*web_img_info)(const char *src,int *w,int *h);
int (*web_img_draw)(const char *src,int x,int y,int w,int h);
void (*web_resolve)(const char *base,const char *ref,char *out,int cap);
int web_default_family=FAM_SANS;

#define MAXIMG 256
#define MAXLINK 2000
static const char *imgsrc[MAXIMG];static int nimg;
static const char **links;static int nlink;
static Box *root,*fixed_list;
static int vw_,vh_,doc_h;
static u32 canvas_bg;
static char title_[128];
static int nbox,f_idx,f_form;
#define MAXBOX 30000

int web_nimages(void){return nimg;}
const char *web_image_src(int i){return i>=0&&i<nimg?imgsrc[i]:"";}
int web_height(void){return doc_h;}
const char *web_title(void){return title_;}
const char *web_link(int id){return links&&id>0&&id<=nlink?links[id-1]:"";}
int web_nfonts(void){return css_nwf;}
const WebFont *web_font(int i){return &css_wf[i];}

static int isws(int c){return c==' '||c=='\t'||c=='\n'||c=='\r'||c=='\f';}
static int imax_(int a,int b){return a>b?a:b;}
static int imin_(int a,int b){return a<b?a:b;}
static int muldiv(int a,int b,int c){          /* a*b/c with a 64-bit product (no libgcc here) */
    if(!c)return 0;
    long long p=(long long)a*b;int neg=(p<0)!=(c<0);
    unsigned long long n=p<0?-p:p,q=0,r=0;u32 d=c<0?-(u32)c:(u32)c;
    for(int i=63;i>=0;i--){r=r<<1|(n>>i&1);if(r>=d){r-=d;q|=1ULL<<i;}}
    int v=q>10000000?10000000:(int)q;return neg?-v:v;
}
static int add_link(const char *s){
    if(!links||nlink>=MAXLINK)return 0;
    if(nlink&&!strcmp(links[nlink-1],s))return nlink;
    links[nlink++]=s;return nlink;
}
static int add_img(const char *s){
    for(int i=0;i<nimg;i++)if(!strcmp(imgsrc[i],s))return i+1;
    if(nimg>=MAXIMG)return 0;
    imgsrc[nimg++]=s;return nimg;
}

/* ================= building the box tree ================= */
static Box *box_new(Box *par,Style *s,Node *e,int kind){
    if(nbox>=MAXBOX)return 0;
    Box *b=w_alloc(sizeof *b);if(!b)return 0;
    nbox++;b->s=s;b->e=e;b->kind=(u8)kind;b->parent=par;
    if(par){b->link=par->link;if(par->last)par->last->next=b;else par->first=b;par->last=b;}
    return b;
}
static Style *anon_style(const Style *p,int display){
    Style *s=w_alloc(sizeof *s);if(!s)return (Style*)p;
    s->display=(u8)display;s->opacity=255;s->shrink=100;for(int k=0;k<4;k++)s->m[k].set=1;
    s->aitems=J_STRETCH;s->aself=J_AUTO;s->jself=J_AUTO;s->jitems=J_STRETCH;s->acontent=J_STRETCH;
    s->color=p->color;s->fam=p->fam;s->size=p->size;s->weight=p->weight;s->italic=p->italic;s->lh=p->lh;s->align=p->align;s->ws=p->ws;s->transform=p->transform;
    s->letter=p->letter;s->word=p->word;s->visibility=p->visibility;s->tshadow=p->tshadow;s->tgrad=p->tgrad;s->deco=p->deco;s->brk=p->brk;s->spacing=p->spacing;s->collapse=p->collapse;
    return s;
}
static const char *transform_text(const char *s,int mode){
    if(!mode)return s;
    int n=(int)strlen(s);char *d=w_alloc((u32)n+1);if(!d)return s;
    int start=1;
    for(int i=0;i<=n;i++){
        u8 c=(u8)s[i];
        if(mode==1||(mode==3&&start))c=(u8)ktoupper(c);else if(mode==2)c=(u8)ktolower(c);
        start=isws(c)||c=='-';d[i]=(char)c;
    }
    return d;
}
static void add_text(Box *par,Style *s,const char *t){
    Box *b=box_new(par,s,0,K_TEXT);if(!b)return;
    b->text=transform_text(t,s->transform);css_note_text(b->text);
}
static int inflow(const Box *b){return !b->isabs&&!b->s->floating;}
static int is_blocklevel(const Box *b){
    if(b->kind==K_TEXT||b->kind==K_BR||b->kind==K_INLINE)return 0;
    switch(b->s->display){case D_INLINE:case D_IBLOCK:case D_IFLEX:case D_IGRID:return 0;default:return 1;}
}
static int all_space(const char *s){while(*s)if(!isws(*s++))return 0;return 1;}
static void build(Node *e,Box *par,const Style *ps,int link);
static void pseudo(Node *e,Box *b,int which){
    Style *s=css_compute(e,b->s,which);
    if(!s||!s->content||s->display==D_NONE)return;
    int inl=s->display==D_INLINE&&!s->floating&&s->position<P_ABSOLUTE;
    Box *p=box_new(b,s,0,inl?K_INLINE:K_BOX);if(!p)return;
    if(!inl&&s->display==D_INLINE)s->display=D_BLOCK;
    p->isabs=s->position>=P_ABSOLUTE;p->isfix=s->position==P_FIXED;
    if(s->content[0])add_text(p,inl?s:anon_style(s,D_INLINE),s->content);
}
static void children(Node *e,Box *b){
    for(Node *c=e->first;c;c=c->next)build(c,b,b->s,b->link);
}
static const char *num_marker(int type,int n){
    char t[24];
    if(type==1)return "\xE2\x80\xA2";if(type==2)return "\xE2\x97\xA6";if(type==3)return "\xE2\x96\xAA";
    if(type==5||type==6){ksnprintf(t,sizeof t,"%c.",(type==5?'a':'A')+(n>0?(n-1)%26:0));}
    else if(type==7||type==8){
        static const char *r[]={"","i","ii","iii","iv","v","vi","vii","viii","ix","x","xi","xii","xiii","xiv","xv","xvi","xvii","xviii","xix","xx"};
        ksnprintf(t,sizeof t,"%s.",n>0&&n<=20?r[n]:"*");if(type==8)for(char *q=t;*q;q++)*q=(char)ktoupper(*q);
    } else ksnprintf(t,sizeof t,"%d.",n);
    return w_strn(t,(int)strlen(t));
}
static void list_marker(Box *b,Node *e){
    if(!b->s->list_type)return;
    int n=1;const Node *p=e->parent;const char *st=p?attr(p,"start"):0;if(st)n=katoi(st);
    for(const Node *q=e->prev;q;q=q->prev)if(q->tag&&!strcmp(q->tag,"li"))n++;
    const char *v=attr(e,"value");if(v)n=katoi(v);
    b->marker=num_marker(b->s->list_type,n);css_note_text(b->marker);
}
/* register a form field (state survives relayouts) */
static int field_begin(Node *e,int type,const char *value){
    if(f_idx>=HF_MAX)return -1;
    HField *f=&hfield[f_idx];const char *nm=attr(e,"name");
    if(!f->edited){scpy(f->val,value?value:"",sizeof f->val);f->checked=attr(e,"checked")?1:0;}
    { const char *j=attr(e,"data-njs"); f->nid=j?katoi(j):0; }
    scpy(f->name,nm?nm:"",sizeof f->name);f->type=(u8)type;
    { const Node *p=e;while(p&&(!p->tag||strcmp(p->tag,"form")))p=p->parent;f->form=(u8)(p&&f_form>0?f_form-1:255); }   /* 255: not in a form */
    if(f_idx>=hnfields)hnfields=f_idx+1;
    return f_idx++;
}
static const char *field_link(char kind,int idx){char t[8];ksnprintf(t,sizeof t,"\x01%c%d",kind,idx);return w_strn(t,(int)strlen(t));}
static const Node *first_option(const Node *e,const Node **sel){
    const Node *first=0;
    for(const Node *c=e->first;c;c=c->next){
        if(!c->tag)continue;
        if(!strcmp(c->tag,"option")){if(!first)first=c;if(attr(c,"selected")&&!*sel)*sel=c;}
        else{const Node *f=first_option(c,sel);if(!first)first=f;}
    }
    return first;
}
static void build_control(Node *e,Box *b){
    const char *t=e->tag,*ty=attr(e,"type"),*val=attr(e,"value");if(!ty)ty="";
    if(!strcmp(t,"select")){
        const Node *sel=0,*o=first_option(e,&sel);if(sel)o=sel;
        const char *label=o&&o->first&&o->first->text?o->first->text:"";
        const char *v=o?attr(o,"value"):0;
        int i=field_begin(e,HF_HIDDEN,v?v:label);
        b->kind=K_CTRL;b->ctrl=C_SELECT;b->text=label;css_note_text(label);b->field=i+1;return;
    }
    if(!strcmp(t,"textarea")){
        int i=field_begin(e,HF_TEXT,e->first&&e->first->text?e->first->text:"");
        b->kind=K_CTRL;b->ctrl=C_AREA;b->field=i+1;if(i>=0){b->link=add_link(field_link('F',i));css_note_text(hfield[i].val);}return;
    }
    if(!stricmp(ty,"checkbox")||!stricmp(ty,"radio")){
        int i=field_begin(e,HF_CHECK,val);
        b->kind=K_CTRL;b->ctrl=!stricmp(ty,"radio")?C_RADIO:C_CHECK;b->field=i+1;if(i>=0)b->link=add_link(field_link('F',i));return;
    }
    if(!stricmp(ty,"submit")||!stricmp(ty,"button")||!stricmp(ty,"image")||!stricmp(ty,"reset")){
        const char *label=val?val:!stricmp(ty,"reset")?"Reset":!stricmp(ty,"button")?"":"Submit";
        int i=field_begin(e,HF_SUBMIT,val);
        if(i>=0&&stricmp(ty,"button")&&stricmp(ty,"reset"))b->link=add_link(field_link('S',i));
        add_text(b,anon_style(b->s,D_INLINE),label);return;
    }
    int pass=!stricmp(ty,"password"),i=field_begin(e,pass?HF_PASS:HF_TEXT,val);
    b->kind=K_CTRL;b->ctrl=pass?C_PASS:C_TEXT;b->field=i+1;
    if(i>=0){b->link=add_link(field_link('F',i));css_note_text(hfield[i].val);}
    const char *ph=attr(e,"placeholder");if(ph){b->text=ph;css_note_text(ph);}
}
static int has_block_child(const Box *b){for(const Box *c=b->first;c;c=c->next)if(is_blocklevel(c)&&inflow(c))return 1;return 0;}
static int svg_num(const char **pp,int *out);
static const char *svg_reg[96];static int svg_nreg;
static void build(Node *e,Box *par,const Style *ps,int link){
    if(!par||w_oom)return;
    int flexp=par->s->display==D_FLEX||par->s->display==D_IFLEX||par->s->display==D_GRID||par->s->display==D_IGRID;
    int tablep=par->s->display==D_TABLE||par->s->display==D_ROW||par->s->display==D_GROUP;
    if(!e->tag){
        if(!e->text||!e->text[0])return;
        if((flexp||tablep)&&all_space(e->text))return;
        if(flexp){Box *a=box_new(par,anon_style(par->s,D_BLOCK),0,K_BOX);if(a)add_text(a,anon_style(a->s,D_INLINE),e->text);return;}
        add_text(par,par->kind==K_INLINE?par->s:anon_style(par->s,D_INLINE),e->text);return;
    }
    Style *s=css_compute(e,ps,0);if(!s)return;
    const char *t=e->tag;
    if(!strcmp(t,"body")&&(s->bg>>24)&&!(canvas_bg>>24)){canvas_bg=s->bg;s->bg=0;}
    if(s->display==D_NONE){
        if(!strcmp(t,"input")){const char *ty=attr(e,"type");if(ty&&!stricmp(ty,"hidden"))field_begin(e,HF_HIDDEN,attr(e,"value"));}
        return;
    }
    if(!strcmp(t,"form")&&f_form<HFORM_MAX){
        HForm *hf=&hform[f_form++];const char *a=attr(e,"action"),*m=attr(e,"method");
        scpy(hf->action,a?a:"",sizeof hf->action);hf->post=(u8)(m&&!stricmp(m,"post"));if(f_form>hnforms)hnforms=f_form;
    }
    if(s->display==D_CONTENTS){for(Node *c=e->first;c;c=c->next)build(c,par,s,link);return;}
    if(flexp&&s->position<P_ABSOLUTE){               /* flex and grid items are blocks */
        s->floating=0;
        if(s->display==D_INLINE||s->display==D_IBLOCK)s->display=D_BLOCK;else if(s->display==D_IFLEX)s->display=D_FLEX;else if(s->display==D_IGRID)s->display=D_GRID;
    }
    if(!strcmp(t,"br")){box_new(par,s,e,K_BR);return;}
    int canvas=!strcmp(t,"canvas")&&attr(e,"data-njs")&&!attr(e,"poster");
    if(canvas){
        const char *aw=attr(e,"width"),*ah=attr(e,"height");int nw=aw?katoi(aw):300,nh=ah?katoi(ah):150;
        nw=imax_(1,imin_(nw,2048));nh=imax_(1,imin_(nh,2048));
        if(!s->w.set&&!s->h.set){s->w.set=1;s->w.px=nw;s->w.pct=0;s->h.set=1;s->h.px=nh;s->h.pct=0;}
        else if(!s->h.set&&!s->ar)s->ar=muldiv(nw,1000,nh);
        else if(!s->w.set){s->w.set=1;s->w.px=s->h.px*nw/nh;s->w.pct=0;}
        if(s->display==D_INLINE)s->display=D_IBLOCK;
        Box *cb=box_new(par,s,e,K_IMG);if(!cb)return;
        cb->isabs=s->position>=P_ABSOLUTE;cb->isfix=s->position==P_FIXED;cb->text="";cb->ctrl=-1;cb->field=katoi(attr(e,"data-njs"));cb->link=link;
        return;
    }
    int replaced=!strcmp(t,"img")||((!strcmp(t,"video")||!strcmp(t,"canvas")||!strcmp(t,"object")||!strcmp(t,"embed"))&&attr(e,"poster"));
    if(!strcmp(t,"svg")&&attr(e,"data-svg")){
        const char *m=attr(e,"data-svg"),*he=strchr(m,'>');
        Box *b=box_new(par,s,e,K_IMG);if(!b||!he)return;
        b->isabs=s->position>=P_ABSOLUTE;b->isfix=s->position==P_FIXED;b->text="";b->svg=m;
        if(svg_nreg<96)svg_reg[svg_nreg++]=m;
        const char *wa=attr(e,"width"),*ha=attr(e,"height"),*vb=attr(e,"viewbox");
        if(!s->w.set&&wa&&*wa>='0'&&*wa<='9'&&!strchr(wa,'%')&&!strstr(wa,"em")){s->w.set=1;s->w.px=katoi(wa);s->w.pct=0;}
        if(!s->h.set&&ha&&*ha>='0'&&*ha<='9'&&!strchr(ha,'%')&&!strstr(ha,"em")){s->h.set=1;s->h.px=katoi(ha);s->h.pct=0;}
        if(vb){const char *q=vb;int v[4],k=0;while(k<4&&svg_num(&q,&v[k]))k++;if(k==4&&v[2]>0&&v[3]>0&&!s->ar)s->ar=muldiv(v[2],1000,v[3]);}
        if(!s->w.set&&!s->h.set){s->w.set=1;s->w.px=24;s->w.pct=0;}
        return;
    }
    int control=!strcmp(t,"input")||!strcmp(t,"select")||!strcmp(t,"textarea");
    int inl=s->display==D_INLINE&&!replaced&&!control&&!s->floating;
    Box *b=box_new(par,s,e,inl?K_INLINE:K_BOX);if(!b)return;
    b->isabs=s->position>=P_ABSOLUTE;b->isfix=s->position==P_FIXED;
    if(!strcmp(t,"a")){const char *h=attr(e,"href");if(h&&h[0])b->link=add_link(h);}
    if(replaced){
        const char *src=attr(e,strcmp(t,"img")?"poster":"src");
        if(!src||!src[0]||!strncmp(src,"data:",5)){static const char *lz[]={"data-src","data-lazy-src","data-original",0};for(int k=0;lz[k];k++){const char *a=attr(e,lz[k]);if(a&&a[0]&&strncmp(a,"data:",5)){src=a;break;}}}
        b->kind=K_IMG;
        if(src&&src[0]&&(strncmp(src,"data:",5)||!strncmp(src,"data:image/",11))){b->img=add_img(src);if(!b->link)b->link=add_link(src);}
        const char *alt=attr(e,"alt");b->text=alt?alt:"image";css_note_text(b->text);
        return;
    }
    if(control){
        if(!strcmp(t,"input")){const char *ty=attr(e,"type");if(ty&&!stricmp(ty,"hidden")){field_begin(e,HF_HIDDEN,attr(e,"value"));b->s->display=D_NONE;return;}}
        build_control(e,b);return;
    }
    if(!strcmp(t,"button")){
        const char *ty=attr(e,"type");
        int i=field_begin(e,HF_SUBMIT,attr(e,"value"));
        if(i>=0&&(!ty||!stricmp(ty,"submit")))b->link=add_link(field_link('S',i));
    }
    if(s->bgimg)add_img(s->bgimg);
    if(s->display==D_LIST)list_marker(b,e);
    pseudo(e,b,1);
    if(!strcmp(t,"details")&&!attr(e,"open")){
        for(Node *c=e->first;c;c=c->next)if(c->tag&&!strcmp(c->tag,"summary"))build(c,b,b->s,b->link);
    } else children(e,b);
    pseudo(e,b,2);
    if(b->kind==K_INLINE&&has_block_child(b)){b->kind=K_BOX;s->display=D_BLOCK;}
}

/* ================= text measuring ================= */
static int face_of(const Style *s){return font_face(s->fam,s->weight,s->italic);}
static int text_w64(const Style *s,int face,const char *p,int len){
    const char *e=p+len;int w=0;
    while(p<e){u32 cp=utf8_next(&p);if(!cp)break;if(cp=='\t'){w+=font_adv(face,' ',s->size)*4;continue;}if(isws((int)cp)&&cp<128)cp=' ';w+=font_adv(face,cp,s->size)+s->letter*64;}
    return w;
}
static int line_px(const Style *s){
    if(s->lh>0)return s->lh;
    if(s->lh<0)return (s->size*-s->lh+50)/100;
    return (s->size*135+50)/100;
}
static int is_cjk(u32 c){return (c>=0x2E80&&c<0xA000)||(c>=0xF900&&c<0xFB00)||(c>=0xFF00&&c<0xFFA0)||c>=0x20000;}
static int no_start(u32 c){return c==0x3001||c==0x3002||c==0xFF0C||c==0xFF0E||c==0x300D||c==0x300F||c==0xFF09||c==0x3011||c==0x3009||c==0x300B||c==0xFF01||c==0xFF1F||c==0x30FB||c==0x30FC||c==0x3063||c==0x30C3||c==0x3083||c==0x3085||c==0x3087||c==0x30E3||c==0x30E5||c==0x30E7;}
static int no_end(u32 c){return c==0x300C||c==0x300E||c==0xFF08||c==0x3010||c==0x3008||c==0x300A;}

/* ================= floats ================= */
typedef struct { int x0,x1,y0,y1; u8 side; } FRect;
typedef struct { int n; FRect r[48]; } Floats;
static void fl_edges(const Floats *f,int y,int h,int *left,int *right){   /* narrows [left,right] (BFC coords) */
    if(!f)return;
    if(h<1)h=1;
    for(int i=0;i<f->n;i++){
        const FRect *r=&f->r[i];if(r->y1<=y||r->y0>=y+h)continue;
        if(r->side==1){if(r->x1>*left)*left=r->x1;}else if(r->x0<*right)*right=r->x0;
    }
}
static int fl_next_y(const Floats *f,int y){
    int best=0x7FFFFFF;for(int i=0;f&&i<f->n;i++)if(f->r[i].y1>y&&f->r[i].y1<best)best=f->r[i].y1;
    return best==0x7FFFFFF?y:best;
}
static int fl_clear(const Floats *f,int y,int clear){
    for(int i=0;f&&i<f->n;i++)if((clear&f->r[i].side)&&f->r[i].y1>y)y=f->r[i].y1;
    return y;
}
static int fl_bottom(const Floats *f){int y=0;for(int i=0;f&&i<f->n;i++)if(f->r[i].y1>y)y=f->r[i].y1;return y;}

/* ================= box metrics ================= */
static void edges(Box *b,int cbw){
    Style *s=b->s;
    b->mt=len_px(s->m[0],cbw);b->mr=len_px(s->m[1],cbw);b->mb=len_px(s->m[2],cbw);b->ml=len_px(s->m[3],cbw);
    b->pt=imax_(0,len_px(s->p[0],cbw));b->pr=imax_(0,len_px(s->p[1],cbw));b->pb=imax_(0,len_px(s->p[2],cbw));b->pl=imax_(0,len_px(s->p[3],cbw));
}
#define HX(b) ((b)->pl+(b)->pr+(b)->s->bw[1]+(b)->s->bw[3])
#define VX(b) ((b)->pt+(b)->pb+(b)->s->bw[0]+(b)->s->bw[2])
/* CSS length -> border-box size */
static int bsize(const Box *b,Len l,int base,int extra){
    int v=len_px(l,base);if(!b->s->box_sizing)v+=extra;else if(v<extra)v=extra;
    return v<0?0:v;
}
static int clamp_w(const Box *b,int w,int cbw){
    const Style *s=b->s;
    if(s->maxw.set&&cbw>=0){int m=bsize(b,s->maxw,cbw,HX(b));if(w>m)w=m;}
    if(s->minw.set&&cbw>=0){int m=bsize(b,s->minw,cbw,HX(b));if(w<m)w=m;}
    return w<0?0:w;
}
static int clamp_h(const Box *b,int h,int cbh){
    const Style *s=b->s;
    if(s->maxh.set&&(!s->maxh.pct||cbh>=0)){int m=bsize(b,s->maxh,cbh<0?0:cbh,VX(b));if(h>m)h=m;}
    if(s->minh.set&&(!s->minh.pct||cbh>=0)){int m=bsize(b,s->minh,cbh<0?0:cbh,VX(b));if(h<m)h=m;}
    return h<0?0:h;
}
static int is_bfc(const Box *b){
    const Style *s=b->s;
    if(!b->parent||s->floating||b->isabs||s->overflow_hidden)return 1;
    if(s->display!=D_BLOCK&&s->display!=D_LIST)return 1;
    int pd=b->parent->s->display;
    return pd==D_FLEX||pd==D_IFLEX||pd==D_GRID||pd==D_IGRID;
}

/* ---- replaced and control sizes (border box) ---- */
static void ctrl_size(Box *b,int cbw,int *ow,int *oh){
    Style *s=b->s;int w=0,h=line_px(s);
    if(b->kind==K_IMG){
        int nw=0,nh=0,st=b->img&&web_img_info?web_img_info(imgsrc[b->img-1],&nw,&nh):2;
        int hasw=s->w.set&&cbw>=0,hash=s->h.set&&!s->h.pct;
        int cw=hasw?len_px(s->w,cbw):0,ch=hash?len_px(s->h,0):0;
        if(b->svg){
            w=hasw?cw:hash&&s->ar?muldiv(ch,s->ar,1000):24;h=hash?ch:s->ar?muldiv(w,1000,s->ar):w;
            if(s->maxw.set&&cbw>0){int m=len_px(s->maxw,cbw);if(w>m&&w>0){h=muldiv(h,m,w);w=m;}}
        } else if(st==1&&nw>0&&nh>0){
            if(s->ar&&hasw!=hash){if(hasw){w=cw;h=muldiv(cw,1000,s->ar);}else{h=ch;w=muldiv(ch,s->ar,1000);}}
            else if(hasw&&hash){w=cw;h=ch;}else if(hasw){w=cw;h=muldiv(nh,cw,nw);}else if(hash){h=ch;w=muldiv(nw,ch,nh);}else{w=nw;h=nh;}
            if(s->maxw.set&&cbw>0){int m=len_px(s->maxw,cbw);if(w>m&&w>0){if(!hash||!hasw)h=muldiv(h,m,w);w=m;}}
            if(s->maxh.set&&!s->maxh.pct){int m=len_px(s->maxh,0);if(h>m&&h>0){w=muldiv(w,m,h);h=m;}}
        } else {
            int f=face_of(s),tw=text_w64(s,f,b->text,(int)strlen(b->text))/64+10;
            w=hasw?cw:(!b->text[0]?0:imin_(tw,240));h=hash?ch:(!b->text[0]&&!hasw?0:imax_(line_px(s),hasw?cw*9/16:20));
            if(s->maxw.set&&cbw>0){int m=len_px(s->maxw,cbw);if(w>m)w=m;}
        }
        *ow=w+HX(b);*oh=h+VX(b);return;
    }
    int f=face_of(s);
    if(b->ctrl==C_CHECK||b->ctrl==C_RADIO){w=s->w.set?len_px(s->w,cbw<0?0:cbw):13;h=s->h.set?len_px(s->h,0):w;*ow=w+HX(b);*oh=h+VX(b);return;}
    int ch=font_adv(f,'0',s->size)/64;if(ch<1)ch=s->size/2;
    if(b->ctrl==C_SELECT)w=text_w64(s,f,b->text,(int)strlen(b->text))/64+22;
    else if(b->ctrl==C_AREA){
        const char *c=b->e?attr(b->e,"cols"):0,*r=b->e?attr(b->e,"rows"):0;
        w=(c?katoi(c):24)*ch;h=(r?katoi(r):3)*line_px(s);
    } else {const char *sz=b->e?attr(b->e,"size"):0;w=(sz?katoi(sz):20)*ch+4;}
    w+=HX(b);h+=VX(b);
    if(s->w.set&&cbw>=0)w=bsize(b,s->w,cbw,HX(b));
    if(s->h.set&&!s->h.pct)h=bsize(b,s->h,0,VX(b));
    *ow=clamp_w(b,w,cbw);*oh=clamp_h(b,h,-1);
}

/* ================= intrinsic widths ================= */
static void intrinsic(Box *b);
typedef struct { int min,max,line; } Acc;
static void acc_break(Acc *a){if(a->line>a->max*64)a->max=(a->line+63)/64;a->line=0;}
static void acc_inline(Box *c,Acc *a){
    Style *s=c->s;
    if(c->kind==K_BR){acc_break(a);return;}
    if(c->kind==K_TEXT){
        int f=face_of(s),sp=font_adv(f,' ',s->size),word=0,nowrap=s->ws==WS_NOWRAP||s->ws==WS_PRE,pre=s->ws==WS_PRE||s->ws==WS_PREWRAP;
        const char *p=c->text;int wasws=0;
        while(*p){
            u32 cp=utf8_next(&p);
            if(cp=='\n'&&(pre||s->ws==WS_PRELINE)){acc_break(a);word=0;continue;}
            if(cp<128&&isws((int)cp)){
                if(pre)a->line+=cp=='\t'?sp*4:sp;else if(!wasws)a->line+=sp+s->word*64;
                wasws=1;
                if(nowrap)word+=sp;else word=0;
                continue;
            }
            wasws=0;
            int w=font_adv(f,cp,s->size)+s->letter*64;a->line+=w;
            word=is_cjk(cp)&&!nowrap?w:word+w;
            if((word+63)/64>a->min)a->min=(word+63)/64;
        }
        return;
    }
    if(c->kind==K_INLINE){
        int cbw=0;edges(c,cbw);
        a->line+=(c->ml+c->pl+s->bw[3])*64;
        for(Box *k=c->first;k;k=k->next)if(!k->isabs)acc_inline(k,a);
        a->line+=(c->mr+c->pr+s->bw[1])*64;return;
    }
    intrinsic(c);
    a->line+=c->imax*64;if(c->imin>a->min)a->min=c->imin;
}
static int table_intrinsic(Box *b,int *mn,int *mx);
static int grid_cols_fixed(Box *b,int *ncols);
static void intrinsic(Box *b){
    if(b->intr)return;
    b->intr=1;
    Style *s=b->s;edges(b,0);
    int mn=0,mx=0;
    int fixed=s->w.set&&!s->w.pct;
    if(b->kind==K_IMG||b->kind==K_CTRL){
        int w,h;ctrl_size(b,-1,&w,&h);if(fixed)w=bsize(b,s->w,0,HX(b));
        mn=mx=w;if(s->w.pct||s->maxw.pct)mn=0;
    } else {
        if(s->display==D_TABLE){table_intrinsic(b,&mn,&mx);}
        else if(s->display==D_FLEX||s->display==D_IFLEX){
            int col=s->fdir>=2,n=0,g=len_px(s->gap_col,0);
            for(Box *c=b->first;c;c=c->next){
                if(c->isabs)continue;intrinsic(c);n++;
                if(col){mn=imax_(mn,c->imin);mx=imax_(mx,c->imax);}else{mx+=c->imax;if(s->fwrap)mn=imax_(mn,c->imin);else mn+=c->imin;}
            }
            if(!col&&n>1){mx+=g*(n-1);if(!s->fwrap)mn+=g*(n-1);}
        } else if(s->display==D_GRID||s->display==D_IGRID){
            int nc=1,fx=grid_cols_fixed(b,&nc),cmin=0,cmax=0;
            for(Box *c=b->first;c;c=c->next)if(!c->isabs){intrinsic(c);cmin=imax_(cmin,c->imin);cmax=imax_(cmax,c->imax);}
            if(fx>0){mn=mx=fx;}else{mn=cmin*nc;mx=cmax*nc;}
            if(nc>1){int g=len_px(s->gap_col,0)*(nc-1);mn+=g;mx+=g;}
        } else {
            Acc a={0,0,0};int fsum=0;
            for(Box *c=b->first;c;c=c->next){
                if(c->isabs)continue;
                if(c->s->floating){intrinsic(c);fsum+=c->imax;mn=imax_(mn,c->imin);continue;}
                if(is_blocklevel(c)){acc_break(&a);intrinsic(c);mn=imax_(mn,c->imin);mx=imax_(mx,c->imax);}
                else acc_inline(c,&a);
            }
            a.line+=fsum*64;acc_break(&a);
            mn=imax_(mn,a.min);mx=imax_(mx,a.max);if(mx<mn)mx=mn;
        }
        mn+=HX(b);mx+=HX(b);
        if(fixed&&s->display!=D_CELL)mn=mx=bsize(b,s->w,0,HX(b));
        else if(fixed){int w=bsize(b,s->w,0,HX(b));mx=imax_(w,mn);mn=imax_(mn,w);}
    }
    if(s->maxw.set&&!s->maxw.pct){int m=bsize(b,s->maxw,0,HX(b));mx=imin_(mx,m);mn=imin_(mn,m);}
    if(s->minw.set&&!s->minw.pct){int m=bsize(b,s->minw,0,HX(b));mx=imax_(mx,m);mn=imax_(mn,m);}
    int mm=(s->m[1].pct?0:s->m[1].px)+(s->m[3].pct?0:s->m[3].px);
    b->imin=imax_(0,mn+mm);b->imax=imax_(0,mx+mm);
}
static int fit_width(Box *b,int avail){          /* shrink-to-fit border-box width */
    intrinsic(b);edges(b,avail);
    int mm=b->ml+b->mr,w=imin_(imax_(b->imin,avail),b->imax)-mm;
    return w<0?0:w;
}

/* ================= layout ================= */
static void layout(Box *b,int cbw,int cbh,int fw,int fh,Floats *fl,int ox,int oy);
static void shift_content(Box *b,int dx,int dy){
    for(Box *c=b->first;c;c=c->next){
        if(c->kind==K_INLINE){shift_content(c,dx,dy);continue;}
        if(c->kind!=K_TEXT&&c->kind!=K_BR&&!c->isabs){c->x+=dx;c->y+=dy;}
    }
    for(Frag *f=b->frags;f;f=f->next){f->x+=dx;f->y+=dy;f->base+=dy;}
}
static void relative_shift(Box *b,int cbw,int cbh){
    const Style *s=b->s;
    if(s->position==P_RELATIVE){
        if(s->inset[3].set)b->x+=len_px(s->inset[3],cbw);else if(s->inset[1].set)b->x-=len_px(s->inset[1],cbw);
        if(s->inset[0].set&&(!s->inset[0].pct||cbh>=0))b->y+=len_px(s->inset[0],cbh<0?0:cbh);else if(s->inset[2].set&&!s->inset[2].pct)b->y-=len_px(s->inset[2],0);
    }
    if(s->trx.set)b->x+=len_px(s->trx,b->w);
    if(s->try_.set)b->y+=len_px(s->try_,b->h);
}
static void queue_abs(Box *b){
    Box *cb=root;
    if(!b->isfix)for(Box *p=b->parent;p&&p!=root;p=p->parent)if(p->s->position!=P_STATIC){cb=p;break;}
    if(b->queued)return;
    b->queued=1;b->pnext=cb->pending;cb->pending=b;
}

/* ---- inline formatting ---- */
typedef struct Item { u8 type,brk; int w; Box *box; const char *s; int len; } Item;   /* w in 1/64 px */
enum { I_WORD,I_SPACE,I_NEWLINE,I_ATOM,I_OPEN,I_CLOSE,I_FLOAT,I_ABS };
typedef struct { Item *v; int n,cap; int last_space; } Items;
static void item(Items *it,int type,int brk,int w,Box *box,const char *s,int len){
    if(it->n>=it->cap){
        int nc=it->cap?it->cap*2:64;Item *v=w_alloc((u32)nc*sizeof *v);if(!v)return;
        memcpy(v,it->v,(u32)it->n*sizeof *v);it->v=v;it->cap=nc;
    }
    Item *i=&it->v[it->n++];i->type=(u8)type;i->brk=(u8)brk;i->w=w;i->box=box;i->s=s;i->len=len;
}
static void gather(Box *c,Items *it,int cbw){
    Style *s=c->s;
    if(c->isabs){item(it,I_ABS,0,0,c,0,0);return;}
    if(s->floating){item(it,I_FLOAT,1,0,c,0,0);return;}
    if(c->kind==K_BR){item(it,I_NEWLINE,1,0,c,0,0);it->last_space=1;return;}
    if(c->kind==K_INLINE){
        edges(c,cbw);
        item(it,I_OPEN,0,(c->ml+c->pl+s->bw[3])*64,c,0,0);
        for(Box *k=c->first;k;k=k->next){
            if(is_blocklevel(k)&&inflow(k)){item(it,I_NEWLINE,1,0,0,0,0);item(it,I_ATOM,1,0,k,0,0);item(it,I_NEWLINE,1,0,0,0,0);}
            else gather(k,it,cbw);
        }
        item(it,I_CLOSE,0,(c->mr+c->pr+s->bw[1])*64,c,0,0);return;
    }
    if(c->kind==K_TEXT){
        int f=face_of(s),pre=s->ws==WS_PRE||s->ws==WS_PREWRAP,nowrap=s->ws==WS_NOWRAP||s->ws==WS_PRE;
        const char *p=c->text;
        while(*p){
            const char *q=p;u32 cp=utf8_next(&q);
            if(cp=='\n'&&(pre||s->ws==WS_PRELINE)){item(it,I_NEWLINE,1,0,c,0,0);p=q;it->last_space=1;continue;}
            if(cp<128&&isws((int)cp)){
                if(pre){
                    int n=cp=='\t'?4:1;
                    item(it,I_SPACE,!nowrap,font_adv(f,' ',s->size)*n,c,"    ",n);p=q;
                } else {
                    while(*p&&isws(*p)&&!(*p=='\n'&&s->ws==WS_PRELINE))p++;
                    if(!it->last_space){item(it,I_SPACE,!nowrap,font_adv(f,' ',s->size)+s->word*64,c," ",1);it->last_space=1;}
                }
                continue;
            }
            const char *st=p;int w=0,brk=0;
            if(is_cjk(cp)){
                w=font_adv(f,cp,s->size)+s->letter*64;p=q;brk=!nowrap&&!no_start(cp);
                if(no_end(cp)&&*p){u32 c2=utf8_next(&q);if(c2>32){w+=font_adv(f,c2,s->size)+s->letter*64;p=q;}}
            } else {
                while(*p){
                    q=p;cp=utf8_next(&q);
                    if((cp<128&&isws((int)cp))||is_cjk(cp))break;
                    w+=font_adv(f,cp,s->size)+s->letter*64;p=q;
                    if(cp=='-'&&p-st>1&&!nowrap)break;
                }
                brk=it->n&&(it->v[it->n-1].type==I_SPACE||(it->v[it->n-1].type==I_WORD&&!nowrap));
                if(it->n&&it->v[it->n-1].type==I_SPACE)brk=it->v[it->n-1].brk;
            }
            item(it,I_WORD,brk,w,c,st,(int)(p-st));it->last_space=0;
        }
        return;
    }
    item(it,I_ATOM,!(s->ws==WS_NOWRAP),0,c,0,0);it->last_space=0;
}
static void frag(Box *b,int type,int x,int y,int w,int h,int base,Box *src,const char *s,int len,int face){
    Frag *f=w_alloc(sizeof *f);if(!f)return;
    f->type=(u8)type;f->x=x;f->y=y;f->w=w;f->h=h;f->base=base;f->box=src;f->s=s;f->len=len;f->st=src->s;f->link=src->link;f->face=face;
    if(b->ftail)b->ftail->next=f;else b->frags=f;b->ftail=f;
}
static void text_metrics(const Style *s,int face,int *asc,int *desc){
    int a,d;font_vmetrics(face,s->size,&a,&d);
    int lh=line_px(s),half=(lh-(a+d))/2;
    *asc=a+half;*desc=lh-(a+half);
}
static int baseline_of(const Box *b){          /* first/last text baseline inside a box, relative to its top */
    int last=-1;
    for(const Frag *f=b->frags;f;f=f->next)if(f->type==F_TEXT)last=f->base;
    for(const Box *c=b->first;c;c=c->next){
        if(c->isabs||c->kind==K_TEXT||c->kind==K_INLINE||c->kind==K_BR)continue;
        int v=baseline_of(c);if(v>=0&&c->y+v>last)last=c->y+v;
    }
    return last;
}
static void atom_layout(Box *a,int avail,int cbh){
    if(a->kind==K_IMG||a->kind==K_CTRL){
        edges(a,avail);ctrl_size(a,avail,&a->w,&a->h);
        a->baseline=a->kind==K_IMG?a->h+a->mb:a->ctrl==C_CHECK||a->ctrl==C_RADIO?a->h-1:a->ctrl==C_AREA?a->h:(a->h+a->s->size*3/4)/2;
        return;
    }
    edges(a,avail);
    int w=a->s->w.set?-1:fit_width(a,avail);
    layout(a,avail,cbh,w,-1,0,0,0);
    int bl=baseline_of(a);a->baseline=bl>=0&&!a->s->overflow_hidden?bl:a->h+a->mb;
}
static void layout_float(Box *c,Box *cont,int cx,int cw,int y,int cbh,Floats *fl,int ox,int oy);
/* cut the words in [i,k) so that they end in an ellipsis no wider than `avail` (1/64 px) */
static void ellipsize(Items *it,int i,int k,int avail){
    int used=0,last=-1;
    for(int q=i;q<k;q++){
        Item *m=&it->v[q];
        if(m->type!=I_WORD){used+=m->w;continue;}
        Style *s=m->box->s;int f=face_of(s),ew=font_adv(f,0x2026,s->size);
        if(used+m->w+ew<=avail){used+=m->w;last=q;continue;}
        const char *p=m->s,*e=p+m->len;int w=0;
        while(p<e){const char *n=p;u32 cp=utf8_next(&n);int a=font_adv(f,cp,s->size)+s->letter*64;if(used+w+a+ew>avail)break;w+=a;p=n;}
        last=q;m->len=(int)(p-m->s);m->w=w;
        break;
    }
    if(last<0)return;
    Item *m=&it->v[last];Style *s=m->box->s;
    char *t=w_alloc((u32)m->len+4);if(!t)return;
    memcpy(t,m->s,(u32)m->len);memcpy(t+m->len,"\xE2\x80\xA6",3);
    m->s=t;m->len+=3;m->w+=font_adv(face_of(s),0x2026,s->size);
    for(int q=last+1;q<k;q++){Item *r=&it->v[q];if(r->type==I_WORD||r->type==I_SPACE){r->w=0;r->len=0;}}
}
/* lays out the run [first,end) of inline-level children of `b`; returns the new y */
static int inline_run(Box *b,Box *first,Box *end,int cx,int cw,int y,int cbh,Floats *fl,int ox,int oy,int first_line){
    Items it={0,0,0,1};
    for(Box *c=first;c!=end;c=c->next)gather(c,&it,cw);
    if(!it.n)return y;
    Style *bs=b->s;
    int strut_face=face_of(bs),sa,sd;text_metrics(bs,strut_face,&sa,&sd);
    static Box *open_[32];int nopen=0;          /* inline ancestors currently open */
    Box **open=w_alloc(32*sizeof(Box*));if(!open)open=open_;
    int i=0,line=0;
    while(i<it.n){
        /* pick the items of one line */
        int left=ox+cx,right=ox+cx+cw;fl_edges(fl,oy+y,sa+sd,&left,&right);
        int lx=left-ox,avail=(right-left)*64;
        int indent=(first_line&&line==0)?len_px(bs->indent,cw)*64:0;
        int used=indent,j=i,brk_at=-1,brk_used=0,has=0;
        for(;j<it.n;j++){
            Item *m=&it.v[j];
            if(m->type==I_NEWLINE){j++;break;}
            if(m->type==I_FLOAT){
                if(!has){layout_float(m->box,b,cx,cw,y,cbh,fl,ox,oy);left=ox+cx;right=ox+cx+cw;fl_edges(fl,oy+y,sa+sd,&left,&right);lx=left-ox;avail=(right-left)*64;m->type=I_CLOSE;m->box=0;m->w=0;}
                continue;
            }
            if(m->type==I_ATOM){atom_layout(m->box,cw,cbh);m->w=(m->box->w+m->box->ml+m->box->mr)*64;}
            if(m->type==I_SPACE){
                if(!has&&!(m->box&&(m->box->s->ws==WS_PRE||m->box->s->ws==WS_PREWRAP)))continue;
                if(m->brk){brk_at=j;brk_used=used;}
                used+=m->w;continue;
            }
            if(m->brk&&has&&(m->type==I_WORD||m->type==I_ATOM)){brk_at=j;brk_used=used;}
            if((m->type==I_WORD||m->type==I_ATOM)&&used+m->w>avail+32){
                if(has&&brk_at>=0){j=brk_at;used=brk_used;break;}
                if(!has&&(right-left)<cw){break;}                       /* does not fit beside a float */
                if(m->type==I_WORD&&m->box->s->brk){          /* overflow-wrap: split the word */
                    Style *s=m->box->s;int f=face_of(s),w=0;const char *p=m->s,*e=m->s+m->len;
                    while(p<e){const char *q=p;u32 cp=utf8_next(&q);int a=font_adv(f,cp,s->size)+s->letter*64;if(used+w+a>avail&&(w||has))break;w+=a;p=q;}
                    if(p>m->s&&p<e){
                        int rest=m->w-w,rl=(int)(e-p);Box *bx=m->box;
                        item(&it,I_CLOSE,0,0,0,0,0);m=&it.v[j];
                        memmove(&it.v[j+2],&it.v[j+1],(u32)(it.n-j-2)*sizeof(Item));
                        it.v[j+1].type=I_WORD;it.v[j+1].brk=1;it.v[j+1].w=rest;it.v[j+1].box=bx;it.v[j+1].s=p;it.v[j+1].len=rl;
                        m->w=w;m->len=(int)(p-m->s);used+=w;has=1;j++;break;
                    }
                }
                if(has&&(m->brk||!m->box||(m->box->s->ws!=WS_NOWRAP&&m->box->s->ws!=WS_PRE)))break;
            }
            used+=m->w;
            if(m->type==I_WORD||m->type==I_ATOM)has=1;
        }
        if(j==i){y=imax_(y+1,fl_next_y(fl,oy+y)-oy);continue;}
        /* trailing spaces do not count */
        int k=j;while(k>i&&(it.v[k-1].type==I_SPACE||it.v[k-1].type==I_NEWLINE)){if(it.v[k-1].type==I_SPACE)used-=it.v[k-1].w;k--;}
        int newline=j>i&&it.v[j-1].type==I_NEWLINE;
        /* line height */
        int asc=sa,desc=sd,content=0,atom_h=0;
        for(int q=i;q<j;q++){
            Item *m=&it.v[q];
            if(m->type==I_WORD||(m->type==I_SPACE&&(m->box->s->ws==WS_PRE||m->box->s->ws==WS_PREWRAP))||(m->type==I_NEWLINE&&m->box)){
                Style *s=m->box->s;int a,d;text_metrics(s,face_of(s),&a,&d);
                if(s->valign==VA_SUPER)a+=s->size/3;else if(s->valign==VA_SUB)d+=s->size/4;
                asc=imax_(asc,a);desc=imax_(desc,d);content=1;
            } else if(m->type==I_ATOM){
                Box *a=m->box;int h=a->h+a->mt+a->mb,va=a->s->valign;content=1;
                if(va==VA_TOP||va==VA_BOTTOM)atom_h=imax_(atom_h,h);
                else if(va==VA_MIDDLE){int up=h/2+bs->size*3/10;asc=imax_(asc,up);desc=imax_(desc,h-up);}
                else {int up=a->mt+imin_(a->baseline,a->h+a->mb);asc=imax_(asc,up);desc=imax_(desc,h-up);}
            } else if(m->type==I_OPEN||m->type==I_CLOSE){if(m->w)content=1;}
        }
        if(atom_h>asc+desc)desc=atom_h-asc;
        if(!content&&!newline){for(int q=i;q<j;q++){Item *m=&it.v[q];if(m->type==I_OPEN&&nopen<32)open[nopen++]=m->box;else if(m->type==I_CLOSE&&m->box&&nopen)nopen--;else if(m->type==I_ABS){m->box->x=cx;m->box->y=y;queue_abs(m->box);}}i=j;continue;}
        int clamped=bs->clamp&&line+1>=bs->clamp&&j<it.n;
        if(clamped||(bs->ellip&&bs->overflow_hidden&&used>avail+32)){
            ellipsize(&it,i,k,clamped&&used+font_adv(strut_face,0x2026,bs->size)<=avail?used+font_adv(strut_face,0x2026,bs->size):avail);
            used=0;for(int q=i;q<k;q++)used+=it.v[q].w;
        }
        int lh=asc+desc,base=y+asc;
        int free_=avail-used,off=0,gaps=0,extra=0;
        if(bs->align==AL_CENTER&&free_>0)off=free_/2;else if(bs->align==AL_RIGHT&&free_>0)off=free_;
        else if(bs->align==AL_JUSTIFY&&j<it.n&&!newline&&free_>0){for(int q=i;q<k;q++)if(it.v[q].type==I_SPACE)gaps++;if(gaps)extra=free_/gaps;}
        /* backgrounds / borders of inline elements: find their extent on this line */
        {
            int x=lx*64+off+indent;
            int start[32];for(int q=0;q<nopen;q++)start[q]=x;
            Box **op=open;int n=nopen;
            for(int q=i;q<=k;q++){
                if(q==k){
                    for(int d=0;d<n;d++){Box *o=op[d];Style *s=o->s;if((s->bg>>24)||s->grad||s->bw[0]||s->bw[1]||s->bw[2]||s->bw[3]){int a,de;font_vmetrics(face_of(s),s->size,&a,&de);
                        frag(b,F_DECO,start[d]/64,base-a-o->pt-s->bw[0],(x-start[d]+63)/64,a+de+o->pt+o->pb+s->bw[0]+s->bw[2],base,o,0,0,0);}}
                    break;
                }
                Item *m=&it.v[q];
                if(m->type==I_OPEN){if(n<32){op[n]=m->box;start[n]=x+m->box->ml*64;n++;}x+=m->w;}
                else if(m->type==I_CLOSE){
                    x+=m->w;
                    if(m->box&&n){n--;Box *o=op[n];Style *s=o->s;if((s->bg>>24)||s->grad||s->bw[0]||s->bw[1]||s->bw[2]||s->bw[3]){int a,de;font_vmetrics(face_of(s),s->size,&a,&de);
                        frag(b,F_DECO,start[n]/64,base-a-o->pt-s->bw[0],(x-o->mr*64-start[n]+63)/64,a+de+o->pt+o->pb+s->bw[0]+s->bw[2],base,o,0,0,0);}}
                } else x+=m->w+(m->type==I_SPACE?extra:0);
            }
        }
        /* place */
        int x=lx*64+off+indent;Frag *prev=0;
        for(int q=i;q<j;q++){
            Item *m=&it.v[q];
            if(q>=k&&m->type!=I_OPEN&&m->type!=I_CLOSE&&m->type!=I_ABS)continue;
            if(m->type==I_WORD||m->type==I_SPACE){
                Style *s=m->box->s;
                if(m->type==I_SPACE&&q==i&&!(s->ws==WS_PRE||s->ws==WS_PREWRAP))continue;
                int f=face_of(s),a,d;font_vmetrics(f,s->size,&a,&d);
                int bl=base+(s->valign==VA_SUPER?-s->size/3:s->valign==VA_SUB?s->size/5:0);
                int ww=m->w+(m->type==I_SPACE?extra:0);
                if(m->type==I_WORD||s->deco||m->box->link){
                    int fx=x/64;
                    frag(b,F_TEXT,fx,bl-a,(x+ww+63)/64-fx,a+d,bl,m->box,m->type==I_WORD?m->s:" ",m->type==I_WORD?m->len:1,f);
                    prev=b->ftail;(void)prev;
                }
                x+=ww;
            } else if(m->type==I_ATOM){
                Box *a=m->box;int h=a->h+a->mt+a->mb,va=a->s->valign;
                a->x=x/64+a->ml;
                a->y=va==VA_TOP?y+a->mt:va==VA_BOTTOM?y+lh-h+a->mt:va==VA_MIDDLE?base-bs->size*3/10-h/2+a->mt:base-imin_(a->baseline,a->h+a->mb);
                frag(b,F_ATOM,a->x,a->y,a->w,a->h,base,a,0,0,0);
                x+=m->w;
            } else if(m->type==I_OPEN){if(nopen<32)open[nopen++]=m->box;x+=m->w;}
            else if(m->type==I_CLOSE){if(m->box&&nopen)nopen--;x+=m->w;}
            else if(m->type==I_ABS){m->box->x=x/64;m->box->y=y;queue_abs(m->box);}
        }
        y+=lh;i=j;line++;if(clamped)i=it.n;
        if(w_oom)break;
    }
    return y;
}

static void layout_float(Box *c,Box *cont,int cx,int cw,int y,int cbh,Floats *fl,int ox,int oy){
    (void)cont;
    edges(c,cw);
    int w=-1,h;
    if(c->kind==K_IMG||c->kind==K_CTRL){ctrl_size(c,cw,&c->w,&h);c->h=h;}
    else{if(!c->s->w.set)w=fit_width(c,cw);layout(c,cw,cbh,w,-1,0,0,0);}
    int ow=c->w+c->ml+c->mr,oh=c->h+c->mt+c->mb;
    int fy=oy+y;fy=fl_clear(fl,fy,c->s->clear);
    for(int tries=0;tries<64;tries++){
        int left=ox+cx,right=ox+cx+cw;fl_edges(fl,fy,oh,&left,&right);
        if(right-left>=ow||(left==ox+cx&&right==ox+cx+cw))  {
            int x=c->s->floating==1?left:right-ow;
            c->x=x-ox+c->ml;c->y=fy-oy+c->mt;
            if(fl&&fl->n<48){FRect *r=&fl->r[fl->n++];r->x0=x;r->x1=x+ow;r->y0=fy;r->y1=fy+oh;r->side=c->s->floating;}
            return;
        }
        int ny=fl_next_y(fl,fy);if(ny<=fy)break;fy=ny;
    }
    c->x=cx+c->ml;c->y=fy-oy+c->mt;
}

/* ---- block formatting ---- */
static int collapse2(int a,int b){
    if(a>=0&&b>=0)return imax_(a,b);if(a<0&&b<0)return imin_(a,b);return a+b;
}
/* top margin of a block including the margins that collapse through it from its first child */
static int eff_margin(Box *b,int cbw,int top){
    int m=len_px(b->s->m[top?0:2],cbw);
    if(b->kind!=K_BOX||is_bfc(b))return m;
    if(top?(b->s->bw[0]||len_px(b->s->p[0],cbw)):(b->s->bw[2]||len_px(b->s->p[2],cbw)||b->s->h.set))return m;
    Box *pick=0;
    for(Box *c=b->first;c;c=c->next){
        if(c->isabs||c->s->floating||(c->kind==K_TEXT&&all_space(c->text)))continue;
        if(!is_blocklevel(c)){if(top)return m;pick=0;continue;}
        pick=c;if(top)break;
    }
    return pick?collapse2(m,eff_margin(pick,cbw,top)):m;
}
static void block_children(Box *b,int cw,int cbh,Floats *fl,int ox,int oy,int *out_y){
    int cx=b->pl+b->s->bw[3],top=b->pt+b->s->bw[0],y=top;
    int bfc=is_bfc(b);
    int join_top=!bfc&&!b->s->bw[0]&&!b->pt,join_bot=!bfc&&!b->s->bw[2]&&!b->pb&&!b->s->h.set;
    int pend=0,have=0,first=1;          /* pending bottom margin */
    Box *c=b->first;
    while(c){
        if(!is_blocklevel(c)||c->s->floating&&!c->isabs){
            /* a run of inline content (floats included) */
            Box *e=c;int real=0;
            while(e&&(!is_blocklevel(e)||(e->s->floating&&!e->isabs))){if(!(e->kind==K_TEXT&&all_space(e->text)&&e->s->ws!=WS_PRE&&e->s->ws!=WS_PREWRAP))real=1;e=e->next;}
            if(real){
                int ny=inline_run(b,c,e,cx,cw,y+pend,cbh,fl,ox,oy,first);
                if(ny>y+pend){y=ny;pend=0;have=0;first=0;}
            }
            c=e;continue;
        }
        if(c->isabs){c->x=cx;c->y=y+pend;queue_abs(c);c=c->next;continue;}
        edges(c,cw);
        int mt=eff_margin(c,cw,1),mb=eff_margin(c,cw,0);
        int gap=have?collapse2(pend,mt):(first&&join_top)?0:mt;
        int cy=y+gap;
        if(c->s->clear)cy=imax_(cy,fl_clear(fl,oy+y,c->s->clear)-oy);
        if(c->kind==K_IMG||c->kind==K_CTRL){
            ctrl_size(c,cw,&c->w,&c->h);
            int ml=c->ml,mr=c->mr;
            if(!c->s->m[3].set&&!c->s->m[1].set)ml=(cw-c->w)/2;else if(!c->s->m[3].set)ml=cw-c->w-mr;
            c->x=cx+imax_(0,ml);c->y=cy;
        } else {
            int w=-1;
            int shrink=c->s->display==D_TABLE&&!c->s->w.set;
            /* a box that starts its own formatting context sits beside floats */
            int lx=0,aw=cw;
            if(is_bfc(c)&&fl&&fl->n){int l=ox+cx,r=ox+cx+cw;fl_edges(fl,oy+cy,8,&l,&r);lx=l-(ox+cx);aw=r-l;}
            if(shrink)w=fit_width(c,aw),edges(c,cw);
            else if(!c->s->w.set&&aw!=cw)w=imax_(0,aw-c->ml-c->mr),w=clamp_w(c,w,cw);
            /* x first: floats inside need the position */
            int pw=w>=0?w:c->s->w.set?clamp_w(c,bsize(c,c->s->w,cw,HX(c)),cw):clamp_w(c,cw-c->ml-c->mr,cw);
            int ml=c->ml;
            if(c->s->w.set||c->s->maxw.set||shrink){
                int al=!c->s->m[3].set,ar=!c->s->m[1].set;
                if(al&&ar)ml=imax_(0,(aw-pw)/2);else if(al)ml=aw-pw-c->mr;
            }
            if(b->s->align==AL_CENTER&&b->e&&!strcmp(b->e->tag,"center"))ml=imax_(0,(aw-pw)/2);
            c->x=cx+lx+ml;c->y=cy;
            layout(c,cw,cbh,w,-1,fl,ox+c->x,oy+c->y);
        }
        y=cy+c->h;pend=mb;have=1;first=0;
        relative_shift(c,cw,cbh);
        c=c->next;
        if(w_oom)break;
    }
    if(have&&!join_bot)y+=pend;
    *out_y=y;
}

/* ---- flex ---- */
typedef struct { Box *b; int basis,size,min,max,outer,grow,shrink,frozen; } FItem;
static void justify_(int just,int free_,int n,int *start,int *between){
    *start=0;*between=0;
    if(free_<=0){if(just==J_CENTER)*start=free_/2;else if(just==J_END)*start=free_;return;}
    if(just==J_END)*start=free_;else if(just==J_CENTER)*start=free_/2;
    else if(just==J_BETWEEN){if(n>1)*between=free_/(n-1);}
    else if(just==J_AROUND){*between=free_/n;*start=*between/2;}
    else if(just==J_EVENLY){*between=free_/(n+1);*start=*between;}
}
static void flex_resolve(FItem *f,int n,int space){
    int used=0;for(int i=0;i<n;i++){used+=f[i].basis+f[i].outer;f[i].size=f[i].basis;f[i].frozen=0;}
    int growing=space>used;
    for(int it=0;it<6;it++){
        int total=0,rem=space,wsum=0;
        for(int i=0;i<n;i++){
            rem-=f[i].outer+(f[i].frozen?f[i].size:f[i].basis);
            if(!f[i].frozen){total+=growing?f[i].grow:f[i].shrink;wsum+=(f[i].shrink*f[i].basis)/100;}
        }
        int any=0;
        for(int i=0;i<n;i++){
            if(f[i].frozen)continue;
            int v=f[i].basis;
            if(growing){if(total&&rem>0)v+=muldiv(rem,f[i].grow,imax_(total,100));}
            else if(wsum&&rem<0){int w=(f[i].shrink*f[i].basis)/100;v+=muldiv(rem,w/4+1,wsum/4+1);}
            int c=v;if(c<f[i].min)c=f[i].min;if(c>f[i].max)c=f[i].max;
            f[i].size=c;if(c!=v){f[i].frozen=1;any=1;}
        }
        if(!any)break;
    }
}
static int flex_align(const Box *c,const Box *b){return c->s->aself==J_AUTO?b->s->aitems:c->s->aself;}
/* would giving this box a definite height move anything inside it? */
static int height_matters(const Box *c){
    const Style *s=c->s;
    if(c->kind!=K_BOX||s->display!=D_BLOCK||s->position!=P_STATIC)return 1;
    if(c->e&&c->e->tag&&!strcmp(c->e->tag,"button"))return 1;
    for(const Box *k=c->first;k;k=k->next)if(k->isabs||(k->s->h.set&&k->s->h.pct))return 1;
    return 0;
}
static void flex_layout(Box *b,int cw,int ch,int *out_y){          /* ch: definite content height or -1 */
    Style *s=b->s;int col=s->fdir>=2,rev=s->fdir&1;
    int cx=b->pl+s->bw[3],top=b->pt+s->bw[0];
    int n=0;for(Box *c=b->first;c;c=c->next)if(!c->isabs)n++;else{c->x=cx;c->y=top;queue_abs(c);}
    *out_y=top;if(!n)return;
    FItem *f=w_alloc((u32)n*sizeof *f);if(!f)return;
    int k=0;
    for(Box *c=b->first;c;c=c->next)if(!c->isabs){
        /* stable insertion by `order` */
        int j=k;while(j>0&&f[j-1].b->s->order>c->s->order){f[j]=f[j-1];j--;}
        f[j].b=c;k++;
    }
    int gcol=len_px(s->gap_col,cw),grow_gap=len_px(s->gap_row,ch<0?0:ch);
    for(int i=0;i<n;i++){
        Box *c=f[i].b;Style *cs=c->s;edges(c,cw);f[i].grow=cs->grow;f[i].shrink=cs->shrink;f[i].max=0x7FFFFF;f[i].min=0;
        if(!col){
            intrinsic(c);edges(c,cw);f[i].outer=c->ml+c->mr;
            int basis=-1;
            if(cs->basis.set)basis=bsize(c,cs->basis,cw,HX(c));else if(cs->w.set)basis=bsize(c,cs->w,cw,HX(c));
            if(basis<0)basis=imax_(0,c->imax-f[i].outer);
            f[i].basis=basis;
            if(cs->minw.set)f[i].min=bsize(c,cs->minw,cw,HX(c));
            else if(!cs->overflow_hidden){f[i].min=imax_(0,c->imin-f[i].outer);if(cs->w.set)f[i].min=imin_(f[i].min,bsize(c,cs->w,cw,HX(c)));}
            if(cs->maxw.set)f[i].max=bsize(c,cs->maxw,cw,HX(c));
            if(f[i].basis<f[i].min&&!cs->basis.set)f[i].basis=f[i].min;
        }
    }
    if(!col){
        int i=0,y=top,lines=0;
        int cross_total=0;(void)cross_total;
        while(i<n){
            int j=i,used=0;
            while(j<n){
                int w=imax_(f[j].min,imin_(f[j].max,f[j].basis))+f[j].outer;
                if(s->fwrap&&j>i&&used+gcol+w>cw)break;
                used+=(j>i?gcol:0)+w;j++;
            }
            int cnt=j-i;
            flex_resolve(f+i,cnt,cw-gcol*(cnt-1));
            int lh=0;
            for(int q=i;q<j;q++){
                Box *c=f[q].b;
                if(c->kind==K_IMG||c->kind==K_CTRL){ctrl_size(c,cw,&c->w,&c->h);c->w=f[q].size;}
                else layout(c,cw,ch,f[q].size,-1,0,0,0);
                lh=imax_(lh,c->h+c->mt+c->mb);
            }
            if(!s->fwrap&&ch>=0)lh=ch;
            int total=0,autos=0;
            for(int q=i;q<j;q++){total+=f[q].b->w+f[q].outer;autos+=!f[q].b->s->m[1].set+!f[q].b->s->m[3].set;}
            total+=gcol*(cnt-1);
            int free_=cw-total,start,between,per=0;
            if(autos&&free_>0){per=free_/autos;start=0;between=0;}else justify_(s->justify,free_,cnt,&start,&between);
            int x=start;
            if(lines)y+=grow_gap;
            for(int q=i;q<j;q++){
                Box *c=f[q].b;int al=flex_align(c,b);
                if(!c->s->m[3].set)x+=per;
                c->x=cx+x+c->ml;
                if(rev)c->x=cx+cw-x-c->w-c->mr;
                x+=c->ml+c->w+c->mr+gcol+between;if(!c->s->m[1].set)x+=per;
                int oh=c->h+c->mt+c->mb;
                if(!c->s->m[0].set&&!c->s->m[2].set)c->y=y+(lh-c->h)/2;
                else if(al==J_CENTER)c->y=y+(lh-oh)/2+c->mt;
                else if(al==J_END)c->y=y+lh-oh+c->mt;
                else{
                    c->y=y+c->mt;
                    if(al==J_STRETCH&&!c->s->h.set&&lh-c->mt-c->mb>c->h){
                        int h=clamp_h(c,lh-c->mt-c->mb,ch);
                        if(c->kind==K_BOX&&height_matters(c))layout(c,cw,ch,f[q].size,h,0,0,0);else c->h=h;
                    }
                }
                relative_shift(c,cw,ch);
            }
            y+=lh;i=j;lines++;
        }
        *out_y=y;
    } else {
        int total=0;
        for(int i=0;i<n;i++){
            Box *c=f[i].b;Style *cs=c->s;int al=flex_align(c,b);
            int w=-1;
            if(!cs->w.set){w=(al==J_STRETCH&&cs->m[1].set&&cs->m[3].set)?clamp_w(c,cw-c->ml-c->mr,cw):fit_width(c,cw);edges(c,cw);}
            if(c->kind==K_IMG||c->kind==K_CTRL){ctrl_size(c,cw,&c->w,&c->h);if(w>=0&&al==J_STRETCH&&c->kind==K_CTRL)c->w=w;}
            else layout(c,cw,ch,w,-1,0,0,0);
            f[i].outer=c->mt+c->mb;
            f[i].basis=cs->basis.set&&(!cs->basis.pct||ch>=0)&&(cs->basis.px||cs->basis.pct)?bsize(c,cs->basis,ch<0?0:ch,VX(c)):c->h;
            f[i].min=cs->minh.set&&(!cs->minh.pct||ch>=0)?bsize(c,cs->minh,ch<0?0:ch,VX(c)):(cs->overflow_hidden?0:imin_(c->h,f[i].basis));
            if(cs->maxh.set&&(!cs->maxh.pct||ch>=0))f[i].max=bsize(c,cs->maxh,ch<0?0:ch,VX(c));
            total+=f[i].basis+f[i].outer;
        }
        total+=grow_gap*(n-1);
        int space=ch;
        if(space<0){space=total;if(s->minh.set&&!s->minh.pct)space=imax_(space,bsize(b,s->minh,0,VX(b))-VX(b));}
        flex_resolve(f,n,space-grow_gap*(n-1));
        int used=grow_gap*(n-1),autos=0;
        for(int i=0;i<n;i++){used+=f[i].size+f[i].outer;autos+=!f[i].b->s->m[0].set+!f[i].b->s->m[2].set;}
        int free_=space-used,start,between,per=0;
        if(autos&&free_>0){per=free_/autos;start=0;between=0;}else justify_(s->justify,free_,n,&start,&between);
        int y=start;
        for(int i=0;i<n;i++){
            Box *c=f[rev?n-1-i:i].b;FItem *fi=&f[rev?n-1-i:i];int al=flex_align(c,b);
            if(fi->size!=c->h){
                if(c->kind==K_BOX&&height_matters(c))layout(c,cw,ch,c->w,fi->size,0,0,0);else c->h=fi->size;
            }
            if(!c->s->m[0].set)y+=per;
            c->y=top+y+c->mt;
            int ow=c->w+c->ml+c->mr;
            if(!c->s->m[3].set&&!c->s->m[1].set)c->x=cx+(cw-c->w)/2;
            else c->x=cx+(al==J_CENTER?(cw-ow)/2:al==J_END?cw-ow:0)+c->ml;
            y+=c->mt+c->h+c->mb+grow_gap+between;if(!c->s->m[2].set)y+=per;
            relative_shift(c,cw,ch);
        }
        *out_y=top+imax_(space,y-grow_gap-between);
    }
}

/* ---- grid ---- */
#define GCOLS 24
typedef struct { u8 kind; int v,min; } Track;          /* kind 0 fixed (px/%), 1 fr (v*100), 2 auto */
static const char *tok_end(const char *p){
    int d=0;for(;*p;p++){if(*p=='(')d++;else if(*p==')'){if(d)d--;else break;}else if(!d&&(isws(*p)||*p==','))break;}return p;
}
static int px_of(const char *p,int base,int *ok){
    int neg=0,v=0,fr=0,div=1;*ok=0;
    if(*p=='-'){neg=1;p++;}
    while(*p>='0'&&*p<='9'){v=v*10+*p-'0';p++;*ok=1;}
    if(*p=='.'){p++;while(*p>='0'&&*p<='9'){if(div<100){fr=fr*10+*p-'0';div*=10;}p++;*ok=1;}}
    int c=v*100+fr*100/div;if(neg)c=-c;
    if(*p=='%')return (base/100)*c/100+(base%100)*c/10000;
    if(*p=='e'||*p=='r')return c*16/100;
    if(*p=='v'&&p[1]=='w')return c*vw_/10000;
    return c/100;
}
static void one_track(const char *p,const char *e,Track *t,int base){
    t->kind=2;t->v=0;t->min=0;int ok;
    if(!strnicmp(p,"minmax(",7)){
        const char *a=p+7,*ae=tok_end(a),*c=ae;while(*c==','||isws(*c))c++;
        Track hi;one_track(c,tok_end(c),&hi,base);
        int mn=px_of(a,base,&ok);*t=hi;t->min=ok?mn:0;return;
    }
    if(!strnicmp(p,"fit-content(",12)){return;}
    int v=px_of(p,base,&ok);if(!ok)return;
    const char *q=p;while(q<e&&((*q>='0'&&*q<='9')||*q=='.'))q++;
    if(q[0]=='f'&&q[1]=='r'){
        int f=0,div=1,dot=0;for(const char *r=p;r<q;r++){if(*r=='.'){dot=1;continue;}if(div<100){f=f*10+*r-'0';if(dot)div*=10;}}
        t->kind=1;t->v=f*100/div;return;
    }
    t->kind=0;t->v=v;
}
static int parse_tracks(const char *s,Track *t,int max,int base,int gap,int nitems){
    int n=0;const char *p=s;
    while(p&&*p&&n<max){
        while(isws(*p))p++;if(!*p)break;
        if(*p=='['){while(*p&&*p!=']')p++;if(*p)p++;continue;}
        if(*p=='"'||*p=='\''||*p=='/')break;
        if(!strnicmp(p,"repeat(",7)){
            const char *a=p+7;while(isws(*a))a++;
            const char *ae=tok_end(a),*list=ae;while(*list==','||isws(*list))list++;
            int depth=0;const char *end=list;for(;*end;end++){if(*end=='(')depth++;else if(*end==')'){if(!depth)break;depth--;}}
            Track sub[8];int ns=0;const char *q=list;
            while(q<end&&ns<8){while(q<end&&isws(*q))q++;if(q>=end)break;const char *qe=tok_end(q);if(*qe=='('){int d=0;while(*qe){if(*qe=='(')d++;else if(*qe==')'){if(--d==0){qe++;break;}}qe++;}}
                if(*q!='[')one_track(q,qe,&sub[ns++],base);q=qe>q?qe:q+1;}
            int cnt;
            if(!strnicmp(a,"auto-fill",9)||!strnicmp(a,"auto-fit",8)){
                int each=0;for(int i=0;i<ns;i++)each+=(sub[i].kind==0?sub[i].v:imax_(sub[i].min,50))+gap;
                cnt=each>0?(base+gap)/each:1;if(cnt<1)cnt=1;
                if(!strnicmp(a,"auto-fit",8)&&nitems>0&&cnt*ns>nitems)cnt=imax_(1,(nitems+ns-1)/imax_(ns,1));
            } else cnt=katoi(a);
            for(int r=0;r<cnt&&n<max;r++)for(int i=0;i<ns&&n<max;i++)t[n++]=sub[i];
            p=*end?end+1:end;continue;
        }
        const char *e=tok_end(p);
        if(*e=='('){int d=0;while(*e){if(*e=='(')d++;else if(*e==')'){if(--d==0){e++;break;}}e++;}}
        if(e==p)e=p+1;
        one_track(p,e,&t[n++],base);p=e;
    }
    return n;
}
#define GR 40
#define GC 12
typedef struct { char name[GR][GC][16]; int rows,cols; } Areas;
static Areas *parse_areas(const char *s){
    Areas *a=w_alloc(sizeof *a);if(!a)return 0;
    while(*s&&a->rows<GR){
        if(*s!='"'&&*s!='\''){s++;continue;}
        char q=*s++;int c=0;
        while(*s&&*s!=q&&c<GC){
            while(isws(*s))s++;if(*s==q||!*s)break;
            int k=0;while(*s&&*s!=q&&!isws(*s)){if(k<15)a->name[a->rows][c][k++]=*s;s++;}
            c++;
        }
        while(*s&&*s!=q)s++;if(*s)s++;
        if(c>a->cols)a->cols=c;a->rows++;
    }
    return a->rows?a:0;
}
static int grid_cols_fixed(Box *b,int *ncols){
    Track t[GCOLS];int n=b->s->gcols?parse_tracks(b->s->gcols,t,GCOLS,0,0,0):0,sum=0,fixed=1;
    if(!n){Areas *a=b->s->gareas?parse_areas(b->s->gareas):0;*ncols=a?a->cols:1;return 0;}
    for(int i=0;i<n;i++){if(t[i].kind||t[i].v<=0)fixed=0;else sum+=t[i].v;}
    *ncols=n;return fixed?sum:0;
}
typedef struct { Box *b; int col,row,cs,rs; } GItem;
static void grid_layout(Box *b,int cw,int ch,int *out_y){
    Style *s=b->s;int cx=b->pl+s->bw[3],top=b->pt+s->bw[0];
    int gc=len_px(s->gap_col,cw),gr=len_px(s->gap_row,ch<0?0:ch);
    int n=0;for(Box *c=b->first;c;c=c->next)if(!c->isabs)n++;else{c->x=cx;c->y=top;queue_abs(c);}
    *out_y=top;if(!n)return;
    Track t[GCOLS];
    Areas *ar=s->gareas?parse_areas(s->gareas):0;
    int nc=s->gcols?parse_tracks(s->gcols,t,GCOLS,cw,gc,n):0;
    if(ar)while(nc<ar->cols&&nc<GCOLS){t[nc].kind=1;t[nc].v=100;t[nc].min=0;nc++;}
    if(!nc){t[0].kind=2;t[0].v=0;t[0].min=0;nc=1;}
    GItem *g=w_alloc((u32)n*sizeof *g);int maxr=n+GR+4;u32 *occ=w_alloc((u32)maxr*4);if(!g||!occ)return;
    int k=0,nr=ar?ar->rows:0,cur_r=0,cur_c=0;
    for(Box *c=b->first;c;c=c->next){
        if(c->isabs)continue;
        Style *cs=c->s;GItem *it=&g[k++];it->b=c;it->cs=1;it->rs=1;it->col=-1;it->row=-1;
        if(cs->garea&&ar){
            for(int r=0;r<ar->rows;r++)for(int q=0;q<ar->cols;q++)if(!strcmp(ar->name[r][q],cs->garea)){
                if(it->col<0){it->col=q;it->row=r;}else{if(q-it->col+1>it->cs)it->cs=q-it->col+1;if(r-it->row+1>it->rs)it->rs=r-it->row+1;}
            }
        }
        if(it->col<0){
            int st=cs->gcol_start,sp=cs->gcol_span,en=cs->gcol_end;
            if(st<0)st=nc+2+st;if(en<0)en=nc+2+en;
            if(st>0&&en>st)sp=en-st;
            it->cs=sp>0?imin_(sp,nc):1;
            if(st>0)it->col=imin_(st-1,nc-1);
            st=cs->grow_start;sp=cs->grow_span;en=cs->grow_end;
            if(st>0&&en>st)sp=en-st;
            it->rs=sp>0?imin_(sp,8):1;
            if(st>0)it->row=imin_(st-1,maxr-9);
        }
        if(it->col>=0&&it->col+it->cs>nc)it->cs=nc-it->col;
    }
    /* placement: fully placed items first, then auto flow */
    for(int pass=0;pass<2;pass++)for(int i=0;i<n;i++){
        GItem *it=&g[i];int placed=it->col>=0&&it->row>=0;
        if(pass==0?!placed:placed)continue;
        if(!pass){}
        else if(it->row>=0){int q=0;for(;q+it->cs<=nc;q++)if(!(occ[it->row]&(((1u<<it->cs)-1)<<q)))break;it->col=q+it->cs<=nc?q:0;}
        else{
            int r=cur_r,q=it->col>=0?it->col:cur_c;
            if(it->col>=0&&q<cur_c)r++;
            for(;r<maxr-8;r++,q=it->col>=0?it->col:0){
                int found=0;
                for(;q+it->cs<=nc;q++){u32 m=((1u<<it->cs)-1)<<q;int ok=1;for(int y=0;y<it->rs;y++)if(occ[r+y]&m)ok=0;if(ok){found=1;break;}if(it->col>=0)break;}
                if(found)break;
            }
            it->row=r;it->col=q;cur_r=r;cur_c=q+it->cs;
        }
        for(int y=0;y<it->rs&&it->row+y<maxr;y++)occ[it->row+y]|=((1u<<it->cs)-1)<<it->col;
        if(it->row+it->rs>nr)nr=it->row+it->rs;
    }
    /* column widths */
    int wid[GCOLS],avail=cw-gc*(nc-1),used=0,frs=0,autos=0;
    for(int i=0;i<nc;i++){
        wid[i]=0;
        if(t[i].kind==0)wid[i]=t[i].v;
        else if(t[i].kind==2){
            int mx=0;for(int q=0;q<n;q++)if(g[q].col==i&&g[q].cs==1){intrinsic(g[q].b);mx=imax_(mx,g[q].b->imax);}
            wid[i]=imax_(mx,t[i].min);autos++;
        }
        if(t[i].kind==1)frs+=t[i].v;else used+=wid[i];
    }
    if(used>avail&&autos){        /* shrink auto columns proportionally */
        int fixed=0,au=0;for(int i=0;i<nc;i++)if(t[i].kind==2)au+=wid[i];else if(t[i].kind==0)fixed+=wid[i];
        int room_=imax_(0,avail-fixed);for(int i=0;i<nc;i++)if(t[i].kind==2&&au)wid[i]=muldiv(wid[i],room_,au);
        used=fixed+imin_(au,room_);
    }
    if(frs){
        int rest=imax_(0,avail-used);
        u32 done=0;
        for(int it=0;it<4;it++){
            int changed=0;
            for(int i=0;i<nc;i++)if(t[i].kind==1&&!(done>>i&1)){
                int v=muldiv(rest,t[i].v,imax_(frs,100));
                if(v<t[i].min){wid[i]=t[i].min;rest=imax_(0,rest-t[i].min);frs-=t[i].v;done|=1u<<i;changed=1;}
                else wid[i]=v;
            }
            if(!changed)break;
        }
    } else if(autos&&used<avail&&(s->justify==J_START||s->justify==J_STRETCH)){
        int ex=(avail-used)/autos;for(int i=0;i<nc;i++)if(t[i].kind==2)wid[i]+=ex;
    }
    int xs[GCOLS+1],start=0,between=0,sum=0;
    for(int i=0;i<nc;i++)sum+=wid[i];
    justify_(s->justify,avail-sum,nc,&start,&between);
    xs[0]=start;for(int i=0;i<nc;i++)xs[i+1]=xs[i]+wid[i]+gc+between;
    /* row heights */
    int *rh=w_alloc((u32)(nr+1)*4),*ys=w_alloc((u32)(nr+2)*4);if(!rh||!ys)return;
    for(int i=0;i<n;i++){
        Box *c=g[i].b;edges(c,cw);
        int aw=xs[g[i].col+g[i].cs]-xs[g[i].col]-gc-between;
        int just=c->s->jself==J_AUTO?s->jitems:c->s->jself;
        int w=-1;
        if(!c->s->w.set){w=(just==J_STRETCH&&c->s->m[1].set&&c->s->m[3].set)?clamp_w(c,aw-c->ml-c->mr,aw):fit_width(c,aw);edges(c,cw);}
        if(c->kind==K_IMG||c->kind==K_CTRL)ctrl_size(c,aw,&c->w,&c->h);else layout(c,aw,-1,w,-1,0,0,0);
        if(g[i].rs==1)rh[g[i].row]=imax_(rh[g[i].row],c->h+c->mt+c->mb);
    }
    if(s->grows){Track rt[16];int m=parse_tracks(s->grows,rt,16,ch<0?0:ch,gr,n);for(int r=0;r<m&&r<nr;r++)if(rt[r].kind==0&&rt[r].v>0)rh[r]=rt[r].v;}
    for(int i=0;i<n;i++)if(g[i].rs>1){
        int have=gr*(g[i].rs-1);for(int r=0;r<g[i].rs;r++)have+=rh[g[i].row+r];
        int need=g[i].b->h+g[i].b->mt+g[i].b->mb;if(need>have)rh[g[i].row+g[i].rs-1]+=need-have;
    }
    if(ch>=0&&nr){int tot=gr*(nr-1),empty=0;for(int r=0;r<nr;r++)tot+=rh[r];(void)empty;if(tot<ch&&(s->acontent==J_STRETCH)){int ex=(ch-tot)/nr;for(int r=0;r<nr;r++)rh[r]+=ex;}}
    ys[0]=top;for(int r=0;r<nr;r++)ys[r+1]=ys[r]+rh[r]+gr;
    for(int i=0;i<n;i++){
        Box *c=g[i].b;int aw=xs[g[i].col+g[i].cs]-xs[g[i].col]-gc-between,ah=ys[g[i].row+g[i].rs]-ys[g[i].row]-gr;
        int just=c->s->jself==J_AUTO?s->jitems:c->s->jself,al=c->s->aself==J_AUTO?s->aitems:c->s->aself;
        int ow=c->w+c->ml+c->mr,oh=c->h+c->mt+c->mb;
        c->x=cx+xs[g[i].col]+c->ml+(just==J_CENTER?(aw-ow)/2:just==J_END?aw-ow:0);
        if(!c->s->m[1].set&&!c->s->m[3].set)c->x=cx+xs[g[i].col]+(aw-c->w)/2;
        c->y=ys[g[i].row]+c->mt+(al==J_CENTER?(ah-oh)/2:al==J_END?ah-oh:0);
        if(al==J_STRETCH&&!c->s->h.set&&ah-c->mt-c->mb>c->h&&c->kind==K_BOX){int gh=clamp_h(c,ah-c->mt-c->mb,-1);if(height_matters(c))layout(c,aw,-1,c->w,gh,0,0,0);else c->h=gh;}
        relative_shift(c,aw,ah);
    }
    *out_y=nr?ys[nr]-gr:top;
}

/* ---- tables ---- */
#define TCOLS 32
typedef struct { Box *b; int col,row,cs,rs; } Cell;
typedef struct { Cell *c; int n,cap; Box **rows; int nr,maxr,nc; Box *caption; } Table;
static void add_row(Table *t,Box *r){
    if(t->nr>=t->maxr)return;
    int row=t->nr++;t->rows[row]=r;
    for(Box *c=r->first;c;c=c->next){
        if(c->kind==K_TEXT||c->isabs||t->n>=t->cap)continue;
        int col=0;
        for(;;){int hit=0;for(int i=0;i<t->n;i++){Cell *o=&t->c[i];if(o->row<=row&&row<o->row+o->rs&&col>=o->col&&col<o->col+o->cs){col=o->col+o->cs;hit=1;break;}}if(!hit)break;}
        const char *cs=c->e?attr(c->e,"colspan"):0,*rs=c->e?attr(c->e,"rowspan"):0;
        Cell *x=&t->c[t->n++];x->b=c;x->col=imin_(col,TCOLS-1);x->row=row;x->cs=cs?katoi(cs):1;x->rs=rs?katoi(rs):1;
        if(x->cs<1)x->cs=1;if(x->col+x->cs>TCOLS)x->cs=TCOLS-x->col;if(x->rs<1)x->rs=1;
        if(x->col+x->cs>t->nc)t->nc=x->col+x->cs;
    }
}
static void collect_rows(Table *t,Box *b,int depth){
    for(Box *c=b->first;c;c=c->next){
        if(c->kind==K_TEXT||c->isabs)continue;
        int d=c->s->display;
        if(d==D_ROW)add_row(t,c);
        else if(d==D_GROUP&&depth<2)collect_rows(t,c,depth+1);
        else if(d==D_CAPTION)t->caption=c;
        else if(d==D_CELL&&c->s)add_row(t,b),c=b->last;
    }
}
static int table_get(Box *b,Table *t){
    memset(t,0,sizeof *t);
    int cells=0,rows=1;
    for(Box *c=b->first;c;c=c->next){rows++;for(Box *d=c->first;d;d=d->next){rows++;cells++;for(Box *e=d->first;e;e=e->next)cells++;}}
    t->cap=cells+16;t->maxr=rows;t->c=w_alloc((u32)t->cap*sizeof(Cell));t->rows=w_alloc((u32)rows*sizeof(Box*));
    if(!t->c||!t->rows)return 0;
    collect_rows(t,b,0);return 1;
}
static void col_widths(Table *t,int *mn,int *mx,int *pct,int sp){
    for(int i=0;i<t->nc;i++)mn[i]=mx[i]=pct[i]=0;
    for(int pass=0;pass<2;pass++)for(int i=0;i<t->n;i++){
        Cell *c=&t->c[i];if((c->cs>1)!=pass)continue;
        intrinsic(c->b);
        if(!pass){mn[c->col]=imax_(mn[c->col],c->b->imin);mx[c->col]=imax_(mx[c->col],c->b->imax);if(c->b->s->w.pct)pct[c->col]=imax_(pct[c->col],c->b->s->w.pct);}
        else{
            int a=sp*(c->cs-1),b_=sp*(c->cs-1);for(int k=0;k<c->cs;k++){a+=mn[c->col+k];b_+=mx[c->col+k];}
            if(c->b->imin>a)for(int k=0;k<c->cs;k++)mn[c->col+k]+=(c->b->imin-a+c->cs-1)/c->cs;
            if(c->b->imax>b_)for(int k=0;k<c->cs;k++)mx[c->col+k]+=(c->b->imax-b_+c->cs-1)/c->cs;
        }
    }
    for(int i=0;i<t->nc;i++)if(mx[i]<mn[i])mx[i]=mn[i];
}
static int table_intrinsic(Box *b,int *omn,int *omx){
    Table t;*omn=*omx=0;if(!table_get(b,&t))return 0;
    int mn[TCOLS],mx[TCOLS],pc[TCOLS],sp=b->s->collapse?0:b->s->spacing;
    col_widths(&t,mn,mx,pc,sp);
    for(int i=0;i<t.nc;i++){*omn+=mn[i];*omx+=mx[i];}
    *omn+=sp*(t.nc+1);*omx+=sp*(t.nc+1);
    if(t.caption){intrinsic(t.caption);*omn=imax_(*omn,t.caption->imin);*omx=imax_(*omx,*omn);}
    return 1;
}
static void table_layout(Box *b,int cw,int *out_y){
    int cx=b->pl+b->s->bw[3],top=b->pt+b->s->bw[0],sp=b->s->collapse?0:b->s->spacing;
    Table t;*out_y=top;if(!table_get(b,&t))return;
    int y=top;
    if(t.caption){Box *c=t.caption;edges(c,cw);layout(c,cw,-1,cw,-1,0,0,0);c->x=cx;c->y=y;y+=c->h;}
    if(!t.nc){*out_y=y;return;}
    int mn[TCOLS],mx[TCOLS],pc[TCOLS],w[TCOLS],xs[TCOLS+1];
    col_widths(&t,mn,mx,pc,sp);
    int avail=imax_(0,cw-sp*(t.nc+1)),smin=0,smax=0;
    for(int i=0;i<t.nc;i++){if(pc[i]){int v=(avail/100)*pc[i]/100;mx[i]=imax_(mn[i],v);}smin+=mn[i];smax+=mx[i];}
    int stretch=b->s->w.set;
    for(int i=0;i<t.nc;i++){
        if(avail>=smax){
            w[i]=mx[i];
            if(stretch){
                int free_=0;for(int k=0;k<t.nc;k++)if(!pc[k])free_+=mx[k];
                if(!pc[i]&&free_)w[i]+=muldiv(avail-smax,mx[i],free_);else if(!free_)w[i]+=(avail-smax)/t.nc;
            }
        } else if(avail>smin&&smax>smin)w[i]=mn[i]+muldiv(mx[i]-mn[i],avail-smin,smax-smin);
        else w[i]=mn[i];
    }
    xs[0]=sp;for(int i=0;i<t.nc;i++)xs[i+1]=xs[i]+w[i]+sp;
    int *rh=w_alloc((u32)(t.nr+1)*4),*ys=w_alloc((u32)(t.nr+2)*4);if(!rh||!ys)return;
    for(int i=0;i<t.n;i++){
        Cell *c=&t.c[i];Box *bx=c->b;edges(bx,cw);bx->mt=bx->mr=bx->mb=bx->ml=0;
        int wd=xs[c->col+c->cs]-xs[c->col]-sp;
        layout(bx,wd,-1,wd,-1,0,0,0);
        if(c->rs==1||c->row+1>=t.nr)rh[c->row]=imax_(rh[c->row],bx->h);
    }
    for(int r=0;r<t.nr;r++){Box *row=t.rows[r];if(row->s->h.set&&!row->s->h.pct)rh[r]=imax_(rh[r],len_px(row->s->h,0));}
    for(int i=0;i<t.n;i++){
        Cell *c=&t.c[i];if(c->rs<2)continue;
        int last=imin_(c->row+c->rs,t.nr)-1,have=sp*(last-c->row);for(int r=c->row;r<=last;r++)have+=rh[r];
        if(c->b->h>have)rh[last]+=c->b->h-have;
    }
    y+=sp;for(int r=0;r<t.nr;r++){ys[r]=y;y+=rh[r]+sp;}ys[t.nr]=y;
    /* groups sit at the table origin, rows inside them */
    for(Box *g=b->first;g;g=g->next)if(g->kind!=K_TEXT&&g->s->display==D_GROUP){g->x=cx;g->y=0;g->w=xs[t.nc];g->h=0;}
    for(int r=0;r<t.nr;r++){
        Box *row=t.rows[r];if(row==b)continue;
        int grp=row->parent!=b;
        row->x=grp?0:cx;row->y=ys[r];row->w=xs[t.nc];row->h=rh[r];
    }
    for(int i=0;i<t.n;i++){
        Cell *c=&t.c[i];Box *bx=c->b;
        int last=imin_(c->row+c->rs,t.nr)-1,hh=ys[last]+rh[last]-ys[c->row];
        int content=bx->h,va=bx->s->valign;
        bx->x=xs[c->col]+(t.rows[c->row]==b?cx:0);bx->y=t.rows[c->row]==b?ys[c->row]:0;
        if(hh>content){bx->h=hh;int d=va==VA_MIDDLE?(hh-content)/2:va==VA_BOTTOM?hh-content:0;if(d)shift_content(bx,0,d);}
    }
    *out_y=y;
}

/* ---- positioned boxes of a containing block ---- */
static void place_abs(Box *cb){
    for(Box *b=cb->pending;b;b=b->pnext){
        Style *s=b->s;int fix=b->isfix;
        int cbw=fix?vw_:cb->w-cb->s->bw[1]-cb->s->bw[3],cbh=fix?vh_:cb->h-cb->s->bw[0]-cb->s->bw[2];
        int bx=fix?0:cb->s->bw[3],by=fix?0:cb->s->bw[0];
        int ox=0,oy=0;          /* parent's position inside the containing block */
        for(Box *p=b->parent;p&&p!=cb;p=p->parent)if(p->kind!=K_INLINE){ox+=p->x;oy+=p->y;}
        edges(b,cbw);
        int sx=b->x+ox,sy=b->y+oy;
        int lset=s->inset[3].set,rset=s->inset[1].set,tset=s->inset[0].set,bset=s->inset[2].set;
        int l=len_px(s->inset[3],cbw),r=len_px(s->inset[1],cbw),t=len_px(s->inset[0],cbh),bt=len_px(s->inset[2],cbh);
        int w=-1,h=-1;
        if(!s->w.set){
            if(lset&&rset)w=clamp_w(b,cbw-l-r-b->ml-b->mr,cbw);
            else{w=fit_width(b,cbw-(lset?l:0)-(rset?r:0));edges(b,cbw);}
        }
        if(!s->h.set&&tset&&bset)h=clamp_h(b,cbh-t-bt-b->mt-b->mb,cbh);
        if(b->kind==K_IMG||b->kind==K_CTRL){ctrl_size(b,cbw,&b->w,&b->h);if(w>=0&&lset&&rset)b->w=w;if(h>=0)b->h=h;}
        else layout(b,cbw,cbh,w,h,0,0,0);
        int x,y;
        if(lset){x=bx+l+b->ml;if(rset&&!s->m[3].set&&!s->m[1].set)x=bx+l+(cbw-l-r-b->w)/2;}
        else if(rset)x=bx+cbw-r-b->w-b->mr;else x=fix?sx:sx+b->ml;
        if(tset){y=by+t+b->mt;if(bset&&!s->m[0].set&&!s->m[2].set)y=by+t+(cbh-t-bt-b->h)/2;}
        else if(bset)y=by+cbh-bt-b->h-b->mb;else y=fix?sy:sy+b->mt;
        if(s->trx.set)x+=len_px(s->trx,b->w);
        if(s->try_.set)y+=len_px(s->try_,b->h);
        if(fix){b->x=x;b->y=y;}else{b->x=x-ox;b->y=y-oy;}
    }
}

/* lay out a box (K_BOX): width from the containing block or forced, height from content or forced */
/* multi-column: everything was laid out in one narrow column, now move it line by line into the next ones */
typedef struct { int n,step,target,col,start,bottom,top; } Cols;
static void col_place(Cols *c,int top,int h){
    if(top+h-c->start>c->target&&top>c->start&&c->col<c->n-1){c->col++;c->start=top;}
    if(top+h-c->start>c->bottom)c->bottom=top+h-c->start;
}
static void col_flow(Box *b,Cols *c,int off,int depth){
    Box *k=b->first;Frag *f=b->frags;
    while(k&&(k->kind==K_TEXT||k->kind==K_BR||k->kind==K_INLINE||k->isabs))k=k->next;
    while(k||f){
        if(f&&(!k||f->y<=k->y)){
            col_place(c,off+f->y,f->h);
            f->x+=c->col*c->step;f->y-=c->start-c->top;f->base-=c->start-c->top;f=f->next;
        }else{
            const Style *s=k->s;
            if(depth<6&&k->kind==K_BOX&&!(s->bg>>24)&&!s->grad&&!s->bw[0]&&!s->bw[2]&&(k->frags||k->first)&&(s->display==D_BLOCK||s->display==D_LIST)){
                col_flow(k,c,off+k->y,depth+1);
            }else{col_place(c,off+k->y,k->h);k->x+=c->col*c->step;k->y-=c->start-c->top;}
            do k=k->next;while(k&&(k->kind==K_TEXT||k->kind==K_BR||k->kind==K_INLINE||k->isabs));
        }
    }
}
static void layout(Box *b,int cbw,int cbh,int fw,int fh,Floats *fl,int ox,int oy){
    static int depth;
    Style *s=b->s;
    if(depth>70||w_oom){b->w=b->h=0;return;}
    depth++;
    edges(b,cbw);
    for(Box *p=b->pending;p;p=p->pnext)p->queued=0;
    b->pending=0;b->frags=b->ftail=0;
    int w;
    if(fw>=0)w=fw;
    else if(s->w.set)w=clamp_w(b,bsize(b,s->w,cbw,HX(b)),cbw);
    else w=clamp_w(b,cbw-b->ml-b->mr,cbw);
    b->w=w;
    int cw=imax_(0,w-HX(b));
    /* definite content height for children using percentages */
    int ch=-1;
    if(fh>=0)ch=imax_(0,fh-VX(b));
    else if(s->ar&&!s->h.set)ch=imax_(ch,muldiv(b->w,1000,s->ar)-VX(b));
    else if(s->h.set&&(!s->h.pct||cbh>=0))ch=imax_(0,clamp_h(b,bsize(b,s->h,cbh<0?0:cbh,VX(b)),cbh)-VX(b));
    int y=b->pt+s->bw[0];
    Floats *own=0;
    if(is_bfc(b)||!fl){own=w_alloc(sizeof *own);fl=own;ox=0;oy=0;}
    if(s->display==D_FLEX||s->display==D_IFLEX){
        int fch=ch;
        if(fch<0&&s->minh.set&&!s->minh.pct&&s->fdir<2)fch=imax_(0,bsize(b,s->minh,0,VX(b))-VX(b));
        flex_layout(b,cw,fch,&y);
    }
    else if(s->display==D_GRID||s->display==D_IGRID)grid_layout(b,cw,ch,&y);
    else if(s->display==D_TABLE)table_layout(b,cw,&y);
    else if(fl){
        int n=s->cols,gap=s->gap_col.set?len_px(s->gap_col,cw):s->size;
        if(s->colw>0){int fit=(cw+gap)/imax_(1,s->colw+gap);n=n?imin_(n,fit):fit;}
        if(n>1&&cw>n*40){
            int one=imax_(1,(cw-(n-1)*gap)/n),top=y;
            Floats *cf=w_alloc(sizeof *cf);
            if(cf){
                block_children(b,one,ch,cf,0,0,&y);
                int total=imax_(y,fl_bottom(cf))-top;
                Cols c={n,one+gap,(total+n-1)/n+4,0,0,0};
                c.start=c.top=top;col_flow(b,&c,0,0);
                y=top+c.bottom;
            }
        }else block_children(b,cw,ch,fl,ox,oy,&y);
    }
    if(own)y=imax_(y,fl_bottom(own));
    int h=y+b->pb+s->bw[2];
    if(ch>=0)h=ch+VX(b);
    if(fh>=0)h=fh;else h=clamp_h(b,h,cbh);
    if(b->e&&b->e->tag&&(!strcmp(b->e->tag,"button")||!strcmp(b->e->tag,"input"))&&s->display!=D_FLEX&&s->display!=D_IFLEX&&s->display!=D_GRID&&s->display!=D_IGRID){
        int dy=(h-(y+b->pb+s->bw[2]))/2;if(dy>0)shift_content(b,0,dy);
    }
    b->h=h;
    if(b->marker){int f=face_of(s),a,d;text_metrics(s,f,&a,&d);if(b->h<a+d&&!b->first)b->h=a+d;}
    if(b->pending&&(s->position!=P_STATIC||b==root))place_abs(b);
    depth--;
}

/* ================= painting ================= */
static int isqrt_(u32 v){u32 r=0,bit=1u<<30;while(bit>v)bit>>=2;while(bit){if(v>=r+bit){v-=r+bit;r=(r>>1)+bit;}else r>>=1;bit>>=2;}return (int)r;}
typedef struct { int x0,y0,x1,y1; } Clip;
static Clip clip_;
static int dev_depth;
typedef struct { Clip c; int sc; } DevSave;
static DevSave dev_enter(void){
    DevSave s={clip_,gfx_sc};
    clip_=(Clip){SC(s.c.x0),SC(s.c.y0),SC(s.c.x1),SC(s.c.y1)};
    gfx_sc=256;dev_depth++;
    set_clip(clip_.x0,clip_.y0,clip_.x1-clip_.x0,clip_.y1-clip_.y0);
    return s;
}
static void dev_leave(DevSave s){
    gfx_sc=s.sc;clip_=s.c;dev_depth--;
    set_clip(clip_.x0,clip_.y0,clip_.x1-clip_.x0,clip_.y1-clip_.y0);
}
static u16 c565(u32 c){return rgb((u8)(c>>16),(u8)(c>>8),(u8)c);}
static inline void px_(int x,int y,u16 c,int a){          /* a 0..255, inside clip */
    u16 *d=drawbuf+y*SW+x;
    if(a>=250)*d=c;else if(a>4)*d=mix_a(*d,c,(u32)(a*32+127)/255);
}
/* inset of a rounded corner at row `dy` (0 = outermost) with radius r, in 1/16 px */
static int corner16(int r,int dy){
    if(dy>=r)return 0;
    int k=(r-dy)*16-8;return r*16-isqrt_((u32)(r*r*256-k*k));
}
/* horizontal span of a rounded rectangle on row `row` (relative), 1/16 px */
static void span_(int w,int h,const int *rad,int row,int *l,int *r){
    int a=0,b=0;
    if(row<rad[0])a=corner16(rad[0],row);else if(row>=h-rad[3])a=corner16(rad[3],h-1-row);
    if(row<rad[1])b=corner16(rad[1],row);else if(row>=h-rad[2])b=corner16(rad[2],h-1-row);
    *l=a;*r=w*16-b;
}
typedef struct { const Grad *g; u32 solid; u16 *lut; u8 *alut; int len,cx,cy,w,h; } Paint;
static u32 mixc(u32 a,u32 b,int t){          /* t 0..256 */
    u32 r=0;for(int s=0;s<32;s+=8){int x=(a>>s)&255,y=(b>>s)&255;r|=(u32)(x+(y-x)*t/256)<<s;}return r;
}
static u16 glut[256];static u8 galut[256];
static void paint_setup(Paint *p,const Grad *g,u32 solid,int w,int h){
    p->g=g;p->solid=solid;p->w=w;p->h=h;
    if(!g)return;
    int len=g->radial?isqrt_((u32)(w*w+h*h))/2:(int)(((long)w*(g->dx<0?-g->dx:g->dx)+(long)h*(g->dy<0?-g->dy:g->dy))/1024);
    if(len<1)len=1;p->len=len;
    int pos[8]={0};
    for(int i=0;i<g->n;i++){
        const Stop *s=&g->st[i];
        pos[i]=!s->has_pos?-1:s->pct?s->pos*256/10000:(dev_depth?(int)(((long long)s->pos*gfx_real_sc)>>8):s->pos)*256/len;
    }
    if(pos[0]<0)pos[0]=0;if(pos[g->n-1]<0)pos[g->n-1]=imax_(256,pos[0]);
    for(int i=1;i<g->n-1;i++)if(pos[i]<0){int j=i+1;while(pos[j]<0)j++;int step=(pos[j]-pos[i-1])/(j-i+1);for(;i<j;i++)pos[i]=pos[i-1]+step;i--;}
    for(int i=1;i<g->n;i++)if(pos[i]<pos[i-1])pos[i]=pos[i-1];
    for(int k=0;k<256;k++){
        int t=k;
        if(g->repeat&&pos[g->n-1]>pos[0]){int per=pos[g->n-1]-pos[0];t=((k-pos[0])%per+per)%per+pos[0];}
        u32 c=g->st[0].c;
        if(t>=pos[g->n-1])c=g->st[g->n-1].c;
        else for(int i=0;i+1<g->n;i++)if(t>=pos[i]&&t<pos[i+1]){c=mixc(g->st[i].c,g->st[i+1].c,(t-pos[i])*256/(pos[i+1]-pos[i]));break;}
        glut[k]=c565(c);galut[k]=(u8)(c>>24);
    }
}
static inline void paint_at(const Paint *p,int rx,int ry,u16 *c,int *a){
    const Grad *g=p->g;int t;
    if(g->radial){int dx=rx*2-p->w,dy=ry*2-p->h;t=isqrt_((u32)(dx*dx+dy*dy))*128/p->len;}
    else{int d=(int)(((long)(rx*2-p->w+1)*g->dx+(long)(ry*2-p->h+1)*g->dy)/2048);t=128+d*256/p->len;}
    t=t<0?0:t>255?255:t;*c=glut[t];*a=galut[t];
}
/* fill a rounded rectangle; `hole` (optional) removes the inner rounded rectangle (borders) */
static void rrect_dev(int x,int y,int w,int h,const int *rad,const Grad *g,u32 col,int alpha,int hx,int hy,int hw,int hh,const int *hrad){
    if(w<=0||h<=0)return;
    Paint p={0};paint_setup(&p,g,col,w,h);
    u16 sc=c565(col);int sa=(int)(col>>24)*alpha/255;
    if(!g&&sa<=4)return;
    int y0=imax_(y,clip_.y0),y1=imin_(y+h,clip_.y1);
    int plain=!rad[0]&&!rad[1]&&!rad[2]&&!rad[3];
    if(plain&&!g&&!hrad&&sa>=250){int x0=imax_(x,clip_.x0),x1=imin_(x+w,clip_.x1);if(x1>x0&&y1>y0)fill(x0,y0,x1-x0,y1-y0,sc);return;}
    for(int yy=y0;yy<y1;yy++){
        int l,r;span_(w,h,rad,yy-y,&l,&r);
        int hl=0,hr=0,inhole=0;
        if(hrad&&yy>=hy&&yy<hy+hh&&hw>0){span_(hw,hh,hrad,yy-hy,&hl,&hr);hl+=(hx-x)*16;hr+=(hx-x)*16;inhole=hr>hl;}
        int a0=imax_(x+l/16,clip_.x0),a1=imin_(x+(r+15)/16,clip_.x1);
        for(int xx=a0;xx<a1;xx++){
            int lo=(xx-x)*16,hi=lo+16;
            int cov=imin_(hi,r)-imax_(lo,l);
            if(inhole){
                int in=imin_(hi,hr)-imax_(lo,hl);
                if(in>=16){int skip=x+hr/16;if(skip>xx+1)xx=skip-1;continue;}
                if(in>0)cov-=in;
            }
            if(cov<=0)continue;
            u16 c=sc;int a=sa;
            if(g){paint_at(&p,xx-x,yy-y,&c,&a);a=a*alpha/255;}
            px_(xx,yy,c,cov>=16?a:a*cov/16);
        }
    }
}
static void rrect(int x,int y,int w,int h,const int *rad,const Grad *g,u32 col,int alpha,int hx,int hy,int hw,int hh,const int *hrad){
    if(w<=0||h<=0)return;
    int r[4],hr[4];
    for(int k=0;k<4;k++){r[k]=SC(rad[k]);hr[k]=hrad?SC(hrad[k]):0;}
    int X=SC(x),Y=SC(y),W=SC(x+w)-X,H=SC(y+h)-Y,HXX=SC(hx),HYY=SC(hy),HW=SC(hx+hw)-HXX,HH=SC(hy+hh)-HYY;
    DevSave s=dev_enter();
    rrect_dev(X,Y,W,H,r,g,col,alpha,HXX,HYY,HW,HH,hrad?hr:0);
    dev_leave(s);
}
static void box_shadow_dev(int x,int y,int w,int h,const int *rad,const Shadow *s,int alpha);
static void box_shadow(int x,int y,int w,int h,const int *rad,const Shadow *s,int alpha){
    Shadow t=*s;t.x=(short)SC(s->x);t.y=(short)SC(s->y);t.blur=(short)SC(s->blur);t.spread=(short)SC(s->spread);
    int r[4];for(int k=0;k<4;k++)r[k]=SC(rad[k]);
    int X=SC(x),Y=SC(y),W=SC(x+w)-X,H=SC(y+h)-Y;
    DevSave d=dev_enter();
    box_shadow_dev(X,Y,W,H,r,&t,alpha);
    dev_leave(d);
}
static void box_shadow_dev(int x,int y,int w,int h,const int *rad,const Shadow *s,int alpha){
    int sx=x+s->x-s->spread,sy=y+s->y-s->spread,sw=w+s->spread*2,sh=h+s->spread*2;
    if(s->inset||sw<=0||sh<=0)return;
    int blur=s->blur,half=blur/2+1,r=rad[0]+s->spread;r=imax_(r,half);r=imin_(r,imin_(sw,sh)/2);
    u16 c=c565(s->c);int ca=(int)(s->c>>24)*alpha/255;
    int y0=imax_(sy-half,clip_.y0),y1=imin_(sy+sh+half,clip_.y1),x0=imax_(sx-half,clip_.x0),x1=imin_(sx+sw+half,clip_.x1);
    int ix0=x+imax_(rad[0],rad[3]),ix1=x+w-imax_(rad[1],rad[2]),iy0=y+imax_(rad[0],rad[1]),iy1=y+h-imax_(rad[2],rad[3]);
    for(int yy=y0;yy<y1;yy++){
        for(int xx=x0;xx<x1;xx++){
            /* nothing is drawn under the box itself */
            if(xx>=x&&xx<x+w&&yy>=y&&yy<y+h&&((xx>=ix0&&xx<ix1)||(yy>=iy0&&yy<iy1))){
                if(xx>=ix0&&xx<ix1&&yy>=iy0&&yy<iy1)xx=ix1-1;
                continue;
            }
            int dx=imax_(imax_(sx+r-xx,xx-(sx+sw-1-r)),0),dy=imax_(imax_(sy+r-yy,yy-(sy+sh-1-r)),0);
            int d;                                  /* signed distance to the edge, 1/4 px */
            if(dx&&dy)d=isqrt_((u32)(dx*dx+dy*dy)*16)-r*4;
            else d=imax_(dx,dy)*4-r*4;
            if(!dx&&!dy)d=-4*imin_(imin_(xx-sx,sx+sw-1-xx),imin_(yy-sy,sy+sh-1-yy));
            int a=blur?ca*imax_(0,imin_(blur*4,blur*2-d))/(blur*4):d<=0?ca:0;
            if(a>4)px_(xx,yy,c,a);
        }
    }
}
static void radii(const Style *s,int w,int h,int *out){
    for(int k=0;k<4;k++){int r=s->radius[k].set?len_px(s->radius[k],w):0;out[k]=imax_(0,imin_(r,imin_(w,h)/2));}
}
static void draw_bgimg(const Style *s,int x,int y,int w,int h){
    int nw=0,nh=0;
    if(!web_img_info||!web_img_draw||web_img_info(s->bgimg,&nw,&nh)!=1||nw<1||nh<1||w<1||h<1)return;
    int iw=nw,ih=nh;
    if(s->bg_size==1||s->bg_size==2){
        int byw=(s->bg_size==1)==((long long)w*nh>(long long)h*nw);
        if(byw){iw=w;ih=muldiv(nh,w,nw);}else{ih=h;iw=muldiv(nw,h,nh);}
    } else if(s->bg_size==3){
        if(s->bg_w.set){iw=len_px(s->bg_w,w);ih=s->bg_h.set?len_px(s->bg_h,h):muldiv(nh,iw,nw);}
        else if(s->bg_h.set){ih=len_px(s->bg_h,h);iw=muldiv(nw,ih,nh);}
    }
    if(iw<1||ih<1||iw>4000||ih>4000)return;
    int ox=s->bg_x.set?(s->bg_x.pct?(w-iw)*s->bg_x.pct/10000:s->bg_x.px):0,oy=s->bg_y.set?(s->bg_y.pct?(h-ih)*s->bg_y.pct/10000:s->bg_y.px):0;
    int rx=s->bg_repeat==0||s->bg_repeat==2,ry=s->bg_repeat==0||s->bg_repeat==3;
    if(rx){ox%=iw;if(ox>0)ox-=iw;}if(ry){oy%=ih;if(oy>0)oy-=ih;}
    Clip c={imax_(clip_.x0,x),imax_(clip_.y0,y),imin_(clip_.x1,x+w),imin_(clip_.y1,y+h)};
    if(c.x1<=c.x0||c.y1<=c.y0)return;
    set_clip(c.x0,c.y0,c.x1-c.x0,c.y1-c.y0);
    int count=0;
    for(int ty=y+oy;ty<y+h&&count<600;ty+=ih){
        if(ty+ih>c.y0&&ty<c.y1)for(int tx=x+ox;tx<x+w&&count<600;tx+=iw){if(tx+iw>c.x0&&tx<c.x1){web_img_draw(s->bgimg,tx,ty,iw,ih);count++;}if(!rx)break;}
        if(!ry)break;
    }
    set_clip(clip_.x0,clip_.y0,clip_.x1-clip_.x0,clip_.y1-clip_.y0);
}
static void decorate(const Style *s,int x,int y,int w,int h,int alpha){
    if(x>=clip_.x1+64||y>=clip_.y1+64||x+w<clip_.x0-64||y+h<clip_.y0-64)return;
    int rad[4];radii(s,w,h,rad);
    for(int i=s->nshadow-1;i>=0;i--)box_shadow(x,y,w,h,rad,&s->shadow[i],alpha);
    if(s->bg>>24)rrect(x,y,w,h,rad,0,s->bg,alpha,0,0,0,0,0);
    if(s->grad)rrect(x,y,w,h,rad,s->grad,0,alpha,0,0,0,0,0);
    if(s->bgimg)draw_bgimg(s,x,y,w,h);
    int any=s->bw[0]|s->bw[1]|s->bw[2]|s->bw[3];if(!any)return;
    int round=rad[0]|rad[1]|rad[2]|rad[3];
    int same=s->bc[0]==s->bc[1]&&s->bc[1]==s->bc[2]&&s->bc[2]==s->bc[3];
    if(round&&same&&s->bs[0]<2&&s->bs[1]<2&&s->bs[2]<2&&s->bs[3]<2){
        int ir[4]={imax_(0,rad[0]-s->bw[0]),imax_(0,rad[1]-s->bw[0]),imax_(0,rad[2]-s->bw[2]),imax_(0,rad[3]-s->bw[2])};
        rrect(x,y,w,h,rad,0,s->bc[0],alpha,x+s->bw[3],y+s->bw[0],w-s->bw[1]-s->bw[3],h-s->bw[0]-s->bw[2],ir);return;
    }
    static const int z[4]={0,0,0,0};
    for(int k=0;k<4;k++){
        int bw=s->bw[k];if(!bw)continue;
        int horiz=k==0||k==2;
        int ex=k==1?x+w-bw:x,ey=k==2?y+h-bw:y,ew=horiz?w:bw,eh=horiz?bw:h;
        if(s->bs[k]==2||s->bs[k]==3){                       /* dashed / dotted */
            int on=s->bs[k]==2?imax_(3,bw*3):bw,step=on+imax_(2,s->bs[k]==2?on*2/3:bw),len=horiz?ew:eh;
            for(int p=0;p<len;p+=step)rrect(horiz?ex+p:ex,horiz?ey:ey+p,horiz?imin_(on,len-p):ew,horiz?eh:imin_(on,len-p),z,0,s->bc[k],alpha,0,0,0,0,0);
        } else if(s->bs[k]==4&&bw>=3){
            int t=(bw+1)/3;
            rrect(ex,ey,horiz?ew:t,horiz?t:eh,z,0,s->bc[k],alpha,0,0,0,0,0);
            rrect(horiz?ex:ex+bw-t,horiz?ey+bw-t:ey,horiz?ew:t,horiz?t:eh,z,0,s->bc[k],alpha,0,0,0,0,0);
        } else rrect(ex,ey,ew,eh,z,0,s->bc[k],alpha,0,0,0,0,0);
    }
}
static void draw_text(const Frag *f,int x,int y,int alpha,u16 color,int ca,int gx,int gw){
    const Style *s=f->st;
    int base=y+f->base-f->y;
    for(int pass=s->tshadow?0:1;pass<2;pass++){
        int x64=x*64,dx=0,dy=0;u16 c=color;int a=ca*alpha/255;
        if(!pass){dx=s->tshadow->x;dy=s->tshadow->y;c=c565(s->tshadow->c);a=(int)(s->tshadow->c>>24)*alpha/255;if(s->tshadow->blur>2)a=a*2/3;}
        gfx_mask_alpha=(u32)a;
        Paint gp={0};
        if(pass&&s->tgrad&&gw>0){paint_setup(&gp,s->tgrad,0,gw,imax_(1,s->size));gfx_mask_alpha=(u32)alpha;}
        const char *p=f->s,*e=p+f->len;
        while(p<e){
            u32 cp=utf8_next(&p);if(!cp)break;if(cp<128&&isws((int)cp))cp=' ';
            if(gp.g){int ga;paint_at(&gp,imax_(0,imin_(gw-1,x64/64+s->size/4-gx)),gp.h/2,&c,&ga);}
            font_draw(f->face,x64+dx*64,base+dy,cp,s->size,c);
            x64+=font_adv(f->face,cp,s->size)+s->letter*64;
        }
        gfx_mask_alpha=255;
    }
}
static Box *hit_box;
static int hit_mode,hit_x,hit_y,hit_link,hover_,collect_only;
typedef struct { Box *b; int ox,oy,alpha,link,z,order; Clip clip; } Layer;
#define MAXLAYER 600
static Layer *layers;static int nlayer;
static int inside(int x,int y,int w,int h){return hit_x>=x&&hit_x<x+w&&hit_y>=y&&hit_y<y+h&&hit_x>=clip_.x0&&hit_x<clip_.x1&&hit_y>=clip_.y0&&hit_y<clip_.y1;}
static void walk(Box *b,int x,int y,int alpha,int link);
static int in_xf;                    /* drawing a transformed subtree off screen: no separate layers */
static void child(Box *c,int x,int y,int alpha,int link){          /* x,y: parent origin */
    if(!in_xf&&(c->s->position!=P_STATIC||(c->s->zset&&c->s->display!=D_INLINE))){
        if(nlayer<MAXLAYER){Layer *l=&layers[nlayer];l->b=c;l->ox=c->isfix?-1:x;l->oy=c->isfix?-1:y;l->alpha=alpha;l->link=link;l->z=c->s->zset?c->s->z:0;l->order=nlayer;l->clip=clip_;nlayer++;}
        return;
    }
    walk(c,x+c->x,y+c->y,alpha,link);
}
static int isin_(int d){                 /* sine of d degrees, * 1024 */
    static const short t[7]={0,265,512,724,887,989,1024};
    d%=360;if(d<0)d+=360;int neg=d>=180;d%=180;if(d>90)d=180-d;
    int k=d/15,v=k>=6?1024:t[k]+(t[k+1]-t[k])*(d%15)/15;return neg?-v:v;
}
#include "web_svg.h"
#include "web_canvas.h"
static Box *q_box;static int q_x0,q_y0,q_x1,q_y1;          /* element whose geometry is wanted */
static void q_add(int x,int y,int w,int h){q_x0=imin_(q_x0,x);q_y0=imin_(q_y0,y);q_x1=imax_(q_x1,x+w);q_y1=imax_(q_y1,y+h);}
static void walk_xf(Box *b,int x,int y,int alpha,int link);
static void draw_control(Box *b,int x,int y,int alpha){
    const Style *s=b->s;
    int w=b->w,h=b->h,i=b->field-1;HField *f=i>=0?&hfield[i]:0;
    if(b->ctrl==C_CHECK||b->ctrl==C_RADIO){
        int r=b->ctrl==C_RADIO?w/2:3;int rad[4]={r,r,r,r},ir[4]={r-1,r-1,r-1,r-1};
        int on=f&&f->checked;
        rrect(x,y,w,h,rad,0,on?0xFF2F6FE0u:0xFFFFFFFFu,alpha,0,0,0,0,0);
        rrect(x,y,w,h,rad,0,on?0xFF2F6FE0u:0xFF8A93A5u,alpha,x+1,y+1,w-2,h-2,ir);
        if(on){
            if(b->ctrl==C_RADIO){int q=w/4;int rr[4]={q,q,q,q};rrect(x+w/2-q,y+h/2-q,q*2,q*2,rr,0,0xFFFFFFFFu,alpha,0,0,0,0,0);}
            else{static const int z[4]={0,0,0,0};for(int k=0;k<3;k++)rrect(x+3+k,y+h/2+k-1,2,2,z,0,0xFFFFFFFFu,alpha,0,0,0,0,0);for(int k=0;k<5;k++)rrect(x+6+k,y+h/2+1-k,2,2,z,0,0xFFFFFFFFu,alpha,0,0,0,0,0);}
        }
        return;
    }
    int tx=x+s->bw[3]+b->pl,ty=y+s->bw[0]+b->pt,tw=w-HX(b),th=h-VX(b);
    Clip keep=clip_;
    clip_.x0=imax_(clip_.x0,tx);clip_.x1=imin_(clip_.x1,x+w-s->bw[1]-2);clip_.y0=imax_(clip_.y0,y);clip_.y1=imin_(clip_.y1,y+h);
    if(clip_.x1>clip_.x0&&clip_.y1>clip_.y0){
        set_clip(clip_.x0,clip_.y0,clip_.x1-clip_.x0,clip_.y1-clip_.y0);
        int face=face_of(s),asc,desc;font_vmetrics(face,s->size,&asc,&desc);
        int lh=line_px(s),base=b->ctrl==C_AREA?ty+(lh-asc-desc)/2+asc:ty+(th-asc-desc)/2+asc;
        const char *p=b->text?b->text:"";u32 col=s->color;int ph=0,pass=b->ctrl==C_PASS;
        if(b->ctrl!=C_SELECT&&f){if(f->val[0]||html_focus==i)p=f->val;else{ph=1;col=0xFF8A93A5u;}}
        u16 c=c565(col);
        int x64=tx*64;
        if((b->ctrl==C_TEXT||b->ctrl==C_PASS)&&f&&!ph){          /* keep the end of long input visible */
            int total=0;const char *q=p;while(*q){u32 cp=utf8_next(&q);total+=font_adv(face,pass?0x2022:cp,s->size);}
            if(total>(tw-4)*64)x64-=total-(tw-4)*64;
        }
        gfx_mask_alpha=(u32)alpha;
        while(*p){
            u32 cp=utf8_next(&p);if(!cp)break;
            if(cp=='\n'){if(b->ctrl==C_AREA){x64=tx*64;base+=lh;continue;}cp=' ';}
            if(pass&&!ph)cp=0x2022;
            int a=font_adv(face,cp,s->size);
            if(b->ctrl==C_AREA&&x64+a>(tx+tw)*64){x64=tx*64;base+=lh;}
            font_draw(face,x64,base,cp,s->size,c);x64+=a;
        }
        gfx_mask_alpha=255;
        if(f&&html_focus==i&&b->ctrl!=C_SELECT){static const int z[4]={0,0,0,0};rrect(x64/64,base-asc,1,asc+desc,z,0,0xFF2F6FE0u,alpha,0,0,0,0,0);}
    }
    clip_=keep;set_clip(clip_.x0,clip_.y0,clip_.x1-clip_.x0,clip_.y1-clip_.y0);
    if(b->ctrl==C_SELECT){static const int z[4]={0,0,0,0};for(int k=0;k<4;k++)rrect(x+w-14+k,y+h/2-2+k,8-k*2,1,z,0,0xFF4A5264u,alpha,0,0,0,0,0);}
    if(f&&html_focus==i){int rad[4],ir[4];radii(s,w,h,rad);for(int k=0;k<4;k++)ir[k]=imax_(0,rad[k]-1);rrect(x,y,w,h,rad,0,0xFF2F6FE0u,alpha,x+2,y+2,w-4,h-4,ir);}
}
/* rotate / scale: draw the box over black and over white (which gives colour and coverage), then map it back */
static void walk_xf(Box *b,int x,int y,int alpha,int link){
    static u16 *lay[2];
    static u32 cap;u32 need=((u32)SW*SH*2+4095)/4096;
    if(need>cap){for(int i=0;i<2;i++){if(lay[i])mem_free_pages(lay[i],cap);lay[i]=mem_alloc_pages(need);}cap=need;}
    Clip keep=clip_;const Style *s=b->s;
    int pad=24,x0=imax_(0,x-pad),y0=imax_(0,y-pad),x1=imin_(SW,x+b->w+pad),y1=imin_(SH,y+b->h+pad);
    x1=imin_(x1,(int)(((long long)SW<<8)/gfx_sc));y1=imin_(y1,(int)(((long long)SH<<8)/gfx_sc));
    if(!lay[0]||!lay[1]||x1<=x0||y1<=y0){in_xf=1;walk(b,x,y,alpha,link);in_xf=0;return;}
    u16 *screen=drawbuf;
    for(int i=0;i<2;i++){
        drawbuf=lay[i];clip_=(Clip){x0,y0,x1,y1};set_clip(x0,y0,x1-x0,y1-y0);
        fill(x0,y0,x1-x0,y1-y0,i?0xFFFF:0);
        in_xf=1;walk(b,x,y,alpha,link);in_xf=0;
    }
    drawbuf=screen;clip_=keep;set_clip(keep.x0,keep.y0,keep.x1-keep.x0,keep.y1-keep.y0);
    x0=SC(x0);y0=SC(y0);x1=SC(x1);y1=SC(y1);
    keep=(Clip){SC(keep.x0),SC(keep.y0),SC(keep.x1),SC(keep.y1)};
    int sx=s->sx?s->sx:1000,sy=s->sy?s->sy:1000,sn=isin_(s->rot),cs=isin_(s->rot+90);
    int cx=SC(x*2+b->w),cy=SC(y*2+b->h);                          /* centre * 2 */
    int hw=muldiv(x1-x0,sx,1000),hh=muldiv(y1-y0,sy,1000);
    int ex=(iabs(cs)*hw+iabs(sn)*hh)/2048+2,ey=(iabs(sn)*hw+iabs(cs)*hh)/2048+2;
    int dx0=imax_(keep.x0,cx/2-ex),dx1=imin_(keep.x1,cx/2+ex),dy0=imax_(keep.y0,cy/2-ey),dy1=imin_(keep.y1,cy/2+ey);
    for(int py=dy0;py<dy1;py++)for(int px=dx0;px<dx1;px++){
        int rx=px*2+1-cx,ry=py*2+1-cy;
        int ux=muldiv(rx*cs+ry*sn,1000,sx)/8,uy=muldiv(ry*cs-rx*sn,1000,sy)/8;   /* 1/256 px from the centre */
        int u=ux+cx*128-128,v=uy+cy*128-128;
        int iu=u>>8,iv=v>>8,fu=(u&255)>>3,fv=(v&255)>>3;
        if(iu<x0-1||iv<y0-1||iu>=x1||iv>=y1)continue;
        int acc[4]={0,0,0,0};                             /* r g b coverage, bilinear */
        for(int k=0;k<4;k++){
            int qx=iu+(k&1),qy=iv+(k>>1),wt=((k&1)?fu:32-fu)*((k>>1)?fv:32-fv);
            if(qx<x0||qy<y0||qx>=x1||qy>=y1||!wt)continue;
            u16 lo=lay[0][qy*SW+qx],hi=lay[1][qy*SW+qx];
            int a=63-((int)((hi>>5)&63)-(int)((lo>>5)&63));
            acc[0]+=(lo>>11)*wt;acc[1]+=((lo>>5)&63)*wt;acc[2]+=(lo&31)*wt;acc[3]+=imax_(0,imin_(63,a))*wt;
        }
        int a=acc[3]>>10;if(a<2)continue;
        u16 *d=screen+py*SW+px;
        int inv=63-a;
        int r=(acc[0]>>10)+(*d>>11)*inv/63,g=(acc[1]>>10)+((*d>>5)&63)*inv/63,bl=(acc[2]>>10)+(*d&31)*inv/63;
        *d=(u16)((imin_(r,31)<<11)|(imin_(g,63)<<5)|imin_(bl,31));
    }
}
static void walk(Box *b,int x,int y,int alpha,int link){
    Style *s=b->s;
    if(s->display==D_NONE)return;
    if(s->opacity<255)alpha=alpha*s->opacity/255;
    if(alpha<6)return;
    if(b->cull&&!q_box&&!in_xf&&(y+b->vy1<=clip_.y0||y+b->vy0>=clip_.y1))return;
    if(b==q_box)q_add(x,y,b->w,b->h);
    if(b->link)link=b->link;
    if((s->rot||(s->sx&&s->sx!=1000)||(s->sy&&s->sy!=1000))&&!in_xf&&!hit_mode&&!collect_only&&b->parent){walk_xf(b,x,y,alpha,link);return;}
    int vis=!s->visibility;
    if(vis){
        if(hit_mode){
            if(inside(x,y,b->w,b->h)){hit_box=b;if(b->link)hit_link=b->link;else if((s->bg>>24)>128&&!link)hit_link=0;}
        } else if(!collect_only){
            decorate(s,x,y,b->w,b->h,alpha);
            if(b->svg||(b->kind==K_IMG&&b->ctrl==-1)){
                int ax=x+s->bw[3]+b->pl,ay=y+s->bw[0]+b->pt,X=SC(ax),Y=SC(ay),W=SC(ax+b->w-HX(b))-X,H=SC(ay+b->h-VX(b))-Y;
                DevSave d=dev_enter();
                if(b->svg)svg_draw(b->svg,X,Y,W,H,s->color,s->fill,alpha);else canvas_paint(b->field,X,Y,W,H,alpha);
                dev_leave(d);
            }
                        else if(b->kind==K_IMG){
                int ix=x+s->bw[3]+b->pl,iy=y+s->bw[0]+b->pt,iw=b->w-HX(b),ih=b->h-VX(b);
                if(iw>0&&ih>0&&iy<clip_.y1&&iy+ih>clip_.y0){
                    set_clip(clip_.x0,clip_.y0,clip_.x1-clip_.x0,clip_.y1-clip_.y0);
                    int dx=ix,dy=iy,dw=iw,dh=ih,nw=0,nh=0;
                    if(s->fit&&b->img&&web_img_info&&web_img_info(imgsrc[b->img-1],&nw,&nh)==1&&nw>0&&nh>0){
                        int bywidth=muldiv(nh,iw,nw);
                        if((s->fit==1)==(bywidth<=ih))dh=bywidth;else dw=muldiv(nw,ih,nh);
                        dx+=(iw-dw)/2;dy+=(ih-dh)/2;
                        int x0=imax_(clip_.x0,ix),y0=imax_(clip_.y0,iy);
                        set_clip(x0,y0,imax_(0,imin_(clip_.x1,ix+iw)-x0),imax_(0,imin_(clip_.y1,iy+ih)-y0));
                    }
                    int drawn=b->img&&web_img_draw&&web_img_draw(imgsrc[b->img-1],dx,dy,dw,dh);
                    if(s->fit)set_clip(clip_.x0,clip_.y0,clip_.x1-clip_.x0,clip_.y1-clip_.y0);
                    if(!drawn&&b->text[0]){
                        static const int z[4]={0,0,0,0};
                        rrect(ix,iy,iw,ih,z,0,0x30808898u,alpha,0,0,0,0,0);
                        rrect(ix,iy,iw,ih,z,0,0xFFA5ACBAu,alpha,ix+1,iy+1,iw-2,ih-2,z);
                        Clip keep=clip_;clip_.x0=imax_(clip_.x0,ix+1);clip_.x1=imin_(clip_.x1,ix+iw-1);clip_.y0=imax_(clip_.y0,iy);clip_.y1=imin_(clip_.y1,iy+ih);
                        if(clip_.x1>clip_.x0&&clip_.y1>clip_.y0){
                            set_clip(clip_.x0,clip_.y0,clip_.x1-clip_.x0,clip_.y1-clip_.y0);
                            int face=face_of(s),x64=(ix+4)*64,asc,desc;font_vmetrics(face,s->size,&asc,&desc);
                            const char *p=b->text;while(*p){u32 cp=utf8_next(&p);if(!cp)break;font_draw(face,x64,iy+(ih-asc-desc)/2+asc,cp,s->size,rgb(85,95,115));x64+=font_adv(face,cp,s->size);}
                        }
                        clip_=keep;set_clip(clip_.x0,clip_.y0,clip_.x1-clip_.x0,clip_.y1-clip_.y0);
                    }
                }
            }
            if(b->kind==K_CTRL)draw_control(b,x,y,alpha);
            if(b->marker){
                int face=face_of(s),asc,desc;font_vmetrics(face,s->size,&asc,&desc);
                int w=text_w64(s,face,b->marker,(int)strlen(b->marker))/64;
                int bl=baseline_of(b),mx=x+s->bw[3]+b->pl-(s->list_inside?0:w+7),lh=line_px(s);
                for(const Frag *f=b->frags;f;f=f->next)if(f->type==F_TEXT){bl=f->base;break;}
                if(bl<0)bl=s->bw[0]+b->pt+(lh-asc-desc)/2+asc;
                const char *p=b->marker;int x64=mx*64;gfx_mask_alpha=(u32)alpha;
                while(*p){u32 cp=utf8_next(&p);font_draw(face,x64,y+bl,cp,s->size,c565(s->color));x64+=font_adv(face,cp,s->size);}
                gfx_mask_alpha=255;
            }
        }
    }
    Clip keep=clip_;
    if(s->overflow_hidden&&b->kind==K_BOX&&b->parent){
        clip_.x0=imax_(clip_.x0,x+s->bw[3]);clip_.y0=imax_(clip_.y0,y+s->bw[0]);
        clip_.x1=imin_(clip_.x1,x+b->w-s->bw[1]);clip_.y1=imin_(clip_.y1,y+b->h-s->bw[2]);
        if(clip_.x1<=clip_.x0||clip_.y1<=clip_.y0){clip_=keep;return;}
        set_clip(clip_.x0,clip_.y0,clip_.x1-clip_.x0,clip_.y1-clip_.y0);
    }
    /* block-level and floated children */
    for(Box *c=b->first;c;c=c->next){
        if(c->kind==K_TEXT||c->kind==K_BR||c->kind==K_INLINE)continue;
        if(is_blocklevel(c)||c->s->floating||c->isabs||b->s->display==D_TABLE||b->s->display==D_ROW||b->s->display==D_GROUP)child(c,x,y,alpha,link);
    }
    /* inline content: backgrounds, atoms and text */
    for(const Frag *f=b->frags;f;f=f->next){
        int fx=x+f->x,fy=y+f->y,l=f->link?f->link:link;
        if(f->type==F_ATOM){
            if(!is_blocklevel(f->box))child(f->box,x,y,alpha,l);
            else walk(f->box,fx,fy,alpha,l);
            continue;
        }
        if(q_box&&q_box->kind==K_INLINE)for(const Box *p=f->box;p;p=p->parent)if(p==q_box){q_add(fx,fy,f->w,f->h);break;}
        if(f->st->visibility)continue;
        if(hit_mode){if(inside(fx,fy,f->w,f->h)){hit_box=f->box;if(f->link)hit_link=f->link;}continue;}
        if(collect_only||fy>=clip_.y1||fy+f->h<clip_.y0)continue;
        int fa=f->st->opacity<255?alpha*f->st->opacity/255:alpha;
        if(f->type==F_DECO){decorate(f->st,fx,fy,f->w,f->h,fa);continue;}
        u32 col=f->st->color;
        draw_text(f,fx,fy,fa,c565(col),(int)(col>>24),x,b->w);
        int hov=hover_&&f->link==hover_&&web_link(hover_)[0]!=1;
        if(f->st->deco||hov){
            static const int z[4]={0,0,0,0};int th=imax_(1,f->st->size/16);
            if((f->st->deco&DECO_UL)||hov)rrect(fx,y+f->base+2,f->w,hov?th+1:th,z,0,col,fa,0,0,0,0,0);
            if(f->st->deco&DECO_LINE)rrect(fx,y+f->base-f->st->size*3/10,f->w,th,z,0,col,fa,0,0,0,0,0);
            if(f->st->deco&DECO_OVER)rrect(fx,fy,f->w,th,z,0,col,fa,0,0,0,0,0);
        }
    }
    if(s->overflow_hidden){clip_=keep;set_clip(clip_.x0,clip_.y0,clip_.x1-clip_.x0,clip_.y1-clip_.y0);}
}
/* normal flow first, then positioned layers by z-index */
static void render(int ox,int oy,int vw,int vh,int scroll){
    if(!root)return;
    if(!layers)layers=mem_alloc_pages((MAXLAYER*sizeof(Layer)+4095)/4096);
    if(!layers)return;
    Clip full={imax_(ox,0),imax_(oy,0),imin_(ox+vw,SW),imin_(oy+vh,SH)};
    if(q_box)full=(Clip){-1000000,-1000000,1000000,1000000};
    int has_neg=0,was=hit_mode;
    /* a first silent pass finds negative z-index layers, which go underneath */
    nlayer=0;clip_=full;collect_only=1;hit_mode=0;walk(root,ox+root->x,oy-scroll+root->y,255,0);
    for(int i=0;i<nlayer;i++)if(layers[i].z<0)has_neg=1;
    hit_mode=was;collect_only=0;
    static u8 done[MAXLAYER];
    for(int phase=has_neg?0:1;phase<2;phase++){
        nlayer=0;clip_=full;set_clip(full.x0,full.y0,full.x1-full.x0,full.y1-full.y0);
        collect_only=phase==0;int keep=hit_mode;if(phase==0)hit_mode=0;
        walk(root,ox+root->x,oy-scroll+root->y,255,0);
        hit_mode=keep;
        memset(done,0,sizeof done);
        for(;;){
            int best=-1;
            for(int i=0;i<nlayer;i++)if(!done[i]&&(best<0||layers[i].z<layers[best].z||(layers[i].z==layers[best].z&&layers[i].order<layers[best].order)))best=i;
            if(best<0)break;
            done[best]=1;Layer l=layers[best];
            collect_only=phase==0&&l.z>=0;
            if(phase==1&&has_neg&&l.z<0)collect_only=1;
            clip_=l.b->isfix?full:l.clip;set_clip(clip_.x0,clip_.y0,clip_.x1-clip_.x0,clip_.y1-clip_.y0);
            int x=l.b->isfix?ox+l.b->x:l.ox+l.b->x,y=l.b->isfix?oy+l.b->y:l.oy+l.b->y;
            walk(l.b,x,y,l.alpha,l.link);
        }
    }
    collect_only=0;gfx_mask_alpha=255;
}
void web_paint(int ox,int oy,int vw,int vh,int scroll,int hover_link){
    int sx,sy,sw,sh;gfx_get_clip(&sx,&sy,&sw,&sh);
    u32 bg=(canvas_bg>>24)?canvas_bg:0xFFFFFFFFu;
    set_clip(ox,oy,vw,vh);
    fill(ox,oy,vw,vh,c565((bg>>24)>=250?bg:mixc(0xFFFFFFFFu,bg,(int)(bg>>24))));
    hit_mode=0;hover_=hover_link;render(ox,oy,vw,vh,scroll);
    set_clip(sx,sy,sw,sh);
}
int web_hit(int x,int y,int scroll){
    if(x<0||y<0||x>=vw_||y>=vh_)return 0;
    int sx,sy,sw,sh;gfx_get_clip(&sx,&sy,&sw,&sh);
    hit_mode=1;hit_x=x;hit_y=y;hit_link=0;hover_=0;
    render(0,0,vw_,vh_,scroll);
    hit_mode=0;set_clip(sx,sy,sw,sh);
    return hit_link;
}

int web_hit_node(int x,int y,int scroll){
    hit_box=0;web_hit(x,y,scroll);
    for(Box *b=hit_box;b;b=b->parent)if(b->e&&b->e->tag){const char *j=attr(b->e,"data-njs");if(j)return katoi(j);}
    return 0;
}

static Box *q_find(Box *b,int nid,int depth){
    if(!b||depth>80)return 0;
    if(b->e&&b->e->tag){const char *j=attr(b->e,"data-njs");if(j&&katoi(j)==nid)return b;}
    for(Box *c=b->first;c;c=c->next){Box *r=q_find(c,nid,depth+1);if(r)return r;}
    return 0;
}
static int rect_of(Box *t,int *o);
int web_rect(int nid,int *o){
    Box *t=q_find(root,nid,0);return t?rect_of(t,o):0;
}
static Box *a_find(Box *b,const char *name,int depth){
    if(!b||depth>80)return 0;
    if(b->e&&b->e->tag){
        if(b->e->id&&!strcmp(b->e->id,name))return b;
        if(!strcmp(b->e->tag,"a")){const char *n=attr(b->e,"name");if(n&&!strcmp(n,name))return b;}
    }
    for(Box *c=b->first;c;c=c->next){Box *r=a_find(c,name,depth+1);if(r)return r;}
    return 0;
}
int web_anchor_y(const char *name){
    int o[4];
    for(Box *t=a_find(root,name,0);t;t=t->parent)if(rect_of(t,o))return o[1]<0?0:o[1];   /* an empty target: use its container */
    return -1;
}
/* Work out how far each subtree reaches, so painting and hit testing can skip what is off screen.
   Anything with positioned or transformed content is always visited (it can draw anywhere). */
static int reach(Box *b,int *lo,int *hi,int depth){          /* 1 = may be culled; *lo,*hi relative to b's top */
    const Style *s=b->s;int ok=depth<70&&s->position==P_STATIC&&!s->zset&&!s->rot&&(!s->sy||s->sy==1000)&&(!s->sx||s->sx==1000);
    int y0=0,y1=b->h;
    for(Box *c=b->first;c;c=c->next){
        int l=0,h=0;
        if(!reach(c,&l,&h,depth+1))ok=0;
        if(c->kind==K_TEXT||c->kind==K_BR||c->kind==K_INLINE)continue;
        y0=imin_(y0,c->y+l);y1=imax_(y1,c->y+h);
    }
    for(const Frag *f=b->frags;f;f=f->next){
        y0=imin_(y0,f->y);y1=imax_(y1,f->y+f->h);
        if(f->type==F_ATOM&&f->box){int l=0,h=0;if(!reach(f->box,&l,&h,depth+1))ok=0;y0=imin_(y0,imin_(f->y,f->box->y)+l);y1=imax_(y1,imax_(f->y,f->box->y)+h);}
    }
    b->vy0=y0-96;b->vy1=y1+96;b->cull=(u8)(ok&&b->parent!=0);
    *lo=b->vy0;*hi=b->vy1;return ok;
}
static int rect_of(Box *t,int *o){
    int sx,sy,sw,sh;gfx_get_clip(&sx,&sy,&sw,&sh);
    int was=hit_mode;q_x0=q_y0=1000000;q_x1=q_y1=-1000000;q_box=t;
    hit_mode=1;hit_x=hit_y=-2000000;render(0,0,vw_,vh_,0);
    q_box=0;hit_mode=was;set_clip(sx,sy,sw,sh);
    if(q_x1<q_x0)return 0;
    o[0]=q_x0;o[1]=q_y0;o[2]=q_x1-q_x0;o[3]=q_y1-q_y0;return 1;
}
/* document height: lowest visible edge */
static void extent(const Box *b,int y,int depth){
    if(b->isfix||depth>70)return;
    int bottom=y+b->h+(b->mb>0?b->mb:0);
    if(bottom>doc_h)doc_h=bottom;
    if(b->s->overflow_hidden&&b->parent)return;
    for(const Box *c=b->first;c;c=c->next)if(c->kind==K_BOX||c->kind==K_IMG||c->kind==K_CTRL)extent(c,y+c->y,depth+1);
    for(const Frag *f=b->frags;f;f=f->next)if(y+f->y+f->h>doc_h)doc_h=y+f->y+f->h;
}
static void find_title(const Node *n){
    for(const Node *c=n->first;c&&!title_[0];c=c->next){
        if(!c->tag)continue;
        if(!strcmp(c->tag,"title")&&c->first&&c->first->text){
            const char *p=c->first->text;while(isws(*p))p++;scpy(title_,p,sizeof title_);
            for(char *q=title_;*q;q++)if(isws(*q))*q=' ';
        } else find_title(c);
    }
}
int web_layout(const u8 *src,int len,int is_html,int charset,int vw,int vh){
    root=0;doc_h=0;title_[0]=0;nimg=0;svg_nreg=0;nlink=0;nbox=0;f_idx=0;f_form=0;canvas_bg=0;hnfields=0;hnforms=0;
    vw_=vw;vh_=vh;
    if(!css_begin_sheets(vw,vh,is_html?ext_css:0,is_html?ext_css_len:0))return 0;
    links=w_alloc(MAXLINK*sizeof(char*));
    Node *dom;
    if(is_html){
        dom=dom_parse(src,len,charset);if(!dom)return 0;
        find_title(dom);
        css_prepare(dom);
    } else {                                    /* plain text / source view */
        dom=dom_parse((const u8*)"<pre style='white-space:pre-wrap;margin:0'></pre>",48,CS_UTF8);if(!dom)return 0;
        Node *body=dom->last,*pre=body->first;
        char *t=w_alloc((u32)len*3+1);
        if(t&&pre){
            int o=0,i=0;while(i<len){u32 cp=html_decode_char(src,len,&i,charset);if(!cp||cp=='\r')continue;o+=utf8_encode(cp,t+o);}
            Node *tn=w_alloc(sizeof *tn);if(tn){tn->text=t;tn->parent=pre;pre->first=pre->last=tn;}
        }
    }
    Style *hs=css_compute(dom,0,0);if(!hs)return 0;
    hs->display=D_BLOCK;
    root=box_new(0,hs,dom,K_BOX);if(!root)return 0;
    if(hs->bg>>24){canvas_bg=hs->bg;hs->bg=0;}
    children(dom,root);
    css_font_faces();
    layout(root,vw,vh,vw,-1,0,0,0);
    extent(root,0,0);
    {int lo,hi;reach(root,&lo,&hi,0);}
    for(const Box *b=root->pending;b;b=b->pnext)if(!b->isfix&&b->y+b->h>doc_h&&b->parent==root)doc_h=b->y+b->h;
    return 1;
}
