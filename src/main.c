#include "compat.h"

#include <stdint.h>
#include <stdbool.h>
#include "io.h"
#include "util.h"
#include "calc_math.h"
#include "display_fmt.h"


/* ---------------- 状态 ---------------- */
__xdata static float sx, sy, sz, st;
static uint8_t page;            /* 0 主页面，1 Fn 页 1，2 Fn 页 2（MVP 仅实现 Page 0） */
static bool err_flag;

/* 输入缓冲：mantissa（7 位有效数字 + 不计数的 leading zeros，最多 1 位整数 0 +
   6 个小数前导 0 + 7 位有效数字 = 14 字符；点用 0x80 标志打在前一位上，不占字符）
   + 指数段（至多 3 位数字）。 */
__xdata static char mant[17];
static uint8_t mant_len;
static uint8_t dot_pos;        /* 小数点所在下标（打在 mant[dot_pos] 的 0x80 位），0xFF = 无点 */
static bool in_neg;
__xdata static char expo[5];
static uint8_t expo_len;
static bool exp_neg;
static bool exp_mode;
static bool input_active;

#define FW_VER 28            /* 开机右上角显示 "b28" 0.6 s；每次改固件递增，用于确认烧录版本 */
#define NO_DOT 0xFF
#define LONG_PRESS_MS 800
#define IDLE_MS 60000            /* 空闲 60 s 关机；io_millis 为 16 位（65.5 s 回绕），
                                  无符号减法在回绕时仍正确，但阈值不能超过 65535 */

static void wait_ms(unsigned int ms) {
    unsigned int start = io_millis();
    while (io_millis() - start < ms) { }
}

static void beep(void) {
    io_buzzer(true);
    wait_ms(100);
    io_buzzer(false);
}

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

/* 已输入的有效数字个数（前导 0 不计：小数点前的单个 0、小数点后的前导 0）。
   小数点以 0x80 标志打在前一位数字上，不占字符。 */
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

/* 旧版 parse_input 的 factor 写法：小数点前 result*10+d，
   小数点后 factor 从 0.1 起逐位缩小。解析后不清缓冲（调用方负责），
   其余输入状态由调用方 clear_input() 处理。 */
static uint8_t pow10_u8(uint8_t e) {   /* 10^e, e ≤ 2 */
    uint8_t r = 1;
    while (e--) r = (uint8_t)(r * 10);
    return r;
}

/* 指数数字串 → 整数。单独成函数：SDCC 4.4 在 parse_input 内联此循环时
   会把累加体判为死代码删掉（n 恒为 0），见 03 §5。 */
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

/* 解析输入缓冲为数值。小数点以 0x80 标志打在前一位数字上。
   为绕开 SDCC 4.4 的优化器 ICE，遍历结构必须保持原样（含 *p &= 0x7f），
   因此进入前记下点的位置，解析后把标志打回去，使 Fn 长按预览后仍可继续输入。
   内联指数累加也会被优化器判为死代码，故指数解析单独成函数（见 03 §5.5）。 */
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

/* 压入一个值：X→Y→Z→T，新值入 X */
static void push_value(float v) {
    st = sz;
    sz = sy;
    sy = sx;
    sx = v;
}

/* 输入中：解析并入栈，清空输入 */
static void push_input(void) {
    if (!input_active) return;
    push_value(parse_input());
    clear_input();
}

static void set_error(__code const char *code) {
    err_flag = true;
    clear_input();
    fmt_str(code);
    beep();
}

/* 输入回显：符号位 + 尾数 + [E + 指数符号 + 指数]。
   最长 13 字符（-1234567 E-123），超过 8 位时**右对齐滚动**：
   首位恒为符号位，第 2-8 位显示输入的最后 7 个字符——
   输入焦点永远在右侧，且指数部分始终可见。 */
static void display_input(void) {
    __xdata static char buf[24];        /* 仅 display_input 使用，无重入 */
    uint8_t p = 0, i, len, start;
    char sign;
    if (in_neg) buf[p++] = '-';
    else buf[p++] = ' ';
    if (mant_len == 0) {
        buf[p++] = '0';
    } else {
        for (i = 0; i < mant_len; i++) buf[p++] = mant[i];
    }
    if (exp_mode) {
        buf[p++] = 'E';
        if (exp_neg) buf[p++] = '-';
        for (i = 0; i < expo_len; i++) buf[p++] = expo[i];
    }
    len = p;
    sign = buf[0];
    start = (len > 8) ? (uint8_t)(len - 7) : 1;
    io_display_clear();
    io_display_put_char(0, (uint8_t)sign);
    for (i = start; i < len; i++) {
        io_display_put_char((uint8_t)(1 + i - start), (uint8_t)buf[i]);
    }
    io_display_update();
}

