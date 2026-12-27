/* The engine's non-blocking HTTP interface on top of the Java networking thread pool. */
#include "net.h"
static int next_https;
static int other_scheme(const char*p){
    for(const char*q=p;*q&&*q!='/'&&*q!='?'&&*q!='#';q++)if(q[0]==':'&&q[1]=='/'&&q[2]=='/')return 1;
    return 0;
}
int url_split(const char*url,char*host,int hcap,u16*port,char*path,int pcap){
    const char*p=url;
    while(*p==' ')p++;
    int https=0;
    if(!strnicmp(p,"https://",8)){p+=8;https=1;}
    else if(!strnicmp(p,"http://",7))p+=7;
    else if(other_scheme(p))return 0;
    int hn=0;
    while(*p&&*p!='/'&&*p!='?'&&*p!='#'){ if(hn<hcap-1)host[hn++]=*p; p++; }
    host[hn]=0;
    *port=https?443:80;
    char*c=strchr(host,':');
    if(c){ *port=(u16)katoi(c+1); *c=0; if(!*port)*port=https?443:80; }
    if(!host[0])return 0;
    int pn=0;
    if(*p!='/')path[pn++]='/';
    while(*p&&*p!='#'&&pn<pcap-1){ path[pn++]=(*p==' ')?'+':*p; p++; }
    path[pn]=0;
    next_https=https;
    return 1;
}
static void start(Http*h,const char*host,u16 port,int https,const char*path,const u8*raw,int rawn,u8*buf,int cap){
    memset(h,0,sizeof *h);
    scpy(h->host,host,sizeof h->host);h->port=port;h->https=https;h->buf=buf;h->cap=cap;
    char url[700];
    if(port==(https?443:80))ksnprintf(url,sizeof url,"%s://%s%s",https?"https":"http",host,path);
    else ksnprintf(url,sizeof url,"%s://%s:%d%s",https?"https":"http",host,port,path);
    h->id=plat_net_start(url,raw,rawn,cap);
    h->state=h->id>0?HTTP_BODY:HTTP_ERROR;
}
void http_get(Http*h,const char*host,u16 port,const char*path,u8*buf,int cap){
    int s=next_https;next_https=0;
    start(h,host,port,s,path,0,0,buf,cap);
}
void http_raw(Http*h,const char*host,u16 port,int https,const u8*req,int reqn,u8*buf,int cap){
    /* request line: METHOD path HTTP/1.1 */
    const char *p=(const char*)req;while(*p&&*p!=' ')p++;if(*p)p++;
    char path[300];int n=0;while(*p&&*p!=' '&&n<299)path[n++]=*p++;path[n]=0;
    next_https=0;
    start(h,host,port,https,path,req,reqn,buf,cap);
}
void http_poll(Http*h){
    if(h->state!=HTTP_BODY)return;
    NetResult r;int k=plat_net_poll(h->id,&r,h->buf,h->cap-1);
    if(!k)return;
    h->id=0;
    if(k<0){scpy(h->err,r.err,sizeof h->err);h->state=HTTP_ERROR;return;}
    h->status=r.status;h->len=r.len;h->truncated=r.truncated;h->cors=r.cors;h->buf[r.len]=0;
    scpy(h->ctype,r.ctype,sizeof h->ctype);scpy(h->location,r.location,sizeof h->location);
    h->state=HTTP_DONE;
}
void http_cancel(Http*h){
    if(h->id>0&&h->state==HTTP_BODY)plat_net_cancel(h->id);
    h->id=0;
    if(h->state!=HTTP_DONE&&h->state!=HTTP_ERROR)h->state=HTTP_IDLE;
}
