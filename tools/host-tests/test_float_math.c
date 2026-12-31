/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */

#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include "calc_math.h"
#ifndef __code
#define __code
#endif

static int worst_id = 0; static double worst_err = 0; static int fails = 0; static int count = 0;
static float last_v;
static float EE(float v) { last_v = v; return v; }
static void chk(const char *name, math_err e, float got, double ref) {
    double err;
    if (e != M_OK) { printf("  FAIL %-10s unexpected error %d\n", name, e); fails++; return; }
    double adiff = fabs((double)got - ref);
    err = adiff / (fabs(ref) > 1.0 ? fabs(ref) : 1.0);   /* |ref|>=1 用相对误差，否则用绝对误差 */
    count++;
    if (err > worst_err) { worst_err = err; worst_id = count; }
    double tol = 1e-5;   /* float(24bit) 下大角度归约的绝对误差 ~ |x|*2^-24 ≈ 1e-6，取 1e-5 为上限 */
    if (err > tol) { printf("  FAIL %-10s got %.9g ref %.9g relerr %.2e\n", name, got, ref, err); fails++; }
}
static void chk_true(const char *name, int cond) {
    count++;
    if (!cond) { printf("  FAIL %-10s expected true\n", name); fails++; }
}
static void chk_err(const char *name, math_err e, math_err want) {
    if (e != want) { printf("  FAIL %-10s got err %d want %d\n", name, e, want); fails++; }
}
#define T(name, expr, ref) { math_err e = ((expr), math_err_last()); chk(name, e, last_v, (ref)); }

