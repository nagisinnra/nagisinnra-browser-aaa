#ifndef TEXTENC_H
#define TEXTENC_H
#include "nagi.h"
#include "html.h"
int text_guess(const u8 *s,int n);                  /* CS_UTF8 / CS_SJIS / CS_EUC / CS_LATIN1 */
u32 sjis_cp(int lead,int trail);                    /* 0 = unassigned */
/* any text file -> UTF-8 (UTF-8 / UTF-16 BOM, Shift_JIS, EUC-JP, Latin-1); returns the length, NUL terminated */
int text_to_utf8(const u8 *src,int n,char *dst,int cap);
#endif
