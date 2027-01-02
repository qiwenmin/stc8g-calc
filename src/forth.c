/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net>
 *
 * 最小 Forth + threaded code 计算器字典（设计 05），数值为 BCD（设计 06）。
 * 栈、存储器、输入结果均为 9 位有效数字的 bcd_t；全部数学运算在 calc_math。 */

#include "compat.h"

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "io.h"
#include "calc_math.h"
#include "display_fmt.h"
#include "forth.h"

/* ================================================================
 * 状态：计算器四栈 X Y Z T（fstack[0..3]）、输入缓冲、解释器状态。
 * ================================================================ */
__xdata static bcd_t fstack[4];
__xdata static bcd_t memory;         /* 单个易失存储器 M：上电清零 */
__xdata static bcd_t stack_bak[4];   /* RNDI 执行前快照，出错恢复用（见 forth_press）；按字节复制 */
static bool err_flag;
__xdata static bcd_t saved_x;        /* UNARY 序列 → CHECK 之间保存的旧 X */
__xdata static bcd_t tmp;            /* 原语共用的临时值（无重入） */

/* 输入缓冲：最多 9 位有效数字（与精度一致，超出忽略），小数点以 0x80 标志打在前一位上；
   小数点后的前导 0 全部保留（不计有效数字），总长受 MANT_MAX 限制。 */
#define MANT_MAX 31                 /* '0' + '.' + 20 个前导 0 + 9 位有效数字 */
__xdata static char mant[MANT_MAX + 1];
static uint8_t mant_len;
static uint8_t dot_pos;              /* 0xFF = 无点 */
static bool in_neg;
__xdata static char expo[3];
static uint8_t expo_len;
static bool exp_neg;
static bool exp_mode;
static bool input_active;

#define NO_DOT 0xFF
#define SIG_DIGITS 9                 /* 接受 9 位，与精度一致 */

static uint8_t param;                /* forth_press 从键表取出的参数（数字/函数索引/运算码） */

void wait_ms(unsigned int ms) {
    unsigned int start = io_millis();
    while (io_millis() - start < ms) { }
}

static void bcp(__xdata bcd_t *d, const __xdata bcd_t *s) { bcd_copy(d, s); }

/* ================================================================
 * 输入解析（行为与原版相同，结果为 BCD）
 * ================================================================ */
static void p_clear_input(void) {
    mant_len = 0; mant[0] = 0;
    dot_pos = NO_DOT; in_neg = false;
    expo_len = 0; expo[0] = 0;
    exp_neg = false; exp_mode = false; input_active = false;
}

static uint8_t mant_digit_count(void) {
    uint8_t i, n = 0; bool significant = false;
    for (i = 0; i < mant_len; i++) {
        uint8_t c = (uint8_t)(mant[i] & 0x7F);
        if (c != '0') significant = true;
        if (significant) n++;
    }
    return n;
}

static uint8_t parse_exponent(void) {        /* 至多两位，≤ 99 */
    uint8_t i, n = 0;
    for (i = 0; i < expo_len; i++) n = (uint8_t)(((n << 3) + (n << 1)) + (uint8_t)(expo[i] - '0'));
    return n;
}

/* 输入串 → bcd_t。数字直接填入尾数，小数点位置与 EE 指数合成十进制指数，
   无任何 ×10/÷10 换算：EE 99 不再有舍入误差。指数 > 99 报 M_OVERFLOW
   （目标不变），< −99 归零（但 5×10^-100 及以上进位成 1×10^-99）。 */
