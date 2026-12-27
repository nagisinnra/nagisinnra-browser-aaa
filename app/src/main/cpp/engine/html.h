#ifndef HTML_H
#define HTML_H
#include "nagi.h"
enum {CS_UTF8=0,CS_LATIN1,CS_SJIS,CS_EUC};
u32 html_entity(const u8 *s,int n,int *i);          /* s[*i]=='&'; 0 = not an entity */
u32 html_decode_char(const u8 *s,int n,int *i,int cs);
int html_charset(const u8 *s,int n,const char *ctype);
int  html_color(const char *s,u16 *out);             /* CSS colour -> RGB565; 0 transparent */
/* ---- forms: fields are clickable boxes whose link string is "\x01F<idx>" (field) or "\x01S<idx>" (submit) ---- */
#define HF_MAX 24
#define HFORM_MAX 8
enum {HF_TEXT=0,HF_SUBMIT,HF_CHECK,HF_HIDDEN,HF_PASS};
typedef struct { char name[24]; char val[96]; u8 type,form,edited,checked; int nid; } HField;
typedef struct { char action[200]; u8 post; } HForm;
extern HField hfield[HF_MAX]; extern int hnfields;
extern HForm hform[HFORM_MAX]; extern int hnforms;
extern int html_focus;                               /* field index being edited, -1 none */
extern const char *ext_css; extern int ext_css_len;   /* external CSS text parsed before inline <style> (set by the browser) */
void html_forms_reset(void);                         /* forget edits (call on navigation) */              /* lk is 1-based id from a cell */
#endif
