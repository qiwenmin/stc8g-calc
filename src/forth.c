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
static bool err_flag;
static float saved_x;                /* UNARY 序列 → CHECK 之间保存的旧 X */

__xdata static char mant[17];        /* 7 位有效数字 + 前导 0（小数点以 0x80 标志打在前一位上） */
static uint8_t mant_len;
static uint8_t dot_pos;              /* 0xFF = 无点 */
static bool in_neg;
__xdata static char expo[5];
static uint8_t expo_len;
static bool exp_neg;
static bool exp_mode;
static bool input_active;

#define NO_DOT 0xFF

/* 代码域以 16 位数值地址寻址：ip = 下一个 CFA 的数值地址，
   0xFFFF 为“解释器已退出”哨兵。返回栈存数值地址。 */
static fcell ip;   /* 代码域地址：下一个 CFA */
static uint8_t param;                /* forth_press 从键表取出的参数（数字/函数索引/运算码） */

void wait_ms(unsigned int ms) {
    unsigned int start = io_millis();
    while (io_millis() - start < ms) { }
}

/* ================================================================
 * 输入解析（行为与原 main.c 相同）
 * ================================================================ */
static void clear_input(void) {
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

static uint8_t pow10_u8(uint8_t e) { uint8_t r = 1; while (e--) r = (uint8_t)(r * 10); return r; }

static int parse_exponent(void) {
    uint8_t i; uint8_t d; int n = 0;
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
    int frac = 0;
    bool after_dot = false;
    char *p = mant;
    while (*p) {
        uint8_t ch = (uint8_t)*p;
        if (ch & 0x80) *p &= 0x7f;
        if (*p >= '0' && *p <= '9') {
            v = v * 10.0f + (*p - '0');
            if (after_dot) frac++;
        }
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

static void push_input(void) {
    if (!input_active) return;
    push_value(parse_input());
    clear_input();
}

static __code const char *err_names[3] = { "E-D0", "E-B0", "E-0F" };

static void set_error(__code const char *code) {
    err_flag = true;
    clear_input();
    fmt_str(code);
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
bool forth_err_flag(void) { return err_flag; }
bool forth_input_active(void) { return input_active; }
float forth_stack(uint8_t i) { return fstack[i & 3]; }

void forth_init(void) {
    uint8_t i;
    for (i = 0; i < 4; i++) fstack[i] = 0.0f;
    err_flag = false; saved_x = 0.0f;
    clear_input();
    ip = 0xFFFF;
}

/* ================================================================
 * 输入编辑辅助函数
 * ================================================================ */
static void handle_digit(uint8_t ch) {
    if (exp_mode) {
        if (expo_len < 3) { expo[expo_len++] = (char)ch; expo[expo_len] = 0; }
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
static void p_exit(void) { ip = 0xFFFF; }  /* 词条结束：退出解释器 */

static void p_commit(void) { if (input_active) push_input(); }
static void p_clear_input(void) { clear_input(); }


static void p_digit(void) { handle_digit(param); }
static void p_dot(void) { handle_dot(); }
static void p_chs(void) { handle_chs(); }
static void p_ee(void) { handle_ee(); }
static void p_del(void) { handle_del(); }

static void p_enter(void) {
    if (input_active) push_input();
    else push_value(fstack[0]);
}

static void p_binop_core(uint8_t op);
static void p_binop(void) { p_binop_core(param); }

static void p_binop_core(uint8_t op) { /* 0 +  1 −  2 ×  3 ÷ */
    float r;
    if (op == 3 && ((input_active && parse_input() == 0.0f) || (!input_active && fstack[0] == 0.0f))) {
        set_error("E-D0"); return;
    }
    if (input_active) push_input();
    r = (op == 0) ? fstack[1] + fstack[0] :
        (op == 1) ? fstack[1] - fstack[0] :
        (op == 2) ? fstack[1] * fstack[0] : fstack[1] / fstack[0];
    if (!math_finite(r)) { set_error("E-0F"); return; }
    fstack[0] = r; shift_down();
}


static void p_save(void) { saved_x = fstack[0]; }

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
static void p_sub_halfpi(void) {
    angle_mode m = math_get_angle();
    fstack[0] -= (m == ANG_RAD) ? 1.5707963f : (m == ANG_GRAD) ? 100.0f : 90.0f;
}

/* π/2 − X（acos(x) = π/2 − asin(x)） */
static void p_halfpi_sub(void) {
    angle_mode m = math_get_angle();
    fstack[0] = ((m == ANG_RAD) ? 1.5707963f : (m == ANG_GRAD) ? 100.0f : 90.0f) - fstack[0];
}

static void p_mul_ln10(void) { fstack[0] *= 2.3025851f; }
static void p_div_ln10(void) { fstack[0] /= 2.3025851f; }

static void p_check(void) {            /* 出错/非有限：恢复旧 X 并报错误码 */
    math_err e = math_err_last();
    if (e == M_OK) {
        if (!math_finite(fstack[0])) { fstack[0] = saved_x; set_error("E-0F"); }
    } else {
        fstack[0] = saved_x;
        set_error(err_names[e - 1]);   /* M_DIV0→0 M_DOMAIN→1 M_OVERFLOW→2 */
    }
}

/* 二元函数（x^y / root）：域检查在入栈之前，出错时 X 恢复为 ox */
static void pow_root_core(bool is_root);
static void p_pow_root(void) { pow_root_core(param != 0); }

static void pow_root_core(bool is_root) {
    float ox, oy;
    bool neg = false;
    if (input_active) { ox = parse_input(); oy = fstack[0]; }
    else { ox = fstack[0]; oy = fstack[1]; }
    if (is_root) {
        if (ox == 0.0f) { set_error("E-D0"); return; }
        if (oy < 0.0f) {
            if (math_is_int(ox) && (math_trunc(ox) & 1)) neg = true;
            else { set_error("E-B0"); return; }
            oy = -oy;
        }
        ox = 1.0f / ox;
    } else if (oy < 0.0f && !math_is_int(ox)) {
        set_error("E-B0"); return;
    }
    if (input_active) push_input();
    saved_x = ox;                        /* 出错时 p_check 恢复 X 为 ox */
    fstack[0] = math_pow(oy, ox);
    p_check();
    if (err_flag) return;
    if (neg) fstack[0] = -fstack[0];
    shift_down();
}


static void p_int(void)  { p_commit(); fstack[0] = trunc_16(fstack[0]); }
static void p_frac(void) { p_commit(); fstack[0] = fstack[0] - trunc_16(fstack[0]); }
static void p_abs(void)  { p_commit(); fstack[0] = math_absf(fstack[0]); }

static void p_swap(void) {
    float t; p_commit();
    t = fstack[0]; fstack[0] = fstack[1]; fstack[1] = t;
}
static void p_drop(void) {
    p_commit();
    fstack[0] = fstack[1]; shift_down(); fstack[3] = 0.0f;
}
static void p_roll(void) {
    float t; p_commit();
    t = fstack[0]; fstack[0] = fstack[1]; shift_down(); fstack[3] = t;
}
static void p_clx(void)  { clear_input(); fstack[0] = 0.0f; }
static void p_clst(void) { clear_input(); fstack[0] = fstack[1] = fstack[2] = fstack[3] = 0.0f; }

static void p_drg(void) {
    static __code const char names[3][5] = { "DEG", "RAD", "GRAD" };
    uint8_t m = (uint8_t)math_get_angle();
    if (++m >= 3) m = 0;
    math_set_angle((angle_mode)m);
    fmt_str(names[m]);
    wait_ms(600);
}

static void p_beep(void) { io_beep(); }

static __code const float const_table[2] = { 3.14159265f, 2.71828183f };
static void p_lit(void) { push_value(const_table[param]); }

typedef void (*prim_fn)(void);
typedef __code const prim_fn *cfa_array;   /* 指向 code 空间 CFA 数组首元素 */

/* ================================================================
 * 字典：词条 = code 空间的 CFA（函数指针）数组。
 *   colon 词条：[p_colon, ...原语..., p_exit]
 *   单原语词条：[原语, p_exit]
 * 一元函数全部共用 COMMIT / SAVE / CHECK 三个原语，
 * 词条本身只有 6 个 CFA（12 B）。
 * ================================================================ */
/* 共享词条：参数由 forth_press 经 param 寄存器传入，原语按 param 分派。
   全部 46 个按键动作共用 5 个词条 + 14 个单原语词条。 */
static __code const void (*const w_unary[])(void) = { p_commit, p_save, p_unary, p_check, p_exit };
/* 组合词条：param 仍为 p_unary 的核索引（sin→cos、acos→asin、log→ln、10^x→exp） */
static __code const void (*const w_sin[])(void)   = { p_commit, p_save, p_sub_halfpi, p_unary, p_check, p_exit };
static __code const void (*const w_acos[])(void)  = { p_commit, p_save, p_unary, p_halfpi_sub, p_check, p_exit };
static __code const void (*const w_log[])(void)   = { p_commit, p_save, p_unary, p_div_ln10, p_check, p_exit };
static __code const void (*const w_pow10[])(void) = { p_commit, p_save, p_mul_ln10, p_unary, p_check, p_exit };
static __code const void (*const w_binop[])(void) = { p_binop, p_exit };
static __code const void (*const w_digit[])(void) = { p_digit, p_exit };
static __code const void (*const w_lit[])(void)   = { p_commit, p_lit, p_exit };
static __code const void (*const w_powroot[])(void) = { p_pow_root, p_exit };

static __code const void (*const w_dot[])(void)   = { p_dot, p_exit };
static __code const void (*const w_chs[])(void)   = { p_chs, p_exit };
static __code const void (*const w_ee[])(void)    = { p_ee, p_exit };
static __code const void (*const w_del[])(void)   = { p_del, p_exit };
static __code const void (*const w_clear[])(void) = { p_clear_input, p_exit };
static __code const void (*const w_enter[])(void) = { p_enter, p_exit };
static __code const void (*const w_int[])(void)   = { p_int, p_exit };
static __code const void (*const w_frac[])(void)  = { p_frac, p_exit };
static __code const void (*const w_abs[])(void)   = { p_abs, p_exit };
static __code const void (*const w_swap[])(void)  = { p_swap, p_exit };
static __code const void (*const w_drop[])(void)  = { p_drop, p_exit };
static __code const void (*const w_roll[])(void)  = { p_roll, p_exit };
static __code const void (*const w_clx[])(void)   = { p_clx, p_exit };
static __code const void (*const w_clst[])(void)  = { p_clst, p_exit };
static __code const void (*const w_drg[])(void)   = { p_drg, p_exit };
static __code const void (*const w_beep[])(void)  = { p_beep, p_exit };

/* ================================================================
 * 键位表：[页][key_id] → {词条，参数}。键 0（Fn）由 main.c 处理，表中为 NULL。
 * 布局与原 handle_key / page1_op / page2_op 完全一致。
 * 参数：数字键为 '0'..'9'；一元函数为 unary_table 索引；
 *       四则为 0+ 1− 2× 3÷；常数为 0=π 1=e；x^y/root 为 0/1。
 * ================================================================ */
typedef struct { cfa_array entry; uint8_t param; } key_entry;

static __code const key_entry key_words[3][20] = {
    { /* Page 0 */
        { NULL, 0 }, { w_ee, 0 }, { w_chs, 0 }, { w_del, 0 },
        { w_digit, '7' }, { w_digit, '8' }, { w_digit, '9' }, { w_binop, 3 },
        { w_digit, '4' }, { w_digit, '5' }, { w_digit, '6' }, { w_binop, 2 },
        { w_digit, '1' }, { w_digit, '2' }, { w_digit, '3' }, { w_binop, 1 },
        { w_digit, '0' }, { w_dot, 0 }, { w_enter, 0 }, { w_binop, 0 }
    },
    { /* Fn 页 1 */
        { NULL, 0 }, { w_lit, 0 }, { w_lit, 1 }, { w_clear, 0 },
        { w_sin, 1 }, { w_unary, 1 }, { w_unary, 2 }, { w_drg, 0 },
        { w_unary, 3 }, { w_acos, 3 }, { w_unary, 4 }, { w_unary, 7 },
        { w_unary, 8 }, { w_unary, 6 }, { w_pow10, 6 }, { w_powroot, 0 },
        { w_unary, 0 }, { w_unary, 5 }, { w_log, 5 }, { w_powroot, 1 }
    },
    { /* Fn 页 2 */
        { NULL, 0 }, { w_swap, 0 }, { w_drop, 0 }, { w_roll, 0 },
        { w_clx, 0 }, { w_clst, 0 }, { w_int, 0 }, { w_frac, 0 },
        { w_abs, 0 }, { w_unary, 9 }, { w_beep, 0 }, { w_beep, 0 },
        { w_beep, 0 }, { w_beep, 0 }, { w_beep, 0 }, { w_beep, 0 },
        { w_beep, 0 }, { w_beep, 0 }, { w_beep, 0 }, { w_beep, 0 }
    }
};

/* ================================================================
 * 内循环 NEXT：取 CFA → 调用原语 → 取下一个。
 * ================================================================ */
static prim_fn fetch(void) {
    cfa_array p = (cfa_array)ip;
    prim_fn fn = *p;
    ip += sizeof(prim_fn);
    return fn;
}

static void forth_run(cfa_array entry) {
    ip = (fcell)entry;
    while (ip != 0xFFFF) {
        prim_fn fn = fetch();
        fn();
    }
}

void forth_press(uint8_t page, uint8_t key_id) {
    cfa_array entry;
    if (page > 2 || key_id >= 20) return;
    err_flag = false;                       /* 错误后任意键恢复 */
    /* 直接按字段读 __code 表（DPTR/movc），不复制结构体，
       避免唯一一处 __memcpy 调用（连带 __gptrget/__gptrput 共 202 B 库代码）。 */
    entry = key_words[page][key_id].entry;
    if (entry) { param = key_words[page][key_id].param; forth_run(entry); }
    forth_refresh();
}
