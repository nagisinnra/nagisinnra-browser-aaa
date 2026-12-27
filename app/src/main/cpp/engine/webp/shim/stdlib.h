#pragma once
#include <stddef.h>
void *wp_malloc(size_t n);
void *wp_calloc(size_t a,size_t b);
void wp_free(void *p);
#define malloc wp_malloc
#define calloc wp_calloc
#define free wp_free
static inline int abs(int v){return v<0?-v:v;}
