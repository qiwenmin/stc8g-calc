/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */

#include "display_fmt.h"
#include "io.h"
#include <stdint.h>
#include "calc_math.h"

void fmt_str(__code const char *s) {
    uint8_t i = 0;
    io_display_clear();
    while (s[i] && i < 8) {
        io_display_put_char(i, (uint8_t)s[i]);
        i++;
    }
    io_display_update();
}

/* 从 [1,10) 的尾数提取 n 位有效数字（最后一位四舍五入）。
   返回 true 表示进位溢出到 10^n（调用方需上移一个量级）。 */
/* 有效数字缓冲：仅 show_eng/extract_digits 使用，无重入。
   不作为参数传递：SDCC 4.4 在 --stack-auto 下，float 参数之后再传通用指针
   会使被调用方的参数偏移错位（实测），改为直接访问全局数组。 */
__xdata static uint8_t dig[7];

static bool extract_digits(float av, uint8_t n) {
    uint8_t i;
    float frac = av - (float)(int)av;
    dig[0] = (uint8_t)(int)av;
    for (i = 1; i < n; i++) {
        frac = frac * 10.0f;
        dig[i] = (uint8_t)(int)frac;
        frac = frac - (float)dig[i];
    }
    if (frac >= 0.5f) {
        int8_t j;
        for (j = (int8_t)n - 1; j >= 0; j--) {
            if (++dig[j] < 10) break;
            dig[j] = 0;
            if (j == 0) {          /* 全部进位：9.999→1.000，量级上移 */
                dig[0] = 1;
                for (i = 1; i < n; i++) dig[i] = 0;
                return true;
            }
        }
    }
    return false;
}

/* 工程计数法显示：指数取 3 的整倍数，尾数 ndig 位有效数字。
   ndig = 4 为正常模式，8 位分配为
     [符号位][4 位有效数字，小数点在第 k 位后，1 ≤ k ≤ 3][指数符号位][两位指数]
   例如 -42 显示为 "-42.00 00"，1.3e9 显示为 " 1.300 09"；
   ndig = 7 为全精度模式（Fn 长按），隐藏指数：
     [符号位][7 位有效数字，小数点在第 k 位后]
   例如 -42 显示为 "-42.00000"，1.3e9 显示为 " 1.300000"。
   正数时符号位留空。 */
static void show_eng(float av, int d, uint8_t r, bool neg, uint8_t ndig) {
    int eng_exp, k, i, e_abs;
    uint8_t pos = 0;
    /* r = d mod 3，在 fmt_value_ndig 的量级归一化中同步计算，避免整数取模。 */
    eng_exp = d - r;
    k = r + 1;               /* 整数位数 1..3 */
    if (extract_digits(av, ndig)) {  /* 进位溢出：9.99→10.0 小数点右移，
                                           999.9→1000 则指数 +3 重归一 */
        if (k < 3) k++;
        else { k = 1; eng_exp += 3; }
    }
    io_display_clear();
    if (neg) io_display_put_char(pos, '-');
    pos++;                                /* 符号位固定占一位，正数留空 */
    for (i = 0; i < k; i++) {
        io_display_put_char(pos++, (uint8_t)('0' + dig[i]));
    }
    io_display_put_dot(pos - 1);
    for (; i < ndig; i++) {
        io_display_put_char(pos++, (uint8_t)('0' + dig[i]));
    }
    if (ndig < 7) {                       /* 正常模式：指数符号位 + 两位指数 */
        if (eng_exp < 0) io_display_put_char(pos, '-');
        pos++;                            /* 指数符号位固定占一位，正指数留空 */
        e_abs = (eng_exp < 0) ? -eng_exp : eng_exp;
        {
            uint8_t tens = 0;
            while (e_abs >= 10) { e_abs -= 10; tens++; }
            io_display_put_char(pos++, (uint8_t)('0' + tens));
            io_display_put_char(pos++, (uint8_t)('0' + e_abs));
        }
    }
    io_display_update();
}

void fmt_value_ndig(float v, uint8_t ndig) {
    float av;
    int d = 0;
    uint8_t r = 0;
    bool neg;
    if (!math_finite(v)) {
        fmt_str("E-0F");
        return;
    }
    neg = (v < 0.0f);
    if (v == 0.0f) {
        av = 0.0f;
        neg = false;
    } else {
        av = neg ? -v : v;
        while (av >= 10.0f) {
            av = av / 10.0f; d++;
            if (r == 2) r = 0; else r++;
        }
        while (av < 1.0f) {
            av = av * 10.0f; d--;
            if (r == 0) r = 2; else r--;
        }
    }
    if (d < -99 || d > 99) {
        fmt_str("E-0F");
        return;
    }
    show_eng(av, d, r, neg, ndig);
}

