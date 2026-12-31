/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */

/* 显示格式化测试：在主机上编译 src/display_fmt.c，经 mock_io 的 cap_buf
   捕获 8 位显示缓冲，断言渲染后的字符串（工程计数法 ndig=4 与全精度
   ndig=7、进位溢出、指数边界、错误码）。
   运行：
     gcc -O1 -Wall -I. -I../../src test_display_fmt.c \
         ../../src/display_fmt.c ../../src/calc_math.c mock_io.c -lm -o /tmp/tdf && /tmp/tdf */
#include <stdio.h>
#include <math.h>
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

/* cap_buf → 可打印字符串：0 显示为空格，0x80 标志在其字符后补 '.' */
static void render(char *out) {
    int p = 0, i;
    for (i = 0; i < 8; i++) {
        uint8_t c = cap_buf[i];
        out[p++] = (c & 0x7F) ? (char)(c & 0x7F) : ' ';
        if (c & 0x80) out[p++] = '.';
    }
    out[p] = 0;
}

static void chk4(const char *name, float v, const char *want) {
    char buf[12];
    fmt_value_ndig(v, 4);
    render(buf);
    chk_str(name, buf, want);
}

static void chk7(const char *name, float v, const char *want) {
    char buf[12];
    fmt_value_ndig(v, 7);
    render(buf);
    chk_str(name, buf, want);
}

int main(void) {
    /* 正常模式 ndig=4：[符号][4 位有效数字][指数符号][两位指数] */
    chk4("zero", 0.0f, " 0.000 00");
    chk4("42", 42.0f, " 42.00 00");
    chk4("-42", -42.0f, "-42.00 00");
    chk4("1.3e9", 1.3e9f, " 1.300 09");
    chk4("-1.3e9", -1.3e9f, "-1.300 09");
    chk4("0.001", 0.001f, " 1.000-03");
    chk4("-0.001", -0.001f, "-1.000-03");
    chk4("1234567", 1234567.0f, " 1.235 06");
    chk4("0.5", 0.5f, " 500.0-03");
    chk4("1", 1.0f, " 1.000 00");
    chk4("999", 999.0f, " 999.0 00");
    chk4("1e38", 1e38f, " 100.0 36");
    chk4("1e-38", 1e-38f, " 10.00-39");
    /* 进位溢出：9.9999→10.0 小数点右移；999.99→1000 指数 +3 重归一。
       （9.99f/999.9f 的 float32 表示略小于十进制值，不进位，见下两项） */
    chk4("9.99 no carry", 9.99f, " 9.990 00");
    chk4("9.9999 carry", 9.9999f, " 10.00 00");
    chk4("999.9 no carry", 999.9f, " 999.9 00");
    chk4("999.99 carry", 999.99f, " 1.000 03");
    chk4("0.0001", 0.0001f, " 100.0-06");
    /* 指数超两位范围与非有限值 → E-0F（float 指数域实际限 ±38，±99 仅防御） */
    chk4("1e39 inf", 1e38f * 10.0f, "E-0F    ");
    chk4("inf", INFINITY, "E-0F    ");
    chk4("nan", NAN, "E-0F    ");
    /* 全精度模式 ndig=7：隐藏指数 */
    chk7("zero 7", 0.0f, " 0.000000");
    chk7("42 7", 42.0f, " 42.00000");
    chk7("-42 7", -42.0f, "-42.00000");
    chk7("1.3e9 7", 1.3e9f, " 1.300000");
    chk7("9.99 7", 9.99f, " 9.990000");
    chk7("999.9 7", 999.9f, " 999.9001");
    chk7("1.9999999 carry 7", 1.9999999f, " 2.000000");

    printf("\n%d checks, %d failures\n", count, fails);
    return fails != 0;
}