static void refresh(void) {
    if (err_flag) return;             /* 错误显示保持到下一键 */
    if (input_active) display_input();
    else fmt_value(sx);
}

/* ---------------- 按键动作 ---------------- */

/* 四则运算（0 +，1 −，2 ×，3 ÷）：输入中先入栈，再算 Y op X，结果放 X，栈下沉。
   除零在入栈之前拦截（栈不变、输入清除）。 */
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

/* Fn：短按切到下一个 Fn 页（一次性：下一键执行后自动回 Page 0）；
   长按（≥ LONG_PRESS_MS）期间显示 7 位有效数字（隐藏指数），松开后恢复，不切页。长按期间显示的是 X 的值（输入中则为正在输入的值）。 */
static void show_page_banner(void) {
    io_display_clear();
    io_display_put_char(0, 'F');
    io_display_put_char(1, (uint8_t)('0' + page));
    io_display_update();
}

static void handle_fn(void) {
    unsigned int press_start = io_millis();
    bool held = false;
    while (io_key() != 0xFF) {
        if (!held && io_millis() - press_start >= LONG_PRESS_MS) {
            held = true;
            if (input_active) fmt_value_full(parse_input());
            else if (!err_flag) fmt_value_full(sx);
        }
    }
    wait_ms(20);                          /* 去抖 */
    if (held) {
        if (page != 0) show_page_banner();  /* Fn 页上长按预览：松开后恢复页横幅 */
        else refresh();
        return;
    }
    page = (uint8_t)((page + 1) % 3);
    if (page != 0) {
        show_page_banner();              /* Fn 页：横幅 F1/F2 持续显示，直到下一键执行完回 Page 0 */
        return;
    }
    refresh();                           /* 回 Page 0：直接恢复正常显示 */
}

/* Fn 页为"一次性"（HP 前缀键风格）：Fn 切到 Page 1/2 后，下一个键执行完自动回 Page 0 */
static void op_roll(void);
static void do_s4(void) { /* S4 短按：Page 0 → DEL；Page 1 → C（清除整个输入） */
    if (page == 0) {
        handle_del();
        return;
    }
    if (page == 1) clear_input();
    else if (page == 2) op_roll();
    else beep();
    page = 0;
}

static const uint8_t digit_for_key[20] = {
    0, 0, 0, 0, '7', '8', '9', 0,
    '4', '5', '6', 0, '1', '2', '3', 0,
    '0', 0, 0, 0
};

/* ---------------- Page 1：数学函数 ---------------- */

/* 输入中先入栈（文档 02 §2.2："输入中先入栈"） */
static void commit_input(void) {
    if (input_active) push_input();
}

/* 把 math_err 映射为错误码并显示；返回 true 表示出错 */
static bool report_math_err(void) {
    math_err e = math_err_last();
    if (e == M_OK) return false;
    if (e == M_DIV0) set_error("E-D0");
    else if (e == M_DOMAIN) set_error("E-B0");
    else set_error("E-0F");
    return true;
}

/* 一元函数表：索引与 page1_op 的 0..12 对齐，含 1/X、x² 两个本地函数 */
static float fn_inv(float x);
static float fn_sq(float x);
typedef float (*unary_fn)(float);
static const unary_fn math_fns[14] = {
    math_sqrt, math_sin, math_cos, math_tan, math_asin, math_acos, math_atan,
    fn_inv, fn_sq, math_exp, math_pow10, math_ln, math_log10,
    math_factorial                 /* 13：x!（Page 2） */
};

/* 本地一元函数：不经过 math_* 入口，须清 last_err 以免沿用上一次的错误码 */
static float fn_inv(float x) { return 1.0f / x; }   /* 1/0 → Inf，由 math_finite 捕获为 E-0F */
static float fn_sq(float x) { return x * x; }

