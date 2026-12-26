#include "tinymath.h"
#include <stdint.h>
#include <math.h>

#ifdef __SDCC
#define INFINITY (1.0f / 0.0f)
#define NAN      (0.0f / 0.0f)
#endif

#define EPSILON 1e-6
#define MAX_ITER 100
#define RAD 57.29578 // 180/PI
#define _abs(x) ((x<0)?(-x):(x))

static float tm_exp_sinf(float x, bool isexp) {
    float result = x;
    float frac = x;
    if (isexp) result = frac = 1.0;
    for (uint8_t i = 1; _abs(frac) > EPSILON && i < MAX_ITER; i++) {
        if (isexp) frac *= x / i; // Fraction for exp
        else frac *=  x / (-2 * i * (2 * i + 1)) * x; // Fraction for sin
        result += frac;
    }

    return result;
}

// float tm_int_powf(float base, int exp) {
//     float result = 1.0f;
//     while (exp > 0) {
//         if (exp & 1) result *= base;
//         base *= base;
//         exp >>= 1;
//     }
//     return result;
// }

// float tm_exp(float x) {
//     if (x < 0.0f) {
//         return 1.0f / tm_exp(-x);
//     }

//     int n = (int)x;
//     x = x - n;

//     return tm_exp_sinf(x, true) * tm_int_powf(2.718281828459045f, n);
// }

float tm_sqrtf(float x) { // Calculating square root without using sqrt()
    if (x < 0.0f) {
        return -NAN; // 返回-1.0f表示错误，因为负数没有实数平方根
    }

    if (x == 0.0f) {
        return 0.0f;
    }

    return (tm_exp_sinf(0.5 * logf(x), true));
}

float tm_sinf(float x) {
    return (tm_exp_sinf(x / RAD, false));
}