static math_err parse_input(__xdata bcd_t *out) {
    __xdata static uint8_t pd[PDIG];        /* 有效数字（XRAM，省内部栈） */
    __xdata uint8_t *d = pd;
    const __xdata char *p = mant, *pe = mant + mant_len;
    int16_t e = 0;
    uint8_t n = 0, seen = 0, after = 0, c;

    for (c = 0; c < PDIG; c++) pd[c] = 0;
    for (; p != pe; p++) {
        c = (uint8_t)*p;
        if ((c & 0x7F) == '0' && !seen) {  /* 前导 0：只有小数点后的才降指数 */
            if (after) e--;
        } else {
            seen = 1;
            if (after) e--;
            if (n < PDIG) *d++ = (uint8_t)((c & 0x7F) - '0');
            n++;
        }
        if (c & 0x80) after = 1;           /* 小数点标志打在前一位上 */
    }
    if (exp_mode) e = (int16_t)(e + (exp_neg ? -(int16_t)parse_exponent() : (int16_t)parse_exponent()));
    if (n == 0) { bcd_zero(out); return M_OK; }
    e = (int16_t)(e + n - 1);              /* 首位数字的十进制指数 E */
    if (e > BCD_BIAS) return M_OVERFLOW;
    bcd_zero(out);
    if (e < -BCD_BIAS) {
        if (e == -BCD_BIAS - 1 && pd[0] >= 5) { out->e = 0; out->m[0] = 0x10; }   /* 5×10^-100 以上 → 1×10^-99 */
        return M_OK;
    }
    out->e = (uint8_t)(e + BCD_BIAS);
    out->s = in_neg;
    for (d = pd; d != pd + 2 * (PM - 1); d += 2) out->m[(d - pd) >> 1] = (uint8_t)((d[0] << 4) | d[1]);
    out->m[PM - 1] = (uint8_t)(pd[2 * (PM - 1)] << 4);   /* 第 9 位，低 nibble 恒 0 */
    return M_OK;
}

static void push_value(const __xdata bcd_t *v) {
    bcp(&fstack[3], &fstack[2]); bcp(&fstack[2], &fstack[1]); bcp(&fstack[1], &fstack[0]);
    bcp(&fstack[0], v);
}

/* Y ← Z，Z ← T（二元运算与 DROP/ROLL 的栈下沉共用） */
static void shift_down(void) { bcp(&fstack[1], &fstack[2]); bcp(&fstack[2], &fstack[3]); }

static void set_error(uint8_t code);

static void p_commit(void) {
    if (!input_active) return;
    if (parse_input(&tmp) != M_OK) { set_error(2); return; }
    push_value(&tmp);
    p_clear_input();
}

static __code const char err_names[3][5] = { "E-D0", "E-B0", "E-0F" };

static void set_error(uint8_t code) {
    err_flag = true;
    p_clear_input();
    fmt_str(err_names[code]);
    io_beep();
}

/* 输入回显：位置 0 是符号，输入串（小数点不占位）+ 指数占位置 1..7 共 7 个字符；
   超过 7 个字符时右对齐滚动（保留末 7 个字符，指数始终可见）。直接定位显示，不经缓冲区。
   （曾把阈值写成 > 8：恰好 8 个字符时既不滚动又放不下，第 8 个字符被写到位置 8 而不可见，
   9 位输入后第 9 个字符才一下子滚两位。） */
static void display_input(void) {
    static uint8_t di_pos;                 /* 跨 io_* 调用，静态省寄存器保护 */
    uint8_t len, ex, start, i, c;
    ex = exp_mode ? (uint8_t)(expo_len + 1 + (exp_neg ? 1 : 0)) : 0;   /* 指数段长度 */
    len = (uint8_t)(mant_len + ex);
    if (mant_len == 0) len = 1;
    start = (len > 7) ? (uint8_t)(len - 7) : 0;
    io_display_clear();
    io_display_put_char(0, in_neg ? '-' : ' ');
    di_pos = 1;
    for (i = start; i < len; i++) {
        if (mant_len == 0) c = '0';
        else if (i < mant_len) c = (uint8_t)mant[i];   /* 高位 0x80 是小数点标志，io_display_put_char 直接识别 */
        else if (i == mant_len) c = 'E';
        else if (exp_neg) c = (i == (uint8_t)(mant_len + 1)) ? '-' : (uint8_t)expo[i - mant_len - 2];
        else c = (uint8_t)expo[i - mant_len - 1];
        io_display_put_char(di_pos++, c);
    }
    io_display_update();
}

void forth_refresh(void) {
    if (err_flag) return;
    if (input_active) display_input();
    else fmt_value_ndig(&fstack[0], 4);
}

