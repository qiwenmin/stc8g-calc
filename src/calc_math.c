#include "calc_math.h"

bool math_finite(float x) {
    /* 阈值取 3.402823e38f（≈ FLT_MAX）：NaN 不等于自身，Inf 超过阈值 */
    return (x == x) && (x < 3.402823e38f) && (x > -3.402823e38f);
}

float math_absf(float x) { return (x < 0.0f) ? -x : x; }

float math_scale10(float x, int n) {
    int i;
    for (i = 0; i < n; i++) x = x * 10.0f;
    for (i = 0; i > n; i--) x = x / 10.0f;
    return x;
}
