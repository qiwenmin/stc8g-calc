
#include <stdio.h>
#include <string.h>
#define NO_DOT 0xFF
#define __code
#include <stdint.h>
#include <stdbool.h>
#include "io.h"
#include "calc_math.h"
#ifndef __code
#define __code
#endif
#include "display_fmt.h"
static float sx, sy, sz, st;
static uint8_t page; static bool err_flag;
static char mant[17]; static uint8_t mant_len; static uint8_t dot_pos; static bool in_neg;
static char expo[5]; static uint8_t expo_len; static bool exp_neg; static bool exp_mode; static bool input_active;
static void beep(void) { }
static void clear_input(void) {
    mant_len = 0;
    mant[0] = 0;
    dot_pos = NO_DOT;
    in_neg = false;
    expo_len = 0;
    expo[0] = 0;
    exp_neg = false;
    exp_mode = false;
    input_active = false;
}

static uint8_t mant_digit_count(void) {
    uint8_t i, n = 0;
    bool significant = false;
    for (i = 0; i < mant_len; i++) {
        uint8_t c = (uint8_t)(mant[i] & 0x7F);
        if (c != '0') significant = true;
        if (significant) n++;
    }
    return n;
}

static uint8_t pow10_u8(uint8_t e) {   /* 10^e, e ≤ 2 */
    uint8_t r = 1;
    while (e--) r = (uint8_t)(r * 10);
    return r;
}

static int parse_exponent(void) {
    uint8_t i;
    uint8_t d;
    int n = 0;
    i = expo_len;
    while (i > 0) {
        d = (uint8_t)(expo[i - 1] - '0');
        if (d > 9) d = 0;
        n = (int)(n + (int)d * pow10_u8(expo_len - i));
        i--;
    }
    return n;
}

static float parse_input(void) {
    float v = 0.0f;
    float factor = 10.0f;
    char *p = mant;
    while (*p) {
        uint8_t ch = (uint8_t)*p;
        if (ch & 0x80) {
            *p &= 0x7f;
        }
        if (*p >= '0' && *p <= '9') {
            if (factor > 1) {
                v = v * factor + (*p - '0');
            } else {
                v += (*p - '0') * factor;
                factor /= 10;
            }
        }
        if (ch & 0x80) {
            factor = 0.1;
        }
        p++;
    }
    if (dot_pos != 0xFF) mant[dot_pos] |= 0x80;   /* 恢复点标志 */
    if (in_neg) v = -v;
    if (exp_mode) {
        int n = parse_exponent();
        if (exp_neg) n = -n;
        v = math_scale10(v, n);
    }
    return v;
}

static void push_value(float v) {
    st = sz;
    sz = sy;
    sy = sx;
    sx = v;
}

static void push_input(void) {
    if (!input_active) return;
    push_value(parse_input());
    clear_input();
}

static void set_error(const char *code) { (void)code; err_flag = true; clear_input(); }

static void handle_digit(uint8_t ch) { /* '0'..'9' */
    if (exp_mode) {
        if (expo_len < 3) {
            expo[expo_len++] = (char)ch;
            expo[expo_len] = 0;
        }
        return;
    }
    if (mant_digit_count() >= 7) return;
    if (dot_pos == NO_DOT) {     /* 整数部分：前导 0 规则 */
        if (mant_len == 1 && mant[0] == '0') {
            if (ch == '0') return;              /* 00 → 0 */
            mant[0] = (char)ch;                 /* 0 后按非 0：替换 */
            mant[1] = 0;
            input_active = true;
            return;
        }
    }
    mant[mant_len++] = (char)ch;
    mant[mant_len] = 0;
    input_active = true;
}

static void handle_dot(void) {
    if (exp_mode || dot_pos != NO_DOT) return;
    if (mant_len == 0) {
        mant[0] = '0';
        mant_len = 1;
        mant[1] = 0;
    }
    dot_pos = (uint8_t)(mant_len - 1);
    mant[dot_pos] |= 0x80;       /* 小数点标志打在前一位数字上 */
    input_active = true;
}

static void handle_del(void) {
    if (exp_mode) {
        if (expo_len > 0) {
            expo_len--;
            expo[expo_len] = 0;
            if (expo_len == 0) {
                exp_mode = false;
                exp_neg = false;
            }
        } else {
            exp_mode = false;
            exp_neg = false;
        }
    } else if (mant_len > 0) {
        uint8_t i = mant_len - 1;
        if (mant[i] & 0x80) {
            mant[i] &= 0x7f;
            dot_pos = NO_DOT;
        } else {
            mant_len = i;
            mant[mant_len] = 0;
            if (mant_len == 0) input_active = false;
        }
    }
}

