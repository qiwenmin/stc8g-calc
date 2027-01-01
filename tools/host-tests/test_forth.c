/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */

/* Forth 字典行为测试：在主机上编译 src/forth.c + calc_math.c + display_fmt.c，
   经 forth_press() 模拟按键（页/key_id 布局见 forth.c 的 key_words 表）。
   运行：
     gcc -O1 -Wall -I. -I../../src test_forth.c ../../src/forth.c \
         ../../src/calc_math.c ../../src/display_fmt.c mock_io.c -lm -o /tmp/tf && /tmp/tf */
#include <stdio.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "forth.h"
#include "calc_math.h"
#include "mock_io.h"

static int fails = 0, count = 0;

static void chk(const char *name, float got, float want, float tol) {
    count++;
    if (fabsf(got - want) > tol) {
        printf("  FAIL %-28s got %.9g want %.9g\n", name, (double)got, (double)want);
        fails++;
    }
}
static void chk_true(const char *name, int cond) {
    count++;
    if (!cond) { printf("  FAIL %-28s expected true\n", name); fails++; }
}

static void D(const char *s) {           /* Page 0 数字/小数点 */
    for (; *s; s++) {
        if (*s == '.') forth_press(0, 17);
        else if (*s >= '0' && *s <= '9') {
            int d = *s - '0';
            forth_press(0, d == 0 ? 16 : d <= 3 ? 11 + d : d <= 6 ? 4 + d : d - 3);
        }
    }
}
#define P0(k) forth_press(0, k)
#define P1(k) forth_press(1, k)
#define P2(k) forth_press(2, k)

static void chk_rel(const char *name, float got, double ref, double reltol) {
    count++;
    if (fabs((double)got - ref) > reltol * (fabs(ref) > 1.0 ? fabs(ref) : 1.0)) {
        printf("  FAIL %-28s got %.9g ref %.9g\n", name, (double)got, ref);
        fails++;
    }
}

/* 经键盘输入数值 v 后执行 page1 的 key；返回实际入栈的 float32 值 */
static float press_num(double v, int key) {
    char buf[16]; float parsed;
    snprintf(buf, sizeof buf, "%.4f", v);
    { int n = (int)strlen(buf);                    /* 裁掉尾随 0 与小数点，避免科学计数法 */
      while (n > 1 && buf[n-1] == '0') buf[--n] = 0;
      if (n > 1 && buf[n-1] == '.') buf[--n] = 0; }
    parsed = strtof(buf, NULL);
    if (buf[0] == '-') { D(buf + 1); P0(2); } else D(buf);
    forth_press(1, key);
    return parsed;
}

#define X() forth_stack(0)
#define Y() forth_stack(1)
#define Z() forth_stack(2)
#define T() forth_stack(3)
#define R() do { forth_init(); math_set_angle(ANG_DEG); } while (0)

