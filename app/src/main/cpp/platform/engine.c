/* Browser engine for Android: the Nagisinnra OS browser (loading, history, forms, tabs, scripts)
   without its window system.  Generated from src/browser.c; the UI lives in Java. */
#include "gfx.h"
#include "engine.h"
#include "html.h"
#include "web.h"
#include "fonts.h"
#include "js.h"
#include "png.h"
#include "webpimg.h"
#include <stdio.h>
#define CONT(c) (((u8)(c)&0xC0)==0x80)
#define K_ESC 0x01
typedef struct { u16 sc; u8 ch; u8 mods; } Key;
static int ui_dirty,js_enabled=1,vw_css=360,vh_css=640,page_secure;
static int ws_command(int op,int id,const unsigned char *d,int len);
/* Web browser: async HTTP -> HTML layout -> scrollable text view with links. */
static u32 rawpages=128;                 /* page buffer: 512 KB on a small machine, up to 8 MB with plenty of RAM */
#define RAWCAP ((int)(rawpages*4096))
static u8 *raw;static int raw_len;
static u16 *img_px;static int img_w,img_h;   /* decoded PNG shown instead of a page */
static void img_drop(void){if(img_px){png_free(img_px,img_w,img_h);img_px=0;}}
static u8 *jsraw;static int js_len,js_on;   /* raw page after <script> blocks were run */
static int mem_ok,started;
static Http http;static int loading,redirects;
static char cur_url[300],req_url[300];
static char urlb[300];static int url_n,url_cur,url_focus,url_sel;
static int scroll,sb_drag,pending_scroll,need_relayout,page_is_html,page_cs,view_src,cols_now;
static char status[140];
typedef struct{char url[300];int scroll;}Hist;
static Hist *hist;static int hist_n,hist_pos=-1;      /* history of the current tab */
static void tab_title(void);static void visit_add(const char *u);static void history_page(int clear);static int tabs_alloc(void);
static u32 last_prog;
static void local_page(const char *u);
static void console_page(void);
static char log_url[300];              /* the page the JS error list belongs to */
static void css_reset(void);
static void img_next(void);static void img_reset(void);static int img_info_cb(const char *src,int *w,int *h);
static int img_draw_cb(const char *src,int x,int y,int w,int h);
static void resolve_cb(const char *base,const char *ref,char *out,int cap);
static void font_next(void);static void font_reset(void);static void font_done(void);
static int font_busy;
static int mem_tier;

static const char HOME_HTML[]=
"<html><head><meta charset=\"utf-8\"><title>\xE3\x83\x9B\xE3\x83\xBC\xE3\x83\xA0</title><style>"
"body{margin:0;padding:40px 20px;font-family:sans-serif;background:#f2f2f7;color:#1c1c1e;text-align:center}"
"h1{font-size:30px;margin:0;letter-spacing:1px}p{color:#8e8e93;font-size:13px;margin:6px 0 28px}"
".g{display:flex;flex-wrap:wrap;justify-content:center;gap:12px}"
".g a{display:block;width:96px;padding:16px 0 10px;background:#fff;border-radius:16px;text-decoration:none;color:#1c1c1e;font-size:12px}"
".i{display:block;width:44px;height:44px;line-height:44px;margin:0 auto 8px;border-radius:12px;color:#fff;font-size:20px;font-weight:bold}"
"</style></head><body><h1>Nagisinnra</h1><p>\xE8\xBB\xBD\xE3\x81\x8F\xE3\x81\xA6\xE3\x80\x81\xE3\x81\x99\xE3\x81\x90\xE9\x96\x8B\xE3\x81\x8F</p><div class=g>"
"<a href=\"https://www.google.com/\"><span class=i style=\"background:#4285f4\">G</span>Google</a>"
"<a href=\"https://ja.m.wikipedia.org/\"><span class=i style=\"background:#3a3a3c\">W</span>Wikipedia</a>"
"<a href=\"https://news.yahoo.co.jp/\"><span class=i style=\"background:#ff2d55\">N</span>\xE3\x83\x8B\xE3\x83\xA5\xE3\x83\xBC\xE3\x82\xB9</a>"
"<a href=\"https://github.com/\"><span class=i style=\"background:#24292f\">H</span>GitHub</a>"
"<a href=\"http://frogfind.com/\"><span class=i style=\"background:#34c759\">F</span>FrogFind</a>"
"<a href=\"nagisinnra://history\"><span class=i style=\"background:#ff9500\">R</span>\xE5\xB1\xA5\xE6\xAD\xB4</a>"
"</div></body></html>";

static void setstatus(const char *fmt,...){va_list ap;va_start(ap,fmt);kvsnprintf(status,sizeof status,fmt,ap);va_end(ap);ui_dirty=1;}
static int alloc_all(void){
    if(mem_ok)return 1;
    /* size every buffer from the RAM that is actually free: 3 tiers (about <32 MB, <160 MB, more) */
    int tier=2;mem_tier=tier;
    static const u32 RP[3]={128,512,1536};
    rawpages=RP[tier];
    raw=mem_alloc_pages(rawpages);jsraw=mem_alloc_pages(rawpages);
    js_ws_hook=ws_command;web_img_info=img_info_cb;web_img_draw=img_draw_cb;web_resolve=resolve_cb;
    mem_ok=raw&&jsraw&&tabs_alloc();return mem_ok;
}
void browser_init(void){started=0;loading=0;hist_n=0;hist_pos=-1;url_n=0;urlb[0]=0;scroll=0;}
static void geom(int *vx,int *vy,int *vw,int *vh){*vx=0;*vy=0;*vw=vw_css;*vh=vh_css;}
/* scrolling is in pixels */
static int max_scroll(int vh){int m=(mem_ok&&raw_len)?web_height()-vh:0;return m>0?m:0;}
static char anchor[128];                  /* #fragment still to be scrolled to */
static void apply_anchor(void);
static void url_dec(const char *in,int n,char *out,int cap);
static void relayout(void){
    if(!mem_ok||!raw_len)return;
    int vx,vy,vw,vh;geom(&vx,&vy,&vw,&vh);
    if(loading){need_relayout=1;return;}
    const u8 *src=raw;int len=raw_len;
    if(js_on&&page_is_html&&!view_src){src=jsraw;len=js_len;}
    if(!web_layout(src,len,page_is_html&&!view_src,page_cs,vw,vh)){setstatus("Not enough memory for this page");return;}
    tab_title();
    int maxs=max_scroll(vh);if(scroll>maxs&&!pending_scroll)scroll=maxs;if(scroll<0)scroll=0;
    apply_anchor();
    need_relayout=0;ui_dirty=1;
}
static void set_anchor(const char *url){
    const char *h=strchr(url,'#');anchor[0]=0;
    if(h&&h[1])url_dec(h+1,(int)strlen(h+1),anchor,sizeof anchor);
}
static void apply_anchor(void){
    if(!anchor[0])return;
    int vx,vy,vw,vh;geom(&vx,&vy,&vw,&vh);
    int y=web_anchor_y(anchor),maxs=max_scroll(vh);
    if(y<0){if(!strcmp(anchor,"top"))scroll=0;return;}
    scroll=y>maxs?maxs:y;
}
/* same document apart from the #fragment */
static int same_doc(const char *a,const char *b){
    while(*a&&*a!='#'&&*a==*b){a++;b++;}
    return (!*a||*a=='#')&&(!*b||*b=='#');
}
static void js_run_now(void);static void js_reset(void);static int js_start(void);static void js_after(void);static void js_update(void);static void js_tick(u32 now);
static void go(const char *input,int push);static void css_start(void);
static void set_page(const u8 *src,int n,int is_html,const char *ctype){
    img_drop();
    if(n>RAWCAP-1)n=RAWCAP-1;
    if(src!=raw)memcpy(raw,src,(u32)n);
    raw[n]=0;raw_len=n;page_is_html=is_html;page_cs=html_charset(raw,n,ctype);view_src=0;
    js_reset();js_run_now();
    relayout();
}
static void show_html(const char *html,const char *title){
    (void)title;set_page((const u8*)html,(int)strlen(html),1,NULL);
}
static void show_error(const char *head,const char *detail,const char *url){
    char b[900];
    ksnprintf(b,sizeof b,"<html><head><title>%s</title></head><body><h2>%s</h2><p>%s</p><p>URL: %s</p><hr><p><a href=\"nagisinnra://home\">Home</a></p></body></html>",head,head,detail,url);
    scroll=0;set_page((const u8*)b,(int)strlen(b),1,NULL);
}
/* ---- URL handling ---- */
static void norm_input(const char *in,char *out,int cap){
    while(*in==' ')in++;
    if(!strnicmp(in,"http://",7)||!strnicmp(in,"https://",8)||!strnicmp(in,"file:",5)||!strnicmp(in,"nagisinnra:",11)||!strnicmp(in,"about:",6)||strstr(in,"://")){scpy(out,in,cap);}
    else ksnprintf(out,cap,"http://%s",in);
    int l=(int)strlen(out);while(l>0&&out[l-1]==' ')out[--l]=0;
}
static void resolve(const char *base,const char *ref,char *out,int cap){
    if(!strnicmp(ref,"http://",7)||!strnicmp(ref,"https://",8)||!strnicmp(ref,"nagisinnra:",11)||!strnicmp(ref,"file:",5)||!strnicmp(ref,"about:",6)||!strnicmp(ref,"mailto:",7)||!strnicmp(ref,"javascript:",11)||!strnicmp(ref,"ftp:",4)){scpy(out,ref,cap);return;}
    char origin[200]="",path[300]="/";
    int isfile=!strnicmp(base,"file:",5);
    if(isfile){
        scpy(origin,"file:",sizeof origin);scpy(path,base+5,sizeof path);
    } else {
        const char *p=strstr(base,"://");
        if(!p){scpy(out,ref,cap);return;}
        p+=3;const char *sl=strchr(p,'/');
        int ol=sl?(int)(sl-base):(int)strlen(base);
        if(ol>(int)sizeof origin-1)ol=(int)sizeof origin-1;memcpy(origin,base,(u32)ol);origin[ol]=0;
        scpy(path,sl?sl:"/",sizeof path);
    }
    char *q=strchr(path,'#');if(q)*q=0;
    if(ref[0]=='#'||!ref[0]){ksnprintf(out,cap,"%s%s",origin,path);return;}
    if(ref[0]=='/'&&ref[1]=='/'){ksnprintf(out,cap,"%s%s",!strnicmp(base,"https:",6)?"https:":"http:",ref);return;}
    char np[400];
    if(ref[0]=='/')scpy(np,ref,sizeof np);
    else if(ref[0]=='?'){char *qq=strchr(path,'?');if(qq)*qq=0;ksnprintf(np,sizeof np,"%s%s",path,ref);}
    else{
        char *qq=strchr(path,'?');if(qq)*qq=0;
        char *ls=path;for(char *s=path;*s;s++)if(*s=='/'||*s=='\\')ls=s;
        int dl=(int)(ls-path)+((*ls=='/'||*ls=='\\')?1:0);if(isfile&&dl==0){}
        if(dl>(int)sizeof np-2)dl=(int)sizeof np-2;memcpy(np,path,(u32)dl);np[dl]=0;
        scpy(np+dl,ref,(int)sizeof np-dl);
    }
    /* normalise dot segments (path part only) */
    char qs[300];qs[0]=0;char *qm=strchr(np,'?');if(qm){scpy(qs,qm,sizeof qs);*qm=0;}
    char res[400];int rl=0;const char *s=np;
    while(*s){
        if(*s=='/'){ if(rl==0||res[rl-1]!='/')res[rl++]='/'; s++; }
        char seg[100];int sn=0;while(*s&&*s!='/'&&sn<99)seg[sn++]=*s++;seg[sn]=0;
        if(!strcmp(seg,".")||!seg[0])continue;
        if(!strcmp(seg,"..")){ if(rl>1){rl--;while(rl>0&&res[rl-1]!='/')rl--;} continue; }
        if(rl+sn+1<(int)sizeof res){memcpy(res+rl,seg,(u32)sn);rl+=sn;}
        if(*s=='/'&&rl+1<(int)sizeof res&&res[rl-1]!='/'){res[rl++]='/';s++;}
    }
    if(!rl)res[rl++]='/';res[rl]=0;
    ksnprintf(out,cap,"%s%s%s",origin,res,qs);
}
static void resolve_cb(const char *base,const char *ref,char *out,int cap){resolve(base[0]?base:cur_url,ref,out,cap);}
static void hist_push(const char *u){
    if(hist_pos>=0)hist[hist_pos].scroll=scroll;
    hist_pos++;hist_n=hist_pos+1;
    if(hist_pos>=16){memmove(&hist[0],&hist[1],sizeof(Hist)*15);hist_pos=15;hist_n=16;}
    scpy(hist[hist_pos].url,u,sizeof hist[0].url);hist[hist_pos].scroll=0;
}
static int is_video_path(const char *p){
    int n=0;while(p[n]&&p[n]!='?'&&p[n]!='#')n++;
    static const char *ex[]={".mp4",".m4v",".mov",0};
    for(int i=0;ex[i];i++){int l=(int)strlen(ex[i]);if(n>=l&&!strnicmp(p+n-l,ex[i],(u32)l))return 1;}
    return 0;
}
static void do_fetch(const char *u){
    img_drop();page_secure=0;
    char host[80],path[300];u16 port;
    int r=url_split(u,host,sizeof host,&port,path,sizeof path);
    if(r!=1){loading=0;show_error("Bad address","The address could not be understood.",u);return;}
    if(is_video_path(path)){loading=0;plat_external(u);return;}
    scpy(req_url,u,sizeof req_url);loading=1;last_prog=ms_now();
    http_get(&http,host,port,path,raw,RAWCAP);
    setstatus("Looking up %s ...",host);
}
static void go(const char *input,int push);
static void jump(const char *frag){          /* frag starts with '#' */
    static char u[300],base[300];
    scpy(base,cur_url,sizeof base);char *h=strchr(base,'#');if(h)*h=0;
    ksnprintf(u,sizeof u,"%s%s",base,frag);
    hist_push(u);if(hist_pos>=0)hist[hist_pos].scroll=scroll;
    scpy(cur_url,u,sizeof cur_url);scpy(urlb,u,sizeof urlb);url_n=(int)strlen(urlb);url_cur=url_n;
    set_anchor(u);if(!anchor[0])scroll=0;else apply_anchor();
    ui_dirty=1;
}
static void go(const char *input,int push){
    if(!alloc_all()){setstatus("Out of memory");return;}
    char u[300];norm_input(input,u,sizeof u);
    if(loading){http_cancel(&http);loading=0;}
    css_reset();img_reset();font_reset();js_reset();
    int to_log=!strnicmp(u,"nagisinnra://console",20);
    if(!to_log){js_log_clear();scpy(log_url,u,sizeof log_url);}
    int on_history=!strnicmp(cur_url,"nagisinnra://history",20);
    redirects=0;
    if(push){hist_push(u);set_anchor(u);}else anchor[0]=0;
    scpy(cur_url,u,sizeof cur_url);scpy(urlb,u,sizeof urlb);url_n=(int)strlen(urlb);url_cur=url_n;url_sel=0;
    scroll=push?0:pending_scroll;pending_scroll=0;
    page_secure=0;
    html_forms_reset();
    if(!strnicmp(u,"nagisinnra://send",17)||!strnicmp(u,"nagisinnra://inbox",18)){local_page(u);return;}
    if(to_log){console_page();return;}
    if(!strnicmp(u,"nagisinnra://history",20)){history_page(on_history&&!!strstr(u,"?clear"));return;}
    if(!strnicmp(u,"nagisinnra:",11)||!strnicmp(u,"about:",6)){show_html(HOME_HTML,"home");setstatus("Home");return;}
    if(!strnicmp(u,"mailto:",7)||!strnicmp(u,"javascript:",11)||!strnicmp(u,"ftp:",4)){plat_external(u);return;}
    do_fetch(u);
}
void browser_open_url(const char *u){started=1;go(u,1);ui_dirty=1;}
void browser_home(void){if(!started){started=1;go("nagisinnra://home",1);}}
int browser_busy(void){return loading;}
static void travel(int to){
    hist[hist_pos].scroll=scroll;hist_pos=to;anchor[0]=0;
    const char *u=hist[to].url;
    if((strchr(u,'#')||strchr(cur_url,'#'))&&same_doc(u,cur_url)&&!loading){   /* a jump within the page */
        scpy(cur_url,u,sizeof cur_url);scpy(urlb,u,sizeof urlb);url_n=(int)strlen(urlb);url_cur=url_n;
        scroll=hist[to].scroll;ui_dirty=1;return;
    }
    pending_scroll=hist[to].scroll;go(u,0);
}
static void back(void){ if(hist_pos>0)travel(hist_pos-1); }
static void forward(void){ if(hist_pos+1<hist_n)travel(hist_pos+1); }
static void reload(void){ pending_scroll=scroll;go(cur_url,0); }