int main(void) {
    double d;
    /* sqrt */
    for (d = 0.001; d < 1e6; d *= 3.7) { float s = math_sqrt((float)d); chk("sqrt", M_OK, s, sqrt(d)); }
    printf("sqrt worst relerr so far %.2e\n", worst_err);
    /* trig DEG：tan 在奇点附近（|cos| < 0.05）只要求有界，不比精度
       （输入 float 的舍入被 tan 的导数放大，属 float 格式固有） */
    math_set_angle(ANG_DEG);
    for (d = -720; d <= 720; d += 7.5) { if (fmod(fabs(d), 90.0) == 0 && fmod(fabs(d), 180.0) != 0) continue;
        T("cos", (last_v = math_cos((float)d)), cos(d * M_PI / 180));
        if (fabs(cos(d * M_PI / 180)) >= 0.05) { T("tan", (last_v = math_tan((float)d)), tan(d * M_PI / 180)); }
        else { float v = math_tan((float)d); chk_true("tan near-sing finite", math_err_last() == M_OK && isfinite(v)); } }
    for (d = -1; d <= 1; d += 0.05) { T("asin", (last_v = math_asin((float)d)), asin(d) * 180 / M_PI); }
    for (d = -100; d <= 100; d += 3.3) T("atan", (last_v = math_atan((float)d)), atan(d) * 180 / M_PI);
    { float v; { math_err ee = ((last_v = math_tan(90)), math_err_last()); chk_err("tan90", ee, M_DIV0); } { math_err ee = ((last_v = math_tan(270)), math_err_last()); chk_err("tan270", ee, M_DIV0); } { math_err ee = ((last_v = math_asin(1.5f)), math_err_last()); chk_err("asin1.5", ee, M_DOMAIN); } }
    printf("DEG worst relerr %.2e\n", worst_err);
    /* RAD */
    math_set_angle(ANG_RAD); worst_err = 0;
    for (d = -4 * M_PI; d <= 4 * M_PI; d += 0.13) { T("cos", (last_v = math_cos((float)d)), cos(d));
        if (fabs(cos(d)) >= 0.05) { T("tan", (last_v = math_tan((float)d)), tan(d)); }
        else { float v = math_tan((float)d); chk_true("tan near-sing finite", math_err_last() == M_OK && isfinite(v)); } }
    for (d = -1; d <= 1; d += 0.05) { T("asin", (last_v = math_asin((float)d)), asin(d)); }
    for (d = -100; d <= 100; d += 3.3) T("atan", (last_v = math_atan((float)d)), atan(d));
    { float v; { math_err ee = ((last_v = math_tan(1.5707964f)), math_err_last()); chk_err("tan(pi/2)", ee, M_DIV0); } }
    printf("RAD worst relerr %.2e\n", worst_err);
    /* GRAD */
    math_set_angle(ANG_GRAD); worst_err = 0;
    for (d = -400; d <= 400; d += 9.1) { if (fmod(fabs(d), 100.0) == 0) continue; T("cos", (last_v = math_cos((float)d)), cos(d * M_PI / 200));
        if (fabs(cos(d * M_PI / 200)) >= 0.05) { T("tan", (last_v = math_tan((float)d)), tan(d * M_PI / 200)); }
        else { float v = math_tan((float)d); chk_true("tan near-sing finite", math_err_last() == M_OK && isfinite(v)); } }
    for (d = -1; d <= 1; d += 0.05) { T("asin", (last_v = math_asin((float)d)), asin(d) * 200 / M_PI); }
    { float v; { math_err ee = ((last_v = math_tan(100)), math_err_last()); chk_err("tan100", ee, M_DIV0); } }
    printf("GRAD worst relerr %.2e\n", worst_err);
    /* 大角度归约：预缩放后商 < 2^24，|x| ≤ 1e8（DEG/GRAD）与 1e6（RAD）
       精确（参考值先对 float 输入 fmod 余角再取 cos）；超大值只保证
       有界且不报错（残差受 float 舍入影响，输入本身已是 24 位尾数） */
    math_set_angle(ANG_DEG);
    { double big[] = { 1e6, 1e8 };
      for (int i = 0; i < 2; i++) T("cos big", (last_v = math_cos((float)big[i])), cos(fmod((double)(float)big[i], 360.0) * M_PI / 180)); }
    { double huge[] = { 1e9, 1e10, 1e15, 1e20, 1e30, 3.4e38 };
      for (int i = 0; i < 6; i++) { float v = math_cos((float)huge[i]); chk_true("cos huge bounded", math_err_last() == M_OK && v >= -1.0f && v <= 1.0f); } }
    math_set_angle(ANG_RAD);
    { double big[] = { 1e4, 1e6 };
      for (int i = 0; i < 2; i++) T("cos big RAD", (last_v = math_cos((float)big[i])), cos(fmod((double)(float)big[i], 2 * M_PI))); }
    { double huge[] = { 1e7, 1e8, 1e10, 1e15 };
      for (int i = 0; i < 4; i++) { float v = math_cos((float)huge[i]); chk_true("cos huge RAD bounded", math_err_last() == M_OK && v >= -1.0f && v <= 1.0f); } }
    math_set_angle(ANG_GRAD);
    { double big[] = { 1e6 };
      T("cos big GRAD", (last_v = math_cos((float)big[0])), cos(fmod((double)(float)big[0], 400.0) * M_PI / 200)); }
    { double huge[] = { 1e9, 1e12 };
      for (int i = 0; i < 2; i++) { float v = math_cos((float)huge[i]); chk_true("cos huge GRAD bounded", math_err_last() == M_OK && v >= -1.0f && v <= 1.0f); } }
    math_set_angle(ANG_DEG);
    /* ln / exp / log / pow */
    worst_err = 0;
    for (d = 1e-10; d < 1e10; d *= 1.37) T("ln", (last_v = math_ln((float)d)), log(d));
    for (d = -40; d <= 40; d += 0.37) T("exp", (last_v = math_exp((float)d)), exp(d));
    printf("ln/exp worst relerr %.2e\n", worst_err);
    { float v; { math_err ee = ((last_v = math_ln(0)), math_err_last()); chk_err("ln0", ee, M_DOMAIN); } { math_err ee = ((last_v = math_ln(-1)), math_err_last()); chk_err("ln-1", ee, M_DOMAIN); } { math_err ee = ((last_v = math_exp(100)), math_err_last()); chk_err("exp100", ee, M_OVERFLOW); } }
    /* pow */
    worst_err = 0;
    T("2^3", (last_v = math_pow(2, 3)), 8); T("2^-3", (last_v = math_pow(2, -3)), 0.125); T("(-2)^3", (last_v = math_pow(-2, 3)), -8); T("(-2)^4", (last_v = math_pow(-2, 4)), 16);
    T("2^0.5", (last_v = math_pow(2, 0.5f)), sqrt(2)); T("10^pi", (last_v = math_pow(10, 3.14159f)), pow(10, 3.14159)); T("0^0", (last_v = math_pow(0, 0)), 1); T("0^5", (last_v = math_pow(0, 5)), 0);
    T("e^10", (last_v = math_pow(2.7182818f, 10)), exp(10)); T("1.01^500", (last_v = math_pow(1.01f, 500)), pow(1.01, 500)); T("3^30", (last_v = math_pow(3, 30)), pow(3, 30));
    { float v; { math_err ee = ((last_v = math_pow(0, -1)), math_err_last()); chk_err("0^-1", ee, M_DIV0); } /* (-2)^0.5 → E-B0 由 main.c binary_fn 在调用前检查，math_pow 本身不再检查 */ { math_err ee = ((last_v = math_pow(10, 100)), math_err_last()); chk_err("10^100", ee, M_OVERFLOW); } }
    printf("pow worst relerr %.2e\n", worst_err);
    /* root */
    worst_err = 0;
    T("cbrt27", (last_v = math_pow(27, 1.0f/3)), 3); T("cbrt(-8)", (last_v = -math_pow(8, 1.0f/3)), -2); T("5throot", (last_v = math_pow(32, 0.2f)), 2);
    
    printf("root worst relerr (via pow) %.2e\n", worst_err);
    printf("root worst relerr %.2e\n", worst_err);
    /* factorial：边界与 uint8_t 截断回归（256/257 不得误返回 1） */
    { float v; { math_err ee = ((last_v = math_factorial(0)), math_err_last()); chk("0!", ee, last_v, 1.0); }
      { math_err ee = ((last_v = math_factorial(5)), math_err_last()); chk("5!", ee, last_v, 120.0); }
      { math_err ee = ((last_v = math_factorial(256)), math_err_last()); chk_err("256! overflow", ee, M_OVERFLOW); }
      { math_err ee = ((last_v = math_factorial(257)), math_err_last()); chk_err("257! overflow", ee, M_OVERFLOW); }
      { math_err ee = ((last_v = math_factorial(200)), math_err_last()); chk_err("200! overflow", ee, M_OVERFLOW); }
      { math_err ee = ((last_v = math_factorial(2.5f)), math_err_last()); chk_err("2.5! domain", ee, M_DOMAIN); } }
    /* 16 位 int 转换守卫：越界不做未定义转换 */
    chk_true("is_int(40000) false", !math_is_int(40000.0f));
    chk_true("is_int(-32768) false", !math_is_int(-32768.0f));
    chk_true("is_int(32767) true", math_is_int(32767.0f));
    { float v; { math_err ee = ((last_v = math_pow(-2, 0.5f)), math_err_last()); chk_err("(-2)^0.5 domain", ee, M_DOMAIN); } }
    { float v; { math_err ee = ((last_v = math_exp(1e38f)), math_err_last()); chk_err("exp(1e38) overflow", ee, M_OVERFLOW); }
      { math_err ee = ((last_v = math_exp(-1e38f)), math_err_last()); chk_err("exp(-1e38) overflow", ee, M_OVERFLOW); } }
    /* random：重播确定性（与 Python 参考 xorshift32 同种子逐位一致）与区间 */
    {
        float first[5], again[5]; int i;
        math_random_seed(0x42280000u);   /* 42.0 的浮点位模式，即 SEED 42 */
        for (i = 0; i < 5; i++) first[i] = math_random();
        math_random_seed(0x42280000u);
        for (i = 0; i < 5; i++) again[i] = math_random();
        for (i = 0; i < 5; i++) { count++; if (first[i] != again[i]) { printf("  FAIL rnd reseed[%d] %.9g != %.9g\n", i, (double)first[i], (double)again[i]); fails++; } }
        if (fabs((double)first[0] - 0.0280153155) > 1e-7 || fabs((double)first[4] - 0.69456774) > 1e-7) { printf("  FAIL rnd seed42 seq %.9g %.9g\n", (double)first[0], (double)first[4]); fails++; count += 2; }
        math_random_seed(0);
        for (i = 0; i < 10000; i++) { float v = math_random(); count++; if (!(v >= 0.0f && v < 1.0f)) { printf("  FAIL rnd range %.9g\n", (double)v); fails++; break; } }
    }

    printf("\n%d checks, %d failures\n", count, fails);
    return fails != 0;
}
