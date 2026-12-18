#pragma once
#ifdef PLAT_HOST
#include_next <math.h>
#else
double exp(double);
double pow(double, double);
double sin(double);
double cos(double);
double log10(double);
double fmod(double, double);
double floor(double);
double ceil(double);
double fabs(double);
long lround(double);
float expf(float);
float powf(float, float);
float sinf(float);
float cosf(float);
float log10f(float);
float fmodf(float, float);
float floorf(float);
float ceilf(float);
float fabsf(float);
long lroundf(float);
#endif