/* ================= forms: send / receive ================= */
static char inbox[8][120];static int inbox_n;
static void url_enc(const char *in,char *out,int cap){
    static const char hx[]="0123456789ABCDEF";int o=0;
    for(;*in&&o<cap-4;in++){u8 c=(u8)*in;
        if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c=='~')out[o++]=(char)c;
        else if(c==' ')out[o++]='+';
        else{out[o++]='%';out[o++]=hx[c>>4];out[o++]=hx[c&15];}}
    out[o]=0;
}
static int hexd(int c){return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;}
static void url_dec(const char *in,int n,char *out,int cap){
    int o=0;for(int i=0;i<n&&o<cap-1;i++){
        if(in[i]=='+')out[o++]=' ';
        else if(in[i]=='%'&&i+2<n&&hexd(in[i+1])>=0&&hexd(in[i+2])>=0){out[o++]=(char)(hexd(in[i+1])*16+hexd(in[i+2]));i+=2;}
        else out[o++]=in[i];}
    out[o]=0;
}
static void html_esc(const char *in,char *out,int cap){
    int o=0;for(;*in&&o<cap-7;in++){
        if(*in=='<'){memcpy(out+o,"&lt;",4);o+=4;}else if(*in=='>'){memcpy(out+o,"&gt;",4);o+=4;}
        else if(*in=='&'){memcpy(out+o,"&amp;",5);o+=5;}else out[o++]=*in;}
    out[o]=0;
}
/* nagisinnra://send?msg=...  /  nagisinnra://inbox : local loopback so send/receive works with no network */
static void local_page(const char *u){
    static char b[3000],t[160],e[400];
    const char *q=strchr(u,'?');int o=0;
    o+=ksnprintf(b+o,sizeof b-o,"<html><head><title>Inbox</title></head><body><h1>NAGISINNRA Inbox</h1>");
    if(q&&!strnicmp(u,"nagisinnra://send",17)){
        q++;char got[120];got[0]=0;int gl=0;
        while(*q){
            const char *amp=strchr(q,'&');int n=amp?(int)(amp-q):(int)strlen(q);
            const char *eq=NULL;for(int z=0;z<n;z++)if(q[z]=='='){eq=q+z;break;}
            if(eq){int kl=(int)(eq-q);char k[40];if(kl>39)kl=39;memcpy(k,q,(u32)kl);k[kl]=0;
                url_dec(eq+1,n-kl-1,t,sizeof t);
                if(gl+(int)strlen(k)+(int)strlen(t)+4<(int)sizeof got)gl+=ksnprintf(got+gl,sizeof got-gl,"%s%s=%s",gl?" ":"",k,t);}
            q+=n;if(*q=='&')q++;
        }
        if(got[0]){scpy(inbox[inbox_n&7],got,120);inbox_n++;html_esc(got,e,sizeof e);
            o+=ksnprintf(b+o,sizeof b-o,"<p>Sent (and received by this OS): <b>%s</b></p>",e);}
    }
    o+=ksnprintf(b+o,sizeof b-o,"<h2>Messages (%d)</h2><ul>",inbox_n);
    int cnt=inbox_n<8?inbox_n:8;
    for(int i=0;i<cnt;i++){html_esc(inbox[(inbox_n-1-i)&7],e,sizeof e);o+=ksnprintf(b+o,sizeof b-o,"<li>%s</li>",e);}
    o+=ksnprintf(b+o,sizeof b-o,"</ul><form action=\"nagisinnra://send\"><p><input type=\"text\" name=\"msg\" value=\"\"> <input type=\"submit\" value=\"Send\"></p></form><p><a href=\"nagisinnra://home\">Home</a></p></body></html>");
    scroll=0;set_page((const u8*)b,(int)strlen(b),1,NULL);setstatus("Inbox: %d message(s)",inbox_n);
}
/* nagisinnra://console : what the last page's scripts printed and where they failed */
static void console_page(void){
    static char b[24000],e[1200];char kind;int times,o=0,n=js_log_count();
    html_esc(log_url,e,sizeof e);
    o+=ksnprintf(b+o,sizeof b-o,"<html><head><meta charset=\"utf-8\"><title>JS console</title></head><body><h2>JavaScript \xE3\x82\xA8\xE3\x83\xA9\xE3\x83\xBC: %d</h2><p>%s</p><hr>",js_log_errors(),e);
    if(!n)o+=ksnprintf(b+o,sizeof b-o,"<p>No errors or messages.</p>");
    for(int i=0;i<n&&o<(int)sizeof b-1500;i++){
        const char *m=js_log_get(i,&kind,&times);html_esc(m,e,sizeof e);
        o+=ksnprintf(b+o,sizeof b-o,"<p><font color=\"%s\"><b>[%s]</b> %s</font>",kind=='E'?"#c00000":kind=='W'?"#a06000":"#303030",kind=='E'?"error":kind=='W'?"warn":"log",e);
        if(times>1)o+=ksnprintf(b+o,sizeof b-o," (x%d)",times);
        o+=ksnprintf(b+o,sizeof b-o,"</p>");
    }
    o+=ksnprintf(b+o,sizeof b-o,"</body></html>");
    scroll=0;set_page((const u8*)b,o,1,NULL);setstatus("JS console: %d error(s)",js_log_errors());
}
static void submit_form(int btn){
    int fm=hfield[btn].form;char act[220],url[300],enc[300],qs[300];int ql=0;
    if(fm<0||fm>=hnforms)return;
    if(hform[fm].action[0])resolve(cur_url,hform[fm].action,act,sizeof act);else scpy(act,cur_url,sizeof act);
    char *qm=strchr(act,'?');if(qm)*qm=0;char *hh=strchr(act,'#');if(hh)*hh=0;
    qs[0]=0;
    for(int i=0;i<hnfields;i++){
        HField *f=&hfield[i];if(f->form!=fm||!f->name[0])continue;
        if(f->type==HF_SUBMIT&&i!=btn)continue;
        if(f->type==HF_CHECK&&!f->checked)continue;
        url_enc(f->name,enc,sizeof enc);if(ql+(int)strlen(enc)+2>=(int)sizeof qs)break;
        ql+=ksnprintf(qs+ql,sizeof qs-ql,"%s%s=",ql?"&":"",enc);
        url_enc(f->val[0]||f->type!=HF_CHECK?f->val:"on",enc,sizeof enc);
        if(ql+(int)strlen(enc)+2>=(int)sizeof qs)break;
        ql+=ksnprintf(qs+ql,sizeof qs-ql,"%s",enc);
    }
    ksnprintf(url,sizeof url,"%s%s%s",act,qs[0]?"?":"",qs);
    html_focus=-1;go(url,1);
    if(hform[fm].post&&loading)setstatus("POST is sent as GET: %s",url);
}
static void field_click(const char *l){
    int idx=l[2]?katoi(l+2):0;if(idx<0||idx>=hnfields)return;
    HField *f=&hfield[idx];
    if(l[1]=='S'){submit_form(idx);return;}
    if(f->type==HF_CHECK){f->checked=(u8)!f->checked;f->edited=1;relayout();return;}
    html_focus=idx;relayout();
}
static void field_changed(HField *f){
    f->edited=1;int nid=f->nid;relayout();
    if(js_page_live()&&nid){js_page_input(nid,f->val,-1,0);js_after();}
}
static int field_key(Key *k){
    if(html_focus<0||html_focus>=hnfields)return 0;
    HField *f=&hfield[html_focus];int n=(int)strlen(f->val);
    if(k->sc==K_ESC){html_focus=-1;relayout();return 1;}
    if(k->ch=='\n'){
        int fm=f->form;int btn=-1;
        for(int i=0;i<hnfields;i++)if(hfield[i].form==fm&&hfield[i].type==HF_SUBMIT){btn=i;break;}
        if(btn<0){for(int i=0;i<hnfields;i++)if(hfield[i].form==fm){btn=i;break;}}   /* no button: submit without a button name */
        if(btn>=0){ int nid=f->nid,bn=btn>=0&&btn<hnfields?hfield[btn].nid:0;
            if(js_page_live()&&nid){ char cur[300];scpy(cur,cur_url,sizeof cur);
                int stop=js_page_key(nid,"Enter");js_page_input(nid,0,-1,1);if(!stop)stop=js_page_submit(nid);js_after();
                if(stop||strcmp(cur,cur_url))return 1;
                for(btn=0;btn<hnfields&&hfield[btn].nid!=bn;btn++);if(btn>=hnfields)return 1; }
            submit_form(btn); }return 1;}
    if(k->ch==8){if(n>0){n--;while(n>0&&CONT(f->val[n]))n--;f->val[n]=0;field_changed(f);}return 1;}
    if(k->ch=='\t'){for(int s=1;s<=hnfields;s++){int j=(html_focus+s)%hnfields;if(hfield[j].type==HF_TEXT||hfield[j].type==HF_PASS){html_focus=j;break;}}relayout();return 1;}
    if(k->ch>=32&&k->ch<127){if(n<(int)sizeof f->val-2){f->val[n]=(char)k->ch;f->val[n+1]=0;field_changed(f);}return 1;}
    return 0;
}
static int looks_html(const u8 *b,int n){
    int m=n<512?n:512;
    for(int i=0;i+4<m;i++)
        if(b[i]=='<'&&(!strnicmp((const char*)b+i,"<html",5)||!strnicmp((const char*)b+i,"<!doc",5)||!strnicmp((const char*)b+i,"<head",5)||!strnicmp((const char*)b+i,"<body",5)||!strnicmp((const char*)b+i,"<div",4)))return 1;
    return 0;
}

