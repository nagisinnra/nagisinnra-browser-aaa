#ifndef NET_H
#define NET_H
#include "nagi.h"
typedef struct { int status,truncated,cors,len; char ctype[48],location[300],err[160]; } NetResult;
int  plat_net_start(const char *url,const u8 *raw_request,int rawn,int cap);
int  plat_net_poll(int id,NetResult *r,u8 *buf,int cap);     /* 0 pending, 1 done, -1 failed */
void plat_net_cancel(int id);
#endif
