/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net>
 *
 * Forth 字典行为测试（BCD 版，设计 06）：在主机上编译 src/forth.c +
 * calc_math.c + display_fmt.c + bcd.c，经 forth_press() 模拟按键
 * （页/key_id 布局见 forth.c 的 key_bytes 表），栈值用 9 位十进制串精确比对，
 * 或与 long double 参考值按相对误差比对。
 * 运行：tools/host-tests/run.sh，或
 *   gcc -O1 -Wall -I. -I../../src test_forth.c ../../src/forth.c ../../src/bcd.c \
 *       ../../src/calc_math.c ../../src/bcd_consts.c ../../src/display_fmt.c mock_io.c -lm -o /tmp/tf && /tmp/tf */
#include <stdio.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "forth.h"
#include "calc_math.h"
#include "mock_io.h"

static int fails = 0, count = 0;

/* "[-]d[.ddd][e[-]ee]" → bcd_t（至多 9 位有效数字，精确；多余位丢弃） */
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

static long double L(const bcd_t *x) {
    char buf[64];
    int i, p = 0;
    buf[p++] = x->s ? '-' : '+';
    for (i = 0; i < 9; i++) buf[p++] = (char)('0' + BCD_DIG(x, i));
    sprintf(buf + p, "e%d", (int)x->e - 99 - 8);
    return strtold(buf, NULL);
}

static bcd_t tv;   /* 取栈值做值比较的临时 */

static void print_b(const bcd_t *x) {
    char buf[64];
    int i, p = 0;
    buf[p++] = x->s ? '-' : '+';
    buf[p++] = (char)('0' + BCD_DIG(x, 0));
    buf[p++] = '.';
    for (i = 1; i < 9; i++) buf[p++] = (char)('0' + BCD_DIG(x, i));
    sprintf(buf + p, "e%d", (int)x->e - 99);
    fputs(buf, stdout);
}

/* 与 9 位十进制串逐位相同 */
static void chk(const char *name, bcd_t got, const char *want) {
    bcd_t w = B(want);
    count++;
    if (memcmp(&got, &w, sizeof got) != 0) {
        printf("  FAIL %-28s got ", name); print_b(&got); printf(" want %s\n", want);
        fails++;
    }
}

static void chk_true(const char *name, int cond) {
    count++;
    if (!cond) { printf("  FAIL %-28s expected true\n", name); fails++; }
}

/* 输入回显：位置 0 符号 + 7 个字符（小数点附在前一字符后，同模拟器的 display_text） */
static void disp_text(char *out) {
    int i, n = 0;
    for (i = 0; i < 8; i++) {
        uint8_t c = (uint8_t)(cap_buf[i] & 0x7F);
        out[n++] = c ? (char)c : ' ';
        if (cap_buf[i] & 0x80) out[n++] = '.';
    }
    while (n > 0 && out[n - 1] == ' ') n--;   /* 去掉末尾空位，期望串可写短些 */
    out[n] = 0;
}

static void chk_disp(const char *name, const char *want) {
    char got[20];
    disp_text(got);
    count++;
    if (strcmp(got, want) != 0) { printf("  FAIL %-28s got '%s' want '%s'\n", name, got, want); fails++; }
}

/* 相对误差 ≤ reltol（|ref| < 1 时用绝对误差） */
static void chk_rel(const char *name, bcd_t got, double ref, double reltol) {
    long double g = L(&got);
    count++;
    if (fabsl((long double)g - ref) > reltol * (fabsl(ref) > 1.0 ? fabsl(ref) : 1.0)) {
        printf("  FAIL %-28s got ", name); print_b(&got); printf(" ref %.20Lg\n", (long double)ref);
        fails++;
    }
}

#define P0(k) forth_press(0, k)
#define P1(k) forth_press(1, k)
#define P2(k) forth_press(2, k)

static void press_digit(int d) { forth_press(0, d == 0 ? 16 : d <= 3 ? 11 + d : d <= 6 ? 4 + d : d - 3); }

/* 键入十进制串 "[-]mantissa[.[e[-]exp]]"：CHS 在尾数/指数输入之后按（对输入取负），
 * EE 进入指数模式；指数最多两位。*/
