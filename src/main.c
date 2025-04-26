#include "compat.h"

#include <stdint.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <float.h>
#include "uart.h"
#include "io.h"
#include "util.h"
#include "tinymath.h"

static int8_t get_first_key_index(uint32_t key) {
    for (int8_t i = 0; i < 32; i++) {
        if (key & (1L << i)) {
            return i;
        }
    }
    return -1;
}

__code static const uint8_t key_char_map[] = "789 456 123 0.  ";
static const uint8_t key_char_map_len = sizeof(key_char_map - 1);

uint8_t in_err = 0;

static void display_str(char *str) {
    io_display_clear();

    for (uint8_t i = 0; i < 8; i++) {
        if (str[i] == 0) {
            break;
        }
        io_display_put_char(i, str[i]);
    }

    io_display_update();
}

static int log10fi(float x) {
    // x > 0
    int result = 0;

    while ((x + 0.0005) >= 10) {
        x /= 10;
        result++;
    }
    while ((x + 0.0005) < 1) {
        x *= 10;
        result--;
    }

    return result;
}

static float scale10f(float x, int n) {
    if (n >= 0) {
        for (int i = 0; i < n; i++) {
            x /= 10;
        }
    } else {
        for (int i = 0; i > n; i--) {
            x *= 10;
        }
    }

    return x;
}

static uint8_t pick_digit(unsigned int a, unsigned int b) {
    return '0' + ((a / b) % 10);
}

static void display_value(float val, bool full_precision) {
    // 显示浮点数val到屏幕。如果full_precision为true，则显示完整精度；否则只显示4位有效数字。
    // 将val转成工程计数法的形式：
    //  - 最前面是符号位，如果val为正数，符号位为空格字符；如果val为负数，符号位为负号字符'-'。
    //  - 然后显示4位有效数字，小数点前面可以有1位、2位或3位数字（保证指数必须是3的倍数）。
    //  - 然后是科学计数法的指数部分，先是指数的符号位，空格字符表示正数，负号字符表示负数。
    //  - 然后是指数的数字部分，显示2位数字，不到2位前面补零。
    // 几个例子：
    //  - 3.1415926 - " 3.142 00"
    //  - 0.000234  - " 234.0-06"
    //  - -12345.67 - "-13.24 03"

    io_display_clear();

    // 特殊情况
    if (val > FLT_MAX || val < -FLT_MAX) {
        display_str("E-0F");
        io_display_update();
        return;
    }

    if (val == 0.0f) {
        io_display_put_char(0, ' ');
        io_display_put_char(1, '0' | 0x80);
        io_display_put_char(2, '0');
        io_display_put_char(3, '0');
        io_display_put_char(4, '0');
        io_display_put_char(5, full_precision ? '0' : ' ');
        io_display_put_char(6, '0');
        io_display_put_char(7, '0');
        io_display_update();
        return;
    }

    // 符号位
    if (val < 0) {
        io_display_put_char(0, '-');
        val = -val;
    }

    // 得到 log10(val)，再向下取整
    // int exp = (int)floorf(log10f(val));
    int exp = log10fi(val);
    int eng_exp = exp - (exp % 3);
    if ((exp < 0) && (eng_exp != exp)) {
        eng_exp -= 3;
    }
    // float scaled = val / powf(10, exp);
    float scaled = scale10f(val, exp);

    if (full_precision) {
        for (int i = 1; i < 8; i++) {
            io_display_put_char(i, '0' + (int)(scaled));
            scaled -= (int)(scaled);
            scaled *= 10;
        }
    } else {
        // 将 scaled 转成整数来获取有效数字（4位）
        // 如 scaled = 1.2345 -> 1234，保留3位小数
        unsigned int fixed = (unsigned int)(scaled * 1000 + 0.5f);  // 四舍五入

        // 显示有效数字
        io_display_put_char(1, pick_digit(fixed, 1000));
        io_display_put_char(2, pick_digit(fixed, 100));
        io_display_put_char(3, pick_digit(fixed, 10));
        io_display_put_char(4, pick_digit(fixed, 1));
    }

    // 放小数点
    io_display_put_dot(1 + (exp - eng_exp), true);

    if (!full_precision) {
        // 显示指数部分
        if (eng_exp < 0) {
            io_display_put_char(5, '-');
            eng_exp = -eng_exp;
        }

        io_display_put_char(6, pick_digit(eng_exp, 10));
        io_display_put_char(7, pick_digit(eng_exp, 1));
    }

    io_display_update();
}

__xdata static char input_buf[8];
static uint8_t input_len = 0;
bool input_dot = false;

static float parse_input(void) {
    float result = 0.0;
    float factor = 10.0;
    char *input = input_buf;
    while (*input) {
        uint8_t ch = *input;
        if (ch & 0x80) {
            *input &= 0x7f;
        }

        if (*input >= '0' && *input <= '9') {
            if (factor > 1) {
                result = result * factor + (*input - '0');
            } else {
                result += (*input - '0') * factor;
                factor /= 10;
            }
        } else if (*input == '-') {
            result = -result;
        } else { // ignore
            // return 0;
        }
        if (ch & 0x80) {
            factor = 0.1;
        }

        input++;
    }
    input_len = 0;
    input_buf[input_len] = 0;
    input_dot = false;

    return result;
}

static float x, y, z, t;

static void shift_stack(void) {
    y = z;
    z = t;
}

static void parse_input_and_push(void) {
    t = z;
    z = y;
    y = x;

    // parse input
    if (input_len > 0) {
        x = parse_input();
    }
}

static void push_input_to_x(void) {
    if (input_len > 0) {
        parse_input_and_push();
    }
}

static void fn_add(void) {
    push_input_to_x();
    x = x + y;
    shift_stack();
}