static void binary_op(int op) {
    float r;
    if (op == 3 && ((input_active && parse_input() == 0.0f) || (!input_active && sx == 0.0f))) {
        set_error("E-D0");
        return;
    }
    if (input_active) push_input();
    r = (op == 0) ? sy + sx : (op == 1) ? sy - sx : (op == 2) ? sy * sx : sy / sx;
    if (!math_finite(r)) { set_error("E-0F"); return; }
    sx = r;
    sy = sz;
    sz = st;
}

static void handle_chs(void) {
    if (input_active) {
        if (exp_mode) exp_neg = !exp_neg;
        else in_neg = !in_neg;
    } else {
        sx = -sx;
        if (sx == 0.0f) sx = 0.0f;
    }
}
static void handle_ee(void) {
    if (input_active && !exp_mode) {
        exp_mode = true;
        expo_len = 0;
        expo[0] = 0;
        exp_neg = false;
    }
}
static int fails = 0;
static void chk(const char *rule, float X, float Y, float Z, float T) {
    int ok = (sx == X && sy == Y && sz == Z && st == T);
    printf("  [%s] %-44s got X=%g Y=%g Z=%g T=%g\n", ok ? "OK " : "FAIL", rule, sx, sy, sz, st);
    if (!ok) fails++;
    }
static void chkerr(const char *rule, int e) {
    int ok = (err_flag == (e != 0));
    printf("  [%s] %-44s err_flag=%d\n", ok ? "OK " : "FAIL", rule, err_flag); if (!ok) fails++;
    }
static void chkbuf(const char *rule, const char *m, int en, int exp_n, int expmode) {
    char mm[16]; int i, p = 0; int ok;
    for (i = 0; i < mant_len; i++) mm[p++] = mant[i] & 0x7F; mm[p] = 0;
    ok = !strcmp(mm, m) && expo_len == en && exp_mode == expmode && (!expmode || exp_neg == exp_n);
    printf("  [%s] %-44s mant='%s' expo_len=%d exp_neg=%d exp_mode=%d\n", ok ? "OK " : "FAIL", rule, mm, expo_len, exp_neg, exp_mode);
    if (!ok) fails++;
    }