/* ================= external stylesheets (<link rel=stylesheet>, @import) ================= */
#define CSSMAX 40
#define CSSFILE (1024*1024)
#define CSSACC (4096*1024)
static u8 *cssbuf,*cssacc;static int css_acc_len,css_n,css_i,css_busy,css_redir;
typedef char CssUrl[300];static CssUrl *css_url;   /* heap: kernel BSS is full */
static int css_alloc(void){
    if(!cssbuf)cssbuf=mem_alloc_pages(CSSFILE/4096);
    if(!cssacc)cssacc=mem_alloc_pages(CSSACC/4096);
    if(!css_url)css_url=mem_alloc_pages((CSSMAX*300+4095)/4096);
    return cssbuf&&cssacc&&css_url;
}
static void css_reset(void){
    if(css_busy){http_cancel(&http);css_busy=0;}
    css_n=0;css_i=0;css_acc_len=0;ext_css=0;ext_css_len=0;
}
/* value of attribute `name` inside a tag's attribute text (no NUL needed: a,al) */
static int tag_attr(const char *a,int al,const char *name,char *out,int cap){
    int nl=(int)strlen(name);out[0]=0;
    for(int i=0;i+nl<al;i++){
        if(i>0&&a[i-1]!=' '&&a[i-1]!='\t'&&a[i-1]!='\n'&&a[i-1]!='\r'&&a[i-1]!='"'&&a[i-1]!='\'')continue;
        if(strnicmp(a+i,name,(u32)nl))continue;
        int j=i+nl;while(j<al&&a[j]==' ')j++;
        if(j>=al||a[j]!='=')continue;
        j++;while(j<al&&a[j]==' ')j++;
        char q=0;if(j<al&&(a[j]=='"'||a[j]=='\'')){q=a[j];j++;}
        int o=0;
        while(j<al&&(q?a[j]!=q:(a[j]!=' '&&a[j]!='>'&&a[j]!='\t'&&a[j]!='\n'&&a[j]!='\r'))){if(o<cap-1)out[o++]=a[j];j++;}
        out[o]=0;return 1;
    }
    return 0;
}
static void css_add(const char *base,const char *ref){
    if(css_n>=CSSMAX||!ref[0])return;
    if(!strnicmp(ref,"data:",5)||!strnicmp(ref,"javascript:",11))return;
    char u[300];resolve(base,ref,u,sizeof u);
    if(strnicmp(u,"http://",7)&&strnicmp(u,"https://",8))return;
    for(int k=0;k<css_n;k++)if(!strcmp(css_url[k],u))return;
    scpy(css_url[css_n++],u,sizeof css_url[0]);
}
/* collect stylesheet links from the page source, in document order */
static void css_scan(const u8 *src,int n){
    for(int i=0;i+6<n&&css_n<CSSMAX;i++){
        if(src[i]!='<')continue;
        if(!strnicmp((const char*)src+i,"<!--",4)){int j=i+4;while(j+2<n&&!(src[j]=='-'&&src[j+1]=='-'&&src[j+2]=='>'))j++;i=j+2;continue;}
        if(strnicmp((const char*)src+i,"<link",5)||(src[i+5]!=' '&&src[i+5]!='\n'&&src[i+5]!='\t'&&src[i+5]!='\r'))continue;
        int j=i+5;char q=0;while(j<n){char c=(char)src[j];if(q){if(c==q)q=0;}else if(c=='"'||c=='\'')q=c;else if(c=='>')break;j++;}
        const char *a=(const char*)src+i+5;int al=j-(i+5);
        char rel[48],href[300],med[40],as[16];
        tag_attr(a,al,"rel",rel,sizeof rel);
        int isss=stristr(rel,"stylesheet")!=NULL;
        if(!isss&&stristr(rel,"preload")){tag_attr(a,al,"as",as,sizeof as);isss=!stricmp(as,"style");}
        if(isss&&stristr(rel,"alternate"))isss=0;
        if(isss){
            if(tag_attr(a,al,"media",med,sizeof med)&&med[0]){
                if((stristr(med,"print")&&!stristr(med,"screen")&&!stristr(med,"all"))||stristr(med,"dark")||stristr(med,"speech"))isss=0;
                else{ char m2[44];scpy(m2,"@media ",sizeof m2);scpy(m2+7,med,(int)sizeof m2-7);
                      
                      const char *mw=stristr(med,"max-width:");if(mw){int v=katoi(mw+10);if(v&&v<vw_css)isss=0;}
                      mw=stristr(med,"min-width:");if(mw){int v=katoi(mw+10);if(v>vw_css)isss=0;} }
            }
            if(isss&&tag_attr(a,al,"href",href,sizeof href))css_add(cur_url,href);
        }
        i=j;
    }
}
/* @import "x.css"; / @import url(x.css);  found in a fetched stylesheet */
static void css_imports(const u8 *c,int n,const char *base){
    for(int i=0;i+8<n&&i<16384;i++){
        if(c[i]!='@')continue;
        if(strnicmp((const char*)c+i,"@import",7))continue;
        int j=i+7;while(j<n&&c[j]==' ')j++;
        if(j+4<n&&!strnicmp((const char*)c+j,"url(",4))j+=4;
        while(j<n&&(c[j]==' '||c[j]=='"'||c[j]=='\''))j++;
        char r[300];int o=0;
        while(j<n&&c[j]!='"'&&c[j]!='\''&&c[j]!=')'&&c[j]!=';'&&c[j]!=' '){if(o<299)r[o++]=(char)c[j];j++;}
        r[o]=0;
        int k=j;while(k<n&&c[k]!=';'&&k-j<120)k++;   /* media list after the url: skip print-only imports */
        int skip=0;for(int m=j;m+5<k;m++)if(!strnicmp((const char*)c+m,"print",5)){skip=1;break;}
        if(!skip)css_add(base,r);
    }
}
static void css_finish(int more){
    css_busy=0;
    if(css_acc_len>0){
        ext_css=(const char*)cssacc;ext_css_len=css_acc_len;
        relayout();
        setstatus("Done: %d stylesheet(s) applied (%d bytes CSS)",css_n,css_acc_len);
    } else setstatus("Done (no stylesheet could be loaded)");
    ui_dirty=1;
    if(more)font_next();   /* then web fonts, then images */
}
static void css_next(void){
    char host[80],path[300];u16 port;
    while(css_i<css_n){
        if(url_split(css_url[css_i],host,sizeof host,&port,path,sizeof path)==1){
            css_redir=0;css_busy=1;last_prog=ms_now();
            http_get(&http,host,port,path,cssbuf,CSSFILE);
            setstatus("Loading stylesheet %d/%d: %s ...",css_i+1,css_n,host);
            return;
        }
        css_i++;
    }
    css_finish(1);
}
static void css_start(void){
    if(!css_alloc()){font_next();return;}
    css_n=0;css_i=0;css_acc_len=0;ext_css=0;ext_css_len=0;
    css_scan(raw,raw_len);
    if(css_n)css_next();else font_next();
}
static void css_done(void){
    Http *h=&http;
    if(h->status>=300&&h->status<400&&h->location[0]&&css_redir<4){
        char nu[300];resolve(css_url[css_i],h->location,nu,sizeof nu);
        scpy(css_url[css_i],nu,sizeof css_url[0]);css_redir++;
        char host[80],path[300];u16 port;
        if(url_split(nu,host,sizeof host,&port,path,sizeof path)==1){http_get(&http,host,port,path,cssbuf,CSSFILE);return;}
    }
    int n=h->len;if(n>=CSSFILE)n=CSSFILE-1;if(n<0)n=0;
    if(h->status>=200&&h->status<300&&n>0){
        cssbuf[n]=0;
        int off=0;if(n>=3&&cssbuf[0]==0xEF&&cssbuf[1]==0xBB&&cssbuf[2]==0xBF)off=3;   /* UTF-8 BOM */
        if(!strnicmp(h->ctype,"text/html",9)){}   /* error page served as 200: ignore */
        else{
            css_imports(cssbuf+off,n-off,css_url[css_i]);
            if(css_acc_len+(n-off)+340<CSSACC){
                css_acc_len+=ksnprintf((char*)cssacc+css_acc_len,330,"@-nagi-base \"%s\";\n",css_url[css_i]);
                memcpy(cssacc+css_acc_len,cssbuf+off,(u32)(n-off));css_acc_len+=n-off;cssacc[css_acc_len++]='\n';}
        }
    }
    css_i++;css_next();
}

