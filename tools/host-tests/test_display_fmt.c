/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net>
 *
 * 显示格式化测试：在主机上编译 src/display_fmt.c，经 mock_io 的 cap_buf
 * 捕获 8 位显示缓冲，断言渲染后的字符串（工程计数法 ndig=4 与全精度
 * ndig=7、进位溢出、指数边界）。
 * 运行：tools/host-tests/run.sh，或
 *   gcc -O1 -Wall -I. -I../../src test_display_fmt.c ../../src/display_fmt.c \
 *       ../../src/bcd.c ../../src/calc_math.c ../../src/bcd_consts.c mock_io.c -lm -o /tmp/tdf && /tmp/tdf */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "display_fmt.h"
#include "mock_io.h"

static int fails = 0, count = 0;

static void chk_str(const char *name, const char *got, const char *want) {
    count++;
    if (strcmp(got, want) != 0) {
        printf("  FAIL %-28s got \"%s\" want \"%s\"\n", name, got, want);
        fails++;
    }
}

/* cap_buf → 可打印字符串：0 显示为空格 */
static void render(char *out) {
    int p = 0, i;
    for (i = 0; i < 8; i++) {
        uint8_t c = cap_buf[i];
        out[p++] = (c & 0x7F) ? (char)(c & 0x7F) : ' ';
        if (c & 0x80) out[p++] = '.';
    }
    out[p] = 0;
}

/* 十进制串 → bcd_t（至多 9 位有效数字） */
static bcd_t B(const char *s) {
    bcd_t r;
    int neg = 0, e = 0, nd = 0, i, seen = 0, frac = 0;
    unsigned char d[9] = {0};
    bcd_zero(&r);
    if (*s == '-') { neg = 1; s++; }
    for (; *s && *s != 'e'; s++) {
        if (*s == '.') { frac = 1; continue; }
        if (*s == '0' && !seen) { if (frac) e--; continue; }
        seen = 1;
        if (nd < 9) d[nd] = (unsigned char)(*s - '0');
        nd++;
        if (frac) e--;
    }
    if (*s == 'e') e += atoi(s + 1);
    if (nd == 0) return r;
    r.s = (uint8_t)neg;
    r.m[0] = (uint8_t)(d[0] << 4);
    for (i = 1; i < 9; i++) {
        if (i & 1) r.m[i >> 1] |= d[i]; else r.m[i >> 1] = (uint8_t)(d[i] << 4);
    }
    r.e = (uint8_t)(e + nd - 1 + BCD_BIAS);
    return r;
}

static void chk4(const char *name, const char *v, const char *want) {
    char buf[12];
    bcd_t x = B(v);
    fmt_value_ndig(&x, 4);
    render(buf);
    chk_str(name, buf, want);
}

static void chk7(const char *name, const char *v, const char *want) {
    char buf[12];
    bcd_t x = B(v);
    fmt_value_ndig(&x, 7);
    render(buf);
    chk_str(name, buf, want);
}

int main(void) {
    /* 正常模式 ndig=4：[符号][4 位有效数字][指数符号][两位指数] */
    chk4("zero", "0", " 0.000 00");
    chk4("-0 canonical", "-0", " 0.000 00");
    chk4("42", "42", " 42.00 00");
    chk4("-42", "-42", "-42.00 00");
    chk4("1.3e9", "1.3e9", " 1.300 09");
    chk4("-1.3e9", "-1.3e9", "-1.300 09");
    chk4("0.001", "0.001", " 1.000-03");
    chk4("-0.001", "-0.001", "-1.000-03");
    chk4("9-digit int", "123456789", " 123.5 06");
    chk4("0.5", "0.5", " 500.0-03");
    chk4("1", "1", " 1.000 00");
    chk4("999", "999", " 999.0 00");
    chk4("1e99", "1e99", " 1.000 99");
    chk4("1e-99", "1e-99", " 1.000-99");
    chk4("9.99e-99", "9.99e-99", " 9.990-99");
    chk4("1e-98", "1e-98", " 10.00-99");
    chk4("1e-97", "1e-97", " 100.0-99");
    chk4("9.99999999e99", "9.99999999e99", " 10.00 99");
    chk4("1e8+1", "100000001", " 100.0 06");
    chk4("9 digits", "3.14159265", " 3.142 00");
    chk4("0.1", "0.1", " 100.0-03");
    chk4("1.5e-12", "1.5e-12", " 1.500-12");
    chk4("-123.456", "-123.456", "-123.5 00");
    chk4("99.99", "99.99", " 99.99 00");
    /* 进位溢出：9.9999→10.0 小数点右移；999.99→1000 指数 +3 重归一 */
    chk4("9.99 no carry", "9.99", " 9.990 00");
    chk4("9.9999 carry", "9.9999", " 10.00 00");
    chk4("999.9 no carry", "999.9", " 999.9 00");
    chk4("999.99 carry", "999.99", " 1.000 03");
    chk4("0.0001", "0.0001", " 100.0-06");
    chk4("0.99999 carry", "0.99999", " 1.000 00");
    chk4("999999 carry", "999999", " 1.000 06");
    chk4("9.99999999 carry", "9.99999999", " 10.00 00");
    chk4("99.9999 carry", "99.9999", " 100.0 00");
    chk4("0.00099999 carry", "0.00099999", " 1.000-03");
    chk4("ties 5 up", "1.2345", " 1.235 00");
    chk4("ties 4 down", "1.2344", " 1.234 00");
    chk4("round 5 exact", "2.5", " 2.500 00");
    chk4("4-digit exact", "1.234", " 1.234 00");
    /* 全精度模式 ndig=7：隐藏指数 */
    chk7("zero 7", "0", " 0.000000");
    chk7("42 7", "42", " 42.00000");
    chk7("-42 7", "-42", "-42.00000");
    chk7("1.3e9 7", "1.3e9", " 1.300000");
    chk7("9.99 7", "9.99", " 9.990000");
    chk7("999.9 7", "999.9", " 999.9000");
    chk7("1.9999999 carry 7", "1.9999999", " 2.000000");
    chk7("pi 7", "3.14159265", " 3.141593");
    chk7("e 7", "2.71828183", " 2.718282");
    chk7("9999999 no carry 7", "9999999", " 9.999999");     /* 7 位输入无第 8 位，不进位 */
    chk7("999999.9 no carry 7", "999999.9", " 999.9999");
    chk7("99999999 carry 7", "99999999", " 100.0000");       /* 9999999|9 → 进位，1e8 = 100e6 */
    chk7("999999.99 carry 7", "999999.99", " 1.000000");
    chk7("123456789 7", "123456789", " 123.4568");
    chk7("0.123456789 7", "0.123456789", " 123.4568");
    chk7("-0.0001234567 7", "-0.0001234567", "-123.4567");
    chk7("1e-99 7", "1e-99", " 1.000000");
    chk7("6.02214076e23 7", "6.02214076e23", " 602.2141");
    chk7("69! 7", "1.71122452e98", " 171.1225");          /* 1.711e98 = 171.1e96 */
    chk7("0.5 7", "0.5", " 500.0000");

    printf("\n%d checks, %d failures\n", count, fails);
    return fails != 0;
}
