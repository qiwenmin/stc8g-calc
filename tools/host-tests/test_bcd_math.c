/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net>
 *
 * BCD 数学库主机测试：gcc 编译 src/bcd.c + src/calc_math.c，与 libm 的
 * long double（x86 80 位，64 位尾数 ≈ 19 位十进制）参考值比较，误差以
 * ulp(9)（公开格式最后一位的 1 个单位）计。基本运算 ≤ 0.5 ulp 的
 * “正确舍入”判定以 tools/host-tests/check_decimal.py（Python decimal，
 * 经 ctypes 调用本库）为最终验收。
 *
 * 运行：tools/host-tests/run.sh，或
 *   gcc -O1 -Wall -I. -I../../src test_bcd_math.c ../../src/bcd.c \
 *       ../../src/calc_math.c ../../src/bcd_consts.c -lm -o /tmp/tb && /tmp/tb */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "calc_math.h"

static int fails = 0, count = 0;
static long double worst = 0;
static char worst_n[64] = "";
static const char *group = "";

/* "[-]d[.ddd][e[-]ee]" → bcd_t（至多 9 位有效数字，精确；多余的位丢弃） */
static bcd_t B(const char *s) {
    bcd_t r;
    int neg = 0, e = 0, nd = 0, i, seen = 0, frac = 0;
    unsigned char d[9] = {0};
    bcd_zero(&r);
    if (*s == '-') { neg = 1; s++; }
    for (; *s && *s != 'e'; s++) {
        if (*s == '.') { frac = 1; continue; }
        if (*s == '0' && !seen) { if (frac) e--; continue; }   /* 前导 0：只有小数点后的才降指数 */
        seen = 1;
        if (nd < 9) d[nd] = (unsigned char)(*s - '0');
        nd++;
        if (frac) e--;                                          /* 值 = D_str × 10^e，D_str 共 nd 位 */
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

static void S(const bcd_t *x, char *buf) {
    int i, p = 0;
    buf[p++] = x->s ? '-' : '+';
    buf[p++] = (char)('0' + BCD_DIG(x, 0));
    buf[p++] = '.';
    for (i = 1; i < 9; i++) buf[p++] = (char)('0' + BCD_DIG(x, i));
    sprintf(buf + p, "e%d", (int)x->e - 99);
}

static long double L(const bcd_t *x) {
    char buf[64];
    S(x, buf);
    return strtold(buf, NULL);
}

static void print_b(const bcd_t *x) {
    char buf[64];
    S(x, buf);
    fputs(buf, stdout);
}

/* |got − ref| 以 got 的 ulp(9) 计 */
static long double ulp_err(const bcd_t *got, long double ref) {
    long double g = L(got), u;
    if (fabsl(ref) < 1e-4950L) return (g == 0) ? 0 : 1e9L;
    u = powl(10, (long double)(got->e - 99 - 8));
    return fabsl(g - ref) / u;
}

static void begin(const char *g) { group = g; worst = 0; worst_n[0] = 0; }
static void end(void) { printf("%-14s worst %.3Lf ulp  (%s)\n", group, worst, worst_n); }

static void chk(const char *n, const bcd_t *got, long double ref, long double max_ulp) {
    long double e = ulp_err(got, ref);
    count++;
    if (e > worst) { worst = e; strncpy(worst_n, n, sizeof worst_n - 1); worst_n[sizeof worst_n - 1] = 0; }
    if (e > max_ulp) {
        printf("  FAIL %-10s got ", n); print_b(got);
        printf("  ref %.20Lg  err %.3Lf ulp\n", ref, e);
        fails++;
    }
}

static void chk_err(const char *n, math_err got, math_err want) {
    count++;
    if (got != want) { printf("  FAIL %-10s error %d, want %d\n", n, got, want); fails++; }
}

static void chk_true(const char *n, int c) {
    count++;
    if (!c) { printf("  FAIL %-10s expected true\n", n); fails++; }
}

typedef void (*unary_fn)(__xdata bcd_t *);

/* 一元函数：输入字符串 → 调用 → 无错且 ≤ max_ulp */
static void T(unary_fn fn, const char *n, const char *in, long double ref, long double max_ulp) {
    bcd_t v = B(in);
    fn(&v);
    if (bcd_last_err != M_OK) { char b[64]; snprintf(b, sizeof b, "%s(%s)", n, in); chk_err(b, bcd_last_err, M_OK); return; }
    chk(n, &v, ref, max_ulp);
}

#define PI 3.14159265358979323846264338327950288L

/* 角度串 s（单位 ang）→ 弧度 long double */
static long double to_rad(const char *s, angle_mode ang) {
    long double v = strtold(s, NULL);
    if (ang == ANG_DEG) return v * PI / 180;
    if (ang == ANG_GRAD) return v * PI / 200;
    return v;
}
static long double from_deg(long double deg, angle_mode ang) {
    if (ang == ANG_DEG) return deg;
    if (ang == ANG_GRAD) return deg * 200 / 180 * (PI / PI);   /* 100 gon = 90° */
    return deg * PI / 180;
}

/* 以 step 扫 [lo, hi]，fn 为 sin/cos/tan（which 0/1/2） */
static void trig_sweep(const char *n, int which, long double lo, long double hi, long double step, angle_mode ang) {
    long double d;
    char s[64];
    static char name[32];
    snprintf(name, sizeof name, "%s %s", n, ang == ANG_DEG ? "DEG" : ang == ANG_RAD ? "RAD" : "GRAD");
    for (d = lo; d <= hi + step / 2; d += step) {
        bcd_t v;
        long double r, c;
        snprintf(s, sizeof s, "%.8Le", d);
        r = to_rad(s, ang);
        c = cosl(r);
        v = B(s);
        if (which == 0) { bcd_sin(&v); chk(name, &v, sinl(r), 5); }
        else if (which == 1) { bcd_cos(&v); chk(name, &v, c, 5); }
        else {
            if (fabsl(c) < 1e-13L) continue;
            bcd_tan(&v);
            if (bcd_last_err != M_OK) { printf("  FAIL tan %s unexpected err\n", s); fails++; continue; }
            chk(name, &v, tanl(r), 5);
        }
    }
}

static void inv_sweep(const char *n, int is_asin, long double lo, long double hi, long double step, angle_mode ang) {
    long double d;
    char s[64];
    for (d = lo; d <= hi + step / 2; d += step) {
        bcd_t v;
        snprintf(s, sizeof s, "%.8Le", d);
        v = B(s);
        if (is_asin) { bcd_asin(&v); chk(n, &v, from_deg(asinl(strtold(s, NULL)) * 180 / PI, ang), 5); }
        else { bcd_atan(&v); chk(n, &v, from_deg(atanl(strtold(s, NULL)) * 180 / PI, ang), 5); }
    }
}

/* 参考值舍入到 9 位有效数字（glibc 的 printf 对 long double 正确舍入） */
static long double round12(long double v) {
    char buf[64];
    if (v == 0 || fabsl(v) < 1e-4950L) return 0;
    snprintf(buf, sizeof buf, "%.8Le", v);
    return strtold(buf, NULL);
}

static int skipped = 0;

/* 四则：与 long double 参考值比较。long double 只有 64 位尾数，9 位十进制输入
   一般不能精确表示；输入的二进制误差在 + − 的抵消、× ÷ 的恰好半单位处会被放大，
   这类情形按误差估计跳过（由 check_decimal.py 用 Python decimal 精确判定）。
   能判定的情形要求 ≤ 1 ulp（设计 06 §2；ties 方向不同也正好差 1 ulp）。 */
static void chk_bin(const char *n, const bcd_t *got, const bcd_t *orig, long double x, long double y, int op) {
    long double ref, noise, ulp;
    count++;
    if (op == 0) ref = x + y; else if (op == 1) ref = x - y; else if (op == 2) ref = x * y; else ref = x / y;
    if (fabsl(ref) >= 9.999999995e99L) { chk_err(n, bcd_last_err, M_OVERFLOW); chk_true("unchanged", memcmp(got, orig, sizeof(bcd_t)) == 0); return; }
    if (bcd_last_err != M_OK) { printf("  FAIL %s unexpected error %d\n", n, bcd_last_err); fails++; return; }
    if (fabsl(ref) < 5e-100L) ref = 0;
    if (ref == 0) { chk(n, got, 0, 0.01L); return; }
    /* 输入二进制表示误差（相对 ~5e-20）传到结果的绝对量，与结果的 ulp(12) 相比 */
    noise = (op < 2) ? 5e-20L * (fabsl(x) + fabsl(y)) : 5e-20L * fabsl(ref) * 2;
    ulp = fabsl(L(got)) * 1e-9L;
    if (noise / ulp > 0.01L) { skipped++; return; }
    chk(n, got, round12(ref), 1.01L);
}

/* 指定参考值的幂测试（参考值无法用 long double 精确表达时用） */
static void pow_case_ref(const char *ys, const char *xs, long double ry, long double max_ulp) {
    bcd_t y = B(ys), x = B(xs);
    bcd_pow(&y, &x);
    if (bcd_last_err != M_OK) { printf("  FAIL pow %s^%s error %d\n", ys, xs, bcd_last_err); fails++; count++; return; }
    { char nm[64]; snprintf(nm, sizeof nm, "pow %s^%s", ys, xs); chk(nm, &y, ry, max_ulp); }
}

static void pow_case(const char *ys, const char *xs, long double max_ulp) {
    bcd_t y = B(ys), x = B(xs);
    long double yy = strtold(ys, NULL), xx = strtold(xs, NULL), ry;
    if (yy == 0 && xx < 0) { bcd_pow(&y, &x); chk_err("pow 0^neg", bcd_last_err, M_DIV0); return; }
    if (xx == 0) ry = 1;                    /* 0^0 = 1 */
    else if (yy == 0) ry = 0;
    else {
        /* 参考值：整数指数用精确整数幂（long double 可容 ≤ 19 位），否则 exp(x·ln|y|) */
        long double ax = fabsl(xx);
        if (ax == floorl(ax) && ax <= 60) {
            long double p = 1; int k;
            for (k = 0; k < (int)ax; k++) p *= fabsl(yy);
            if (ax > 0 && fmodl(ax, 2) == 1 && yy < 0) p = -p;
            ry = (xx < 0) ? 1 / p : p;
        } else ry = expl(xx * logl(fabsl(yy))) * ((yy < 0 && fmodl(ax, 2) == 1) ? -1 : 1);
    }
    bcd_pow(&y, &x);
    if (bcd_last_err != M_OK) { printf("  FAIL pow %s^%s error %d\n", ys, xs, bcd_last_err); fails++; count++; return; }
    if (fabsl(ry) < 5e-100L) { char nm[64]; snprintf(nm, sizeof nm, "pow underflow %s^%s", ys, xs); chk(nm, &y, 0, 0.01L); return; }
    { char nm[64]; snprintf(nm, sizeof nm, "pow %s^%s", ys, xs); chk(nm, &y, ry, max_ulp); }
}

int main(void) {
    long double d;
    char s[64];
    int i, j;
    static const char *nums[] = { "1", "2", "3", "0.5", "0.1", "7", "9.99999999", "1.00000001",
        "123456789", "3.14159265", "1e10", "1e-10", "1e99", "1e-99", "6.02214076e23", "1.602176634e-19" };
    const int nn = (int)(sizeof(nums) / sizeof(nums[0]));
    bcd_t tmpb;

    /* ---------------- 四则（long double 参考，≤ 1 ulp） ---------------- */
    begin("add/sub/mul/div");
    for (i = 0; i < nn; i++) for (j = 0; j < nn; j++) {
        bcd_t a, o = B(nums[i]), b = B(nums[j]);
        long double x = L(&o), y = L(&b);
        a = o; bcd_add(&a, &b); chk_bin("add", &a, &o, x, y, 0);
        a = o; bcd_sub(&a, &b); chk_bin("sub", &a, &o, x, y, 1);
        a = o; bcd_mul(&a, &b); chk_bin("mul", &a, &o, x, y, 2);
        a = o; bcd_div(&a, &b); chk_bin("div", &a, &o, x, y, 3);
    }
    for (i = 0; i < 20000; i++) {
        bcd_t a, o, b;
        long double x, y;
        snprintf(s, sizeof s, "%d.%08de%d", rand() % 9 + 1, rand(), rand() % 160 - 80);
        a = B(s); o = a; x = L(&a);
        snprintf(s, sizeof s, "%d.%08de%d", rand() % 9 + 1, rand(), rand() % 160 - 80);
        b = B(s); y = L(&b);
        j = rand() % 4;
        if (j == 0) { bcd_add(&a, &b); chk_bin("add*", &a, &o, x, y, 0); }
        else if (j == 1) { bcd_sub(&a, &b); chk_bin("sub*", &a, &o, x, y, 1); }
        else if (j == 2) { bcd_mul(&a, &b); chk_bin("mul*", &a, &o, x, y, 2); }
        else { bcd_div(&a, &b); chk_bin("div*", &a, &o, x, y, 3); }
        if (fails > 20) break;
    }
    { /* 符号、抵消、规格化 */
        bcd_t a, b;
        a = B("-0"); chk_true("canonical -0", !a.s && bcd_is_zero(&a));
        a = B("5"); b = B("-5"); bcd_add(&a, &b); chk("5 + -5", &a, 0, 0); chk_true("5 + -5 canonical", !a.s);
        a = B("5"); b = B("3"); bcd_sub(&a, &b); chk("5-3", &a, 2, 0);
        a = B("3"); b = B("5"); bcd_sub(&a, &b); chk("3-5", &a, -2, 0);
        a = B("-3"); b = B("-5"); bcd_sub(&a, &b); chk("-3 - -5", &a, 2, 0);
        a = B("-3"); b = B("5"); bcd_add(&a, &b); chk("-3+5", &a, 2, 0);
        a = B("-5"); b = B("3"); bcd_add(&a, &b); chk("-5+3", &a, -2, 0);
        a = B("0"); b = B("-7"); bcd_sub(&a, &b); chk("0 - -7", &a, 7, 0);
        a = B("0"); b = B("-7"); bcd_add(&a, &b); chk("0 + -7", &a, -7, 0);
        a = B("1e99"); b = B("9.99999999e98"); bcd_add(&a, &b); chk("1e99 + 9.99e98", &a, 2e99L, 0);   /* 1.999999999999|5 → ties 远离零 → 2e99 */
        a = B("5e99"); b = B("5.00000001e99"); bcd_add(&a, &b); chk_err("round to 1e100", bcd_last_err, M_OVERFLOW); chk_true("round to 1e100 unchanged", L(&a) == 5e99L);
        a = B("4.99999999e99"); b = B("4.99999999e99"); bcd_add(&a, &b); chk("9.99999998e99", &a, 9.99999998e99L, 0);
        a = B("9.99999999e99"); b = B("9.99999999e99"); bcd_add(&a, &b); chk_err("max + max", bcd_last_err, M_OVERFLOW);
        a = B("9.99999999e99"); b = B("-9.99999999e99"); bcd_add(&a, &b); chk("max - max", &a, 0, 0);
        a = B("1e-99"); b = B("1e-99"); bcd_div(&a, &b); chk("1e-99/1e-99", &a, 1, 0);
        a = B("1e-99"); b = B("1e99"); bcd_div(&a, &b); chk_err("underflow", bcd_last_err, M_OK); chk("underflow zero", &a, 0, 0);
        chk_true("underflow canonical", !a.s);
        a = B("-1e-99"); b = B("1e99"); bcd_div(&a, &b); chk("underflow -zero", &a, 0, 0); chk_true("underflow -canonical", !a.s);
        a = B("5"); b = B("0"); bcd_div(&a, &b); chk_err("5/0", bcd_last_err, M_DIV0); chk_true("5/0 unchanged", L(&a) == 5);
        a = B("0"); b = B("0"); bcd_div(&a, &b); chk_err("0/0", bcd_last_err, M_DIV0);
        a = B("0"); b = B("5"); bcd_div(&a, &b); chk("0/5", &a, 0, 0);
        a = B("5"); b = B("0"); bcd_mul(&a, &b); chk("5*0", &a, 0, 0); chk_true("5*0 canonical", !a.s);
        a = B("-5"); b = B("0"); bcd_mul(&a, &b); chk_true("-5*0 canonical", !a.s && bcd_is_zero(&a));
        a = B("9.99999999e99"); b = B("-2"); bcd_mul(&a, &b); chk_err("overflow neg", bcd_last_err, M_OVERFLOW);
        a = B("9.99999999e99"); b = B("0.1"); bcd_mul(&a, &b); chk("max*0.1", &a, 9.99999999e98L, 0);
        a = B("0.333333333"); b = B("3"); bcd_mul(&a, &b); chk("1/3*3", &a, 0.999999999L, 0);
        a = B("1"); b = B("3"); bcd_div(&a, &b); chk("1/3", &a, 0.333333333L, 0);
        a = B("2"); b = B("3"); bcd_div(&a, &b); chk("2/3", &a, 0.666666667L, 0);   /* ties 远离零 */
        a = B("1"); b = B("6"); bcd_div(&a, &b); chk("1/6", &a, 0.166666667L, 0);
        a = B("1"); b = B("200000000000"); bcd_div(&a, &b); chk("1/2e11", &a, 5e-12L, 0);
        a = B("999999999"); b = B("2"); bcd_div(&a, &b); chk("999999999/2", &a, 5e8L, 0);   /* 499999999999.5 恰半单位，ties 远离零 → 5.00000000000e11 */
        /* 10 位（保护位）经 wto_bcd 舍入：第 10 位 5 → 进位（ties 远离零） */
        a = B("7"); math_clear_err(); (tmpb = B("999999999"), wfrom_bcd(&tmpb)); t[R0].b[9] = 5; wto_bcd(&a); chk("round 10th=5", &a, 1e9L, 0);   /* 9.99999999999|5 → 1.00000000000e12 */
        a = B("7"); math_clear_err(); (tmpb = B("123456789"), wfrom_bcd(&tmpb)); t[R0].b[9] = 4; t[R0].b[10] = 9; wto_bcd(&a); chk("round 10th=4", &a, 123456789.0L, 0);
        a = B("7"); math_clear_err(); (tmpb = B("123456789"), wfrom_bcd(&tmpb)); t[R0].b[9] = 5; t[R0].e = 88; wto_bcd(&a); chk("round 10th=5 e88", &a, 1.2345679e88L, 0);
        a = B("7"); math_clear_err(); (tmpb = B("999999999"), wfrom_bcd(&tmpb)); t[R0].b[9] = 5; t[R0].e = 99; wto_bcd(&a); chk_err("round carry overflow", bcd_last_err, M_OVERFLOW); chk_true("round carry overflow unchanged", L(&a) == 7);
        a = B("7"); math_clear_err(); (tmpb = B("999999999"), wfrom_bcd(&tmpb)); t[R0].b[9] = 5; t[R0].e = -100; wto_bcd(&a); chk("round carry to 1e-99", &a, 1e-99L, 0);   /* 9.99…|5e-100 → 1.00e-99 */
        a = B("7"); math_clear_err(); (tmpb = B("499999999999"), wfrom_bcd(&tmpb)); t[R0].e = -100; wto_bcd(&a); chk("underflow 4.99e-100", &a, 0, 0);
        a = B("7"); math_clear_err(); (tmpb = B("1"), wfrom_bcd(&tmpb)); t[R0].e = -101; wto_bcd(&a); chk("underflow 1e-101", &a, 0, 0);
        a = B("7"); math_clear_err(); (tmpb = B("1"), wfrom_bcd(&tmpb)); t[R0].e = 100; wto_bcd(&a); chk_err("1e100 overflow", bcd_last_err, M_OVERFLOW); chk_true("1e100 unchanged", L(&a) == 7);
    }
    printf("         (%d 项因 long double 参考值不够精确而跳过，见 check_decimal.py)\n", skipped);
    end();

    /* ---------------- sqrt ---------------- */
    begin("sqrt");
    T(bcd_sqrt, "sqrt2", "2", sqrtl(2), 5); T(bcd_sqrt, "sqrt3", "3", sqrtl(3), 5); T(bcd_sqrt, "sqrt9", "9", 3, 0);
    T(bcd_sqrt, "sqrt1e-6", "0.000001", 0.001L, 5); T(bcd_sqrt, "sqrt1e99", "1e99", powl(10, 49.5L), 5); T(bcd_sqrt, "sqrt1e-98", "1e-98", 1e-49L, 5);
    T(bcd_sqrt, "sqrt1e-99", "1e-99", powl(10, -49.5L), 5); T(bcd_sqrt, "sqrt9.99e99", "9.99999999e99", sqrtl(9.99999999e99L), 5);
    T(bcd_sqrt, "sqrt123", "123.456789", sqrtl(123.456789012L), 5); T(bcd_sqrt, "sqrt0.5", "0.5", sqrtl(0.5L), 5);
    T(bcd_sqrt, "sqrt1", "1", 1, 0); T(bcd_sqrt, "sqrt1.9", "1.9", sqrtl(1.9L), 5); T(bcd_sqrt, "sqrt9.9", "9.9", sqrtl(9.9L), 5);
    for (d = 1e-10; d < 1e10; d *= 3.7) { snprintf(s, sizeof s, "%.8Le", d); T(bcd_sqrt, "sqrt*", s, sqrtl(strtold(s, NULL)), 5); }
    { bcd_t v; v = B("-4"); bcd_sqrt(&v); chk_err("sqrt -4", bcd_last_err, M_DOMAIN); chk_true("sqrt -4 unchanged", L(&v) == -4);
      v = B("0"); bcd_sqrt(&v); chk_err("sqrt 0", bcd_last_err, M_OK); chk("sqrt 0 val", &v, 0, 0);
      v = B("-0"); bcd_sqrt(&v); chk_err("sqrt -0", bcd_last_err, M_OK); }
    end();

    /* ---------------- ln ---------------- */
    begin("ln");
    T(bcd_ln, "ln2", "2", logl(2), 5); T(bcd_ln, "ln10", "10", logl(10), 5); T(bcd_ln, "ln1e99", "1e99", 99 * logl(10), 5);
    T(bcd_ln, "ln1e-99", "1e-99", -99 * logl(10), 5); T(bcd_ln, "ln1+", "1.00000001", strtold("9.99999995e-9", NULL), 0.01L);   /* long double 表示不了 1+1e-11，期望值由 decimal 算出 */
    T(bcd_ln, "ln9.99", "9.99999999", logl(strtold("9.99999999", NULL)), 5); T(bcd_ln, "ln123", "123.456789", logl(123.456789012L), 5);
    T(bcd_ln, "lne", "2.71828183", logl(2.71828183L), 5); T(bcd_ln, "ln0.5", "0.5", logl(0.5L), 5); T(bcd_ln, "ln1", "1", 0, 0);
    T(bcd_ln, "ln7.7", "7.7", logl(7.7L), 5); T(bcd_ln, "ln1.9", "1.9", logl(1.9L), 5);
    for (d = 1e-10; d < 1e10; d *= 1.37) { snprintf(s, sizeof s, "%.8Le", d); T(bcd_ln, "ln*", s, logl(strtold(s, NULL)), 5); }
    { bcd_t v; v = B("-1"); bcd_ln(&v); chk_err("ln -1", bcd_last_err, M_DOMAIN); v = B("0"); bcd_ln(&v); chk_err("ln 0", bcd_last_err, M_DOMAIN); }
    end();

    /* ---------------- log10 / 10^x（16 位中间精度的衍生核） ---------------- */
    begin("log10");
    T(bcd_log10, "log10 100", "100", 2, 0); T(bcd_log10, "log10 1e99", "1e99", 99, 0); T(bcd_log10, "log10 1e-99", "1e-99", -99, 0);
    T(bcd_log10, "log10 2", "2", logl(2) / logl(10), 5); T(bcd_log10, "log10 1e-85", "1e-85", -85, 0); T(bcd_log10, "log10 0.5", "0.5", logl(0.5L) / logl(10), 5);
    T(bcd_log10, "log10 9.99e99", "9.99999999e99", 99.99999999565706L, 5);
    for (d = 1e-10; d < 1e10; d *= 1.37) { snprintf(s, sizeof s, "%.8Le", d); T(bcd_log10, "log10*", s, logl(strtold(s, NULL)) / logl(10), 5); }
    { bcd_t v; v = B("0"); bcd_log10(&v); chk_err("log10 0", bcd_last_err, M_DOMAIN); v = B("-1"); bcd_log10(&v); chk_err("log10 -1", bcd_last_err, M_DOMAIN); }
    end();
    begin("exp10");
    T(bcd_exp10, "10^2", "2", 100, 0); T(bcd_exp10, "10^99", "99", 1e99L, 0); T(bcd_exp10, "10^-99", "-99", 1e-99L, 0); T(bcd_exp10, "10^0", "0", 1, 0);
    T(bcd_exp10, "10^0.5", "0.5", sqrtl(10), 5); T(bcd_exp10, "10^-0.5", "-0.5", 1 / sqrtl(10), 5); T(bcd_exp10, "10^pi", "3.14159265", powl(10, 3.14159265L), 5);
    T(bcd_exp10, "10^99.99", "99.99", powl(10, 99.99L), 5); T(bcd_exp10, "10^-99.5", "-99.5", powl(10, -99.5L), 5);
    for (d = -40; d <= 40; d += 0.73) { snprintf(s, sizeof s, "%.8Le", d); T(bcd_exp10, "10^x*", s, powl(10, strtold(s, NULL)), 5); }
    { bcd_t v; v = B("100"); bcd_exp10(&v); chk_err("10^100", bcd_last_err, M_OVERFLOW); chk_true("10^100 unchanged", L(&v) == 100); }
    end();

    /* ---------------- exp ---------------- */
    begin("exp");
    T(bcd_exp, "exp1", "1", expl(1), 5); T(bcd_exp, "exp-1", "-1", expl(-1), 5); T(bcd_exp, "exp0", "0", 1, 0);
    T(bcd_exp, "exp10", "10", expl(10), 5); T(bcd_exp, "exp-10", "-10", expl(-10), 5); T(bcd_exp, "exp100", "100", expl(100), 5);
    T(bcd_exp, "exp-100", "-100", expl(-100), 5); T(bcd_exp, "exp230", "230.25", expl(230.25L), 5); T(bcd_exp, "exp-228", "-228", expl(-228), 5);
    T(bcd_exp, "exp0.3466", "0.34657359", expl(0.34657359L), 5); T(bcd_exp, "exp-0.3466", "-0.34657359", expl(-0.34657359L), 5);
    T(bcd_exp, "exp1e-12", "0.000000000001", expl(strtold("0.000000000001", NULL)), 5); T(bcd_exp, "exp-228.649", "-228.649", expl(-228.649L), 5);
    for (d = -40; d <= 40; d += 0.37) { snprintf(s, sizeof s, "%.8Le", d); T(bcd_exp, "exp*", s, expl(strtold(s, NULL)), 5); }
    for (d = -230; d <= 230; d += 23.7) { snprintf(s, sizeof s, "%.8Le", d); T(bcd_exp, "exp big", s, expl(strtold(s, NULL)), 5); }
    { bcd_t v; v = B("230.26"); bcd_exp(&v); chk_err("exp 230.26", bcd_last_err, M_OVERFLOW); chk_true("exp ovf unchanged", L(&v) == 230.26L);
      v = B("1e99"); bcd_exp(&v); chk_err("exp 1e99", bcd_last_err, M_OVERFLOW);
      v = B("-228.65"); bcd_exp(&v); chk_err("exp -228.65", bcd_last_err, M_OK); chk("exp -228.65", &v, 0, 0);
      v = B("-228.6"); bcd_exp(&v); chk("exp -228.6", &v, expl(-228.6L), 5);
      v = B("99.9999999"); bcd_exp(&v); chk("exp 100ish", &v, expl(99.9999999L), 5); }
    end();

    /* ---------------- 三角：DEG / RAD / GRAD ---------------- */
    math_set_angle(ANG_DEG);
    begin("sin DEG"); trig_sweep("sin", 0, -720, 720, 7.5, ANG_DEG); end();
    begin("cos DEG"); trig_sweep("cos", 1, -720, 720, 7.5, ANG_DEG); end();
    begin("tan DEG"); trig_sweep("tan", 2, -720, 720, 7.5, ANG_DEG); end();
    T(bcd_sin, "sin30", "30", 0.5, 0); T(bcd_cos, "cos60", "60", 0.5, 0); T(bcd_sin, "sin90", "90", 1, 0); T(bcd_cos, "cos180", "180", -1, 0);
    T(bcd_sin, "sin0", "0", 0, 0); T(bcd_tan, "tan45", "45", 1, 0); T(bcd_tan, "tan0", "0", 0, 0);
    T(bcd_cos, "cos359.99", "359.999999", cosl(strtold("359.999999", NULL) * PI / 180), 5);
    T(bcd_cos, "cos89.99", "89.9999999", sinl(strtold("1e-7", NULL) * PI / 180), 5);     /* cos(90° − 1e-7°) = sin(1e-7°) */
    T(bcd_tan, "tan89.99", "89.9999999", 1 / tanl(strtold("1e-7", NULL) * PI / 180), 5);
    T(bcd_sin, "sin3600000", "3600000", sinl(3600000 * PI / 180), 5);
    T(bcd_cos, "cos1e6", "1000000", cosl(1e6L * PI / 180), 5);
    T(bcd_sin, "sin1e6", "1000000", sinl(1e6L * PI / 180), 5);
    T(bcd_cos, "cos1e7", "10000000", cosl(1e7L * PI / 180), 5);
    T(bcd_cos, "cos1234567", "1234567.89", cosl(1234567.89L * PI / 180), 5);
    T(bcd_tan, "tan1234567", "1234567.89", tanl(1234567.89L * PI / 180), 5);
    T(bcd_cos, "cos1e8", "100000000", cosl(1e8L * PI / 180), 5);
    T(bcd_cos, "cos1e12", "1000000000000", cosl(fmodl(1e12L, 360) * PI / 180), 5);   /* 10^12 mod 360 = 280 */
    { bcd_t v; long double r;
      v = B("90"); bcd_tan(&v); chk_err("tan 90", bcd_last_err, M_DIV0); chk_true("tan 90 unchanged", L(&v) == 90);
      v = B("270"); bcd_tan(&v); chk_err("tan 270", bcd_last_err, M_DIV0); v = B("-90"); bcd_tan(&v); chk_err("tan -90", bcd_last_err, M_DIV0);
      v = B("360"); bcd_tan(&v); chk("tan 360", &v, 0, 0);
      for (i = 0; i < 8; i++) { snprintf(s, sizeof s, "1e%d", 14 + 10 * i); v = B(s); bcd_cos(&v); chk_err("cos huge ok", bcd_last_err, M_OK); chk_true("cos huge bounded", fabsl(L(&v)) <= 1); }
      v = B("9.99999999e99"); bcd_sin(&v); chk_err("sin max ok", bcd_last_err, M_OK); chk_true("sin max bounded", fabsl(L(&v)) <= 1);
      v = B("-1e50"); bcd_cos(&v); chk_err("cos -1e50 ok", bcd_last_err, M_OK); chk_true("cos -1e50 bounded", fabsl(L(&v)) <= 1);
      (void)r; }
    math_set_angle(ANG_RAD);
    begin("sin RAD"); trig_sweep("sin", 0, -12.6, 12.6, 0.13, ANG_RAD); end();
    begin("cos RAD"); trig_sweep("cos", 1, -12.6, 12.6, 0.13, ANG_RAD); end();
    begin("tan RAD"); trig_sweep("tan", 2, -12.6, 12.6, 0.13, ANG_RAD); end();
    /* 函数零点附近：long double 参考值受输入二进制舍入限制，期望值用 Python decimal 预先算好
       （cos(1.57079632679) = π/2 − x = 4.89661923132e-12；sin(6.28318530717) = x − 2π） */
    T(bcd_cos, "cos pi/2-", "1.57079633", strtold("-3.20510338e-9", NULL), 5);
    T(bcd_sin, "sin 2pi-", "6.28318531", strtold("2.82041352e-9", NULL), 5);
    T(bcd_cos, "cos pi-", "3.14159265", -1, 0);
    T(bcd_sin, "sin 1e4", "10000", sinl(1e4L), 5); T(bcd_cos, "cos 1e6", "1000000", cosl(1e6L), 5);
    T(bcd_sin, "sin 1e7", "10000000", sinl(1e7L), 5); T(bcd_cos, "cos 1e8", "100000000", cosl(1e8L), 5);
    T(bcd_tan, "tan 1e6", "1000000", tanl(1e6L), 5); T(bcd_cos, "cos 12345.6789", "12345.6789", cosl(12345.6789L), 5);
    { bcd_t v; v = B("1.57079633"); bcd_tan(&v); chk_err("tan pi/2+3e-9 ok", bcd_last_err, M_OK); chk("tan pi/2+3e-9", &v, strtold("-3.12002417e8", NULL), 5);   /* cos = −3.2e-9，|cos| > 1e-14，合法大值 */
      v = B("1e20"); bcd_sin(&v); chk_err("sin 1e20 ok", bcd_last_err, M_OK); chk_true("sin 1e20 bounded", fabsl(L(&v)) <= 1);
      v = B("9.99999999e99"); bcd_cos(&v); chk_err("cos max ok", bcd_last_err, M_OK); chk_true("cos max bounded", fabsl(L(&v)) <= 1);
      v = B("3.14159265"); bcd_tan(&v); chk("tan pi", &v, strtold("-3.58979324e-9", NULL), 5); }   /* x − π = −3.5898e-9 */
    math_set_angle(ANG_GRAD);
    begin("sin GRAD"); trig_sweep("sin", 0, -400, 400, 9.1, ANG_GRAD); end();
    begin("cos GRAD"); trig_sweep("cos", 1, -400, 400, 9.1, ANG_GRAD); end();
    begin("tan GRAD"); trig_sweep("tan", 2, -400, 400, 9.1, ANG_GRAD); end();
    T(bcd_sin, "sin100g", "100", 1, 0); T(bcd_tan, "tan50g", "50", 1, 0);
    { bcd_t v; v = B("100"); bcd_tan(&v); chk_err("tan 100", bcd_last_err, M_DIV0); v = B("1e6"); bcd_cos(&v); chk("cos 1e6 g", &v, cosl(1e6L * PI / 200), 5); }

    /* ---------------- 反三角 ---------------- */
    math_set_angle(ANG_DEG);
    begin("asin DEG"); inv_sweep("asin", 1, -1, 1.0001, 0.05, ANG_DEG); end();
    begin("atan DEG"); inv_sweep("atan", 0, -100, 100, 3.3, ANG_DEG); end();
    begin("atan small"); inv_sweep("atan", 0, -0.5, 0.5, 0.013, ANG_DEG); end();
    T(bcd_asin, "asin1", "1", 90, 0); T(bcd_asin, "asin-1", "-1", -90, 0); T(bcd_asin, "asin0.5", "0.5", 30, 0);
    T(bcd_asin, "asin0.999", "0.999999999", asinl(strtold("0.999999999", NULL)) * 180 / PI, 5);
    T(bcd_asin, "asin-0.999", "-0.999999999", asinl(strtold("-0.999999999", NULL)) * 180 / PI, 5);
    T(bcd_atan, "atan1", "1", 45, 0); T(bcd_atan, "atan-1", "-1", -45, 0); T(bcd_atan, "atan0", "0", 0, 0);
    T(bcd_atan, "atan1e99", "1e99", 90, 0); T(bcd_atan, "atan-1e-99", "-1e-99", atanl(-1e-99L) * 180 / PI, 5);
    T(bcd_atan, "atan tan(pi/8)", "0.414213562", atanl(0.414213562L) * 180 / PI, 5);
    T(bcd_atan, "atan tan(pi/16)", "0.198912367", atanl(0.198912367L) * 180 / PI, 5);
    T(bcd_atan, "atan tan(pi/32)", "0.0984914034", atanl(0.0984914034L) * 180 / PI, 5);
    T(bcd_atan, "atan 3", "3", atanl(3) * 180 / PI, 5); T(bcd_atan, "atan 0.3", "0.3", atanl(0.3L) * 180 / PI, 5);
    { bcd_t v; v = B("1.5"); bcd_asin(&v); chk_err("asin 1.5", bcd_last_err, M_DOMAIN); chk_true("asin 1.5 unchanged", L(&v) == 1.5);
      v = B("-1.00000001"); bcd_asin(&v); chk_err("asin -1.1", bcd_last_err, M_DOMAIN); }
    math_set_angle(ANG_RAD);
    begin("asin RAD"); inv_sweep("asin", 1, -1, 1.0001, 0.05, ANG_RAD); end();
    begin("atan RAD"); inv_sweep("atan", 0, -100, 100, 3.3, ANG_RAD); end();
    T(bcd_asin, "asin1 r", "1", PI / 2, 5); T(bcd_atan, "atan1 r", "1", PI / 4, 5); T(bcd_atan, "atan 1e99 r", "1e99", PI / 2, 5);
    math_set_angle(ANG_GRAD);
    T(bcd_asin, "asin1 g", "1", 100, 0); T(bcd_atan, "atan1 g", "1", 50, 0); T(bcd_asin, "asin0.5 g", "0.5", asinl(0.5L) * 200 / PI, 5);
    math_set_angle(ANG_DEG);

    /* ---------------- pow / root ---------------- */
    begin("pow/root");
    pow_case("2", "3", 0); pow_case("2", "-3", 0); pow_case("-2", "3", 0); pow_case("-2", "4", 0); pow_case("-2", "-3", 0);
    pow_case("2", "0.5", 5); pow_case("10", "3.14159265", 5); pow_case("0", "0", 0); pow_case("0", "5", 0);
    pow_case("1.01", "500", 5); pow_case("3", "30", 5); pow_case_ref("1.00000001", "10000000", strtold("1.10517092", NULL), 5);   /* e^(0.1 − 5e-13)，decimal 算出 */
    pow_case("1.00000001", "2000", 5);
    pow_case("2", "33", 0.5L); pow_case("2", "32", 0.5L); pow_case("7", "11", 0.5L);   /* 10 位整数正确舍入到 9 位：≤ 0.5 ulp */
    pow_case("1.5", "0.000000000001", 5);
    pow_case("2", "-1", 0); pow_case("0.5", "-2", 0); pow_case("5", "1", 0); pow_case("9.99999999", "2", 5);
    pow_case("-8", "3", 0); pow_case("-8", "2", 0); pow_case("1.9", "25.5", 5); pow_case("0.3", "0.3", 5); pow_case("10", "0.301029996", 5);
    pow_case("1e50", "0.5", 5); pow_case("1e-99", "0.5", 5); pow_case("1e-99", "-1", 5); pow_case("123456789", "3", 5);
    pow_case("2", "-400", 0);                                   /* 2^-400 ≈ 4e-121 → 下溢为 0 */
    pow_case("3", "2", 0); pow_case("999999999", "2", 0.5L);   /* 18 位整数正确舍入到 9 位 */
    { bcd_t y, x;
      y = B("10"); x = B("100"); bcd_pow(&y, &x); chk_err("10^100", bcd_last_err, M_OVERFLOW); chk_true("10^100 unchanged", L(&y) == 10);
      y = B("10"); x = B("99"); bcd_pow(&y, &x); chk("10^99", &y, 1e99L, 0);
      y = B("1e50"); x = B("2"); bcd_pow(&y, &x); chk_err("1e50^2 = 1e100", bcd_last_err, M_OVERFLOW); chk_true("1e50^2 unchanged", L(&y) == 1e50L);
      y = B("2"); x = B("64"); bcd_pow(&y, &x); chk("2^64", &y, 18446744073709551616.0L, 0.5L);    /* 20 位整数正确舍入到 9 位 */
      y = B("2"); x = B("100"); bcd_pow(&y, &x); chk("2^100", &y, 1.267650600228229401496703205376e30L, 5);
      y = B("-2"); x = B("0.5"); bcd_pow(&y, &x); chk_err("(-2)^0.5", bcd_last_err, M_DOMAIN); chk_true("(-2)^0.5 unchanged", L(&y) == -2);
      y = B("-2"); x = B("0.333333333"); bcd_pow(&y, &x); chk_err("(-2)^(1/3)", bcd_last_err, M_DOMAIN);
      y = B("0"); x = B("-5"); bcd_pow(&y, &x); chk_err("0^-5", bcd_last_err, M_DIV0);
      y = B("0"); x = B("0"); bcd_pow(&y, &x); chk("0^0", &y, 1, 0);
      y = B("2"); x = B("-200"); bcd_pow(&y, &x); chk_err("2^-200 ok", bcd_last_err, M_OK); chk("2^-200", &y, expl(-200 * logl(2)), 5);
      y = B("2"); x = B("-300"); bcd_pow(&y, &x); chk_err("2^-300 ok", bcd_last_err, M_OK); chk("2^-300", &y, strtold("4.909093465297727e-91", NULL), 5);
      y = B("5"); x = B("1e20"); bcd_pow(&y, &x); chk_err("5^1e20", bcd_last_err, M_OVERFLOW);
      y = B("1.00000001"); x = B("1e20"); bcd_pow(&y, &x); chk_err("1+1e-11 ^ 1e20", bcd_last_err, M_OVERFLOW);
      y = B("0.5"); x = B("2000"); bcd_pow(&y, &x); chk("0.5^2000", &y, expl(-2000 * logl(2)), 5);
      y = B("27"); x = B("3"); bcd_root(&y, &x); chk_err("root 27,3", bcd_last_err, M_OK); chk("cbrt 27", &y, 3, 5);
      y = B("-8"); x = B("3"); bcd_root(&y, &x); chk("cbrt -8", &y, -2, 5);
      y = B("32"); x = B("5"); bcd_root(&y, &x); chk("root 32,5", &y, 2, 5);
      y = B("2"); x = B("2"); bcd_root(&y, &x); chk("root 2,2", &y, sqrtl(2), 5);
      y = B("1e-90"); x = B("3"); bcd_root(&y, &x); chk("root 1e-90,3", &y, powl(1e-90L, 1 / 3.0L), 5);
      y = B("9.99999999e99"); x = B("2"); bcd_root(&y, &x); chk("root max,2", &y, sqrtl(9.99999999e99L), 5);
      y = B("0"); x = B("5"); bcd_root(&y, &x); chk("root 0,5", &y, 0, 0);
      y = B("0"); x = B("-5"); bcd_root(&y, &x); chk_err("root 0,-5", bcd_last_err, M_DIV0);
      y = B("-8"); x = B("2"); bcd_root(&y, &x); chk_err("root -8,2 ok (域由调用方检查)", bcd_last_err, M_OK); chk("root -8,2 = -sqrt(8)", &y, -sqrtl(8), 5); }
    end();

    /* ---------------- 阶乘 ---------------- */
    begin("factorial");
    { bcd_t v; long double f = 1; int k;
      for (k = 0; k <= 25; k++) { if (k) f *= k; snprintf(s, sizeof s, "%d", k); v = B(s); bcd_factorial(&v); chk_err("n! ok", bcd_last_err, M_OK); chk("n!", &v, round12(f), k <= 20 ? 0.01L : 5); }
      v = B("69"); bcd_factorial(&v); chk_err("69! ok", bcd_last_err, M_OK); chk("69!", &v, 1.711224524281413113072e98L, 5);
      v = B("50"); bcd_factorial(&v); chk("50!", &v, 3.04140932017133780436126e64L, 5);
      v = B("70"); bcd_factorial(&v); chk_err("70!", bcd_last_err, M_OVERFLOW); chk_true("70! unchanged", L(&v) == 70);
      v = B("2.5"); bcd_factorial(&v); chk_err("2.5!", bcd_last_err, M_DOMAIN); v = B("-1"); bcd_factorial(&v); chk_err("-1!", bcd_last_err, M_DOMAIN);
      v = B("1e20"); bcd_factorial(&v); chk_err("1e20!", bcd_last_err, M_OVERFLOW); }
    end();

    /* ---------------- INT / FRAC / ABS / 判定 ---------------- */
    begin("int/frac");
    { bcd_t v, w; static bcd_t tb;
      v = B("3.75"); bcd_int(&v); chk("int 3.75", &v, 3, 0); v = B("-3.75"); bcd_int(&v); chk("int -3.75", &v, -3, 0);
      v = B("123456789"); bcd_int(&v); chk("int big", &v, 123456789.0L, 0); v = B("0.5"); bcd_int(&v); chk("int 0.5", &v, 0, 0);
      v = B("-0.5"); bcd_int(&v); chk("int -0.5", &v, 0, 0); chk_true("int -0.5 canonical", !v.s);
      v = B("1e50"); bcd_int(&v); chk("int 1e50", &v, 1e50L, 0); v = B("1e-30"); bcd_int(&v); chk("int 1e-30", &v, 0, 0);
      v = B("3.75"); bcd_frac(&v); chk("frac 3.75", &v, 0.75, 0); v = B("-3.75"); bcd_frac(&v); chk("frac -3.75", &v, -0.75, 0);
      v = B("1e50"); bcd_frac(&v); chk("frac 1e50", &v, 0, 0); v = B("-1e50"); bcd_frac(&v); chk("frac -1e50", &v, 0, 0);
      v = B("1e-30"); bcd_frac(&v); chk("frac 1e-30", &v, 1e-30L, 0); v = B("5"); bcd_frac(&v); chk("frac 5", &v, 0, 0);
      v = B("-5"); bcd_abs(&v); chk("abs -5", &v, 5, 0); v = B("5"); bcd_abs(&v); chk("abs 5", &v, 5, 0);
      v = B("-0"); chk_true("abs -0", !bcd_is_neg(&v));
      v = B("0"); bcd_inv(&v); chk_err("inv 0", bcd_last_err, M_DIV0); v = B("4"); bcd_inv(&v); chk("1/4", &v, 0.25, 0);
      v = B("3"); bcd_sq(&v); chk("sq 3", &v, 9, 0); v = B("1e60"); bcd_sq(&v); chk_err("sq 1e60", bcd_last_err, M_OVERFLOW);
#define IS_INT(str) (tb = B(str), bcd_is_int(&tb))
#define IS_ODD(str) (tb = B(str), bcd_is_odd_int(&tb))
      chk_true("is_int 5", IS_INT("5")); chk_true("is_int 5.5", !IS_INT("5.5")); chk_true("is_int 1e50", IS_INT("1e50"));
      chk_true("is_int 0.5", !IS_INT("0.5")); chk_true("is_int 0", IS_INT("0")); chk_true("is_int 1e-30", !IS_INT("1e-30"));
      chk_true("is_int -3", IS_INT("-3")); chk_true("is_int 100.000001", !IS_INT("100.000001"));
      chk_true("is_odd 3", IS_ODD("3")); chk_true("is_odd 4", !IS_ODD("4")); chk_true("is_odd -7", IS_ODD("-7"));
      chk_true("is_odd 0.5", !IS_ODD("0.5")); chk_true("is_odd 1e50", !IS_ODD("1e50")); chk_true("is_odd 0", !IS_ODD("0"));
      chk_true("is_odd 999999999", IS_ODD("999999999")); chk_true("is_odd 100000000000", !IS_ODD("100000000000"));
      v = B("123.456"); w = B("123.456"); chk_true("copy", memcmp(&v, &w, sizeof v) == 0); }
    end();

    /* ---------------- 常数 ---------------- */
    begin("consts");
    { bcd_t v; bcd_const(&v, BCD_K_PI); chk("pi", &v, PI, 0.51L); bcd_const(&v, BCD_K_E); chk("e", &v, 2.718281828459045L, 0.51L);
      bcd_one(&v); chk("one", &v, 1, 0);
      bcd_halfpi(&v); chk("halfpi deg", &v, 90, 0);
      math_set_angle(ANG_RAD); bcd_halfpi(&v); chk("halfpi rad", &v, PI / 2, 0.51L); math_set_angle(ANG_GRAD); bcd_halfpi(&v); chk("halfpi grad", &v, 100, 0); math_set_angle(ANG_DEG); }
    end();

    /* ---------------- 随机数（参考序列由 tools/host-tests/rnd_model.py 生成） ---------------- */
    begin("random");
    { bcd_t v, w; int k; long double lo = 1, hi = 0; int nonzero = 0;
      /* SEED 42 后的参考序列：xorshift32 滚动哈希 + 每位数字拒绝采样 */
      const char *ref42[8] = { "0.373658274", "0.990209013", "0.436819748", "0.676976292", "0.544292968", "0.547592748", "0.815319594", "0.946862182" };
      v = B("42"); math_random_seed_bcd(&v);
      for (k = 0; k < 8; k++) { bcd_t e = B(ref42[k]); math_random(&w); chk("rnd seed42 seq", &w, L(&e), 0); }
      v.pad = w.pad = 0;
      math_random_seed(0x42280000u); for (k = 0; k < 5; k++) math_random(&v);
      math_random_seed(0x42280000u); for (k = 0; k < 5; k++) math_random(&w); chk_true("rnd reseed same", memcmp(&v, &w, sizeof v) == 0);
      math_random_seed(0); for (k = 0; k < 2000; k++) { math_random(&v); count++; if (!(L(&v) >= 0 && L(&v) < 1)) { printf("  FAIL rnd range "); print_b(&v); printf("\n"); fails++; break; } if (L(&v) < lo) lo = L(&v); if (L(&v) > hi) hi = L(&v); if (!bcd_is_zero(&v)) nonzero++; }
      chk_true("rnd spread", lo < 0.01L && hi > 0.99L); chk_true("rnd nonzero", nonzero > 1900);
      v.pad = w.pad = 0;
      v = B("42"); w = B("42"); math_random_seed_bcd(&v); math_random(&v); math_random_seed_bcd(&w); math_random(&w); chk_true("seed bcd same", memcmp(&v, &w, sizeof v) == 0);
      v.pad = w.pad = 0;
      v = B("42"); w = B("-42"); math_random_seed_bcd(&v); math_random(&v); math_random_seed_bcd(&w); math_random(&w); chk_true("seed ±42 differ", memcmp(&v, &w, sizeof v) != 0);
      v = B("0"); math_random_seed_bcd(&v); for (k = 0; k < 100; k++) math_random(&w); chk_true("seed 0 ok", L(&w) >= 0 && L(&w) < 1);
      v = B("0.1"); math_random_seed_bcd(&v); math_random(&v); w = B("1e11"); math_random_seed_bcd(&w); math_random(&w); chk_true("seed 0.1 vs 1e11 differ", memcmp(&v, &w, sizeof v) != 0);
      /* 开机后第一次按键的时刻混入状态（math_random_mix）：同刻同序列、异刻异序列；
         SEED 在混合之后仍给出文档序列 */
      { bcd_t a[3], c[3]; int j;
        memset(a, 0, sizeof a); memset(c, 0, sizeof c);   /* math_random 不写 pad 字节 */
        math_random_seed(0x9E3779B9u + 104); math_random_mix(1234); for (j = 0; j < 3; j++) math_random(&a[j]);
        math_random_seed(0x9E3779B9u + 104); math_random_mix(1234); for (j = 0; j < 3; j++) math_random(&c[j]);
        chk_true("mix same time same seq", memcmp(a, c, sizeof a) == 0);
        math_random_seed(0x9E3779B9u + 104); math_random_mix(1235); math_random(&c[0]);
        chk_true("mix different time differs", memcmp(&a[0], &c[0], sizeof a[0]) != 0);
        math_random_seed(0x9E3779B9u + 104); math_random(&c[0]);
        chk_true("mix changes boot seq", memcmp(&a[0], &c[0], sizeof a[0]) != 0);
        math_random_seed(0x9E3779B9u + 104); math_random_mix(1234); v = B("42"); math_random_seed_bcd(&v);
        for (j = 0; j < 2; j++) { bcd_t e = B(ref42[j]); math_random(&w); chk("SEED after mix seq", &w, L(&e), 0); }
        math_random_seed(0x9E3779B9u); math_random_mix(0x9E3779B9u & 0xFFFF); math_random(&w);
        chk_true("mix keeps state nonzero", L(&w) >= 0 && L(&w) < 1); } }
    end();

    printf("\n%d checks, %d failures\n", count, fails);
    return fails != 0;
}