/* Fn 长按全精度预览：7 位有效数字，隐藏指数 */
void forth_preview_full(void) {
    if (input_active) {
        if (parse_input(&tmp) != M_OK) { fmt_str("E-0F"); return; }
        fmt_value_ndig(&tmp, 7);
    } else if (!err_flag) fmt_value_ndig(&fstack[0], 7);
}

void forth_clear_err(void) { err_flag = false; }
#if defined(__GNUC__)   /* 仅主机测试用：固件不调用，隔离以省 Flash */
bool forth_err_flag(void) { return err_flag; }
bool forth_input_active(void) { return input_active; }
bcd_t forth_stack(uint8_t i) { return fstack[i & 3]; }
bcd_t forth_memory(void) { return memory; }
#endif

void forth_init(void) {
    uint8_t i;
    for (i = 0; i < 4; i++) bcd_zero(&fstack[i]);
    bcd_zero(&memory);
    err_flag = false; bcd_zero(&saved_x);
    p_clear_input();
    /* 上电默认种子：计时器取值混合（非真随机熵源）；恒非 0，见设计 04 §1 */
    math_random_seed((uint32_t)(unsigned int)io_millis() + 0x9E3779B9u);
}

/* ================================================================
 * 输入编辑辅助函数
 * ================================================================ */
static void handle_digit(uint8_t ch) {
    if (exp_mode) {
        if (expo_len < 2) { expo[expo_len++] = (char)ch; expo[expo_len] = 0; }
        return;
    }
    if (mant_digit_count() >= SIG_DIGITS) return;    /* 第 10 位起忽略 */
    if (mant_len >= MANT_MAX) { io_beep(); return; } /* 前导 0 过多：用 EE 输入 */
    if (dot_pos == NO_DOT && mant_len == 1 && mant[0] == '0') {
        if (ch == '0') return;
        mant[0] = (char)ch; mant[1] = 0; input_active = true; return;
    }
    mant[mant_len++] = (char)ch;
    mant[mant_len] = 0;
    input_active = true;
}

static void handle_dot(void) {
    if (exp_mode || dot_pos != NO_DOT) return;
    if (mant_len == 0) { mant[0] = '0'; mant_len = 1; mant[1] = 0; }
    dot_pos = (uint8_t)(mant_len - 1);
    mant[dot_pos] |= 0x80;
    input_active = true;
}

static void handle_chs(void) {
    if (input_active) {
        if (exp_mode) exp_neg = !exp_neg; else in_neg = !in_neg;
    } else {
        if (!bcd_is_zero(&fstack[0])) fstack[0].s ^= 1;   /* 零保持规范形式 */
    }
}

static void handle_ee(void) {
    if (input_active && !exp_mode) { exp_mode = true; expo_len = 0; expo[0] = 0; exp_neg = false; }
}

static void handle_del(void) {
    if (exp_mode) {
        if (expo_len > 0) {
            expo_len--; expo[expo_len] = 0;
            if (expo_len == 0) { exp_mode = false; exp_neg = false; }
        } else { exp_mode = false; exp_neg = false; }
    } else if (mant_len > 0) {
        uint8_t i = mant_len - 1;
        if (mant[i] & 0x80) { mant[i] &= 0x7f; dot_pos = NO_DOT; }
        else {
            mant_len = i; mant[mant_len] = 0;
            if (mant_len == 0) input_active = false;
        }
    }
}

/* ================================================================
 * 原语（primitive）：解释器直接调用的最小功能单元。
 * 一元函数原语统一形状：清错误码 → fstack[0] = f(x)。
 * ================================================================ */

static void p_digit(void) { handle_digit((uint8_t)('0' + param)); }
static void p_dot(void) { handle_dot(); }
static void p_chs(void) { handle_chs(); }
static void p_ee(void) { handle_ee(); }
static void p_del(void) { handle_del(); }

static void p_enter(void) {
    if (input_active) p_commit();
    else push_value(&fstack[0]);
}

static void p_binop_core(uint8_t op);
static void p_binop(void) { p_binop_core(param); }

/* 专用四则原语：线程码里不能改 param 寄存器，组合词条（RNDI）直接用它们 */
static void p_add(void) { p_binop_core(0); }
static void p_sub(void) { p_binop_core(1); }
static void p_mul(void) { p_binop_core(2); }

