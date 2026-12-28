#ifndef OSC_MATH_H
#define OSC_MATH_H
/*
 * The functions a plugin would take from <math.h>. They use no memory, so a scalar plugin may call them.
 * Each takes about 110 WebAssembly instructions, osc_pow 210. The relative error is below 1e-13.
 * sqrt, fabs, floor, ceil, trunc and rint are single instructions: __builtin_sqrt(x) and so on.
 */
#include <stdint.h>

typedef union { double value; uint64_t bits; } OscDouble;

/* Natural logarithm of a normal x > 0. NaN otherwise. */
static inline double osc_log(double x) {
    if (!(x >= 0x1p-1022 && x < __builtin_inf())) return __builtin_nan("");
    OscDouble m = {x};
    int exponent = (int)(m.bits >> 52) - 1023;
    m.bits = (m.bits & 0xFFFFFFFFFFFFFull) | 0x3FF0000000000000ull; /* 1 <= m < 2 */
    if (m.value > 1.4142135623730951) { m.value *= 0.5; ++exponent; }
    /* log m = 2 atanh((m - 1) / (m + 1)) */
    const double s = (m.value - 1) / (m.value + 1), z = s * s;
    const double series = 1 + z * (1.0 / 3 + z * (1.0 / 5 + z * (1.0 / 7 + z * (1.0 / 9 + z * (1.0 / 11 +
                          z * (1.0 / 13 + z * (1.0 / 15 + z * (1.0 / 17 + z * (1.0 / 19)))))))));
    return exponent * 0.6931471805599453 + 2 * s * series;
}

/* e to the power of x. 0 below -708, infinity above 709. */
static inline double osc_exp(double x) {
    if (x != x) return x;
    if (x < -708) return 0;
    if (x > 709) return __builtin_inf();
    const double k = __builtin_rint(x * 1.4426950408889634);
    const double r = (x - k * 0x1.62e42feep-1) - k * 0x1.a39ef35793c76p-33; /* ln 2 in two parts */
    const double series = 1 + r * (1 + r * (1.0 / 2 + r * (1.0 / 6 + r * (1.0 / 24 + r * (1.0 / 120 + r * (1.0 / 720 +
                          r * (1.0 / 5040 + r * (1.0 / 40320 + r * (1.0 / 362880 + r * (1.0 / 3628800 +
                          r * (1.0 / 39916800 + r * (1.0 / 479001600))))))))))));
    const OscDouble scale = {.bits = (uint64_t)((int)k + 1023) << 52};
    return series * scale.value;
}

/* x to the power of y for a normal x > 0. */
static inline double osc_pow(double x, double y) { return osc_exp(y * osc_log(x)); }

/* Sine of x + quadrant * pi / 2, for |x| up to 1e5 radians, NaN beyond. The absolute error is below 1e-13. */
static inline double osc_sin_quadrant(double x, int quadrant) {
    if (!(x >= -1e5 && x <= 1e5)) return __builtin_nan("");
    const double n = __builtin_rint(x * 0.6366197723675814);
    const double r = (x - n * 1.5707963267341256) - n * 6.077100506506192e-11, z = r * r;
    quadrant += (int)n;
    const double sine = r * (1 + z * (-1.0 / 6 + z * (1.0 / 120 + z * (-1.0 / 5040 + z * (1.0 / 362880 +
                        z * (-1.0 / 39916800 + z * (1.0 / 6227020800.0)))))));
    const double cosine = 1 + z * (-1.0 / 2 + z * (1.0 / 24 + z * (-1.0 / 720 + z * (1.0 / 40320 +
                          z * (-1.0 / 3628800 + z * (1.0 / 479001600 + z * (-1.0 / 87178291200.0)))))));
    const double value = quadrant & 1 ? cosine : sine;
    return quadrant & 2 ? -value : value;
}
static inline double osc_sin(double x) { return osc_sin_quadrant(x, 0); }
static inline double osc_cos(double x) { return osc_sin_quadrant(x, 1); }
#endif
