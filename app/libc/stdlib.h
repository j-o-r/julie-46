#pragma once
#ifdef PLAT_HOST
#include_next <stdlib.h>
#else
#include <stddef.h>
void *malloc(size_t);
void *calloc(size_t, size_t);
void free(void *);
#endif