/* ================= web fonts (@font-face) ================= */
#define FONTMAX 20
static u8 *fontbuf;static u32 fontbuf_cap;static WebFont font_cur;static char font_url[300];static int font_redir,font_n,font_ok;
static u32 font_seen[FONTMAX];
static u32 font_key(const WebFont *f){
    u32 h=5381;for(const char *p=f->url;*p;p++)h=h*33+(u8)*p;
    for(const char *p=f->family;*p;p++)h=h*33+(u8)*p;
    return h*33+(u32)f->weight+(u32)f->italic*7919u;
}
static void font_reset(void){
    if(font_busy){http_cancel(&http);font_busy=0;}
    font_n=0;font_ok=0;font_web_reset();
}
static int font_get(const char *u){
    char host[80],path[300];u16 port;
    if(url_split(u,host,sizeof host,&port,path,sizeof path)!=1)return 0;
    font_busy=1;last_prog=ms_now();scpy(font_url,u,sizeof font_url);
    http_get(&http,host,port,path,fontbuf,(int)fontbuf_cap);
    setstatus("Loading font %s ...",font_cur.family);
    return 1;
}
/* fetch the next face the page asks for; when none is left go on with the images */
static void font_next(void){
    font_busy=0;
    for(int i=0;i<web_nfonts()&&font_n<FONTMAX;i++){
        const WebFont *f=web_font(i);
        u32 k=font_key(f);int seen=0;for(int j=0;j<font_n;j++)if(font_seen[j]==k)seen=1;
        if(seen)continue;
        if(strnicmp(f->url,"http://",7)&&strnicmp(f->url,"https://",8))continue;
        if(!fontbuf){static const u32 FB[3]={1u<<20,3u<<20,6u<<20};fontbuf_cap=FB[mem_tier];fontbuf=mem_alloc_pages(fontbuf_cap/4096);}
        if(!fontbuf)break;
        font_seen[font_n++]=k;font_cur=*f;font_redir=0;
        if(font_get(font_cur.url))return;
    }
    if(font_ok){font_ok=0;relayout();setstatus("Done: web fonts applied");}
    img_next();
}
static void font_done(void){
    Http *h=&http;
    if(h->status>=300&&h->status<400&&h->location[0]&&font_redir<4){
        char nu[300];resolve(font_url,h->location,nu,sizeof nu);font_redir++;
        if(font_get(nu))return;
    }
    if(h->status>=200&&h->status<300&&h->len>12&&!h->truncated
       &&font_web_add(font_cur.family,font_cur.weight,font_cur.italic,fontbuf,(u32)h->len,font_cur.ranges,font_cur.nranges))font_ok++;
    font_next();
}

/* ================= images =================
   The layout engine lists the image addresses of the page.  After stylesheets and fonts the browser fetches
   them one after another (same single HTTP client), decodes them (PNG/GIF/JPEG) and caches them by absolute URL. */