int main(void) {
    /* 输入规则 */
    R(); D("123"); P0(18); chk("123 Enter", X(), 123, 0);
    R(); D("007"); P0(18); chk("007 -> 7", X(), 7, 0);
    R(); D("0.00000012345678"); P0(18); chk("7 sig digits", X(), 1.234567e-7f, 1e-12f);
    R(); D("1.3"); P0(1); D("12"); P0(18); chk("1.3 EE 12", X(), 1.3e12f, 1e6f);
    R(); D("7"); P0(18);
    D("1"); P0(1); D("99"); P0(18);
    chk_true("EE 99 overflow err", forth_err_flag());
    chk("EE 99 X kept", X(), 7, 0); chk("EE 99 Y kept", Y(), 0, 0);
    chk_true("EE 99 input cleared", !forth_input_active());
    R(); D("1"); P0(1); D("129"); P0(18);
    chk_true("EE 129 no error", !forth_err_flag());
    chk("EE third digit ignored", X(), 1e12f, 1e6f);
    R(); D("7"); P0(18);
    D("1"); P0(1); D("38"); P0(18);
    chk_true("EE 38 no error", !forth_err_flag());
    chk("EE 38 value", X(), 1e38f, 1e32f);
    R(); D("12"); P0(3); P0(18); chk("12 DEL -> 1", X(), 1, 0);
    R(); D("12"); P1(3); chk_true("C clears input", !forth_input_active());
    R(); D("5"); P0(2); P0(18); chk("CHS input", X(), -5, 0);
    R(); D("5"); P0(18); P0(2); chk("CHS no input", X(), -5, 0);

    /* Page 0 四则与栈 */
    R(); D("2"); P0(18); D("3"); P0(19); chk("2 Enter 3 +", X(), 5, 0);
    R(); D("2"); P0(18); D("3"); P0(15); chk("2 Enter 3 -", X(), -1, 0);
    R(); D("2"); P0(18); D("3"); P0(11); chk("2 Enter 3 x", X(), 6, 0);
    R(); D("6"); P0(18); D("3"); P0(7);  chk("6 Enter 3 /", X(), 2, 0);
    R(); D("5"); P0(18); P0(18); chk("Enter dup X", X(), 5, 0); chk("Enter dup Y", Y(), 5, 0);
    R(); D("5"); P0(18); D("0"); P0(7); chk_true("div0 err", forth_err_flag()); chk("div0 X kept", X(), 5, 0);
    R(); D("2"); P0(19); chk_true("no err on +", !forth_err_flag());

    /* Page 1 函数 */
    R(); D("30"); P1(4); chk("SIN 30 DEG", X(), 0.5f, 1e-6f);
    R(); D("60"); P1(5); chk("COS 60 DEG", X(), 0.5f, 1e-6f);
    R(); D("16"); P1(16); chk("SQRT 16", X(), 4, 1e-5f);
    R(); D("2"); P0(18); D("3"); P1(15); chk("2^3", X(), 8, 1e-5f);
    R(); D("27"); P0(18); D("3"); P1(19); chk("27^(1/3)", X(), 3, 1e-5f);
    R(); D("8"); P0(18); D("3"); P1(19); chk("-8 cbrt path (8)", X(), 2, 1e-5f);
    P1(1); chk("pi", X(), 3.14159265f, 1e-6f);
    P1(2); chk("e", X(), 2.71828183f, 1e-6f);
    R(); D("100"); P1(18); chk("LOG 100", X(), 2, 1e-5f);
    R(); D("2"); P1(13); chk("EXP 2", X(), 7.389056f, 1e-4f);
    R(); D("2"); P1(14); chk("10^2", X(), 100, 1e-4f);
    R(); D("4"); P1(12); chk("4^2", X(), 16, 1e-5f);
    R(); D("4"); P1(11); chk("1/4", X(), 0.25f, 1e-6f);
    R(); D("0"); P1(11); chk_true("1/0 err", forth_err_flag()); chk("1/0 X kept", X(), 0, 0);
    R(); D("2"); P1(8); chk_true("ASIN 2 domain err", forth_err_flag()); chk("ASIN err X kept", X(), 2, 0);
    R(); D("0.5"); P1(8); chk("ASIN 0.5", X(), 30, 1e-4f);
    R(); D("1"); P1(7); chk_true("DRG -> RAD", math_get_angle() == ANG_RAD);
    P0(18); D("1.5708"); P1(4); chk("SIN(pi/2) RAD", X(), 1, 1e-3f);

    /* Page 2 栈操作 */
    R(); D("1"); P0(18); D("2"); P2(1); chk("SWAP X", X(), 1, 0); chk("SWAP Y", Y(), 2, 0);
    R(); D("1"); P0(18); D("2"); P0(18); D("3"); P0(18); D("4"); P2(6);
    chk("DROP keeps T", X(), 3, 0); chk("DROP keeps T Y", Y(), 2, 0);
    chk("DROP keeps T Z", Z(), 1, 0); chk("DROP keeps T T", T(), 1, 0);
    R(); D("1"); P0(18); D("2"); P0(18); D("3"); P0(18); D("4"); P2(7);
    chk("ROLL X", X(), 3, 0); chk("ROLL Y", Y(), 2, 0); chk("ROLL Z", Z(), 1, 0); chk("ROLL T", T(), 4, 0);
    R(); D("5"); P0(18); D("6"); P0(18); D("3"); P2(4); chk("CLX X", X(), 0, 0); chk("CLX Y", Y(), 5, 0);
    R(); D("5"); P0(18); D("3"); P2(5); chk("CLST X", X(), 0, 0); chk("CLST Y", Y(), 0, 0);
    R(); D("3.75"); P2(2); chk("INT 3.75", X(), 3, 0);
    R(); D("3.75"); P2(3); chk("FRAC 3.75 (S4 short press)", X(), 0.75f, 1e-6f);
    R(); D("5"); P0(2); P2(16); chk("ABS -5", X(), 5, 0);
    R(); D("5"); P2(17); chk("5!", X(), 120, 0);
    R(); D("35"); P2(17); chk_true("35! overflow err", forth_err_flag());
    R(); D("256"); P2(17); chk_true("256! overflow err (uint8_t 回归)", forth_err_flag());

    /* 单存储器：S9 STO / S10 MR / S11 MC */
    R(); chk("M power-on zero", forth_memory(), 0, 0);
    D("5"); P2(8); chk("STO commits input", X(), 5, 0);
    chk_true("STO clears input", !forth_input_active());
    chk("STO stores X", forth_memory(), 5, 0); chk("STO keeps X", X(), 5, 0);
    P2(9); chk("MR replaces X", X(), 5, 0); chk("MR keeps Y", Y(), 0, 0);
    D("99"); P2(9); chk("MR discards input", X(), 5, 0);
    D("7"); P2(10); chk("MC leaves stack", X(), 5, 0);
    chk("MC clears M", forth_memory(), 0, 0); P2(9); chk("MR reads cleared M", X(), 0, 0);
    R(); D("2"); P0(18); D("3"); P0(18); D("4"); P0(18); D("5");
    P2(8); chk("STO input X", X(), 5, 0); chk("STO input Y", Y(), 4, 0);
    chk("STO input Z", Z(), 3, 0); chk("STO input T", T(), 2, 0);
    P2(9); D("8"); P2(9); chk("MR replaces X keeps Y", X(), 5, 0);
    chk("MR replaces X keeps Z", Z(), 3, 0); chk("MR replaces X keeps T", T(), 2, 0);
    R(); D("1"); P0(1); D("99"); P2(8);
    chk_true("STO overflow err", forth_err_flag());
    chk("STO overflow M unchanged", forth_memory(), 0, 0);
    chk_true("STO overflow input cleared", !forth_input_active());
    R(); D("9"); P2(8); D("1"); P0(1); D("99"); P2(8);
    chk_true("STO overflow keeps old M", forth_err_flag());
    chk("STO overflow old M", forth_memory(), 9, 0);
    /* 预留键只蜂鸣，不改变栈（直接调用 page 2，不依赖 main 的 Fn 状态） */
    R(); D("7"); P0(18); D("8"); P0(18);
    P2(11); chk("reserved S12 keeps X", X(), 8, 0); chk("reserved S12 keeps Y", Y(), 7, 0);
    P2(15); chk("reserved S16 keeps X", X(), 8, 0); chk("reserved S16 keeps Y", Y(), 7, 0);
    P2(18); chk("reserved S19 keeps X", X(), 8, 0); chk("reserved S19 keeps Y", Y(), 7, 0);
    P2(19); chk("reserved S20 keeps X", X(), 8, 0); chk("reserved S20 keeps Y", Y(), 7, 0);

    /* ---- 组合词条精度扫掠：sin/acos/log10/10^x 全部经 Forth 词条 ---- */
    { double d; float x;
      R(); for (d = -720; d <= 720; d += 30) { x = press_num(d, 4); chk_rel("sin DEG", X(), sin((double)x * M_PI / 180), 1e-5); }
      R(); for (d = -720; d <= 720; d += 30) { x = press_num(d, 5); chk_rel("cos DEG", X(), cos((double)x * M_PI / 180), 1e-5); }
      R(); for (d = -720; d <= 720; d += 30) { if (fmod(fabs(d), 180.0) == 90.0) continue; x = press_num(d, 6); chk_rel("tan DEG", X(), tan((double)x * M_PI / 180), 1e-4); }
      R(); for (d = -1; d <= 1.001; d += 0.1) { x = press_num(d, 9); chk_rel("acos DEG", X(), acos((double)x) * 180 / M_PI, 1e-4); }
      R(); P1(7); /* -> RAD */
      for (d = -12.5; d <= 12.5; d += 0.5) { x = press_num(d, 4); chk_rel("sin RAD", X(), sin((double)x), 1e-5); }
      for (d = -12.5; d <= 12.5; d += 0.5) { x = press_num(d, 5); chk_rel("cos RAD", X(), cos((double)x), 1e-5); }
      P1(7); /* -> GRAD */
      for (d = -400; d <= 400; d += 40) { x = press_num(d, 4); chk_rel("sin GRAD", X(), sin((double)x * M_PI / 200), 1e-5); }
      R(); for (d = -3; d <= 3; d += 0.5) { x = press_num(d, 14); chk_rel("10^x", X(), pow(10, (double)x), 1e-4); }
    }
    /* LOG 固定值：输入 1 EE ±|k| = 10^k，LOG 应得 k */
    { int k; char eb[4]; for (k = -3; k <= 6; k++) {
        R(); D("1"); P0(1); if (k < 0) P0(2);
        snprintf(eb, sizeof eb, "%d", k < 0 ? -k : k); D(eb);
        P1(18); chk_rel("LOG 10^k", X(), k, 1e-4);
    } }

    /* ---- 随机数（设计 04）：SEED 42 后序列与 Python 参考 xorshift32 一致 ---- */
    { float seq[5] = { 0.0280153155f, 0.42393154f, 0.22586536f, 0.041792631f, 0.69456774f };
      int i; float lo, hi;
      R(); D("42"); P2(14); chk("SEED consumes X", X(), 0, 0); chk_true("SEED no err", !forth_err_flag());
      for (i = 0; i < 5; i++) { P2(12); chk("SEED 42 RND seq", X(), seq[i], 1e-7f); }
      R(); D("42"); P0(18); P2(14); P2(12); chk("SEED via Enter RND", X(), seq[0], 1e-7f);
      R(); D("43"); P2(14); P2(12); chk_true("SEED 43 differs", X() != seq[0]);
      R(); D("7"); P0(18); D("8"); P0(18); P2(12); chk("RND pushes (Y=old X)", Y(), 8, 0); chk("RND pushes (Z=old Y)", Z(), 7, 0);
      R(); lo = 1.0f; hi = 0.0f;
      for (i = 0; i < 2000; i++) { P2(12); count++; if (!(X() >= 0.0f && X() < 1.0f)) { printf("  FAIL RND range %.9g\n", (double)X()); fails++; break; } if (X() < lo) lo = X(); if (X() > hi) hi = X(); }
      chk_true("RND spread", lo < 0.1f && hi > 0.9f);
      /* 无 RNDI：整数区间用 RND 组合，[lo,hi] = INT(lo + (hi−lo+1)·u)；
         SEED 42 后首个 u=0.0280153，6·u+1=1.168 → INT 得 1 */
      R(); D("42"); P2(14); P2(12); D("6"); P0(11); D("1"); P0(19); P2(2); chk("RND recipe [1,6]", X(), 1, 0);
      /* RNDI（线程码 w_rndi）：SEED 42 后 [1,6] 序列 1,3,2,1,5,4；
         栈效果同二元运算：(结果, 旧 Z, 旧 T, 旧 T)，Z/T 保留 */
      { int want[6] = { 1, 3, 2, 1, 5, 4 };
        R(); D("42"); P2(14);
        for (i = 0; i < 6; i++) { D("1"); P0(18); D("6"); P2(13); chk("RNDI [1,6] seq", X(), want[i], 0); }
      }
      R(); D("7"); P0(18); D("8"); P0(18); D("1"); P0(18); D("42"); P2(14);
      D("6"); P2(13); chk("RNDI preserves Z", Y(), 8, 0); chk("RNDI preserves T", Z(), 7, 0); chk("RNDI T dup", T(), 7, 0); chk("RNDI result", X(), 1, 0);
      /* RNDI 中间环节溢出（hi−lo=6e38→Inf）：forth_run 出错即停、栈恢复不变 */
      R(); D("7"); P0(18); D("8"); P0(18);
      D("3"); P0(2); P0(1); D("38"); P0(18);           /* lo = -3e38（CHS 须在 EE 前） */
      D("3"); P0(1); D("38"); P0(18);                   /* hi =  3e38 */
      P2(13);
      chk_true("RNDI overflow err", forth_err_flag());
      chk("RNDI err X restored", X(), 3e38f, 1e32f); chk("RNDI err Y restored", Y(), -3e38f, 1e32f);
      chk("RNDI err Z restored", Z(), 8, 0); chk("RNDI err T restored", T(), 7, 0);
      /* SEED 不校验：非整数、0、大数均可，同值重播确定 */
      { float a, b;
        R(); D("2.5"); P2(14); P2(12); a = X();
        R(); D("2.5"); P2(14); P2(12); b = X();
        chk("SEED 2.5 reseed", b, a, 0); chk_true("SEED 2.5 no err", !forth_err_flag());
        R(); D("0"); P2(14); P2(12); a = X();
        R(); D("0"); P2(14); P2(12); chk("SEED 0 reseed (fallback)", X(), a, 0);
        R(); D("1"); P0(1); D("8"); P2(14); P2(12); chk_true("SEED 1e8 ok", !forth_err_flag() && X() >= 0.0f && X() < 1.0f);
      }
    }

    /* 输入溢出：COMMIT 不入栈，组合词条后续 CFA 停止 */
    R(); D("7"); P0(18); D("8"); P0(18);
    D("1"); P0(1); D("99"); P2(13); /* RNDI */
    chk_true("RNDI input overflow err", forth_err_flag());
    chk("RNDI input overflow X kept", X(), 8, 0);
    chk("RNDI input overflow Y kept", Y(), 7, 0);
    chk("RNDI input overflow Z kept", Z(), 0, 0);
    /* 直接原语后的计算也必须停止：INT 不得继续改写 X */
    R(); D("7"); P0(18); D("1"); P0(1); D("99"); P2(2);
    chk_true("INT input overflow err", forth_err_flag());
    chk("INT input overflow X kept", X(), 7, 0);
    /* x^y/root 的预检查须把非有限输入识别为溢出，而非域错误 */
    R(); D("2"); P0(18); D("1"); P0(1); D("99"); P1(15);
    chk_true("POW input overflow err", forth_err_flag());
    chk("POW input overflow X kept", X(), 2, 0);
    /* 下溢为 0 是有限 float，不属于本次非有限值修复范围 */
    R(); D("7"); P0(18);
    D("1"); P0(1); P0(2); D("99"); P0(18);
    chk_true("EE negative underflow no err", !forth_err_flag());
    chk("EE negative underflow zero", X(), 0, 0);

    printf("\n%d checks, %d failures\n", count, fails);
    return fails != 0;
}