static __code const void (*const binop_tab[4])(__xdata bcd_t *, __xdata bcd_t *) = {
    bcd_add, bcd_sub, bcd_mul, bcd_div
};

static void p_binop_core(uint8_t op) { /* 0 +  1 −  2 ×  3 ÷ */
    math_err e;
    if (op == 3) {                        /* 除零：先判，栈不变 */
        if (input_active) {
            if (parse_input(&tmp) != M_OK) { set_error(2); return; }
            if (bcd_is_zero(&tmp)) { set_error(0); return; }
        } else if (bcd_is_zero(&fstack[0])) { set_error(0); return; }
    }
    if (input_active) p_commit();
    if (err_flag) return;
    binop_tab[op](&fstack[1], &fstack[0]);
    e = math_err_last();
    if (e != M_OK) { set_error((uint8_t)(e - 1)); return; }   /* M_DIV0→0 M_DOMAIN→1 M_OVERFLOW→2 */
    bcp(&fstack[0], &fstack[1]);
    shift_down();
}

static void p_save(void) { bcp(&saved_x, &fstack[0]); }

/* 把 saved_x 压入栈（p_save 的配对原语，供 w_rndi 暂存 lo 用） */
static void p_recall(void) { push_value(&saved_x); }

typedef void (*unary_fn)(__xdata bcd_t *);
/* 基本核表：一元函数原语只算这些（下标即键位编码的 param，0..9；param 10 会与
 * 无参数词条的 0xA0 段冲突，故 SIN/log10/10^x 另有专用原语）。 */
static __code const unary_fn unary_table[10] = {
    bcd_sqrt, bcd_cos, bcd_tan, bcd_asin, bcd_atan,
    bcd_ln, bcd_exp, bcd_inv, bcd_sq, bcd_factorial
};

static void p_unary(void) {
    math_clear_err();
    unary_table[param](&fstack[0]);
}

static void p_sin(void) {                  /* SIN：BCD 版有独立 sin 核，词条与 w_unary 同形 */
    math_clear_err();
    bcd_sin(&fstack[0]);
}

/* π/2 − X（acos(x) = π/2 − asin(x)），配合 w_acos 在 p_unary(asin) 之后执行 */
static void p_halfpi_sub(void) {
    bcd_halfpi(&tmp);
    bcd_sub(&tmp, &fstack[0]);
    bcp(&fstack[0], &tmp);
}

/* log10 / 10^x：专用核（13 位中间精度），词条与 w_unary 同形、param 不用 */
static void p_log10(void) { math_clear_err(); bcd_log10(&fstack[0]); }
static void p_exp10(void) { math_clear_err(); bcd_exp10(&fstack[0]); }

static void p_check(void) {            /* 出错：恢复旧 X 并报错误码 */
    math_err e = math_err_last();
    if (e != M_OK) {
        bcp(&fstack[0], &saved_x);
        set_error((uint8_t)(e - 1));   /* M_DIV0→0 M_DOMAIN→1 M_OVERFLOW→2 */
    }
}

/* 二元函数（x^y / root）：域检查在入栈之前（出错时栈不变），计算结果替换 X、Y 丢弃 */
static void pow_root_core(bool is_root);
static void p_pow_root(void) { pow_root_core(param != 0); }

static void pow_root_core(bool is_root) {
    const __xdata bcd_t *ox, *oy;
    if (input_active) {
        if (parse_input(&tmp) != M_OK) { set_error(2); return; }
        ox = &tmp; oy = &fstack[0];
    } else {
        ox = &fstack[0]; oy = &fstack[1];
    }
    if (is_root) {
        if (bcd_is_zero(ox)) { set_error(0); return; }                                   /* 根指数 0 → E-D0 */
        if (bcd_is_neg(oy) && !bcd_is_odd_int(ox)) { set_error(1); return; }             /* 负数非奇次根 */
    } else if (bcd_is_neg(oy) && !bcd_is_int(ox)) {
        set_error(1); return;                                                            /* 负底非整数次幂 */
    }
    if (input_active) p_commit();            /* 此后 X = ox，Y = oy */
    if (err_flag) return;
    bcp(&saved_x, &fstack[0]);                /* 出错时 p_check 恢复 X */
    if (is_root) bcd_root(&fstack[1], &fstack[0]);
    else bcd_pow(&fstack[1], &fstack[0]);
    bcp(&fstack[0], &fstack[1]);
    p_check();
    if (err_flag) return;
    shift_down();
}