#define IMGMAX 64
typedef struct{u8 state;u16 nw,nh,vw,vh;u16 *px,*vpx;}ImgEnt;   /* state: 0 loading/queued, 1 ready, 2 failed */
static ImgEnt *imgs;static char (*img_url)[300];static int img_n,img_busy,img_cur,img_redir,img_ok,img_bad;
static u8 *imgbuf;static u32 imgbuf_cap,img_bytes,img_budget,img_relayout_due;static char img_fetch_url[300];
static int img_alloc(void){
    static const u32 IF[3]={512u*1024,2048u*1024,4096u*1024},IB[3]={4u<<20,24u<<20,96u<<20};
    if(!imgs){imgs=mem_alloc_pages((IMGMAX*sizeof(ImgEnt)+4095)/4096);if(imgs)memset(imgs,0,IMGMAX*sizeof(ImgEnt));}
    if(!img_url)img_url=mem_alloc_pages((IMGMAX*300+4095)/4096);
    if(!imgbuf){imgbuf_cap=IF[mem_tier];imgbuf=mem_alloc_pages(imgbuf_cap/4096);}
    img_budget=IB[mem_tier];
    return imgs&&img_url&&imgbuf;
}
static u32 img_pgs(int w,int h){return ((u32)w*(u32)h*2+4095)&~4095u;}
static void img_free_ent(ImgEnt *e){
    if(e->px){png_free(e->px,e->nw,e->nh);img_bytes-=img_pgs(e->nw,e->nh);e->px=0;}
    if(e->vpx){mem_free_pages(e->vpx,img_pgs(e->vw,e->vh)/4096);img_bytes-=img_pgs(e->vw,e->vh);e->vpx=0;}
}
static void img_reset(void){
    if(img_busy){http_cancel(&http);img_busy=0;}
    for(int i=0;i<img_n;i++)img_free_ent(&imgs[i]);
    img_n=0;img_bytes=0;img_relayout_due=0;img_ok=0;img_bad=0;
}
static int img_find(const char *u){for(int i=0;i<img_n;i++)if(!strcmp(img_url[i],u))return i;return -1;}
static void img_key(const char *src,char *out);static int data_bytes(const char *s,u8 *buf,int cap);static int img_store(ImgEnt *e,const u8 *d,int n);
/* hook for html.c: how does this image look right now? 0 unknown/loading, 1 loaded (size), 2 failed */
static int img_info_cb(const char *src,int *w,int *h){
    static char u[300];
    if(!img_n)return 0;
    img_key(src,u);
    int i=img_find(u);if(i<0)return 0;
    if(imgs[i].state==1){*w=imgs[i].nw;*h=imgs[i].nh;return 1;}
    return imgs[i].state==2?2:0;
}
static void img_finish(void){
    if(img_relayout_due){img_relayout_due=0;relayout();}
    setstatus("Done: %d of %d image(s) loaded%s",img_ok,img_n,img_n>=IMGMAX?" (limit reached)":"");
    ui_dirty=1;
}
static void img_next(void){
    img_busy=0;
    if(!mem_ok||!raw_len||!web_nimages()||!img_alloc())return;
    for(int k=0;k<web_nimages();k++){
        const char *src=web_image_src(k);char u[300];img_key(src,u);
        int data=!strncmp(u,"data:",5);
        if(!data&&strnicmp(u,"http://",7)&&strnicmp(u,"https://",8))continue;
        if(img_find(u)>=0)continue;
        if(img_n>=IMGMAX)break;
        char host[80],path[300];u16 port;
        int i=img_n++;ImgEnt *e=&imgs[i];memset(e,0,sizeof *e);scpy(img_url[i],u,300);
        if(data){
            int n=data_bytes(src,imgbuf,(int)imgbuf_cap);
            if(n&&img_store(e,imgbuf,n)){e->state=1;img_ok++;}else{e->state=2;img_bad++;}
            if(!img_relayout_due)img_relayout_due=ms_now()+50;
            continue;
        }
        if(url_split(u,host,sizeof host,&port,path,sizeof path)!=1){e->state=2;img_bad++;continue;}
        img_cur=i;img_redir=0;img_busy=1;last_prog=ms_now();
        scpy(img_fetch_url,u,sizeof img_fetch_url);
        http_get(&http,host,port,path,imgbuf,(int)imgbuf_cap);
        setstatus("Loading image %d: %s ...",i+1,host);
        return;
    }
    if(img_n>0)img_finish();
}
static int any_image(const u8 *d,int n){return n>8&&(png_check(d,n)||gif_check(d,n)||jpg_check(d,n)||webp_check(d,n));}
static int any_decode(const u8 *d,int n,u16 **px,int *w,int *h){
    return png_check(d,n)?png_decode(d,n,px,w,h):gif_check(d,n)?gif_decode(d,n,px,w,h):webp_check(d,n)?webp_decode(d,n,px,w,h):jpg_decode(d,n,px,w,h);
}
/* cache key of an image reference: the absolute URL, or a digest for data: (which can be very long) */
static void img_key(const char *src,char *out){
    if(strnicmp(src,"data:",5)){resolve(cur_url,src,out,300);return;}
    u32 v=2166136261u,n=0;while(src[n]){v=(v^(u8)src[n])*16777619u;n++;}
    ksnprintf(out,300,"data:%x:%u",v,n);
}
/* data:image/...;base64 -> bytes in buf */
static int data_bytes(const char *s,u8 *buf,int cap){
    const char *c=strchr(s,',');if(!c||c-s<7||strnicmp(c-7,";base64",7))return 0;
    u32 acc=0;int bits=0,n=0;
    for(c++;*c&&*c!='=';c++){
        int k=*c,v=k>='A'&&k<='Z'?k-'A':k>='a'&&k<='z'?k-'a'+26:k>='0'&&k<='9'?k-'0'+52:k=='+'?62:k=='/'?63:-1;
        if(v<0)continue;
        acc=(acc<<6)|(u32)v;bits+=6;
        if(bits>=8){bits-=8;if(n>=cap)return 0;buf[n++]=(u8)(acc>>bits);}
    }
    return n;
}
static int img_store(ImgEnt *e,const u8 *d,int n){
    u16 *px=0;int w=0,h=0;
    if(!any_image(d,n)||any_decode(d,n,&px,&w,&h)||!px)return 0;
    if(w>0&&h>0&&w<=8192&&h<=8192&&img_bytes+img_pgs(w,h)<=img_budget){e->px=px;e->nw=(u16)w;e->nh=(u16)h;img_bytes+=img_pgs(w,h);return 1;}
    png_free(px,w,h);return 0;
}
static void img_done(void){
    Http *h=&http;ImgEnt *e=&imgs[img_cur];
    if(h->status>=300&&h->status<400&&h->location[0]&&img_redir<4){
        char nu[300];resolve(img_fetch_url,h->location,nu,sizeof nu);
        char host[80],path[300];u16 port;
        if(url_split(nu,host,sizeof host,&port,path,sizeof path)==1){
            img_redir++;scpy(img_fetch_url,nu,sizeof img_fetch_url);
            http_get(&http,host,port,path,imgbuf,(int)imgbuf_cap);return;
        }
    }
    int ok=0;
    if(h->status>=200&&h->status<300&&h->len>8&&!h->truncated)ok=img_store(e,imgbuf,h->len);
    e->state=ok?1:2;if(ok)img_ok++;else img_bad++;
    if(!img_relayout_due)img_relayout_due=ms_now()+350;
    ui_dirty=1;
    img_next();
}
static void img_stop(void){
    if(!img_busy)return;
    http_cancel(&http);img_busy=0;
    if(img_cur<img_n&&imgs[img_cur].state==0){imgs[img_cur].state=2;img_bad++;}
    if(img_relayout_due){img_relayout_due=0;relayout();}
}
/* area-average scale (nearest where enlarging) of an RGB565 bitmap */
static u16 *img_scale(const u16 *src,int sw,int sh,int dw,int dh){
    u16 *d=mem_alloc_pages(img_pgs(dw,dh)/4096);if(!d)return 0;
    for(int dy=0;dy<dh;dy++){
        int y0=dy*sh/dh,y1=(dy+1)*sh/dh;if(y1<=y0)y1=y0+1;if(y1>sh)y1=sh;
        for(int dx=0;dx<dw;dx++){
            int x0=dx*sw/dw,x1=(dx+1)*sw/dw;if(x1<=x0)x1=x0+1;if(x1>sw)x1=sw;
            u32 cnt=(u32)(x1-x0)*(u32)(y1-y0);
            if(cnt==1){d[dy*dw+dx]=src[y0*sw+x0];continue;}
            u32 r=0,g=0,b=0;
            for(int yy=y0;yy<y1;yy++){const u16 *row=src+yy*sw;for(int xx=x0;xx<x1;xx++){u16 c=row[xx];r+=c>>11;g+=(c>>5)&63;b+=c&31;}}
            d[dy*dw+dx]=(u16)(((r/cnt)<<11)|((g/cnt)<<5)|(b/cnt));
        }
    }
    return d;
}
static int img_view(ImgEnt *e,int w,int h){
    if(e->vpx&&e->vw==w&&e->vh==h)return 1;
    if(e->vpx){mem_free_pages(e->vpx,img_pgs(e->vw,e->vh)/4096);img_bytes-=img_pgs(e->vw,e->vh);e->vpx=0;}
    u16 *v=img_scale(e->px,e->nw,e->nh,w,h);if(!v)return 0;
    e->vpx=v;e->vw=(u16)w;e->vh=(u16)h;img_bytes+=img_pgs(w,h);return 1;
}
static int img_draw_cb(const char *src,int x,int y,int w,int h){
    static char u[300];
    if(!img_n||w<1||h<1)return 0;
    img_key(src,u);
    int i=img_find(u);if(i<0||imgs[i].state!=1||!imgs[i].px)return 0;
    ImgEnt *e=&imgs[i];
    {int X=SC(x),Y=SC(y);w=SC(x+w)-X;h=SC(y+h)-Y;x=X;y=Y;}
    if(w<1||h<1)return 0;
    if(w==e->nw&&h==e->nh){blit565(x,y,w,h,e->px);return 1;}
    if((u32)w*(u32)h<=1200000u&&img_view(e,w,h)){blit565(x,y,w,h,e->vpx);return 1;}
    int keep_sc=gfx_sc;gfx_sc=256;int cx,cy,cw,ch;gfx_get_clip(&cx,&cy,&cw,&ch);gfx_sc=keep_sc;       /* very large: sample straight from the source */
    for(int yy=y<cy?cy:y;yy<y+h&&yy<cy+ch;yy++){
        const u16 *row=e->px+((yy-y)*e->nh/h)*e->nw;
        for(int xx=x<cx?cx:x;xx<x+w&&xx<cx+cw;xx++)drawbuf[yy*SW+xx]=row[(xx-x)*e->nw/w];
    }
    return 1;
}
static int ws_command(int op,int id,const unsigned char *d,int len){return 0;}
/* browser_js.h - the live page: external scripts, events, timers and fetch (included by browser.c) */
static void ws_reset(void){}
#define JSSRC_MAX 64
static Http jhttp;
static u8 *jbuf; static int jused,jmode,jn,ji,jredir,jdl_id;   /* jmode 1 = loading scripts, 2 = a fetch() in flight */
static struct { char src[300],url[300]; int off,len; } jsrc[JSSRC_MAX];
static char jurl[300],jreq[2400]; static u32 jlast,jstart;
static int JSBUF;                  /* script buffer: 4 MB, or 512 KB when memory is short */
static int jalloc(void){
    if(jbuf)return 1;
    JSBUF=4096*1024; jbuf=mem_alloc_pages(JSBUF/4096);
    if(!jbuf){ JSBUF=512*1024; jbuf=mem_alloc_pages(JSBUF/4096); }
    return jbuf!=0;
}
static const char *js_loader(const char *src,int *len){
    for(int i=0;i<jn;i++)if((!strcmp(jsrc[i].src,src)||!strcmp(jsrc[i].url,src))&&jsrc[i].len>0){*len=jsrc[i].len;return (const char*)jbuf+jsrc[i].off;}
    return 0;
}
static void js_reset(void){
    if(jmode){http_cancel(&jhttp);jmode=0;}
    ws_reset();js_page_close();js_on=0;jn=ji=jused=0;web_canvas_reset();
}
static void js_force_layout(int len){js_len=len;js_on=1;relayout();}
static int js_rect(int nid,int *o){if(!web_rect(nid,o))return 0;o[1]-=scroll;return 1;}
static int js_canvas(int nid,int w,int h,int op,const char *path,const char *style,int num){
    ui_dirty=1;int keep=gfx_sc;gfx_sc=256;int r=web_canvas(nid,w,h,op,path,style,num);gfx_sc=keep;return r;}
