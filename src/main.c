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
static bool has_dot;
static bool in_neg;
__xdata static char expo[5];
static uint8_t expo_len;
static bool exp_neg;
static bool exp_mode;
static bool input_active;

#define LONG_PRESS_MS 800
#define IDLE_MS 30000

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
    has_dot = false;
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
   小数点后 factor 从 0.1 起逐位缩小。解析后清 mant/has_dot，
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
                v = v + (*p - '0') * factor;
                factor = factor / 10.0f;
            }
        }
        if (ch & 0x80) {
            factor = 0.1;
        }
        p++;
    }
    /* 注意：不清空输入缓冲——调用方负责（push_input/binary_op 之后 clear_input()，
       Fn 长按预览则保持输入不变） */
    if (in_neg) v = -v;
    if (exp_mode) {
        int n = parse_exponent();
        if (exp_neg) n = -n;
        v = math_scale10(v, n);
    }
    return v;
}

static void push_input(void) {
    float v;
    if (!input_active) return;
    v = parse_input();
    clear_input();
    st = sz;
    sz = sy;
    sy = sx;
    sx = v;
}

static void push_copy(void) { /* Enter 无输入：复制 X */
    st = sz;
    sz = sy;
    sy = sx;
}

static void set_error(const char *code) {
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
    char buf[24];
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

static void binary_op(int op) { /* 0 +，1 -，2 *，3 / */
    float r;
    if (op == 3 && ((input_active && parse_input() == 0.0f) || (!input_active && sx == 0.0f))) {
        set_error("E-D0");             /* 除零：在入栈之前拦截，栈与输入均清除 */
        return;
    }
    if (input_active) {
        /* 输入中：先入栈（X→Y→Z→T，输入值入 X），再与 Y 运算，等价于 Enter 后按运算键 */
        push_input();
    }
    r = (op == 0) ? sy + sx : (op == 1) ? sy - sx :
        (op == 2) ? sy * sx : sy / sx;
    if (!math_finite(r)) { set_error("E-0F"); return; }
    sx = r;                 /* 结果放 X，Y 丢弃（栈下沉） */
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
    if (!has_dot) {              /* 整数部分：前导 0 规则 */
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
    if (exp_mode || has_dot) return;
    if (mant_len == 0) {
        mant[0] = '0';
        mant_len = 1;
        mant[1] = 0;
    }
    mant[mant_len - 1] |= 0x80;  /* 小数点标志打在前一位数字上 */
    has_dot = true;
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
            has_dot = false;
        } else {
            mant_len = i;
            mant[mant_len] = 0;
            if (mant_len == 0) input_active = false;
        }
    }
}

/* Fn：长按（≥ LONG_PRESS_MS）期间显示 7 位有效数字（隐藏指数），松开后恢复；
   短按则切页。长按期间显示的是 X 的值（输入中则为正在输入的值）。 */
static void handle_fn(void) {
    unsigned int press_start = io_millis();
    bool held = false;
    while (io_key()) {
        if (!held && io_millis() - press_start >= LONG_PRESS_MS) {
            held = true;
            if (input_active) fmt_value_full(parse_input());
            else if (!err_flag) fmt_value_full(sx);
        }
    }
    wait_ms(20);                          /* 去抖 */
    if (held) {
        refresh();                        /* 恢复正常显示模式 */
        return;
    }
    page = (uint8_t)((page + 1) % 3);
    fmt_str(page == 0 ? "F0" : (page == 1 ? "F1" : "F2"));
    wait_ms(300);
    refresh();
}

static void do_s4(void) { /* S4 短按：MVP 仅 Page 0 的 DEL */
    if (page == 0) handle_del();
    else beep();
}

static const uint8_t digit_for_key[20] = {
    0, 0, 0, 0, '7', '8', '9', 0,
    '4', '5', '6', 0, '1', '2', '3', 0,
    '0', 0, 0, 0
};

static int8_t get_first_key_index(uint32_t key) {
    int8_t i;
    for (i = 0; i < 32; i++) {
        if (key & (1UL << i)) return i;
    }
    return -1;
}

static void handle_key(uint8_t key_id) {
    if (key_id >= 20) return;
    if (err_flag) err_flag = false;
    if (key_id == 0) {          /* Fn：切页（MVP 仅 Page 0 有功能） */
        handle_fn();
        return;
    }
    if (page != 0) {            /* Fn 页 1/2 尚未实现 */
        beep();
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
            else push_copy();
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

    /* 上电时开机键仍被按下：等松开再进入主循环 */
    while (io_key() != 0) { }

    for (;;) {
        uint32_t key;
        int8_t first;
        unsigned int last_press = io_millis();

        while ((key = io_key()) == 0) {           /* 等待按键按下 */
            if (io_millis() - last_press > IDLE_MS) power_off();
        }

        first = get_first_key_index(key);
        if (first < 0 || first >= 20) {           /* 不应发生，防御 */
            while (io_key()) { }
            continue;
        }

        if (first == 3) {                         /* S4：长按关机 / 短按 DEL */
            press_start = io_millis();
            while (io_key()) {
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
            handle_key((uint8_t)first);
            while (io_key()) { }                  /* 等待按键释放 */
            wait_ms(20);
        }
    }
}
