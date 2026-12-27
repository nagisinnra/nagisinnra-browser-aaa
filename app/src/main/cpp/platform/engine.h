#ifndef ENGINE_H
#define ENGINE_H
#include "nagi.h"
void plat_download(const char *url,const char *ctype);
void plat_external(const char *url);
void eng_init(void);
void eng_viewport(int dev_w,int dev_h,int scale256);     /* bitmap size and CSS->device scale */
void eng_render(u16 *pixels);
int  eng_tick(void);                                     /* 1 = redraw needed */
int  eng_busy(void);
void eng_cmd(int op,int a,int b,const char *s,char *out,int cap);
void eng_state(char *out,int cap);
#endif