/* 一元函数：f(X) → X。先保存旧 X 以便出错时恢复（文档 02 §2.5："运算不执行、栈不变"） */
static void unary_op(uint8_t fn) {
    float old;
    commit_input();
    old = sx;
    if (fn == 7 && old == 0.0f) { set_error("E-D0"); return; }   /* 1/0：单独给出 E-D0 */
    math_clear_err();                /* fn_inv/fn_sq 不经 math_* 入口，在此统一清 */
    sx = math_fns[fn](old);
    if (report_math_err()) { sx = old; return; }
    if (!math_finite(sx)) { sx = old; set_error("E-0F"); }
}

/* 二元函数：Y op X → X，栈下沉。域检查在入栈之前，出错时栈不变。
   is_root：Y^(1/X)，根指数 0 → E-D0；负被开方数仅奇整数次根有效（结果取负） */
static void binary_fn(bool is_root) {
    float ox, oy;
    bool neg = false;
    if (input_active) { ox = parse_input(); oy = sx; }
    else { ox = sx; oy = sy; }
    if (is_root) {
        if (ox == 0.0f) { set_error("E-D0"); return; }
        if (oy < 0.0f) {
            if (math_is_int(ox) && (math_trunc(ox) & 1)) neg = true;   /* 奇整数次根 */
            else { set_error("E-B0"); return; }
            oy = -oy;
        }
        ox = 1.0f / ox;
    } else if (oy < 0.0f && !math_is_int(ox)) {
        set_error("E-B0"); return;                 /* 负底非整数次幂 */
    }
    commit_input();
    sx = math_pow(oy, ox);
    if (report_math_err()) { sx = ox; return; }
    if (!math_finite(sx)) { sx = ox; set_error("E-0F"); return; }
    if (neg) sx = -sx;
    sy = sz;
    sz = st;
}

/* 常数 π / e：作为新值入栈。若正在输入，输入值先入栈，再入栈常数：
   "2 π" 等价于 "2 Enter π" → X=π, Y=2。无输入时与 Enter 后输入常数一致：X=π, Y=原X。 */
static void push_const(float v) {
    commit_input();
    push_value(v);
}

static void handle_drg(void) {
    static __code const char names[3][5] = {"DEG", "RAD", "GRAD"};   /* "GRAD" 含 \0 共 5 字节 */
    uint8_t m = (uint8_t)math_get_angle();
    if (++m >= 3) m = 0;
    math_set_angle((angle_mode)m);
    fmt_str(names[m]);
    wait_ms(600);
}

/* Page 1 键 → 操作表（键 1..19）。
   0..12：一元函数（unary_op 索引）；13：x^y；14：root；15：π；16：e；17：DRG；255：无 */
static __code const uint8_t page1_op[20] = {
    255, 15, 16, 255,            /* Fn  π   e   C(S4) */
    1,   2,  3,  17,             /* SIN COS TAN DRG  */
    4,   5,  6,  7,              /* ASIN ACOS ATAN 1/X */
    8,   9,  10, 13,             /* x²  EXP 10^x x^y  */
    0,  11,  12, 14              /* SQRT LN  LOG  root */
};

static void handle_page1(uint8_t key_id) {
    uint8_t op = page1_op[key_id];
    if (op <= 12) unary_op(op);
    else if (op == 13) binary_fn(false);
    else if (op == 14) binary_fn(true);
    else if (op == 15) push_const(3.14159265f);
    else if (op == 16) push_const(2.71828183f);
    else if (op == 17) handle_drg();
}

/* ---------------- Page 2：栈操作 ---------------- */

/* |x| 超出 16 位 int 范围时小数部分必为 0（float 24 位尾数），直接用 x 本身 */
static float trunc_16(float x) {
    if (x >= 32768.0f || x <= -32768.0f) return x;
    return (float)(int)x;
}

/* 栈重排：(sx,sy,sz,st) ← (a,b,c,d) */
static void reorder(float a, float b, float c, float d) {
    sx = a; sy = b; sz = c; st = d;
}

static void op_roll(void) {
    commit_input();
    reorder(sy, sz, st, sx);
}

/* Page 2 键 → 操作表（键 1..19）：0 ⇄ 1 DROP 2 ROLL 3 CLX 4 CLST 5 INT 6 FRAC 7 ABS 8 x!；255 未实现 */
static __code const uint8_t page2_op[20] = {
    255, 0, 1, 2,                /* Fn  ⇄   DROP ROLL(S4) */
    3,   4, 5, 6,                /* CLX CLST INT FRAC */
    7,   8,  255,255,            /* ABS x!   —    —   */
    255, 255,255,255,            /* —   —    —    —   */
    255, 255,255,255             /* —   —    —    —   */
};