static void R(void) { sx=sy=sz=st=0; err_flag=0; clear_input(); }
static void D(const char *s) { while (*s) { if (*s == '.') { handle_dot(); s++; } else handle_digit(*s++); } }
int main(void) {
    puts("§5.1 最多 7 位有效数字，第 8 个丢弃（前导 0 不计）");
    R(); D("12345678"); chkbuf("12345678 -> 7 digits", "1234567", 0, 0, 0);
    R(); D("0001234"); chkbuf("0001234 -> leading zeros not counted", "1234", 0, 0, 0);
    R(); D("0.000012345"); printf("  [%s] 0.000012345 -> leading zeros not counted, all 5 sig kept: digits=%d\n", (mant_digit_count()==5 && mant_len==10) ? "OK " : "FAIL", mant_digit_count());
    R(); D("0.00000012345678"); printf("  [%s] 0.00000012345678 -> 7 sig digits\n", (mant_digit_count()==7) ? "OK " : "FAIL", 0);
    puts("§5.2 小数点");
    R(); handle_dot(); chkbuf("empty '.' -> '0.'", "0", 0, 0, 0); chk("  input_active", 0,0,0,0);
    printf("  [%s] '.' dot_pos != NO_DOT=%d mant[0]=0x%02X input_active=%d\n", (dot_pos != NO_DOT && (mant[0] & 0x80) && input_active) ? "OK " : "FAIL", dot_pos != NO_DOT, (uint8_t)mant[0], input_active);
    R(); D("1"); handle_dot(); handle_dot(); D("5"); chkbuf("1..5 -> single dot", "15", 0, 0, 0); printf("  [%s] dot_pos != NO_DOT=%d\n", dot_pos != NO_DOT ? "OK " : "FAIL", dot_pos != NO_DOT);
    puts("§5.3 +/-");
    R(); D("5"); handle_chs(); chkbuf("5 +/- -> neg mantissa", "5", 0, 0, 0);
    printf("  [%s] in_neg=%d\n", in_neg ? "OK " : "FAIL", in_neg);
    R(); D("5"); handle_ee(); handle_chs(); chkbuf("5 EE +/- -> neg exponent", "5", 0, 1, 1); printf("  [%s] in_neg=%d (mantissa sign untouched)\n", !in_neg ? "OK " : "FAIL", in_neg);
    R(); sx = 3; handle_chs(); chk("no input: X = -X", -3, 0, 0, 0);
    puts("§5.4 EE");
    R(); handle_ee(); chkbuf("EE with no input -> no-op", "", 0, 0, 0);
    R(); D("1"); handle_ee(); D("1234"); chkbuf("1 EE 1234 -> 3 exp digits", "1", 3, 0, 1);
    R(); D("1"); handle_ee(); handle_dot(); chkbuf("'.' in exp mode ignored", "1", 0, 0, 1); printf("  [%s] dot_pos != NO_DOT=%d\n", !dot_pos != NO_DOT ? "OK " : "FAIL", dot_pos != NO_DOT);
    R(); D("1"); handle_ee(); D("2"); push_input(); printf("  [%s] 1 EE 2 -> X=%g (expect 100)\n", sx == 100 ? "OK " : "FAIL", sx);
    R(); sx = 5; handle_ee(); chk("EE with no input: X untouched", 5, 0, 0, 0);
    puts("§5.5 DEL");
    R(); D("123"); handle_del(); chkbuf("123 DEL -> 12", "12", 0, 0, 0);
    R(); D("1"); handle_dot(); D("5"); handle_del(); printf("  [%s] 1.5 DEL -> '1.' (digit removed, dot kept)\n", (mant_len==1 && (mant[0]&0x81)==0x81) ? "OK " : "FAIL"); handle_del(); printf("  [%s] 1. DEL -> '1' (dot removed)\n", (mant_len==1 && mant[0]=='1' && !dot_pos != NO_DOT) ? "OK " : "FAIL"); handle_del(); printf("  [%s] 1 DEL -> empty, input_active=%d\n", (!input_active && mant_len==0) ? "OK " : "FAIL", input_active);
    R(); D("1"); handle_del(); chkbuf("1 DEL -> empty", "", 0, 0, 0); printf("  [%s] input_active=%d\n", !input_active ? "OK " : "FAIL", input_active);
    R(); D("1"); handle_ee(); D("23"); handle_del(); handle_del(); chkbuf("1 EE 23 DEL DEL -> exit exp mode", "1", 0, 0, 0);
    R(); D("1"); handle_ee(); handle_del(); chkbuf("1 EE DEL (empty exp) -> exit exp mode", "1", 0, 0, 0);
    R(); sx = 7; handle_del(); chk("DEL with no input: stack untouched", 7, 0, 0, 0);
    puts("§2.1 Enter");
    R(); D("2"); push_input(); chk("2 Enter", 2, 0, 0, 0);
    R(); sx=1; sy=2; sz=3; st=4; push_value(sx); chk("Enter (no input) copies X", 1, 1, 2, 3);
    puts("§2.1 四则运算（输入中先入栈，Y 丢弃）");
    R(); D("2"); push_input(); D("3"); binary_op(0); chk("2 Ent 3 +", 5, 0, 0, 0);
    binary_op(0); chk("  then +  (5+0)", 5, 0, 0, 0);
    R(); sx=2; sy=8; binary_op(3); chk("Y/X: 8 ÷ 2 (no input)", 4, 0, 0, 0);
    R(); sx=1; sy=2; sz=3; st=4; binary_op(1); chk("2-1 with stack 1,2,3,4 -> drop", 1, 3, 4, 4);
    R(); D("6"); push_input(); D("0"); binary_op(3); chk("6 Ent 0 ÷: stack unchanged", 6, 0, 0, 0); chkerr("  E-D0 set", 1);
    R(); D("1"); binary_op(1); chk("1 - (Y=0): 0-1 = -1", -1, 0, 0, 0);
    puts("§2.5 错误后任意键恢复");
    R(); sx=0; sy=1; binary_op(3); err_flag = 0; D("5"); chk("after error, next key proceeds (stack kept)", 0, 1, 0, 0); chkbuf("  input '5' accepted", "5", 0, 0, 0);
    printf("\n%s (%d failures)\n", fails ? "SOME CHECKS FAILED" : "ALL PASSED", fails);
    return 0;
}