static u32 js_sig,js_sig_len,js_next_layout;
static void js_update(void){     /* a script changed the DOM: serialise and lay out again, keeping the focused field */
    if(!js_page_live()||view_src||(js_on&&!TIME_AFTER(ms_now(),js_next_layout))||!js_page_dirty())return;
    int fnid=html_focus>=0&&html_focus<hnfields?hfield[html_focus].nid:0;
    int r=js_page_serialize(jsraw,RAWCAP);if(r<0)return;
    u32 sig=2166136261u;for(int i=0;i<r;i++)sig=(sig^jsraw[i])*16777619u;
    if(js_on&&sig==js_sig&&(u32)r==js_sig_len)return;          /* same document: nothing to redo */
    js_sig=sig;js_sig_len=(u32)r;
    u32 t0=ms_now();
    js_len=r;js_on=1;jlast=t0;html_forms_reset();relayout();
    if(fnid)for(int i=0;i<hnfields;i++)if(hfield[i].nid==fnid){html_focus=i;relayout();break;}
    if(!loading&&!css_busy&&!font_busy&&!img_busy&&!jmode)img_next();
    u32 t1=ms_now();js_next_layout=t1+(t1-t0);
    ui_dirty=1;
}
static void js_log_fail(const char *what,const char *url,int status){
    char m[220];if(status)ksnprintf(m,sizeof m,"%s (status %d): %s",what,status,url);else ksnprintf(m,sizeof m,"%s: %s",what,url);
    js_log_add('E',m);
}
static void js_after(void){      /* after any script ran: messages, navigation, redraw */
    const char *a=js_page_alert();if(a)setstatus("alert: %s",a);
    const char *nav=js_page_nav();
    if(nav){
        static char nu[300];static u32 last_nav;static int burst;
        resolve(cur_url,nav,nu,sizeof nu);
        u32 now=ms_now();if(now-last_nav<2000)burst++;else burst=0;last_nav=now;
        if(burst>5){setstatus("Stopped a script that kept reloading the page");return;}
        if(strnicmp(nu,"file:",5)||!strnicmp(cur_url,"file:",5))go(nu,1);
        return;
    }
    js_update();
}
static void js_run_now(void){
    js_on=0;
    if(!js_enabled||!page_is_html||!jsraw||raw_len<=0)return;
    int vx,vy,vw,vh;geom(&vx,&vy,&vw,&vh);
    js_host_layout=js_force_layout;js_host_rect=js_rect;js_host_canvas=js_canvas;
    int r=js_page_open(raw,raw_len,jsraw,RAWCAP,cur_url,js_loader,vw,vh);
    if(r>=0){js_len=r;js_on=1;html_forms_reset();}
}
static void js_ready(void){      /* all external scripts are here */
    jmode=0;js_run_now();relayout();css_start();js_after();
}
static int js_get(const char *url,u8 *buf,int cap){
    char host[80],path[300];u16 port;
    if(url_split(url,host,sizeof host,&port,path,sizeof path)!=1)return 0;
    http_get(&jhttp,host,port,path,buf,cap);return 1;
}
/* queue the chunks a module imports: from"./x.js", import "./x.js", import("./x.js") */
static void js_scan_imports(const u8 *s,int n,const char *base){
    for(int i=0;i+8<n&&jn<JSSRC_MAX;i++){
        int p;
        if(s[i]=='f'&&!strncmp((const char*)s+i,"from",4))p=i+4;
        else if(s[i]=='i'&&!strncmp((const char*)s+i,"import",6))p=i+6;
        else continue;
        while(p<n&&(s[p]==' '||s[p]=='('))p++;
        if(p>=n||(s[p]!='"'&&s[p]!='\''))continue;
        char q=(char)s[p++],ref[300];int o=0;
        while(p<n&&s[p]!=(u8)q&&s[p]!='\n'&&o<299)ref[o++]=(char)s[p++];
        ref[o]=0;
        if(p>=n||s[p]!=(u8)q||(ref[0]!='.'&&ref[0]!='/'&&strncmp(ref,"http",4))||(!strstr(ref,".js")&&!strstr(ref,".mjs")))continue;
        resolve(base,ref,jsrc[jn].url,300);
        int dup=0;for(int k=0;k<jn;k++)if(!strcmp(jsrc[k].url,jsrc[jn].url)){dup=1;break;}
        if(dup||(strnicmp(jsrc[jn].url,"http://",7)&&strnicmp(jsrc[jn].url,"https://",8)))continue;
        scpy(jsrc[jn].src,jsrc[jn].url,300);jsrc[jn].len=0;jn++;
    }
}
static void js_next_script(void){
    for(;ji<jn;ji++){
        if(jused<JSBUF-4096){
            jredir=0;scpy(jurl,jsrc[ji].url,sizeof jurl);
            if(js_get(jurl,jbuf+jused,JSBUF-jused)){jmode=1;jstart=ms_now();setstatus("Loading script %d/%d ...",ji+1,jn);return;}
        }
    }
    js_ready();
}
/* returns 1 when external scripts are being fetched first (js_ready continues) */
static int js_start(void){
    jn=ji=jused=0;
    if(!js_enabled)return 0;
    for(int i=0;i+8<raw_len&&jn<JSSRC_MAX;i++){
        if(raw[i]!='<'||strnicmp((const char*)raw+i,"<script",7))continue;
        int e=i+7;while(e<raw_len&&raw[e]!='>')e++;
        for(int k=i+7;k+4<e;k++){
            if((raw[k-1]!=' '&&raw[k-1]!='\n'&&raw[k-1]!='\t'&&raw[k-1]!='\r'&&raw[k-1]!='"'&&raw[k-1]!='\'')||strnicmp((const char*)raw+k,"src",3))continue;
            int p=k+3;while(p<e&&raw[p]==' ')p++;if(p>=e||raw[p]!='=')continue;p++;while(p<e&&raw[p]==' ')p++;
            char q=raw[p]=='"'||raw[p]=='\''?(char)raw[p++]:0;
            int o=0;while(p<e&&(q?raw[p]!=q:raw[p]!=' ')){
                if(o<299)jsrc[jn].src[o++]=(char)raw[p];
                if(raw[p]=='&'&&!strnicmp((const char*)raw+p,"&amp;",5))p+=4;
                p++;}
            jsrc[jn].src[o]=0;jsrc[jn].len=0;
            if(o){resolve(cur_url,jsrc[jn].src,jsrc[jn].url,300);
                if(!strnicmp(jsrc[jn].url,"http://",7)||!strnicmp(jsrc[jn].url,"https://",8))jn++;}
            break;
        }
        i=e;
    }
    if(stristr((const char*)raw,"module"))js_scan_imports(raw,raw_len,cur_url);   /* inline modules */
    if(!jn)return 0;
    if(!jalloc()){jn=0;return 0;}
    js_next_script();return 1;
}
static int same_origin(const char *a,const char *b){
    char ha[80],hb[80],pa[300];u16 oa,ob;
    int sa=!strnicmp(a,"https:",6),sb=!strnicmp(b,"https:",6);
    if(url_split(a,ha,sizeof ha,&oa,pa,sizeof pa)!=1||url_split(b,hb,sizeof hb,&ob,pa,sizeof pa)!=1)return 0;
    return sa==sb&&oa==ob&&!stricmp(ha,hb);
}
static int js_send(const char *url,const char *method,const char *body,const char *hdr){
    char host[80],path[300];u16 port;int https=!strnicmp(url,"https:",6);
    if(url_split(url,host,sizeof host,&port,path,sizeof path)!=1)return 0;
    int bl=(int)strlen(body);
    int get=!strcmp(method,"GET")||!strcmp(method,"HEAD");
    if(strlen(method)>8||strlen(hdr)>600||bl>1000)return 0;
    char cl[48]="";if(!get)ksnprintf(cl,sizeof cl,"Content-Length: %d\r\n",bl);
    char hp[96];if(port==(https?443:80))scpy(hp,host,sizeof hp);else ksnprintf(hp,sizeof hp,"%s:%d",host,port);
    int n=ksnprintf(jreq,sizeof jreq,"%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: NagisinnraBrowser\r\nAccept: */*\r\nAccept-Encoding: identity\r\nConnection: close\r\n%s%s\r\n%s",method,path,hp,hdr,cl,get?"":body);
    if(n<=0||n>=(int)sizeof jreq-1)return 0;
    if(!jalloc()||JSBUF-jused<8192)return 0;
    http_raw(&jhttp,host,port,https,(const u8*)jreq,n,jbuf+jused,JSBUF-jused);
    return 1;
}
static void js_tick(u32 now){
    if(jmode==1){
        http_poll(&jhttp);
        if(jhttp.state==HTTP_DONE){
            if(jhttp.status>=300&&jhttp.status<400&&jhttp.location[0]&&++jredir<5){
                char nu[300];resolve(jurl,jhttp.location,nu,sizeof nu);scpy(jurl,nu,sizeof jurl);
                if(js_get(jurl,jbuf+jused,JSBUF-jused))return;
            }else if(jhttp.status>=200&&jhttp.status<300&&!jhttp.truncated){jsrc[ji].off=jused;jsrc[ji].len=jhttp.len;jused+=jhttp.len;js_scan_imports(jbuf+jsrc[ji].off,jsrc[ji].len,jurl);}
            else js_log_fail(jhttp.truncated?"script too large":"script not loaded",jurl,jhttp.status);
            ji++;js_next_script();ui_dirty=1;
        }else if(jhttp.state==HTTP_ERROR||now-jstart>20000){http_cancel(&jhttp);js_log_fail("script not loaded",jurl,0);ji++;js_next_script();ui_dirty=1;}
        return;
    }
    if(loading||!js_page_live())return;
    if(jmode==2){
        http_poll(&jhttp);
        if(jhttp.state==HTTP_DONE){
            jmode=0;
            if(jhttp.status>=300&&jhttp.status<400&&jhttp.location[0]&&++jredir<5){
                char nu[300];resolve(jurl,jhttp.location,nu,sizeof nu);scpy(jurl,nu,sizeof jurl);
                if(same_origin(cur_url,jurl)&&js_send(jurl,"GET","","")){jmode=2;return;}
                js_page_fetch_done(jdl_id,0,0,0,"",jurl);
            }else{
                /* another origin must opt in (CORS), so a page cannot read e.g. a router's admin pages */
                int ok=same_origin(cur_url,jurl)||jhttp.cors;
                if(!ok)js_log_fail("fetch blocked (CORS)",jurl,0);else if(jhttp.status>=400)js_log_fail("fetch failed",jurl,jhttp.status);
                js_page_fetch_done(jdl_id,ok?jhttp.status:0,jbuf+jused,jhttp.len,jhttp.ctype,jurl);
            }
            js_after();
        }else if(jhttp.state==HTTP_ERROR||now-jstart>20000){http_cancel(&jhttp);jmode=0;js_log_fail("fetch failed",jurl,0);js_page_fetch_done(jdl_id,0,0,0,"",jurl);js_after();}
        return;
    }
    const char *u,*m,*b,*h;int id=js_page_fetch(&u,&m,&b,&h);
    if(id){
        resolve(cur_url,u,jurl,sizeof jurl);
        jalloc();
        int web=!strnicmp(jurl,"http://",7)||!strnicmp(jurl,"https://",8);
        jredir=0;
        if(web&&jbuf&&js_send(jurl,m,b,h)){jmode=2;jdl_id=id;jstart=now;}
        else{js_page_fetch_done(id,0,0,0,"",jurl);js_after();}
        return;
    }
    if(now-jlast>=30){        /* timers */
        jlast=now;
        js_page_tick();
        js_after();
    }
}
/* browser_tabs.h - Firefox-like tabs and the browsing history (included by browser.c).
   There is one page engine, so only the current tab is live.  A tab that is left keeps its HTML and
   stylesheets (when memory allows) and is rebuilt from them; images and scripts are loaded again. */
#define TABMAX 12
#define CLOSEDMAX 8
#define VISMAX 128
#define TAB_H 30
typedef struct { char url[300],title[96]; Hist h[16]; int hn,hp,scroll; u8 *cache; u32 cpages; int clen,ccss,chtml,ccs; } Tab;
typedef struct { char url[240],title[80]; u8 mo,d,h,mi; } Visit;
static Tab *tabs,*closed;static int ntab,curtab,nclosed;
static Visit *vis;static int nvis;
static char *histbuf;
#define HISTBUF (96*1024)

