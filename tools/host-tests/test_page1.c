
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <math.h>
#include "calc_math.h"
#define __code
#define NO_DOT 0xFF
#define LONG_PRESS_MS 800
static float sx, sy, sz, st;
static uint8_t page; static bool err_flag;
static char mant[17]; static uint8_t mant_len; static uint8_t dot_pos; static bool in_neg;
static char expo[5]; static uint8_t expo_len; static bool exp_neg; static bool exp_mode; static bool input_active;
static void beep(void) { }
static void fmt_str(const char *s) { (void)s; }
static int last_banner = -1;   /* -1 none, 0/1/2 = page shown, 9 = refresh */
static void refresh(void) { last_banner = 9; }
static void wait_ms(unsigned int ms) { (void)ms; }
static void handle_drg(void);
static unsigned int fake_ms = 0; static unsigned char fake_key = 0xFF;
static unsigned int io_millis(void) { return fake_ms; }
static uint8_t io_key(void) { uint8_t k = fake_key; fake_key = 0xFF; return k; }   /* 每次读取后自动'松开'，避免忙等卡死 */
static float fn_inv(float x) { return 1.0f / x; }
static float fn_sq(float x) { return x * x; }
typedef float (*unary_fn)(float);
static const unary_fn math_fns[13] = {
    math_sqrt, math_sin, math_cos, math_tan, math_asin, math_acos, math_atan,
    fn_inv, fn_sq, math_exp, math_pow10, math_ln, math_log10
};
static const uint8_t page1_op[20] = {255, 15, 16, 255, 1, 2, 3, 17, 4, 5, 6, 7, 8, 9, 10, 13, 0, 11, 12, 14};
static const uint8_t digit_for_key[20] = {0,0,0,0,'7','8','9',0,'4','5','6',0,'1','2','3',0,'0',0,0,0};
static void handle_fn(void);
static void do_s4(void);
static void handle_key(uint8_t key_id);
static void io_display_clear(void) {} static void io_display_put_char(uint8_t p, uint8_t c) {} static void io_display_update(void) {}
static void fmt_value_full(float v) { (void)v; }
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

static void set_error(__code const char *code) {
    err_flag = true;
    clear_input();
    fmt_str(code);
    beep();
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

static void commit_input(void) {
    if (input_active) push_input();
}

static bool report_math_err(void) {
    math_err e = math_err_last();
    if (e == M_OK) return false;
    if (e == M_DIV0) set_error("E-D0");
    else if (e == M_DOMAIN) set_error("E-B0");
    else set_error("E-0F");
    return true;
}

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

static void push_const(float v) {
    commit_input();
    push_value(v);
}

static void show_page_banner(void) {
    last_banner = page;
    io_display_clear();
    io_display_put_char(0, 'F');
    io_display_put_char(1, (uint8_t)('0' + page));
    io_display_update();
}

static void handle_page1(uint8_t key_id) {
    uint8_t op = page1_op[key_id];
    if (op <= 12) unary_op(op);
    else if (op == 13) binary_fn(false);
    else if (op == 14) binary_fn(true);
    else if (op == 15) push_const(3.14159265f);
    else if (op == 16) push_const(2.71828183f);
    else if (op == 17) handle_drg();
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

static void do_s4(void) { /* S4 短按：Page 0 → DEL；Page 1 → C（清除整个输入） */
    if (page == 0) {
        handle_del();
        return;
    }
    if (page == 1) clear_input();
    else beep();
    page = 0;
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
        else beep();            /* Page 2 尚未实现 */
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

static void handle_drg(void) {
    static const char names[3][5] = {"DEG", "RAD", "GRAD"};
    uint8_t m = (uint8_t)math_get_angle();
    if (++m >= 3) m = 0;
    math_set_angle((angle_mode)m);
    fmt_str(names[m]); wait_ms(600);
}
static int fails = 0;
static void chk(const char *rule, int cond) { printf("  [%s] %s\n", cond ? "OK " : "FAIL", rule); if (!cond) fails++; }
static void R(void) { sx=sy=sz=st=0; err_flag=0; clear_input(); page=0; }
static void K(uint8_t k) { fake_key = k; handle_key(k); fake_key = 0xFF; }        /* 普通键（非 S4） */
static void S4(void) { fake_key = 3; do_s4(); refresh(); fake_key = 0xFF; }         /* S4 短按 */
static void FN(void) { fake_key = 0; fake_ms = 0; handle_fn(); fake_key = 0xFF; }  /* Fn 短按 */
static void D(const char *s) { while (*s) { if (*s == '.') { handle_dot(); s++; } else handle_digit(*s++); } }
int main(void) {
    math_set_angle(ANG_DEG);
    puts("Fn 一次性：执行 Fn 页按键后自动回 Page 0");
    R(); D("30"); FN(); chk("Fn -> Page 1", page == 1);
    K(4); /* SIN */  chk("SIN 执行且回到 Page 0", page == 0 && fabs(sx - 0.5) < 1e-6);
    K(4); /* 现在是 Page 0 的 '7' */ chk("再按同键 = Page 0 的数字 7（输入中）", page == 0 && input_active && mant[0] == '7');
    R(); sx=9; FN(); K(16); chk("SQRT(9)=3 并回 Page 0", page == 0 && fabs(sx - 3) < 1e-6);
    R(); sx=1; sy=0; FN(); K(1); chk("π 入栈并回 Page 0", page == 0 && fabs(sx - 3.14159265f) < 1e-6 && sy == 1);
    R(); D("1"); handle_ee(); D("23"); FN(); chk("Fn -> Page 1", page == 1); S4(); chk("C 清输入并回 Page 0", page == 0 && !input_active);
    R(); FN(); K(7); chk("DRG->RAD 并回 Page 0", page == 0 && math_get_angle() == ANG_RAD); math_set_angle(ANG_DEG);
    R(); FN(); FN(); chk("Fn Fn -> Page 2", page == 2); K(4); chk("Page 2 未实现：beep 并回 Page 0", page == 0);
    R(); sx=2; FN(); FN(); FN(); chk("Fn×3 回 Page 0", page == 0);
    R(); sx=5; D("3"); FN(); chk("输入中 Fn 保留输入", page == 1 && input_active); K(15); chk("x^y: 5^3=125 并回 Page 0", page == 0 && fabs(sx - 125) < 1e-3);
    puts("连续函数需多次 Fn（B 方案的代价）");
    R(); sx=30; FN(); K(4); FN(); K(5); chk("cos(sin(30°)) = cos(0.5°) ≈ 0.99996（DEG）", page == 0 && fabs(sx - 0.9999619) < 1e-5);
    puts("Fn 页横幅：切到 F1/F2 持续显示，回 Page 0 直接正常显示");
    R(); last_banner = -1; FN(); chk("Fn → F1 横幅保持显示", page == 1 && last_banner == 1);
    FN(); chk("Fn → F2 横幅保持显示", page == 2 && last_banner == 2);
    FN(); chk("Fn → Page 0：refresh，不显示横幅", page == 0 && last_banner == 9);
    R(); sx = 5; FN(); last_banner = -1; K(16); chk("F1 上执行 SQRT 后回 Page 0 正常显示", page == 0 && last_banner == 9 && fabs(sx - 2.236068) < 1e-5);
    printf("\n%d failures\n", fails); return fails != 0;
}