static void D(const char *s) {
    int neg = 0, i, n;
    char mant[32], exp_[8];
    n = 0;
    if (*s == '-') { neg = 1; s++; }
    while (*s && *s != 'e' && *s != 'E') mant[n++] = *s++;
    mant[n] = 0;
    exp_[0] = 0;
    if (*s) {
        int eneg = 0, k = 0;
        s++;
        if (*s == '-') { eneg = 1; s++; }
        if (*s == '+') s++;
        while (*s && k < 2) exp_[k++] = *s++;
        exp_[k] = 0;
        (void)eneg;
        for (i = 0; mant[i]; i++) {
            if (mant[i] == '.') forth_press(0, 17);
            else press_digit(mant[i] - '0');
        }
        if (neg) P0(2);
        P0(1);
        if (eneg) P0(2);
        for (i = 0; exp_[i]; i++) press_digit(exp_[i] - '0');
        return;
    }
    for (i = 0; mant[i]; i++) {
        if (mant[i] == '.') forth_press(0, 17);
        else press_digit(mant[i] - '0');
    }
    if (neg) P0(2);
}

#define X() forth_stack(0)
#define Y() forth_stack(1)
#define Z() forth_stack(2)
#define T() forth_stack(3)
#define R() do { forth_init(); math_set_angle(ANG_DEG); } while (0)

