/* Android replacement for the OS kernel header: only what the browser engine needs. */
#ifndef NAGI_H
#define NAGI_H
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32;
#define VERSION_STR "43"
int stricmp(const char *a,const char *b);
int strnicmp(const char *a,const char *b,u32 n);
char *scpy(char *d,const char *s,int n);
char *stristr(const char *h,const char *n);
int ktolower(int c); int ktoupper(int c);
int katoi(const char *s);
int ksnprintf(char *buf,int n,const char *fmt,...);
int kvsnprintf(char *buf,int n,const char *fmt,va_list ap);
void dbg(const char *s);
void dbgf(const char *fmt,...);
u32 ms_now(void);
#define TIME_AFTER(a,b) ((s32)((a)-(b))>=0)
void rtc_read(int *y,int *mo,int *d,int *h,int *mi,int *s);
void *mem_alloc_pages(u32 count);
void mem_free_pages(void *p,u32 count);
u32 mem_free_pages_count(void);

/* HTTP client, implemented on Android's HttpURLConnection (system TLS) */
enum {HTTP_IDLE=0,HTTP_DNS,HTTP_CONNECT,HTTP_REQUEST,HTTP_HEADERS,HTTP_BODY,HTTP_DONE,HTTP_ERROR,HTTP_WAITNET,HTTP_TLS};
typedef struct {
    int state; char host[80]; u16 port; int https;
    int status; char location[300]; char ctype[48]; char err[160];
    u8 *buf; int cap; int len; int truncated; int cors; int id;
} Http;
int url_split(const char *url,char *host,int hcap,u16 *port,char *path,int pcap);
void http_get(Http *h,const char *host,u16 port,const char *path,u8 *buf,int cap);
void http_raw(Http *h,const char *host,u16 port,int https,const u8 *req,int reqn,u8 *buf,int cap);
void http_poll(Http *h);
void http_cancel(Http *h);

/* asset + glyph fallback, provided by the JNI layer */
u8 *plat_asset(const char *name,u32 *len);                       /* mem_alloc_pages'd, or NULL */
int plat_glyph(u32 cp,int px,int serif,int bold,u8 *alpha,int box);   /* box x box coverage bitmap */
#endif
