#ifndef JS_H
#define JS_H
#ifdef JS_HOST
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
typedef uint8_t u8; typedef int32_t s32; typedef uint32_t u32;
#else
#include "nagi.h"
#endif
/* Tiny JavaScript (integer-only, byte strings). */
/* a live page: open runs the scripts and returns the serialised length, or -1 if the page has none */
int  js_page_open(const u8 *src,int n,u8 *dst,int cap,const char *url,const char *(*loader)(const char *src,int *len),int vw,int vh);
void js_page_close(void);
int  js_page_live(void),js_page_dirty(void),js_page_tick(void);
int  js_page_serialize(u8 *dst,int cap);
int  js_page_click(int nid),js_page_key(int nid,const char *key),js_page_submit(int nid);   /* 1 = default prevented */
void js_page_input(int nid,const char *val,int checked,int committed);
const char *js_page_nav(void),*js_page_alert(void);
int  js_page_fetch(const char **url,const char **method,const char **body,const char **hdr);   /* request id or 0 */
extern int (*js_ws_hook)(int op,int id,const u8 *data,int len);   /* op 0 open(url) 1 text 2 binary 3 close(len=code) */
void js_page_ws_event(int id,int type,const u8 *data,int len);       /* type 0 open 1 text 2 binary 3 error 4 close(len=code) */
void js_page_fetch_done(int id,int status,const u8 *data,int len,const char *ctype,const char *url);
/* provided by the browser (NULL in host builds): forced layout, element geometry, canvas drawing */
extern void (*js_host_layout)(int len);
extern int (*js_host_rect)(int nid,int *xywh);
extern int (*js_host_canvas)(int nid,int w,int h,int op,const char *path,const char *style,int num);
/* error console: kept outside the script heap so it survives the page */
void js_log_add(char kind,const char *msg),js_log_clear(void);   /* kind: 'E' error, 'W' warning, 'L' log */
int  js_log_count(void),js_log_errors(void);
const char *js_log_get(int i,char *kind,int *times);
int js_eval(const char *code,char *out,int cap);            /* console.log output + final value; 0 ok, -1 error */
#endif