static void p_int(void)  { p_commit(); if (!err_flag) bcd_int(&fstack[0]); }
static void p_frac(void) { p_commit(); if (!err_flag) bcd_frac(&fstack[0]); }
static void p_abs(void)  { p_commit(); if (!err_flag) bcd_abs(&fstack[0]); }

static void p_swap(void) {
    p_commit();
    if (err_flag) return;
    bcp(&tmp, &fstack[0]); bcp(&fstack[0], &fstack[1]); bcp(&fstack[1], &tmp);
}
static void p_drop(void) {
    p_commit();
    if (err_flag) return;
    bcp(&fstack[0], &fstack[1]); shift_down();   /* T 保留原值（HP 约定，与二元运算一致） */
}
static void p_roll(void) {
    p_commit();
    if (err_flag) return;
    bcp(&tmp, &fstack[0]); bcp(&fstack[0], &fstack[1]); shift_down(); bcp(&fstack[3], &tmp);
}
static void p_clx(void)  { p_clear_input(); bcd_zero(&fstack[0]); }
static void p_clst(void) {
    uint8_t i;
    p_clear_input();
    for (i = 0; i < 4; i++) bcd_zero(&fstack[i]);
}

static void p_drg(void) {
    static __code const char names[3][5] = { "DEG", "RAD", "GRAD" };
    uint8_t m = (uint8_t)math_get_angle();
    if (++m >= 3) m = 0;
    math_set_angle((angle_mode)m);
    fmt_str(names[m]);
    wait_ms(600);
}

/* RND：把 [0, 1) 的均匀随机数压入栈（X ← u，Y ← 旧 X，Z ← 旧 Y，T ← 旧 Z），
   与 Enter 的压入语义一致；输入中先 COMMIT 再压入。 */
static void p_rnd(void) {
    p_commit();
    if (err_flag) return;
    math_random(&tmp);
    push_value(&tmp);
}

/* SEED：以 X 的 BCD 字节（尾数、指数、符号）做滚动哈希设生成器种子后消耗 X
   （X ← Y、Y ← Z、Z ← T，T 不变），如把 X 当作参数传入。正负同值序列不同（设计 06 Q10）。 */
static void p_seed(void) {
    p_commit();
    if (err_flag) return;
    math_random_seed_bcd(&fstack[0]);
    bcp(&fstack[0], &fstack[1]); shift_down();
}

static void p_beep(void) { io_beep(); }

/* 单存储器 M：STO 先提交输入；MR 替换 X，不移动栈并丢弃当前输入 */
static void p_store(void)  { p_commit(); if (!err_flag) bcp(&memory, &fstack[0]); }
static void p_recall_mem(void) { p_clear_input(); bcp(&fstack[0], &memory); }
static void p_clear_mem(void) { bcd_zero(&memory); }

/* RNDI 组合词条用的辅助原语：推 1（字面数） */
static void p_one(void)  { bcd_one(&tmp); push_value(&tmp); }

static void p_lit(void) { bcd_const(&tmp, param); push_value(&tmp); }

typedef void (*prim_fn)(void);
typedef __code const prim_fn *cfa_array;   /* 指向 code 空间 CFA 数组首元素 */

/* ================================================================
 * 字典：全部键位功能均为 colon 词条 = code 空间的 CFA（函数指针）
 * 数组，以 NULL CFA 结束；按压按键即 forth_run 执行词条。
 * 一元函数全部共用 COMMIT / SAVE / CHECK 三个原语，词条本身只有 5 个 CFA。
 * ================================================================ */
/* colon 词条：参数由 forth_press 经 param 寄存器传入，原语按 param 分派。 */
static __code const void (*const w_unary[])(void) = { p_commit, p_save, p_unary, p_check, NULL };
/* SIN：BCD 版有独立的 sin 核（设计 06 §7.4），不再用 cos(x − π/2) 组合；
 * 保留本槽位以维持 colon_words 下标与键位编码不变。 */
