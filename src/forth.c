/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */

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
__xdata static float fstack[4];
__xdata static float memory;         /* 单个易失存储器 M：上电清零 */
static float stack_bak[4];       /* RNDI 执行前快照（内部 RAM，出错恢复用，见 forth_press） */
static bool err_flag;
static float saved_x;                /* UNARY 序列 → CHECK 之间保存的旧 X */

__xdata static char mant[17];        /* 7 位有效数字 + 前导 0（小数点以 0x80 标志打在前一位上） */
static uint8_t mant_len;
static uint8_t dot_pos;              /* 0xFF = 无点 */
static bool in_neg;
__xdata static char expo[3];
static uint8_t expo_len;
static bool exp_neg;
static bool exp_mode;
static bool input_active;

#define NO_DOT 0xFF

static uint8_t param;                /* forth_press 从键表取出的参数（数字/函数索引/运算码） */

void wait_ms(unsigned int ms) {
    unsigned int start = io_millis();
    while (io_millis() - start < ms) { }
}

/* ================================================================
 * 输入解析（行为与原 main.c 相同）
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

static int parse_exponent(void) {
    uint8_t i; int n = 0;
    /* expo[] 只会写入数字键 '0'..'9'，正向累乘即可，无需 pow10 辅助函数 */
    /* 10n = 8n + 2n；移位加法省去整型乘法运行库 __mulint。 */
    for (i = 0; i < expo_len; i++) n = (n << 3) + (n << 1) + (expo[i] - '0');
    return n;
}

static float parse_input(void) {
    float v = 0.0f;
    int frac = 0;
    bool after_dot = false;
    char *p = mant;
    while (*p) {
        uint8_t ch = (uint8_t)*p;
        if (ch & 0x80) *p &= 0x7f;
        /* mant[] 恒为数字 + 0x80 标志位，无需范围检查；标志在
           数字累加后才生效（标志位打在小数点前的最后一位上） */
        v = v * 10.0f + (*p - '0');
        if (after_dot) frac++;
        if (ch & 0x80) after_dot = true;
        p++;
    }
    if (dot_pos != NO_DOT) mant[dot_pos] |= 0x80;
    if (frac) v = math_scale10(v, -frac);
    if (in_neg) v = -v;
    if (exp_mode) {
        int n = parse_exponent();
        if (exp_neg) n = -n;
        v = math_scale10(v, n);
    }
    return v;
}

static void push_value(float v) { fstack[3] = fstack[2]; fstack[2] = fstack[1]; fstack[1] = fstack[0]; fstack[0] = v; }

/* Y ← Z，Z ← T（二元运算与 DROP/ROLL 的栈下沉共用） */
static void shift_down(void) { fstack[1] = fstack[2]; fstack[2] = fstack[3]; }

static void set_error(uint8_t code);

static void p_commit(void) {
    float v;
    if (!input_active) return;
    v = parse_input();
    if (!math_finite(v)) { set_error(2); return; }
    push_value(v);
    p_clear_input();
}

static __code const char err_names[3][5] = { "E-D0", "E-B0", "E-0F" };

static void set_error(uint8_t code) {
    err_flag = true;
    p_clear_input();
    fmt_str(err_names[code]);
    io_beep();
}

static void display_input(void) {
    __xdata static char buf[24];
    uint8_t p = 0, i, len, start; char sign;
    if (in_neg) buf[p++] = '-'; else buf[p++] = ' ';
    if (mant_len == 0) buf[p++] = '0';
    else for (i = 0; i < mant_len; i++) buf[p++] = mant[i];
    if (exp_mode) {
        buf[p++] = 'E';
        if (exp_neg) buf[p++] = '-';
        for (i = 0; i < expo_len; i++) buf[p++] = expo[i];
    }
    len = p; sign = buf[0];
    start = (len > 8) ? (uint8_t)(len - 7) : 1;
    io_display_clear();
    io_display_put_char(0, (uint8_t)sign);
    for (i = start; i < len; i++) io_display_put_char((uint8_t)(1 + i - start), (uint8_t)buf[i]);
    io_display_update();
}

void forth_refresh(void) {
    if (err_flag) return;
    if (input_active) display_input();
    else fmt_value_ndig(fstack[0], 4);
}

void forth_preview_full(void) {
    if (input_active) fmt_value_ndig(parse_input(), 7);
    else if (!err_flag) fmt_value_ndig(fstack[0], 7);
}

void forth_clear_err(void) { err_flag = false; }
#if defined(__GNUC__)   /* 仅主机测试用：固件不调用，隔离以省 Flash */
bool forth_err_flag(void) { return err_flag; }
bool forth_input_active(void) { return input_active; }
float forth_stack(uint8_t i) { return fstack[i & 3]; }
float forth_memory(void) { return memory; }
#endif

