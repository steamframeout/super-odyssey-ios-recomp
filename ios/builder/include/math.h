// (string.h)
#pragma once
#define INFINITY __builtin_inff()
#define NAN __builtin_nanf("")
#define HUGE_VAL __builtin_huge_val()
#define isnan(x) __builtin_isnan(x)
#define isinf(x) __builtin_isinf(x)
#define isfinite(x) __builtin_isfinite(x)
#define signbit(x) __builtin_signbit(x)
#define M1(n) double n(double); float n##f(float);
#define M2(n) double n(double, double); float n##f(float, float);
M1(sqrt) M1(floor) M1(ceil) M1(trunc) M1(rint) M1(round) M1(nearbyint) M1(fabs) M1(sin) M1(cos) M1(tan) M1(atan) M1(asin)
M1(acos) M1(exp) M1(exp2) M1(log) M1(log2) M1(log10)
M2(copysign) M2(fmin) M2(fmax) M2(atan2) M2(pow) M2(hypot) M2(fmod)
#undef M1
#undef M2
double fma(double, double, double);
float fmaf(float, float, float);
double ldexp(double, int);
float ldexpf(float, int);
long lrint(double);
long lrintf(float);