static int tabs_alloc(void){
    if(tabs)return 1;
    u32 tp=(TABMAX*sizeof(Tab)+4095)/4096,cp=(CLOSEDMAX*sizeof(Tab)+4095)/4096,vp=(VISMAX*sizeof(Visit)+4095)/4096;
    Tab *t=mem_alloc_pages(tp);closed=mem_alloc_pages(cp);vis=mem_alloc_pages(vp);histbuf=mem_alloc_pages(HISTBUF/4096);
    if(!t||!closed||!vis||!histbuf)return 0;
    memset(t,0,TABMAX*sizeof(Tab));tabs=t;ntab=1;curtab=0;hist=tabs[0].h;
    return 1;
}
/* ---- visited pages ---- */
static void visit_add(const char *u){
    if(!vis||!strnicmp(u,"nagisinnra:",11)||!strnicmp(u,"about:",6))return;
    Visit v;memset(&v,0,sizeof v);scpy(v.url,u,sizeof v.url);
    int at=nvis<VISMAX?nvis:VISMAX-1;
    for(int i=0;i<nvis;i++)if(!strcmp(vis[i].url,v.url)){at=i;scpy(v.title,vis[i].title,sizeof v.title);break;}
    if(at==nvis&&nvis<VISMAX)nvis++;
    int y,mo,d,h,mi,s;rtc_read(&y,&mo,&d,&h,&mi,&s);v.mo=(u8)mo;v.d=(u8)d;v.h=(u8)h;v.mi=(u8)mi;
    memmove(vis+1,vis,(u32)at*sizeof(Visit));vis[0]=v;
}
static void utf8_copy(char *d,const char *s,int cap){     /* never cuts a character in half */
    int n=(int)strlen(s);if(n>cap-1){n=cap-1;while(n>0&&CONT(s[n]))n--;}
    memcpy(d,s,(u32)n);d[n]=0;
}
static void tab_title(void){
    if(!tabs||!raw_len||!page_is_html||view_src)return;
    utf8_copy(tabs[curtab].title,web_title(),sizeof tabs[0].title);
    if(nvis&&!strncmp(vis[0].url,cur_url,sizeof vis[0].url-1))utf8_copy(vis[0].title,web_title(),sizeof vis[0].title);
}
static void attr_esc(const char *in,char *out,int cap){
    int o=0;for(;*in&&o<cap-7;in++){
        if(*in=='<'){memcpy(out+o,"&lt;",4);o+=4;}else if(*in=='>'){memcpy(out+o,"&gt;",4);o+=4;}
        else if(*in=='&'){memcpy(out+o,"&amp;",5);o+=5;}else if(*in=='"'){memcpy(out+o,"&quot;",6);o+=6;}else out[o++]=*in;}
    out[o]=0;
}
static void history_page(int clear){
    if(!histbuf)return;
    if(clear)nvis=0;
    char *b=histbuf;static char u[900],t[480];int o=0,day=-1;
    o+=ksnprintf(b,HISTBUF,"<html><head><title>履歴</title><style>body{font-family:sans-serif;margin:16px;color:#15141a}h2{font-size:15px;border-bottom:1px solid #d7d7db;padding-bottom:4px}p{margin:8px 0}a{color:#0060df;text-decoration:none}.t{color:#777;margin-right:10px}.u{color:#888;font-size:12px}</style></head><body><h1>履歴</h1><p><a href=\"nagisinnra://history?clear\">履歴をすべて消去</a></p>");
    if(!nvis)o+=ksnprintf(b+o,HISTBUF-o,"<p>履歴はまだありません。</p>");
    for(int i=0;i<nvis&&o<HISTBUF-1800;i++){
        Visit *v=&vis[i];
        if(v->mo*32+v->d!=day){day=v->mo*32+v->d;o+=ksnprintf(b+o,HISTBUF-o,"<h2>%d月%d日</h2>",v->mo,v->d);}
        attr_esc(v->url,u,sizeof u);attr_esc(v->title[0]?v->title:v->url,t,sizeof t);
        o+=ksnprintf(b+o,HISTBUF-o,"<p><span class=t>%02d:%02d</span><a href=\"%s\">%s</a><br><span class=u>%s</span></p>",v->h,v->mi,u,t,u);
    }
    o+=ksnprintf(b+o,HISTBUF-o,"</body></html>");
    scroll=0;set_page((const u8*)b,o,1,NULL);setstatus("History: %d page(s)",nvis);
}
/* ---- switching ---- */
static void page_stop(void){
    if(loading){http_cancel(&http);loading=0;}
    css_reset();img_reset();font_reset();js_reset();img_drop();
    html_forms_reset();html_focus=-1;url_focus=0;
}
static void cache_free(Tab *t){if(t->cache){mem_free_pages(t->cache,t->cpages);t->cache=0;}}
static void tab_save(void){
    Tab *t=&tabs[curtab];cache_free(t);
    scpy(t->url,cur_url,sizeof t->url);t->hn=hist_n;t->hp=hist_pos;t->scroll=scroll;
    if(hist_pos>=0)hist[hist_pos].scroll=scroll;
    if(loading||view_src||img_px||!raw_len||(strnicmp(cur_url,"http://",7)&&strnicmp(cur_url,"https://",8)))return;
    int css=ext_css&&!css_busy?css_acc_len:0;
    u32 pg=((u32)raw_len+(u32)css+4095)/4096;
    if(mem_free_pages_count()<pg+6000)return;                            /* small machine: reload instead */
    t->cache=mem_alloc_pages(pg);if(!t->cache)return;
    t->cpages=pg;t->clen=raw_len;t->ccss=css;t->chtml=page_is_html;t->ccs=page_cs;
    memcpy(t->cache,raw,(u32)raw_len);if(css)memcpy(t->cache+raw_len,cssacc,(u32)css);
}
static void set_urlbar(const char *u){
    scpy(cur_url,u,sizeof cur_url);scpy(urlb,u,sizeof urlb);url_n=(int)strlen(urlb);url_cur=url_n;url_sel=0;
}
static void tab_load(int i){
    curtab=i;Tab *t=&tabs[i];hist=t->h;hist_n=t->hn;hist_pos=t->hp;
    raw_len=0;scroll=0;
    if(!t->url[0]){set_urlbar("");go("nagisinnra://home",1);return;}
    if(!t->cache||(t->ccss&&!css_alloc())){cache_free(t);pending_scroll=t->scroll;go(t->url,0);return;}
    set_urlbar(t->url);
    memcpy(raw,t->cache,(u32)t->clen);raw[t->clen]=0;raw_len=t->clen;page_is_html=t->chtml;page_cs=t->ccs;view_src=0;
    int css=t->ccss;
    if(css){memcpy(cssacc,t->cache+t->clen,(u32)css);css_acc_len=css;ext_css=(const char*)cssacc;ext_css_len=css;}
    scroll=t->scroll;cache_free(t);
    setstatus("Done");
    int waiting=page_is_html&&js_start();       /* external scripts first (js_ready continues) */
    if(!waiting)js_run_now();
    pending_scroll=1;relayout();pending_scroll=0;
    if(!waiting&&page_is_html){if(css)font_next();else css_start();js_after();}
}
static void tab_switch(int i){
    if(!tabs||i<0||i>=ntab||i==curtab)return;
    tab_save();page_stop();tab_load(i);ui_dirty=1;
}
/* url NULL = home page.  A background tab is loaded when it is first selected. */
static void tab_new(const char *url,int background){
    if(!tabs)return;
    if(ntab>=TABMAX){setstatus("Too many tabs (max %d)",TABMAX);return;}
    int i=curtab+1;
    memmove(tabs+i+1,tabs+i,(u32)(ntab-i)*sizeof(Tab));memset(&tabs[i],0,sizeof(Tab));ntab++;
    hist=tabs[curtab].h;
    if(background&&url){
        Tab *t=&tabs[i];scpy(t->url,url,sizeof t->url);utf8_copy(t->title,url,sizeof t->title);
        scpy(t->h[0].url,url,sizeof t->h[0].url);t->hn=1;t->hp=0;ui_dirty=1;return;
    }
    char u[300];u[0]=0;if(url)scpy(u,url,sizeof u);
    tab_save();page_stop();
    curtab=i;hist=tabs[i].h;hist_n=0;hist_pos=-1;raw_len=0;scroll=0;set_urlbar("");
    go(u[0]?u:"nagisinnra://home",1);
    
    ui_dirty=1;
}
static void tab_close(int i){
    if(!tabs||i<0||i>=ntab)return;
    if(i==curtab){tab_save();page_stop();}
    cache_free(&tabs[i]);
    if(tabs[i].url[0]){
        if(nclosed==CLOSEDMAX){memmove(closed,closed+1,(CLOSEDMAX-1)*sizeof(Tab));nclosed--;}
        closed[nclosed++]=tabs[i];
    }
    if(ntab==1){                                   /* the last tab: close the window */
        memset(&tabs[0],0,sizeof(Tab));hist=tabs[0].h;hist_n=0;hist_pos=-1;raw_len=0;urlb[0]=0;url_n=0;cur_url[0]=0;
        go("nagisinnra://home",1);return;
    }
    memmove(tabs+i,tabs+i+1,(u32)(ntab-i-1)*sizeof(Tab));ntab--;
    if(i==curtab){tab_load(i<ntab?i:ntab-1);}
    else{if(i<curtab)curtab--;hist=tabs[curtab].h;}
    ui_dirty=1;
}
static void tab_reopen(void){
    if(!tabs||!nclosed||ntab>=TABMAX)return;
    Tab t=closed[--nclosed];
    tab_save();page_stop();
    int i=ntab++;tabs[i]=t;tabs[i].cache=0;
    tab_load(i);ui_dirty=1;
}
static void fetch_done(void){
    Http *h=&http;
    if(h->status>=300&&h->status<400&&h->location[0]){
        if(++redirects>6){loading=0;show_error("Too many redirects","The server redirected too many times.",req_url);return;}
        char nu[300];resolve(req_url,h->location,nu,sizeof nu);
        scpy(cur_url,nu,sizeof cur_url);scpy(urlb,nu,sizeof urlb);url_n=(int)strlen(urlb);url_cur=url_n;
        setstatus("Redirect -> %s",nu);do_fetch(nu);return;
    }
    loading=0;
    const char *ct=h->ctype;
    int html=!strnicmp(ct,"text/html",9)||stristr(ct,"xhtml")||(!ct[0]&&looks_html(raw,h->len));
    int ispng=any_image(raw,h->len);
    if(ispng)html=0;
    int text=!ispng&&(html||!strnicmp(ct,"text/",5)||stristr(ct,"json")||stristr(ct,"xml")||stristr(ct,"javascript")||(!ct[0]&&!looks_html(raw,h->len)));
    if(!html&&h->status<400&&h->len>12&&!strnicmp(ct,"video/",6)){plat_external(req_url);return;}
    if(h->status>=400&&!html){char d[120];ksnprintf(d,sizeof d,"The server answered with status %d.",h->status);show_error("Request failed",d,req_url);return;}
    if(text){
        scpy(cur_url,req_url,sizeof cur_url);scpy(urlb,req_url,sizeof urlb);url_n=(int)strlen(urlb);url_cur=url_n;
        page_is_html=html;page_cs=html_charset(raw,h->len,ct);raw_len=h->len;raw[h->len]=0;view_src=0;js_reset();
        scroll=pending_scroll;pending_scroll=0;page_secure=h->https;
        visit_add(cur_url);
        int waiting=html&&js_start();
        if(!waiting&&html)js_run_now();
        relayout();
        setstatus("Done: %d bytes%s%s",h->len,h->truncated?" (truncated)":"","");
        if(html&&!waiting){css_start();js_after();}
        return;
    }
    if(ispng&&!h->truncated){
        u16 *px;int iw,ih;
        if(!any_decode(raw,h->len,&px,&iw,&ih)){
            img_drop();img_px=px;img_w=iw;img_h=ih;raw_len=0;scroll=0;page_secure=h->https;
            scpy(cur_url,req_url,sizeof cur_url);scpy(urlb,req_url,sizeof urlb);
            setstatus("Image %dx%d",iw,ih);ui_dirty=1;return;
        }
    }
    plat_download(req_url,ct);
    show_html("<html><head><meta charset=\"utf-8\"><title>Download</title></head><body style=\"font-family:sans-serif;padding:24px\"><h2>\xE3\x83\x80\xE3\x82\xA6\xE3\x83\xB3\xE3\x83\xAD\xE3\x83\xBC\xE3\x83\x89\xE3\x82\x92\xE9\x96\x8B\xE5\xA7\x8B\xE3\x81\x97\xE3\x81\xBE\xE3\x81\x97\xE3\x81\x9F</h2></body></html>","dl");
    scpy(cur_url,req_url,sizeof cur_url);
}
void browser_tick(u32 now){
    js_tick(now);
    if(img_relayout_due&&!loading&&TIME_AFTER(now,img_relayout_due)){img_relayout_due=0;relayout();}
    if(font_busy&&!loading&&!css_busy){
        http_poll(&http);
        if(http.state==HTTP_ERROR){font_next();ui_dirty=1;return;}
        if(http.state==HTTP_DONE){font_done();ui_dirty=1;return;}
        return;
    }
    if(img_busy&&!loading&&!css_busy){
        http_poll(&http);
        if(http.state==HTTP_ERROR){if(img_cur<img_n&&imgs[img_cur].state==0){imgs[img_cur].state=2;img_bad++;}ui_dirty=1;img_next();return;}
        if(http.state==HTTP_DONE){img_done();return;}
        return;
    }
    if(css_busy&&!loading){
        http_poll(&http);
        if(http.state==HTTP_ERROR){css_i++;css_next();ui_dirty=1;return;}
        if(http.state==HTTP_DONE){css_done();ui_dirty=1;return;}
        if(now-last_prog>3000){last_prog=now;}
        return;
    }
    if(!loading)return;
    http_poll(&http);
    if(http.state==HTTP_ERROR){loading=0;show_error("Cannot open page",http.err,req_url);setstatus("Error: %s",http.err);return;}
    if(http.state==HTTP_DONE){fetch_done();ui_dirty=1;return;}

}