static __code const void (*const w_sin[])(void)   = { p_commit, p_save, p_sin, p_check, NULL };
/* 组合词条：acos = π/2 − asin（param 仍为 p_unary 的核索引）；log10/10^x 用专用核 */
static __code const void (*const w_acos[])(void)  = { p_commit, p_save, p_unary, p_halfpi_sub, p_check, NULL };
static __code const void (*const w_log[])(void)   = { p_commit, p_save, p_log10, p_check, NULL };
static __code const void (*const w_pow10[])(void) = { p_commit, p_save, p_exp10, p_check, NULL };
static __code const void (*const w_binop[])(void) = { p_binop, NULL };
static __code const void (*const w_digit[])(void) = { p_digit, NULL };
static __code const void (*const w_lit[])(void)   = { p_commit, p_lit, NULL };
static __code const void (*const w_powroot[])(void) = { p_pow_root, NULL };
/* 单原语词条：输入键与栈/状态键，各自只有一条原语 + NULL CFA */
static __code const void (*const w_dot[])(void)         = { p_dot, NULL };
static __code const void (*const w_chs[])(void)         = { p_chs, NULL };
static __code const void (*const w_ee[])(void)          = { p_ee, NULL };
static __code const void (*const w_del[])(void)         = { p_del, NULL };
static __code const void (*const w_clear_input[])(void) = { p_clear_input, NULL };
static __code const void (*const w_enter[])(void)       = { p_enter, NULL };
static __code const void (*const w_int[])(void)         = { p_int, NULL };
static __code const void (*const w_frac[])(void)        = { p_frac, NULL };
static __code const void (*const w_abs[])(void)         = { p_abs, NULL };
static __code const void (*const w_swap[])(void)        = { p_swap, NULL };
static __code const void (*const w_drop[])(void)        = { p_drop, NULL };
static __code const void (*const w_roll[])(void)        = { p_roll, NULL };
static __code const void (*const w_clx[])(void)         = { p_clx, NULL };
static __code const void (*const w_clst[])(void)        = { p_clst, NULL };
static __code const void (*const w_drg[])(void)         = { p_drg, NULL };
static __code const void (*const w_beep[])(void)        = { p_beep, NULL };
static __code const void (*const w_rnd[])(void)         = { p_rnd, NULL };
static __code const void (*const w_seed[])(void)        = { p_seed, NULL };
static __code const void (*const w_store[])(void)       = { p_store, NULL };
static __code const void (*const w_recall_mem[])(void)  = { p_recall_mem, NULL };
static __code const void (*const w_clear_mem[])(void)   = { p_clear_mem, NULL };
/* RNDI：X ← INT(lo + (hi−lo+1)·u)，lo=Y（先推）、hi=X（后推），
   u 由 RND 压入。SWAP 后 p_save 暂存 lo，SUB/one/ADD 得宽度、
   RND/MUL 得偏移、p_recall 取回 lo、ADD 加 lo、INT 截断。
   栈效果与二元运算一致：(x', 旧 Z, 旧 T, 旧 T)，Z/T 保留。
   不做域检查（组合语义），浮点舍入极端情况下结果可能超出 hi
   （见设计 05 §3）。 */
static __code const void (*const w_rndi[])(void)        = {
    p_commit, p_swap, p_save, p_sub,
    p_one, p_add, p_rnd, p_mul, p_recall, p_add, p_int, NULL
};

/* ================================================================
 * 键位表：[页][key_id] → 一字节编码。键 0（Fn）由 main.c 处理，编码 0xFF。
 *   bit7=0 且 e < 0xA0：带参数词条，低 4 位 = colon_words 索引（0..8），
 *           高 4 位 = param（数字键 0..9；一元函数为 unary_table 索引；
 *            四则 0+ 1− 2× 3÷；常数 0=π 1=e；x^y/root 0/1）
 *           （param ≤ 9 时 e ≤ 0x98，不与 0xA0 段重叠）
 *   e ≥ 0xA0：无参数词条，索引 = 9 + (e − 0xA0)，param 恒为 0
 * 全部键位均经 forth_run 执行词条；不再有 prims[] 直调路径。
 * 布局与原 handle_key / page1_op / page2_op 完全一致。
 * ================================================================ */
