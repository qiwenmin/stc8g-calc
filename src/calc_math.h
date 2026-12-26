#pragma once

#include <stdbool.h>

/* Page 0 MVP 阶段：仅基本辅助；超越函数在后续步骤加入。 */
typedef enum {
    M_OK = 0,
    M_DIV0,
    M_DOMAIN,
    M_OVERFLOW
} math_err;

bool math_finite(float x);            /* x == x 且 |x| < 3.4e38f */
float math_absf(float x);
float math_scale10(float x, int n);    /* x * 10^n，n 有界循环 */