/* ================= interface for the UI ================= */
void eng_init(void){alloc_all();}
void eng_viewport(int dw,int dh,int sc){
    if(dw<1||dh<1||sc<64)return;
    int w=(dw*256)/sc,h=(dh*256)/sc,changed=w!=vw_css||h!=vh_css;
    SW=dw;SH=dh;gfx_real_sc=gfx_sc=sc;vw_css=w;vh_css=h;
    if(changed&&mem_ok&&raw_len){relayout();}
    ui_dirty=1;
}
void eng_render(u16 *pixels){
    drawbuf=pixels;gfx_sc=256;clip_reset();fill(0,0,SW,SH,0xFFFF);
    gfx_sc=gfx_real_sc;
    if(img_px){
        /* a picture opened on its own: fit it into the screen */
        int dw=SW,dh=(int)((long long)img_h*SW/img_w);
        if(dh>SH){dh=SH;dw=(int)((long long)img_w*SH/img_h);}
        if(dw>0&&dh>0){int ox=(SW-dw)/2,oy=(SH-dh)/2;
            for(int y=0;y<dh;y++){const u16 *s=img_px+(size_t)((long long)y*img_h/dh)*img_w;u16 *d=drawbuf+(size_t)(oy+y)*SW+ox;
                for(int x=0;x<dw;x++)d[x]=s[(long long)x*img_w/dw];}}
    } else if(mem_ok&&raw_len){clip_reset();web_paint(0,0,vw_css,vh_css,scroll,0);}
    ui_dirty=0;
}
int eng_tick(void){
    if(mem_ok){browser_tick(ms_now());js_update();}
    return ui_dirty;
}
int eng_busy(void){return loading||css_busy||font_busy||img_busy||jmode;}
static void stop_all(void){
    if(loading){http_cancel(&http);loading=0;}
    else if(css_busy){http_cancel(&http);css_finish(0);}
    else if(font_busy){http_cancel(&http);font_busy=0;}
    else img_stop();
    setstatus("Stopped");
}
static void set_scroll(int v){
    int maxs=max_scroll(vh_css);if(v>maxs)v=maxs;if(v<0)v=0;
    if(v!=scroll){scroll=v;anchor[0]=0;ui_dirty=1;}
}
/* a tap at (x,y) in CSS px */
static void tap(int x,int y){
    if(!mem_ok||!raw_len||img_px)return;
    int hl=web_hit(x,y,scroll);
    char lk[300];lk[0]=0;if(hl){const char *l=web_link(hl);if(l)scpy(lk,l,sizeof lk);}
    if(js_page_live()&&!view_src){
        int nid=web_hit_node(x,y,scroll);
        if(nid){
            int fi=lk[0]==1&&lk[2]?katoi(lk+2):-1;
            int fnid=fi>=0&&fi<hnfields?hfield[fi].nid:0,type=fnid?hfield[fi].type:-1;
            char cur[300];scpy(cur,cur_url,sizeof cur);
            int pv=js_page_click(nid);js_after();
            if(pv||strcmp(cur,cur_url)||type==HF_CHECK)return;
            if(fnid){
                fi=-1;for(int i=0;i<hnfields;i++)if(hfield[i].nid==fnid){fi=i;break;}
                if(fi<0)return;
                if(lk[1]=='S'){int stop=js_page_submit(fnid);js_after();if(stop||strcmp(cur,cur_url))return;
                    for(fi=0;fi<hnfields&&hfield[fi].nid!=fnid;fi++);if(fi<hnfields)submit_form(fi);return;}
                html_focus=fi;relayout();return;
            }
        }
    }
    if(lk[0]==1){field_click(lk);return;}
    if(lk[0]=='#'){jump(lk);return;}
    if(lk[0]){char nu[300];resolve(cur_url,lk,nu,sizeof nu);
        const char *frag=strchr(lk,'#');
        if(frag&&!loading&&same_doc(nu,cur_url)){jump(frag);return;}
        go(nu,1);}
    else if(html_focus>=0){html_focus=-1;relayout();}
}
static int wants_text(void){
    return html_focus>=0&&html_focus<hnfields&&(hfield[html_focus].type==HF_TEXT||hfield[html_focus].type==HF_PASS);
}
static void insert_text(const char *s){
    if(!wants_text())return;
    HField *f=&hfield[html_focus];int n=(int)strlen(f->val),l=(int)strlen(s);
    if(n+l>(int)sizeof f->val-1)return;
    memcpy(f->val+n,s,(size_t)l+1);field_changed(f);ui_dirty=1;
}
/* JSON string (truncates safely) */
static int jstr(char *o,int cap,const char *s){
    int n=0;if(cap<8)return 0;o[n++]='"';
    while(*s&&n<cap-8){
        const u8 *p=(const u8*)s;int len=1;
        if(*p>=0xF0)len=4;else if(*p>=0xE0)len=3;else if(*p>=0xC0)len=2;
        int ok=1;for(int i=1;i<len;i++)if((p[i]&0xC0)!=0x80){ok=0;break;}
        if(*p=='"'||*p=='\\'){o[n++]='\\';o[n++]=(char)*p;s++;}
        else if(*p<32){o[n++]=' ';s++;}
        else if(*p>=0x80&&(len==1||!ok)){o[n++]='?';s++;}
        else{memcpy(o+n,s,(size_t)len);n+=len;s+=len;}
    }
    o[n++]='"';o[n]=0;return n;
}
#define ADD(...) do{ if(n<cap-1){int r=snprintf(out+n,(size_t)(cap-n),__VA_ARGS__);n+=r<cap-n?r:cap-1-n;} }while(0)
#define STR(s) do{ n+=jstr(out+n,cap-n,s); }while(0)
void eng_state(char *out,int cap){
    int n=0;
    ADD("{\"url\":");STR(cur_url);
    ADD(",\"title\":");STR(tabs&&raw_len&&page_is_html?web_title():"");
    ADD(",\"loading\":%d,\"back\":%d,\"forward\":%d,\"secure\":%d,\"text\":%d,\"js\":%d,\"source\":%d,\"scroll\":%d,\"max\":%d,\"tab\":%d,\"tabs\":[",
        eng_busy()!=0,hist_pos>0,hist_pos+1<hist_n,page_secure,wants_text(),js_enabled,view_src,scroll,max_scroll(vh_css),curtab);
    for(int i=0;i<ntab&&n<cap-900;i++){
        ADD("%s{\"title\":",i?",":"");STR(tabs[i].title);
        ADD(",\"url\":");STR(i==curtab?cur_url:tabs[i].url);ADD("}");
    }
    ADD("]}");
}
static void save_history(const char *path){
    FILE *f=fopen(path,"wb");if(!f)return;
    fwrite(&nvis,sizeof nvis,1,f);fwrite(vis,sizeof(Visit),(size_t)nvis,f);fclose(f);
}
static void load_history(const char *path){
    FILE *f=fopen(path,"rb");if(!f)return;
    int n=0;if(fread(&n,sizeof n,1,f)==1&&n>0&&n<=VISMAX)nvis=(int)fread(vis,sizeof(Visit),(size_t)n,f);
    fclose(f);
    for(int i=0;i<nvis;i++){vis[i].url[sizeof vis[i].url-1]=0;vis[i].title[sizeof vis[i].title-1]=0;}
}
enum{OP_GO,OP_BACK,OP_FORWARD,OP_RELOAD,OP_STOP,OP_TAB_NEW,OP_TAB_SWITCH,OP_TAB_CLOSE,OP_TAB_REOPEN,OP_TAP,OP_SCROLL,
     OP_LINK_AT,OP_TEXT,OP_KEY,OP_JS,OP_SOURCE,OP_CONSOLE,OP_SAVE,OP_LOAD,OP_TAB_BG,OP_BLUR};
void eng_cmd(int op,int a,int b,const char *s,char *out,int cap){
    out[0]=0;
    if(!alloc_all())return;
    switch(op){
    case OP_GO:go(s,1);break;
    case OP_BACK:back();break;
    case OP_FORWARD:forward();break;
    case OP_RELOAD:if(cur_url[0])reload();break;
    case OP_STOP:stop_all();break;
    case OP_TAB_NEW:tab_new(s[0]?s:0,0);break;
    case OP_TAB_BG:tab_new(s,1);break;
    case OP_TAB_SWITCH:tab_switch(a);break;
    case OP_TAB_CLOSE:tab_close(a);break;
    case OP_TAB_REOPEN:tab_reopen();break;
    case OP_TAP:tap(a,b);break;
    case OP_SCROLL:set_scroll(a);break;
    case OP_LINK_AT:{
        if(!mem_ok||!raw_len||img_px)break;
        int hl=web_hit(a,b,scroll);const char *l=hl?web_link(hl):0;
        if(l&&l[0]!=1)resolve(cur_url,l,out,cap);
        break;}
    case OP_TEXT:insert_text(s);break;
    case OP_KEY:{Key k={0,(u8)a,0};field_key(&k);ui_dirty=1;break;}
    case OP_JS:js_enabled=a;break;
    case OP_SOURCE:if(mem_ok&&raw_len&&!loading){view_src=!view_src;scroll=0;relayout();}break;
    case OP_CONSOLE:go("nagisinnra://console",1);break;
    case OP_SAVE:save_history(s);break;
    case OP_LOAD:load_history(s);break;
    case OP_BLUR:if(html_focus>=0){html_focus=-1;relayout();}break;
    }
    ui_dirty=1;
}