#define KB(colon_idx, param) ((uint8_t)(((param) << 4) | (colon_idx)))
#define KBW(word_idx)        ((uint8_t)(0xA0 | ((word_idx) - 9)))
#define KB_NONE              0xFF

static __code const cfa_array colon_words[31] = {
    w_unary, w_sin, w_acos, w_log, w_pow10, w_binop, w_digit, w_lit, w_powroot,
    w_dot, w_chs, w_ee, w_del, w_clear_input, w_enter,
    w_int, w_frac, w_abs, w_swap, w_drop, w_roll,
    w_clx, w_clst, w_drg, w_beep, w_rnd, w_seed, w_rndi,
    w_store, w_recall_mem, w_clear_mem
};

static __code const uint8_t key_bytes[3][20] = {
    { /* Page 0 */
        KB_NONE, KBW(11), KBW(10), KBW(12),
        KB(6, 7), KB(6, 8), KB(6, 9), KB(5, 3),
        KB(6, 4), KB(6, 5), KB(6, 6), KB(5, 2),
        KB(6, 1), KB(6, 2), KB(6, 3), KB(5, 1),
        KB(6, 0), KBW(9), KBW(14), KB(5, 0)
    },
    { /* Fn 页 1：π e C / SIN COS TAN DRG / ASIN ACOS ATAN 1/X / x² EXP 10^x x^y / SQRT LN LOG root */
        KB_NONE, KB(7, 0), KB(7, 1), KBW(13),
        KB(1, 0), KB(0, 1), KB(0, 2), KBW(23),
        KB(0, 3), KB(2, 3), KB(0, 4), KB(0, 7),
        KB(0, 8), KB(0, 6), KB(4, 6), KB(8, 0),
        KB(0, 0), KB(0, 5), KB(3, 5), KB(8, 1)
    },
    { /* Fn 页 2：栈操作、STO/MR/MC、随机数、ABS/x!；其余预留蜂鸣 */
        KB_NONE, KBW(18), KBW(15), KBW(16),
        KBW(21), KBW(22), KBW(19), KBW(20),
        KBW(28), KBW(29), KBW(30), KBW(24),
        KBW(25), KBW(27), KBW(26), KBW(24),
        KBW(17), KB(0, 9), KBW(24), KBW(24)
    }
};

/* ================================================================
 * 内循环 NEXT：取 CFA → 调用原语 → 取下一个。
 * ================================================================ */
static void forth_run(cfa_array entry) {
    cfa_array p = entry;
    for (;;) {
        prim_fn fn = *p++;
        if (fn == NULL) break;              /* NULL CFA：词条结束 */
        fn();
        if (err_flag) break;                /* 出错即停：后续原语不再执行 */
    }
}

void forth_press(uint8_t page, uint8_t key_id) {
    uint8_t e, i;
    cfa_array entry;
    if (page > 2 || key_id >= 20) return;
    err_flag = false;                       /* 错误后任意键恢复 */
    e = key_bytes[page][key_id];
    if (e == KB_NONE) { forth_refresh(); return; }   /* Fn 由 main.c 处理 */
    if (e >= 0xA0) entry = colon_words[9 + (e - 0xA0)];
    else { param = e >> 4; entry = colon_words[e & 0x0F]; }
    /* RNDI 是唯一中间环节可能出错的组合词条：执行前快照栈，出错恢复，
       与单原语词条“出错栈不变”一致（forth_run 出错即停） */
    if (entry == w_rndi) {
        for (i = 0; i < sizeof(fstack); i++) ((__xdata uint8_t *)stack_bak)[i] = ((__xdata uint8_t *)fstack)[i];
    }
    forth_run(entry);
    if (entry == w_rndi && err_flag) {
        for (i = 0; i < sizeof(fstack); i++) ((__xdata uint8_t *)fstack)[i] = ((__xdata uint8_t *)stack_bak)[i];
    }
    forth_refresh();
}