static void fn_sub(void) {
    push_input_to_x();
    x = y - x;
    shift_stack();
}

static void fn_mul(void) {
    push_input_to_x();
    x = x * y;
    shift_stack();
}

static void fn_div(void) {
    push_input_to_x();
    if (x == 0) {
        display_str("E-D0");
        in_err = 1;
        return;
    }
    x = y / x;
    shift_stack();
}

static void print_float_to_uart(float f) {
    uart_send_string("\n x = ");

    if (f > FLT_MAX || f < -FLT_MAX) {
        uart_send_string("E-0F\n");
        return;
    }

    if (f == 0.0f) {
        uart_send_string("0.0\n");
        return;
    }

    if (f < 0.0f) {
        uart_send('-');
        f = -f;
    }

    int exp = log10fi(f);
    // int exp = (int)floorf(log10f(f));
    f = scale10f(f, exp);

    uart_send('0' + (int)(f));
    uart_send('.');
    for (int i = 0; i < 11; i++) {
        f -= (int)(f);
        f *= 10;
        uart_send('0' + (int)(f));
    }
    uart_send('\n');
}

static uint8_t key_id = 0;

typedef void (*fn_t)(void);

static void fn_____(void) {}

#define fn_enter parse_input_and_push

static void fn_digit(void) {
    uint8_t ch = key_char_map[key_id - 4];

    if (input_len >= 7) return;

    if (ch == '.') {
        if (input_len == 0) {
            input_buf[input_len++] = '0';
            input_buf[input_len] = 0;
        }

        if (!input_dot) {
            input_buf[input_len - 1] |= 0x80;
            input_dot = true;
        }

        return;
    }

    if (ch != '0' || input_len != 1 || input_buf[0] != '0') {
        input_buf[input_len++] = ch;
        input_buf[input_len] = 0;
    }
}

#define FN_PAGE_COUNT 2
#define FN_PAGE_SIZE 20

static uint8_t fn_page = 0;
static bool power_off = false;
static unsigned int last_press_time = 0;

#define LONG_PRESS_DELAY 800

static void wait_key_release(void) {
    while (io_key()) ; // 等待按键释放
    delay_50ms();
}

static void fn_fn(void) {
    while (io_key()) {
        if (io_millis() - last_press_time > LONG_PRESS_DELAY) {
            display_value(x, true);
            wait_key_release();
            return;
        }
    }
    fn_page = (fn_page + 1);
    if (fn_page >= FN_PAGE_COUNT) {
        fn_page = 0;
    }
}

static void fn_sqrt(void) {
    push_input_to_x();
    x = tm_sqrtf(x);
}

static void fn_sin(void) {
    push_input_to_x();
    x = tm_sinf(x);
}

static void fn_ee(void) {
    push_input_to_x();
    x = scale10f(y, -(int)(x+0.5f));
    // x = y * tm_exp(x * 2.302585092994046f);
    // x = y * powf(10.0, x);
    shift_stack();
}

static void fn_bs(void) {
    while (io_key()) {
        if (io_millis() - last_press_time > LONG_PRESS_DELAY) {
            display_str("0FF");
            io_display_update();
            power_off = true;
            return;
        }
    }

    if (input_len > 0) {
        uint8_t i = input_len - 1;
        if (input_buf[i] & 0x80) {
            input_buf[i] &= 0x7f;
            input_dot = false;
        } else {
            input_buf[i] = 0;
            input_len = i;
        }
    }
}

static void fn_chs(void) {
    push_input_to_x();
    x = -x;
}

static const fn_t prog_map[] = {
    fn_fn,      fn_ee,      fn_chs,     fn_bs,
    fn_digit,   fn_digit,   fn_digit,   fn_div,
    fn_digit,   fn_digit,   fn_digit,   fn_mul,
    fn_digit,   fn_digit,   fn_digit,   fn_sub,
    fn_digit,   fn_digit,   fn_enter,   fn_add,

    fn_fn,      fn_sin,     fn_____,    fn_div,
    fn_____,    fn_sqrt,    fn_____,    fn_mul,
    fn_____,    fn_____,    fn_____,    fn_sub,
    fn_____,    fn_____,    fn_____,    fn_add,
    fn_____,    fn_____,    fn_____,    fn_____
};

static uint8_t get_fn_id(uint8_t key_id) {
    return fn_page * FN_PAGE_SIZE + key_id;
}

// 主函数
void main(void) {
    uart_init();
    io_init();
    io_enable_interrupts();

    delay_100ms();

    // // 稳定后再保持电源接通
    // io_power_on(true);

    uart_send_string("=== STC8G Calculator ===\n");
    uart_send_string("> ");

    io_display_update();
    io_display_brightness(3);
    io_display_on(true);

    x = y = z = t = 0.0f;

    input_len = 0;
    input_buf[input_len] = 0;
    input_dot = false;

    power_off = false;

    display_value(x, false);

    wait_key_release();
    last_press_time = io_millis();

    for (;;) {
        uint32_t key;
        while ((key = io_key()) == 0) { // 等待按键按下
            // 如果超时则关机
            if (io_millis() - last_press_time > 30000) {
                io_power_on(false);
            }
        }

        last_press_time = io_millis();

        key_id = get_first_key_index(key);
        uint8_t fn_id = get_fn_id(key_id);

        prog_map[fn_id]();

        if (!power_off) {
            if (in_err) {
                in_err = 0;
            } else if (input_len > 0) {
                display_str(input_buf);
            } else {
                io_display_on(false);
                delay_50ms();

                display_value(x, false);
                io_display_on(true);

                print_float_to_uart(x);
            }
        }

        wait_key_release();

        if (power_off) {
            delay_100ms();

            io_power_on(false);
        }
    }
}
