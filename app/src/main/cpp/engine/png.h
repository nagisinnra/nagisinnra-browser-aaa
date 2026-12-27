#ifndef PNG_H
#define PNG_H
int deflate_inflate(const u8 *in,u32 n,u8 *out,u32 cap,int *cut);   /* raw deflate; keeps partial output */
int zlib_inflate(const u8 *in,u32 n,u8 *out,u32 cap);
int png_check(const unsigned char *d,int n);                 /* 1 if PNG signature */
/* decode to RGB565 (alpha composited on white). *out must be freed with png_free(). returns 0 or <0 */
int png_decode(const unsigned char *d,int n,unsigned short **out,int *w,int *h);
void png_free(unsigned short *px,int w,int h);
const char *png_errstr(int e);

int gif_check(const unsigned char *d,int n);
int gif_decode(const unsigned char *d,int n,unsigned short **out,int *w,int *h);
int jpg_check(const unsigned char *d,int n);
int jpg_decode(const unsigned char *d,int n,unsigned short **out,int *w,int *h);
#endif