int main(void) {
    /* 输入规则：9 位有效数字（第 10 位起忽略），EE 两位指数，EE 99 合法 */
    R(); D("123"); P0(18); chk("123 Enter", X(), "123");
    R(); D("007"); P0(18); chk("007 -> 7", X(), "7");
    R(); D("0.000000000123456789012345"); P0(18); chk("9 sig digits", X(), "1.23456789e-10");
    R(); D("1.3"); P0(1); D("12"); P0(18); chk("1.3 EE 12", X(), "1.3e12");
    R(); D("7"); P0(18);
    D("1"); P0(1); D("99"); P0(18);
    chk_true("EE 99 no error", !forth_err_flag());
    chk("EE 99 value", X(), "1e99"); chk("EE 99 Y kept", Y(), "7");
    R(); D("1"); P0(1); D("129"); P0(18);
    chk_true("EE 129 no error", !forth_err_flag());
    chk("EE third digit ignored", X(), "1e12");
    R(); D("9.99999999"); P0(1); D("99"); P0(18);
    chk_true("9.99..e99 no error", !forth_err_flag()); chk("max value", X(), "9.99999999e99");
    R(); D("7"); P0(18);
    D("999999999"); P0(1); D("99"); P0(18);          /* 9.99999999e107 → 溢出 */
    chk_true("EE 99 overflow err", forth_err_flag());
    chk("overflow X kept", X(), "7"); chk("overflow Y kept", Y(), "0");
    chk_true("overflow input cleared", !forth_input_active());
    R(); D("7"); P0(18);
    D("123456789"); D("5"); P0(18); chk("10th digit ignored", X(), "123456789");
    R(); D("123456789"); D("9"); D("9"); D("9"); P0(18); chk("11th+ digits ignored", X(), "123456789");
    /* 输入回显：位置 0 是符号，输入串只占 1..7；超过 7 个字符右对齐滚动。曾把阈值写成
       > 8，恰好 8 个字符时第 8 个被写到位置 8（不可见，且越界写到了 display_buf 之外），
       第 9 个字符才一下子滚两位。cap_oflow 记录任何越界位置的写入。 */
    { static const char *step[9] = { " 1", " 12", " 123", " 1234", " 12345", " 123456", " 1234567", " 2345678", " 3456789" };
      static const char dig[9] = { '1', '2', '3', '4', '5', '6', '7', '8', '9' };
      int k; char d[2];
      R(); cap_oflow = 0;
      for (k = 0; k < 9; k++) { d[0] = dig[k]; d[1] = 0; D(d); chk_disp("echo scroll", step[k]); }
      P0(1); chk_disp("echo E after 9 digits", " 456789E"); D("9"); chk_disp("echo exp 1st digit", " 56789E9");
      D("9"); chk_disp("echo exp 2nd digit", " 6789E99");
      chk_true("echo no out-of-range write", cap_oflow == 0);
      R(); D("1.234567"); chk_disp("echo 7 chars with dot", " 1.234567"); D("8"); chk_disp("echo 8th char scrolls", " 2345678");
      P0(2); chk_disp("echo CHS sign position", "-2345678");
      chk_true("echo no out-of-range write 2", cap_oflow == 0);
      R(); D("1234567"); P0(1); chk_disp("echo E after 7 digits", " 234567E");   /* len 8 → 滚动，E 可见 */
      chk_true("echo no out-of-range write 3", cap_oflow == 0); }
    R(); D("0.000000000001"); P0(18); chk("tiny input", X(), "1e-12");
    R(); D("1"); P0(1); D("99"); P0(2); P0(18);          /* 1 EE 99 CHS(指数取负) */
    chk("1e-99", X(), "1e-99");
    R(); D("1"); P0(1); D("99"); P0(2); P0(18); P0(2);   /* CHS 作用于 X */
    chk("-1e-99 chs", X(), "-1e-99");
    R(); D("0.0000000000001"); P0(1); D("99"); P0(2); P0(18);   /* 1e-13 × 10^-99 = 1e-112 → 下溢 */
    chk_true("underflow no err", !forth_err_flag()); chk("underflow zero", X(), "0");
    R(); D("12"); P0(3); P0(18); chk("12 DEL -> 1", X(), "1");
    R(); D("12"); P1(3); chk_true("C clears input", !forth_input_active());
    R(); D("5"); P0(2); P0(18); chk("CHS input", X(), "-5");
    R(); D("5"); P0(18); P0(2); chk("CHS no input", X(), "-5");
    R(); D("5"); P0(18); P0(2); P0(2); chk("CHS twice", X(), "5");
    R(); D("0"); P0(18); P0(2); chk("CHS zero canonical", X(), "0");
    /* 13 位指数限制：前导 0 过多时蜂鸣但不改值 */
    R(); D("0.0000000000000000000000012345"); P0(18); chk("leading zeros kept", X(), "1.2345e-24");

    /* Page 0 四则与栈 */
    R(); D("2"); P0(18); D("3"); P0(19); chk("2 Enter 3 +", X(), "5");
    R(); D("2"); P0(18); D("3"); P0(15); chk("2 Enter 3 -", X(), "-1");
    R(); D("2"); P0(18); D("3"); P0(11); chk("2 Enter 3 x", X(), "6");
    R(); D("6"); P0(18); D("3"); P0(7);  chk("6 Enter 3 /", X(), "2");
    R(); D("1"); P0(18); D("3"); P0(7);  chk("1/3", X(), "0.333333333");
    R(); D("2"); P0(18); D("3"); P0(7);  chk("2/3 ties away", X(), "0.666666667");
    R(); D("123456789"); P0(18); D("1"); P0(19); chk("9-digit add", X(), "123456790");
    R(); D("123456789"); P0(18); D("9"); P0(11); chk("9-digit mul", X(), "1.11111110e9");   /* 1111111101 → 9 位 */
    R(); D("1e60"); P0(18); D("1e60"); P0(11);                       /* 1e120 溢出，X 保持 */
    chk_true("1e120 overflow", forth_err_flag()); chk("1e120 X kept", X(), "1e60");
    R(); D("5"); P0(18); P0(18); chk("Enter dup X", X(), "5"); chk("Enter dup Y", Y(), "5");
    R(); D("5"); P0(18); D("0"); P0(7); chk_true("div0 err", forth_err_flag()); chk("div0 X kept", X(), "5");
    R(); D("2"); P0(19); chk_true("no err on +", !forth_err_flag());
    R(); D("9.99999999e99"); P0(18); D("9.99999999e99"); P0(19); chk_true("max+max overflow", forth_err_flag());
    chk("max+max X kept", X(), "9.99999999e99"); chk("max+max Y kept", Y(), "9.99999999e99");
    R(); D("1e-99"); P0(18); D("1e-99"); P0(7); chk("min/min", X(), "1");
    R(); D("1e-99"); P0(18); D("1e99"); P0(7); chk("underflow to 0", X(), "0");
    R(); D("-7"); P0(18); D("0"); P0(19); chk("-7 + 0 keeps sign", X(), "-7");

    /* Page 1 函数 */
    R(); D("30"); P1(4); chk("SIN 30 DEG", X(), "0.5");
    R(); D("90"); P1(5); chk("COS 90 DEG", X(), "0");
    R(); D("60"); P1(5); chk("COS 60 DEG", X(), "0.5");
    R(); D("45"); P1(6); chk("TAN 45 DEG", X(), "1");
    R(); D("89.9999999"); P1(6); chk_rel("TAN 89.9999999", X(), 1 / tan(1e-7 * M_PI / 180), 1e-9);
    R(); D("90"); P1(6); chk_true("TAN 90 err", forth_err_flag()); chk("TAN 90 X kept", X(), "90");
    R(); D("16"); P1(16); chk("SQRT 16", X(), "4");
    R(); D("2"); P1(16); chk_rel("SQRT 2", X(), sqrt(2), 5e-9);
    R(); D("-4"); P1(16); chk_true("SQRT -4 err", forth_err_flag()); chk("SQRT -4 X kept", X(), "-4");
    R(); D("2"); P0(18); D("3"); P1(15); chk("2^3", X(), "8");
    R(); D("27"); P0(18); D("3"); P1(19); chk("27^(1/3)", X(), "3");
    R(); D("8"); P0(18); D("3"); P1(19); chk("8 cbrt", X(), "2");
    R(); D("-8"); P0(18); D("3"); P1(19); chk("-8 cbrt", X(), "-2");
    R(); D("-8"); P0(18); D("2"); P1(19); chk_true("root -8,2 err", forth_err_flag()); chk("root -8,2 X kept", X(), "-8");   /* 域检查在入栈前，输入被清除 */
    R(); D("8"); P0(18); D("0"); P1(19); chk_true("root 8,0 err", forth_err_flag());
    R(); D("-2"); P0(18); D("0.5"); P1(15); chk_true("(-2)^0.5 err", forth_err_flag()); chk("(-2)^0.5 X kept", X(), "-2");
    R(); D("-2"); P0(18); D("3"); P1(15); chk("(-2)^3", X(), "-8");
    R(); D("-2"); P0(18); D("-3"); P1(15); chk("(-2)^-3", X(), "-0.125");
    R(); D("0"); P0(18); D("0"); P1(15); chk("0^0", X(), "1");
    R(); D("0"); P0(18); D("-1"); P1(15); chk_true("0^-1 err", forth_err_flag());
    R(); D("10"); P0(18); D("100"); P1(15); chk_true("10^100 overflow", forth_err_flag()); chk("10^100 X kept", X(), "100");
    R(); D("2"); P0(18); D("100"); P1(15); chk("2^100", X(), "1.26765060e30");
    P1(1); chk("pi", X(), "3.14159265359");
    P1(2); chk("e", X(), "2.71828183");
    R(); D("100"); P1(18); chk("LOG 100", X(), "2");
    R(); D("2"); P1(18); chk_rel("LOG 2", X(), log10(2.0), 5e-9);
    R(); D("1e99"); P1(18); chk("LOG 1e99", X(), "99");
    R(); D("2"); P1(13); chk_rel("EXP 2", X(), exp(2), 5e-9);
    R(); D("1"); P1(13); chk_rel("EXP 1", X(), exp(1), 5e-9);
    R(); D("2"); P1(14); chk("10^2", X(), "100");
    R(); D("2"); P1(14); P1(18); chk("LOG 10^2 = 2", X(), "2");
    R(); D("4"); P1(12); chk("4^2", X(), "16");
    R(); D("4"); P1(11); chk("1/4", X(), "0.25");
    R(); D("3"); P1(11); chk("1/3", X(), "0.333333333");
    R(); D("0"); P1(11); chk_true("1/0 err", forth_err_flag()); chk("1/0 X kept", X(), "0");
    R(); D("2"); P1(8); chk_true("ASIN 2 domain err", forth_err_flag()); chk("ASIN err X kept", X(), "2");
    R(); D("0.5"); P1(8); chk("ASIN 0.5", X(), "30");
    R(); D("1"); P1(8); chk("ASIN 1", X(), "90");
    R(); D("-1"); P1(9); chk("ACOS -1", X(), "180");
    R(); D("0.5"); P1(9); chk_rel("ACOS 0.5", X(), acos(0.5) * 180 / M_PI, 5e-9);
    R(); D("1"); P1(10); chk("ATAN 1", X(), "45");
    R(); D("1e99"); P1(10); chk("ATAN 1e99", X(), "90");
    R(); D("1e-99"); P1(10); chk("ATAN 1e-99", X(), "5.72957795e-98");
    R(); D("1"); P1(7); chk_true("DRG -> RAD", math_get_angle() == ANG_RAD);
    P0(18); D("1.57079632679"); P1(4); chk("SIN(pi/2-) RAD", X(), "1");
    P1(7); chk_true("DRG -> GRAD", math_get_angle() == ANG_GRAD);
    D("100"); P1(4); chk("SIN 100 gon", X(), "1");
    P1(7); chk_true("DRG -> DEG", math_get_angle() == ANG_DEG);

    /* Page 2 栈操作 */
    R(); D("1"); P0(18); D("2"); P2(3); chk("SWAP X (S4 short press)", X(), "1"); chk("SWAP Y", Y(), "2");
    R(); D("1"); P0(18); D("2"); P0(18); D("3"); P0(18); D("4"); P2(6);
    chk("DROP keeps T", X(), "3"); chk("DROP keeps T Y", Y(), "2");
    chk("DROP keeps T Z", Z(), "1"); chk("DROP keeps T T", T(), "1");
    R(); D("1"); P0(18); D("2"); P0(18); D("3"); P0(18); D("4"); P2(7);
    chk("ROLL X", X(), "3"); chk("ROLL Y", Y(), "2"); chk("ROLL Z", Z(), "1"); chk("ROLL T", T(), "4");
    R(); D("5"); P0(18); D("6"); P0(18); D("3"); P2(4); chk("CLX X", X(), "0"); chk("CLX Y", Y(), "5");
    R(); D("5"); P0(18); D("3"); P2(5); chk("CLST X", X(), "0"); chk("CLST Y", Y(), "0");
    R(); D("3.75"); P2(12); chk("INT 3.75", X(), "3");
    R(); D("-3.75"); P2(12); chk("INT -3.75", X(), "-3");
    R(); D("1e50"); D("7"); P2(12); chk("INT 1e50", X(), "1e50");
    R(); D("0.5"); P2(12); chk("INT 0.5", X(), "0");
    R(); D("3.75"); P2(13); chk("FRAC 3.75", X(), "0.75");
    R(); D("-3.75"); P2(13); chk("FRAC -3.75", X(), "-0.75");
    R(); D("1e50"); P2(13); chk("FRAC 1e50", X(), "0");
    R(); D("-5"); P0(2); P2(14); chk("ABS -5", X(), "5");
    R(); D("5"); P2(15); chk("5!", X(), "120");
    R(); D("20"); P2(15); chk("20!", X(), "2.43290201e18");
    R(); D("35"); P2(15); chk("35!", X(), "1.03331480e40");
    R(); D("69"); P2(15); chk("69!", X(), "1.71122452e98");
    R(); D("70"); P2(15); chk_true("70! overflow err", forth_err_flag()); chk("70! X kept", X(), "70");
    R(); D("256"); P2(15); chk_true("256! overflow err", forth_err_flag());
    R(); D("2.5"); P2(15); chk_true("2.5! domain err", forth_err_flag()); chk("2.5! X kept", X(), "2.5");
    R(); D("-1"); P2(15); chk_true("-1! domain err", forth_err_flag());

    /* 单存储器（HP 语义）：S2 STO / S3 RCL；RCL 先提交输入再压入 M；无 MC，清 M 用 0 STO */
    R(); chk("M power-on zero", forth_memory(), "0");
    D("5"); P2(1); chk("STO commits input", X(), "5");
    chk_true("STO clears input", !forth_input_active());
    chk("STO stores X", forth_memory(), "5"); chk("STO keeps X", X(), "5");
    P2(2); chk("RCL pushes M", X(), "5"); chk("RCL lifts old X to Y", Y(), "5");
    R(); D("5"); P2(1); D("7"); P0(18); D("8");                     /* M = 5，栈 (8, 7, 0, 0) */
    P2(2); chk("RCL X is M", X(), "5"); chk("RCL Y old X", Y(), "8"); chk("RCL Z old Y", Z(), "7");
    D("99"); P2(2); chk("RCL commits typed value", X(), "5"); chk("RCL typed value in Y", Y(), "99");
    R(); D("5"); P2(1); D("7"); P0(18);
    D("999999999"); P0(1); D("99"); P2(2);                           /* 输入溢出：COMMIT 出错，不压 M */
    chk_true("RCL input overflow err", forth_err_flag()); chk("RCL input overflow X kept", X(), "7");
    chk("RCL input overflow Y kept", Y(), "5"); chk("RCL overflow M unchanged", forth_memory(), "5");
    /* RCL RCL × = M²；RCL π × = π·M */
    R(); D("5"); P2(1); P2(2); P2(2); P0(11); chk("RCL RCL x", X(), "25");
    R(); D("5"); P2(1); P2(2); P1(1); P0(11); chk("RCL pi x", X(), "15.7079633");
    /* 清 M：0 STO（压一个 0 进栈），DROP 找回原 X */
    R(); D("3"); P0(18); D("0"); P2(1); chk("0 STO clears M", forth_memory(), "0");
    chk("0 STO pushes 0", X(), "0"); chk("0 STO old X in Y", Y(), "3");
    P2(6); chk("DROP restores X", X(), "3"); P2(2); chk("RCL after 0 STO", X(), "0");
    /* 原来 MR 的"顶掉输错的数"：DROP 丢掉输入（栈未动）再 RCL */
    R(); D("5"); P2(1); D("99"); P2(6); chk_true("DROP clears input", !forth_input_active()); chk("DROP keeps X", X(), "5");
    P2(2); chk("DROP RCL X", X(), "5"); chk("DROP RCL Y", Y(), "5");
    R(); D("2"); P0(18); D("3"); P0(18); D("4"); P0(18); D("5");
    P2(1); chk("STO input X", X(), "5"); chk("STO input Y", Y(), "4");
    chk("STO input Z", Z(), "3"); chk("STO input T", T(), "2");
    P2(2); chk("RCL X", X(), "5"); chk("RCL Y", Y(), "5"); chk("RCL Z", Z(), "4"); chk("RCL T", T(), "3");
    R(); D("9.99999999e99"); P2(1); D("1e99"); P2(1);
    chk_true("STO big ok", !forth_err_flag()); chk("STO big M", forth_memory(), "1e99");
    R(); D("9"); P2(1); D("999999999"); P0(1); D("99"); P2(1);
    chk_true("STO overflow err", forth_err_flag());
    chk("STO overflow M unchanged", forth_memory(), "9");
    chk_true("STO overflow input cleared", !forth_input_active());
    /* 预留键只蜂鸣，不改变栈 */
    R(); D("7"); P0(18); D("8"); P0(18);
    P2(11); chk("reserved S12 keeps X", X(), "8"); chk("reserved S12 keeps Y", Y(), "7");
    P2(16); chk("reserved S17 keeps X", X(), "8"); chk("reserved S17 keeps Y", Y(), "7");
    P2(17); chk("reserved S18 keeps X", X(), "8"); chk("reserved S18 keeps Y", Y(), "7");
    P2(18); chk("reserved S19 keeps X", X(), "8"); chk("reserved S19 keeps Y", Y(), "7");
    P2(19); chk("reserved S20 keeps X", X(), "8"); chk("reserved S20 keeps Y", Y(), "7");

    /* ---- 组合词条精度扫掠：sin/acos/log10/10^x 全部经 Forth 词条 ---- */
    { double d; char s[32]; long double x;
      R(); for (d = -720; d <= 720; d += 30) { snprintf(s, sizeof s, "%.10Lf", (long double)d); D(s); x = strtold(s, NULL); P1(4); chk_rel("sin DEG", X(), sin((double)x * M_PI / 180), 5e-9); }
      R(); for (d = -720; d <= 720; d += 30) { snprintf(s, sizeof s, "%.10Lf", (long double)d); D(s); x = strtold(s, NULL); P1(5); chk_rel("cos DEG", X(), cos((double)x * M_PI / 180), 5e-9); }
      R(); for (d = -720; d <= 720; d += 30) { if (fmod(fabs(d), 180.0) == 90) continue; snprintf(s, sizeof s, "%.10Lf", (long double)d); D(s); x = strtold(s, NULL); P1(6); chk_rel("tan DEG", X(), tan((double)x * M_PI / 180), 5e-9); }
      R(); for (d = -1; d <= 1.001; d += 0.1) { snprintf(s, sizeof s, "%.10Lf", (long double)d); D(s); x = strtold(s, NULL); P1(9); chk_rel("acos DEG", X(), acos((double)x) * 180 / M_PI, 5e-9); }
      R(); P1(7); /* -> RAD */
      for (d = -12.5; d <= 12.5; d += 0.5) { snprintf(s, sizeof s, "%.10Lf", (long double)d); D(s); x = strtold(s, NULL); P1(4); chk_rel("sin RAD", X(), sin((double)x), 5e-9); }
      for (d = -12.5; d <= 12.5; d += 0.5) { snprintf(s, sizeof s, "%.10Lf", (long double)d); D(s); x = strtold(s, NULL); P1(5); chk_rel("cos RAD", X(), cos((double)x), 5e-9); }
      P1(7); /* -> GRAD */
      for (d = -400; d <= 400; d += 40) { snprintf(s, sizeof s, "%.10Lf", (long double)d); D(s); x = strtold(s, NULL); P1(4); chk_rel("sin GRAD", X(), sin((double)x * M_PI / 200), 5e-9); }
      P1(7);
      R(); for (d = -3; d <= 3; d += 0.5) { snprintf(s, sizeof s, "%.10Lf", (long double)d); D(s); x = strtold(s, NULL); P1(14); chk_rel("10^x", X(), pow(10, (double)x), 5e-9); }
    }
    /* LOG 固定值：输入 1 EE ±|k| = 10^k，LOG 应得 k */
    { int k; char eb[4]; for (k = -99; k <= 99; k += 7) {
        R(); D("1"); P0(1); if (k < 0) P0(2);
        snprintf(eb, sizeof eb, "%d", k < 0 ? -k : k); D(eb);
        P1(18); { char w[16]; snprintf(w, sizeof w, "%d", k); chk("LOG 10^k", X(), w); }
    } }
    /* 大角度：3600000° 与 1e12 rad */
    R(); D("3600000"); P1(4); chk("sin 3600000", X(), "0");           /* 精确十进制输入：3600000 mod 360 = 0 */
    R(); D("1000000"); P1(5); chk_rel("cos 1e6 deg", X(), cos(1e6 * M_PI / 180), 5e-9);
    R(); D("1e20"); P1(4); tv = X(); chk_true("sin 1e20 bounded", !forth_err_flag() && L(&tv) <= 1 && L(&tv) >= -1);

    /* ---- 随机数（设计 04 / 06）：SEED 42 后序列与 tools/host-tests/rnd_model.py 一致 ---- */
    { const char *seq[6] = { "0.373658274", "0.990209013", "0.436819748", "0.676976292", "0.544292968", "0.547592748" };

      int i; bcd_t lo, hi;
      R(); D("42"); P2(8); chk("SEED consumes X", X(), "0"); chk_true("SEED no err", !forth_err_flag());
      for (i = 0; i < 6; i++) { P2(9); chk("SEED 42 RND seq", X(), seq[i]); }
      R(); D("42"); P0(18); P2(8); P2(9); chk("SEED via Enter RND", X(), seq[0]);
      R(); D("43"); P2(8); P2(9); tv = X(); { bcd_t w = B(seq[0]); chk_true("SEED 43 differs", memcmp(&tv, &w, sizeof(bcd_t)) != 0); }
      R(); D("-42"); P2(8); P2(9); tv = X(); { bcd_t w = B(seq[0]); chk_true("SEED -42 differs", memcmp(&tv, &w, sizeof(bcd_t)) != 0); }
      R(); D("7"); P0(18); D("8"); P0(18); P2(9); chk("RND pushes (Y=old X)", Y(), "8"); chk("RND pushes (Z=old Y)", Z(), "7");
      R(); lo = B("1"); hi = B("0");
      for (i = 0; i < 2000; i++) { P2(9); tv = X(); count++; if (!(L(&tv) >= 0.0 && L(&tv) < 1.0)) { printf("  FAIL RND range "); print_b(&tv); printf("\n"); fails++; break; } if (L(&tv) < L(&lo)) lo = tv; if (L(&tv) > L(&hi)) hi = tv; }
      chk_true("RND spread", L(&lo) < 0.01L && L(&hi) > 0.99L);
      /* RNDI（线程码 w_rndi）：SEED 42 后 [1,6] 序列；栈效果同二元运算：(结果, 旧 Z, 旧 T, 旧 T) */
      { int want[6] = { 3, 6, 3, 5, 4, 4 };
        R(); D("42"); P2(8);
        for (i = 0; i < 6; i++) { D("1"); P0(18); D("6"); P2(10); { char w[8]; snprintf(w, sizeof w, "%d", want[i]); chk("RNDI [1,6] seq", X(), w); } }
      }
      R(); D("7"); P0(18); D("8"); P0(18); D("1"); P0(18); D("42"); P2(8);
      D("3"); P2(10); chk("RNDI preserves Z", Y(), "8"); chk("RNDI preserves T", Z(), "7"); chk("RNDI T dup", T(), "7"); chk("RNDI result", X(), "2");   /* 闭区间 [1,3]：INT(1 + 3·u) = INT(2.121) = 2 */
      /* RNDI 中间环节溢出（hi−lo ≥ 1e100）：forth_run 出错即停、栈恢复不变 */
      R(); D("7"); P0(18); D("8"); P0(18);
      D("-5"); P0(1); D("99"); P0(18);           /* lo = -5e99 */
      D("6"); P0(1); D("99"); P0(18);            /* hi =  6e99 → hi−lo = 1.1e100 溢出 */
      P2(10);
      chk_true("RNDI overflow err", forth_err_flag());
      chk("RNDI err X restored", X(), "6e99"); chk("RNDI err Y restored", Y(), "-5e99");
      chk("RNDI err Z restored", Z(), "8"); chk("RNDI err T restored", T(), "7");
      /* SEED 不校验：非整数、0、大数均可，同值重播确定 */
      { bcd_t a, b;
        R(); D("2.5"); P2(8); P2(9); a = X();
        R(); D("2.5"); P2(8); P2(9); b = X();
        chk("SEED 2.5 reseed", b, "0.969033661"); chk("SEED 2.5 reseed 2", a, "0.969033661");
        R(); D("0"); P2(8); P2(9); a = X();
        R(); D("0"); P2(8); P2(9); b = X();
        chk_true("SEED 0 reseed (fallback)", memcmp(&a, &b, sizeof a) == 0);
        R(); D("1"); P0(1); D("99"); P2(8); P2(9); tv = X(); chk_true("SEED 1e99 ok", !forth_err_flag() && L(&tv) >= 0.0L && L(&tv) < 1.0L);
      }
    }

    /* 输入溢出：COMMIT 不入栈，组合词条后续 CFA 停止 */
    R(); D("7"); P0(18); D("8"); P0(18);
    D("999999999"); P0(1); D("99"); P2(10); /* RNDI */
    chk_true("RNDI input overflow err", forth_err_flag());
    chk("RNDI input overflow X kept", X(), "8");
    chk("RNDI input overflow Y kept", Y(), "7");
    chk("RNDI input overflow Z kept", Z(), "0");
    /* 直接原语后的计算也必须停止：INT 不得继续改写 X */
    R(); D("7"); P0(18); D("999999999"); P0(1); D("99"); P2(12);
    chk_true("INT input overflow err", forth_err_flag());
    chk("INT input overflow X kept", X(), "7");
    /* x^y/root 的预检查须把溢出输入识别为溢出，而非域错误 */
    R(); D("2"); P0(18); D("999999999"); P0(1); D("99"); P1(15);
    chk_true("POW input overflow err", forth_err_flag());
    chk("POW input overflow X kept", X(), "2");
    /* 错误后任意键恢复 */
    R(); D("1"); P0(18); D("0"); P0(7); chk_true("err set", forth_err_flag()); P0(18); chk_true("err cleared by key", !forth_err_flag());

    printf("\n%d checks, %d failures\n", count, fails);
    return fails != 0;
}