static void handle_page2(uint8_t key_id) {
    uint8_t op = page2_op[key_id];
    if (op == 255) { beep(); return; }
    if (op == 3) { clear_input(); sx = 0.0f; return; }              /* CLX：丢弃输入，清 X */
    if (op == 4) { clear_input(); sx = sy = sz = st = 0.0f; return; } /* CLST */
    commit_input();                                                  /* 其余操作先终止输入 */
    switch (op) {
        case 0: reorder(sy, sx, sz, st); break;                      /* ⇄ */
        case 1: reorder(sy, sz, st, 0.0f); break;                    /* DROP */
        case 2: reorder(sy, sz, st, sx); break;                      /* ROLL */
        case 5: sx = trunc_16(sx); break;                            /* INT */
        case 6: sx = sx - trunc_16(sx); break;                       /* FRAC */
        case 7: sx = math_absf(sx); break;                           /* ABS */
        case 8: unary_op(13); break;                                 /* x! */
        default: break;
    }
}

static void handle_key(uint8_t key_id) {
    if (key_id >= 20) return;
    if (err_flag) err_flag = false;
    if (key_id == 0) {          /* Fn：切页（MVP 仅 Page 0 有功能） */
        handle_fn();
        return;
    }
    if (page != 0) {            /* Fn 页（一次性）：执行后自动回 Page 0 */
        if (page == 1) handle_page1(key_id);
        else handle_page2(key_id);
        page = 0;
        refresh();
        return;
    }
    switch (key_id) {
        case 1: handle_ee(); break;
        case 2: handle_chs(); break;    /* +/- */
        case 3: break;          /* S4 由释放沿处理（do_s4） */
        case 4: case 5: case 6:
        case 8: case 9: case 10:
        case 12: case 13: case 14:
        case 16: handle_digit(digit_for_key[key_id]); break;
        case 7: binary_op(3); break;   /* ÷ */
        case 11: binary_op(2); break;  /* × */
        case 15: binary_op(1); break;  /* − */
        case 17: handle_dot(); break;
        case 18:
            if (input_active) push_input();
            else push_value(sx);
            break;
        case 19: binary_op(0); break;  /* + */
        default: break;
    }
    refresh();
}

/* ---------------- 主循环 ---------------- */
/* 与原版相同的阻塞式按键模型（硬件已验证）：等按下 → 处理 → 等释放。
   S4 按住期间计时，≥ LONG_PRESS_MS 显示 0FF 并关机；短按则在释放时执行。 */
static void power_off(void) {
    io_power_on(false);
    for (;;) { }
}

void main(void) {
    unsigned int press_start;

    io_init();
    io_enable_interrupts();
    io_display_update();
    wait_ms(100);

    io_display_brightness(3);
    io_display_on(true);

    sx = sy = sz = st = 0.0f;
    page = 0;
    err_flag = false;
    clear_input();
    fmt_value(sx);

    /* 版本标识：右上角显示 2 位版本号 0.6 s，用于确认烧录的是哪一版 */
    io_display_clear();
    io_display_put_char(0, 'b');
    io_display_put_char(1, (uint8_t)('0' + FW_VER / 10));
    io_display_put_char(2, (uint8_t)('0' + FW_VER % 10));
    io_display_update();
    wait_ms(600);
    fmt_value(sx);

    /* 上电时开机键仍被按下：等松开再进入主循环 */
    while (io_key() != 0xFF) { }

    for (;;) {
        uint8_t first;
        unsigned int last_press = io_millis();

        while ((first = io_key()) == 0xFF) {        /* 等待按键按下（只读一次，用读到的键号） */
            if (io_millis() - last_press > IDLE_MS) power_off();
        }
        if (first >= 20) {                          /* 不应发生，防御 */
            while (io_key() != 0xFF) { }
            continue;
        }

        if (first == 3) {                         /* S4：长按关机 / 短按 DEL */
            press_start = io_millis();
            while (io_key() != 0xFF) {
                if (io_millis() - press_start >= LONG_PRESS_MS) {
                    fmt_str("0FF");               /* O 与 0 同段码 */
                    wait_ms(400);
                    power_off();
                }
            }
            wait_ms(20);                          /* 去抖 */
            if (err_flag) err_flag = false;
            do_s4();
            refresh();
        } else {
            handle_key(first);
            while (io_key() != 0xFF) { }                  /* 等待按键释放 */
            wait_ms(20);
        }
    }
}
