#pragma once
#ifdef PLAT_HOST
#include_next <string.h>
#else
void *memcpy(void *, const void *, unsigned long);
void *memset(void *, int, unsigned long);
int memcmp(const void *, const void *, unsigned long);
#endif
