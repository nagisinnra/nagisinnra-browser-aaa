#pragma once
int webp_check(const u8 *d,int n);
int webp_decode(const u8 *d,int n,u16 **out,int *ow,int *oh);
