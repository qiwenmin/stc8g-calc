/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */

#include "display_fmt.h"
#include "io.h"
#include <stdint.h>
#include "bcd.h"

/* 双 unsigned char 的除/模才内联 DIV AB（uint8 常量除法会被 SDCC 提升为 int 调 __divsint） */
#define DIV10(v)   ((uint8_t)((unsigned char)(v) / (unsigned char)10))
#define MOD10(v)   ((uint8_t)((unsigned char)(v) % (unsigned char)10))

void fmt_str(__code const char *s) {
    uint8_t i = 0;
    io_display_clear();
    while (s[i] && i < 8) {
        io_display_put_char(i, (uint8_t)s[i]);
        i++;
    }
    io_display_update();
}

/* 有效数字缓冲：仅 fmt_value_ndig 使用，无重入（XRAM，省内部 RAM） */
__xdata static uint8_t dig[PDIG];

/* 工程计数法显示：指数取 3 的整倍数，尾数 ndig 位有效数字（末位按第 ndig+1 位
   四舍五入、ties 远离零）。bcd_t 的 9 位尾数直接按 nibble 取出，指数就是 e−99。
   ndig = 4（正常模式）8 位分配为
     [符号位][4 位有效数字，小数点在第 k 位后，1 ≤ k ≤ 3][指数符号位][两位指数]
   例如 -42 显示为 "-42.00 00"，1.3e9 显示为 " 1.300 09"；
   ndig = 7（Fn 长按全精度预览）隐藏指数：
     [符号位][7 位有效数字，小数点在第 k 位后]
   例如 -42 显示为 "-42.00000"，1.3e9 显示为 " 1.300000"。正数符号位留空。 */
/* 跨 io_* 调用的局部量用静态变量，省去 SDCC 每次调用前后的寄存器保护 */
static uint8_t d_pos, d_k, d_i, d_neg;
static int8_t d_e;

static void show_eng(const __xdata bcd_t *v, uint8_t ndig) {
    __xdata uint8_t *p, *q;
    const __xdata uint8_t *m;
    int8_t eng, r;

    for (m = v->m, q = dig; q != dig + 2 * (PM - 1);) {   /* nibble 直取前 8 位 */
        *q++ = (uint8_t)(*m >> 4);
        *q++ = (uint8_t)(*m++ & 0x0F);
    }
    *q = (uint8_t)(*m >> 4);                            /* 第 9 位 */
    d_neg = v->s;
    d_e = (int8_t)(v->e - BCD_BIAS);
    if (bcd_is_zero(v)) { d_e = 0; d_neg = 0; }
    if (dig[ndig] >= 5) {                        /* 舍入到 ndig 位（ties 远离零） */
        for (p = dig + ndig; p != dig;) {
            if (++*--p < 10) break;
            *p = 0;
            if (p == dig) {                      /* 全部进位：9.999→10.00，量级 +1 */
                *p = 1;
                for (q = dig + 1; q != dig + PDIG;) *q++ = 0;
                d_e++;
            }
        }
    }
    r = d_e;                                     /* r = e mod 3（floor），减法循环免取模 */
    while (r >= 3) r = (int8_t)(r - 3);
    while (r < 0) r = (int8_t)(r + 3);
    eng = (int8_t)(d_e - r);                     /* 工程指数：3 的倍数 */
    d_k = (uint8_t)(r + 1);                      /* 整数位数 1..3 */
    io_display_clear();
    if (d_neg) io_display_put_char(0, '-');
    d_pos = 1;                                   /* 符号位固定占一位，正数留空 */
    for (p = dig, d_i = 0; d_i < d_k; d_i++) io_display_put_char(d_pos++, (uint8_t)('0' + *p++));
    io_display_put_dot((uint8_t)(d_pos - 1));
    for (; d_i < ndig; d_i++) io_display_put_char(d_pos++, (uint8_t)('0' + *p++));
    if (ndig < 7) {                              /* 正常模式：指数符号位 + 两位指数 */
        uint8_t ea = (eng < 0) ? (uint8_t)-eng : (uint8_t)eng;
        if (eng < 0) io_display_put_char(d_pos, '-');
        d_pos++;                                 /* 指数符号位固定占一位，正指数留空 */
        io_display_put_char(d_pos++, (uint8_t)('0' + DIV10(ea)));
        io_display_put_char(d_pos, (uint8_t)('0' + MOD10(ea)));
    }
    io_display_update();
}

void fmt_value_ndig(const __xdata bcd_t *v, uint8_t ndig) {
    show_eng(v, ndig);
}