void forth_init(void) {
    uint8_t i;
    for (i = 0; i < 4; i++) fstack[i] = 0.0f;
    memory = 0.0f;
    err_flag = false; saved_x = 0.0f;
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
    if (mant_digit_count() >= 7) return;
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
        fstack[0] = -fstack[0];
        if (fstack[0] == 0.0f) fstack[0] = 0.0f;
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

static float trunc_16(float x) {
    if (x >= 32768.0f || x <= -32768.0f) return x;
    return (float)(int)x;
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
    else push_value(fstack[0]);
}

static void p_binop_core(uint8_t op);
static void p_binop(void) { p_binop_core(param); }

/* 专用四则原语：线程码里不能改 param 寄存器，组合词条（RNDI）直接用它们 */
static void p_add(void) { p_binop_core(0); }
static void p_sub(void) { p_binop_core(1); }
static void p_mul(void) { p_binop_core(2); }

static void p_binop_core(uint8_t op) { /* 0 +  1 −  2 ×  3 ÷ */
    float r;
    if (op == 3 && ((input_active && parse_input() == 0.0f) || (!input_active && fstack[0] == 0.0f))) {
        set_error(0); return;
    }
    if (input_active) p_commit();
    if (err_flag) return;
    r = (op == 0) ? fstack[1] + fstack[0] :
        (op == 1) ? fstack[1] - fstack[0] :
        (op == 2) ? fstack[1] * fstack[0] : fstack[1] / fstack[0];
    if (!math_finite(r)) { set_error(2); return; }
    fstack[0] = r; shift_down();
}


static void p_save(void) { saved_x = fstack[0]; }

/* 把 saved_x 压入栈（p_save 的配对原语，供 w_rndi 暂存 lo 用） */
static void p_recall(void) { push_value(saved_x); }

static float fn_inv(float x) { return 1.0f / x; }
static float fn_sq(float x) { return x * x; }

typedef float (*unary_fn)(float);
/* 基本核表：一元函数原语只算这些。sin/acos/log10/10^x 由词条组合
   （sin = cos(x−π/2)；acos = π/2 − asin(x)；log10 = ln(x)/ln10；10^x = exp(x·ln10)）。 */
static __code const unary_fn unary_table[10] = {
    math_sqrt, math_cos, math_tan, math_asin, math_atan,
    math_ln, math_exp, fn_inv, fn_sq, math_factorial
};

static void p_unary(void) {
    math_clear_err();
    fstack[0] = unary_table[param](fstack[0]);
}

/* X − 当前角度单位的直角（90° / π/2 / 100 gon）：
   sin(x) = cos(x − π/2) 与 acos(x) = π/2 − asin(x) 共用。 */
static void p_sub_halfpi(void) { fstack[0] -= math_halfpi(); }

/* π/2 − X（acos(x) = π/2 − asin(x)） */
static void p_halfpi_sub(void) { fstack[0] = math_halfpi() - fstack[0]; }

static void p_mul_ln10(void) { fstack[0] *= 2.3025851f; }
static void p_div_ln10(void) { fstack[0] /= 2.3025851f; }

static void p_check(void) {            /* 出错/非有限：恢复旧 X 并报错误码 */
    math_err e = math_err_last();
    if (e == M_OK) {
        if (!math_finite(fstack[0])) { fstack[0] = saved_x; set_error(2); }
    } else {
        fstack[0] = saved_x;
        set_error((uint8_t)(e - 1));   /* M_DIV0→0 M_DOMAIN→1 M_OVERFLOW→2 */
    }
}

/* 二元函数（x^y / root）：域检查在入栈之前，出错时 X 恢复为 ox */
static void pow_root_core(bool is_root);
static void p_pow_root(void) { pow_root_core(param != 0); }

static void pow_root_core(bool is_root) {
    float ox, oy;
    bool neg = false;
    if (input_active) {
        ox = parse_input();
        if (!math_finite(ox)) { set_error(2); return; }
        oy = fstack[0];
    }
    else { ox = fstack[0]; oy = fstack[1]; }
    if (is_root) {
        if (ox == 0.0f) { set_error(0); return; }
        if (oy < 0.0f) {
            if (math_is_int(ox) && (math_trunc(ox) & 1)) neg = true;
            else { set_error(1); return; }
            oy = -oy;
        }
        ox = 1.0f / ox;
    } else if (oy < 0.0f && !math_is_int(ox)) {
        set_error(1); return;
    }
    if (input_active) p_commit();
    if (err_flag) return;
    saved_x = ox;                        /* 出错时 p_check 恢复 X 为 ox */
    fstack[0] = math_pow(oy, ox);
    p_check();
    if (err_flag) return;
    if (neg) fstack[0] = -fstack[0];
    shift_down();
}


static void p_int(void)  { p_commit(); if (!err_flag) fstack[0] = trunc_16(fstack[0]); }
static void p_frac(void) { p_commit(); if (!err_flag) fstack[0] = fstack[0] - trunc_16(fstack[0]); }
static void p_abs(void)  { p_commit(); if (!err_flag) fstack[0] = math_absf(fstack[0]); }

static void p_swap(void) {
    float t; p_commit();
    if (err_flag) return;
    t = fstack[0]; fstack[0] = fstack[1]; fstack[1] = t;
}
static void p_drop(void) {
    p_commit();
    if (err_flag) return;
    fstack[0] = fstack[1]; shift_down();   /* T 保留原值（HP 约定，与二元运算一致） */
}
static void p_roll(void) {
    float t; p_commit();
    if (err_flag) return;
    t = fstack[0]; fstack[0] = fstack[1]; shift_down(); fstack[3] = t;
}
static void p_clx(void)  { p_clear_input(); fstack[0] = 0.0f; }
static void p_clst(void) { p_clear_input(); fstack[0] = fstack[1] = fstack[2] = fstack[3] = 0.0f; }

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
static void p_rnd(void) { p_commit(); if (!err_flag) push_value(math_random()); }

/* SEED：以 X 的浮点位模式（剥离符号位）设生成器种子后消耗 X
   （X ← Y、Y ← Z、Z ← T，T 不变），如把 X 当作参数传入。
   不校验 X：栈中值恒为有限数（运算经 p_check/p_binop_core 检查），
   即便 X 为 Inf/NaN，其位模式也是合法的非零状态；唯一非法的状态 0
   已由 math_random_seed 兜底。非整数、负数、0 均可作种子。 */
static void p_seed(void) {
    union { float f; uint32_t u; } v;
    p_commit();
    if (err_flag) return;
    v.f = fstack[0];
    math_random_seed(v.u & 0x7FFFFFFFu);
    fstack[0] = fstack[1]; shift_down();
}

static void p_beep(void) { io_beep(); }

/* 单存储器 M：STO 先提交输入；MR 替换 X，不移动栈并丢弃当前输入 */
static void p_store(void)  { p_commit(); if (!err_flag) memory = fstack[0]; }
static void p_recall_mem(void) { p_clear_input(); fstack[0] = memory; }
static void p_clear_mem(void) { memory = 0.0f; }

/* RNDI 组合词条用的辅助原语：推 1（字面数） */
static void p_one(void)  { push_value(1.0f); }

static __code const float const_table[2] = { 3.14159265f, 2.71828183f };
static void p_lit(void) { push_value(const_table[param]); }

typedef void (*prim_fn)(void);
typedef __code const prim_fn *cfa_array;   /* 指向 code 空间 CFA 数组首元素 */

/* ================================================================
 * 字典：全部键位功能均为 colon 词条 = code 空间的 CFA（函数指针）
 * 数组，以 NULL CFA 结束；按压按键即 forth_run 执行词条。
 * 一元函数全部共用 COMMIT / SAVE / CHECK 三个原语，词条本身只有 5 个 CFA。
 * ================================================================ */
/* colon 词条：参数由 forth_press 经 param 寄存器传入，原语按 param 分派。 */
static __code const void (*const w_unary[])(void) = { p_commit, p_save, p_unary, p_check, NULL };
/* 组合词条：param 仍为 p_unary 的核索引（sin→cos、acos→asin、log→ln、10^x→exp） */
static __code const void (*const w_sin[])(void)   = { p_commit, p_save, p_sub_halfpi, p_unary, p_check, NULL };
static __code const void (*const w_acos[])(void)  = { p_commit, p_save, p_unary, p_halfpi_sub, p_check, NULL };
static __code const void (*const w_log[])(void)   = { p_commit, p_save, p_unary, p_div_ln10, p_check, NULL };
static __code const void (*const w_pow10[])(void) = { p_commit, p_save, p_mul_ln10, p_unary, p_check, NULL };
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
    { /* Fn 页 1 */
        KB_NONE, KB(7, 0), KB(7, 1), KBW(13),
        KB(1, 1), KB(0, 1), KB(0, 2), KBW(23),
        KB(0, 3), KB(2, 3), KB(0, 4), KB(0, 7),
        KB(0, 8), KB(0, 6), KB(4, 6), KB(8, 0),
        KB(0, 0), KB(0, 5), KB(3, 5), KB(8, 1)
    },
    { /* Fn 页 2：S9–S16 为 STO/MR/MC/ABS/RND/RNDI/SEED/x! */
        KB_NONE, KBW(18), KBW(19), KBW(20),
        KBW(21), KBW(22), KBW(15), KBW(16),
        KBW(28), KBW(29), KBW(30), KBW(17),
        KBW(25), KBW(27), KBW(26), KB(0, 9),
        KBW(24), KBW(24), KBW(24), KBW(24)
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
    uint8_t e;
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
        uint8_t i;
        for (i = 0; i < 4; i++) stack_bak[i] = fstack[i];
    }
    forth_run(entry);
    if (entry == w_rndi && err_flag) {
        uint8_t i;
        for (i = 0; i < 4; i++) fstack[i] = stack_bak[i];
    }
    forth_refresh();
}
