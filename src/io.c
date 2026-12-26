#include "io.h"

#include <stc15.h>
#include "util.h"

// 引脚定义
#define TM1638_DIO P3_4
#define TM1638_CLK P3_5
#define TM1638_STB P3_6

// 命令定义
#define TM1638_CMD1    0x40    // 数据命令设置
#define TM1638_CMD2    0xC0    // 地址命令设置
#define TM1638_CMD3    0x80    // 显示控制命令

// 向TM1638写入一个字节
static void tm1638_write_byte(uint8_t data) {
    uint8_t i;

    for (i = 0; i < 8; i++) {
        TM1638_CLK = 0;
        delay_us(2);
        TM1638_DIO = (data & 0x01) ? 1 : 0;
        data >>= 1;
        delay_us(2);
        TM1638_CLK = 1;
        delay_us(2);
    }
}

// 向TM1638写入命令
static void tm1638_write_cmd(uint8_t cmd) {
    TM1638_STB = 0;
    tm1638_write_byte(cmd);
    TM1638_STB = 1;
}

// 向TM1638指定地址写入数据
static void tm1638_write_data(uint8_t addr, uint8_t data) {
    tm1638_write_cmd(TM1638_CMD1);  // 设置数据命令
    TM1638_STB = 0;
    tm1638_write_byte(TM1638_CMD2 | addr);  // 设置地址
    tm1638_write_byte(data);                // 写入数据
    TM1638_STB = 1;
}

// 清除所有显示
static void tm1638_clear(void) {
    uint8_t i;
    for (i = 0; i < 16; i++) {
        tm1638_write_data(i, 0x00);
    }
}

static uint8_t brightness_and_on_off;
__xdata static uint8_t display_buf[8];

static const uint8_t char_to_segment[] = {
    0x3F, // 0
    0x06, // 1
    0x5B, // 2
    0x4F, // 3
    0x66, // 4
    0x6D, // 5
    0x7D, // 6
    0x07, // 7
    0x7F, // 8
    0x6F, // 9
    0x77, // A
    0x7C, // b
    0x39, // C
    0x5E, // d
    0x79, // E
    0x71, // F
    0x00, // SPACE
    0x40  // -
};

static uint8_t get_segment(uint8_t ch) {
    if (ch >= '0' && ch <= '9') {
        return char_to_segment[ch - '0'];
    } else if (ch >= 'A' && ch <= 'F') {
        return char_to_segment[ch - 'A' + 10];
    } else if (ch == 'G') {
        return 0x7D; // G: a,f,g,e,c,d
    } else if (ch == 'R') {
        return 0x50; // R (r): g,e
    } else if (ch == '-') {
        return char_to_segment[17];
    } else {
        return char_to_segment[16];
    }
}

static void update_display(void) {
    for (int i = 0; i < 8; i++) {
        int val = 0;

        for (int j = 0; j < 8; j++) {
            uint8_t segs = 0;
            uint8_t d = display_buf[j];
            if (d & 0x80) {
                segs |= 0x80;
            }

            segs |= get_segment(d & 0x7F);

            val |= ((segs >> i) & 1) << (8 - j - 1);
        }

        tm1638_write_data(i << 1, val);
      }
}

static uint8_t receive(void) {
    uint8_t ret = 0;

    // 设置DIO为输入
    P3M0 &= ~(1 << 4);
    P3M1 |= (1 << 4);

    for (int i = 0; i < 8; i++) {
        ret >>= 1;

        TM1638_CLK = 0;
        delay_us(2);
        if (TM1638_DIO)
            ret |= 0x80;

        TM1638_CLK = 1;
        delay_us(2);
    }

    // 设置DIO为输出
    P3M0 |= (1 << 4);
    P3M1 &= ~(1 << 4);

    return ret;
}

void io_init(void) {
    // 初始化IO口：P3.3蜂鸣器、P3.4~P3.6 TM1638 推挽输出；P3.7 输出保持电源接通。
    P3M0 = 0x80 | (1 << 3);
    P3M1 = 0x00;
    P3_3 = 1;       // 蜂鸣器关断（低电平有效）
    P3_7 = 1;       // 保持电源接通

    // 右上角按钮：设置 P3.2 为准双向输入（默认就是输入，只需要配置成带上拉）
    P3M1 &= ~(1 << 2);  // P3.2M1 = 0
    P3M0 &= ~(1 << 2);  // P3.2M0 = 0  → 高阻输入/准双向（内部上拉）

    // 设置定时器，1ms中断，用来提供系统运行时间。
    AUXR &= 0xFB;   //Timer clock is 12T mode

    T2L = (0x10000 - F_CPU / 12 / 1000) & 0xFF;
    T2H = (0x10000 - F_CPU / 12 / 1000) >> 8;

    IE2 |= 0x04;    // 使能 Timer2 中断
    AUXR |= 0x10;   // Timer2 start run

    // TM1638初始化
    TM1638_STB = 1;
    TM1638_CLK = 1;
    TM1638_DIO = 1;

    // TODO 需要从系统配置中获得亮度
    brightness_and_on_off = 0x08 | 0x03;  // 亮度3，显示开启
}

void io_enable_interrupts(void) {
    EA = 1; // 全局中断使能
}

void io_display_put_char(uint8_t pos, uint8_t ch) {
    display_buf[pos & 0x07] = ch;
}

void io_display_put_dot(uint8_t pos, uint8_t dot) {
    if (dot) {
        display_buf[pos & 0x07] |= 0x80;
    } else {
        display_buf[pos & 0x07] &= 0x7F;
    }
}

void io_display_clear(void) {
    for (uint8_t i = 0; i < 8; i++) {
        display_buf[i] = 0;
    }
}

void io_display_update(void) {
    update_display();
}

void io_display_brightness(uint8_t val) {
    brightness_and_on_off &= 0x08;
    brightness_and_on_off |= (val & 0x07);
    tm1638_write_cmd(TM1638_CMD3 | brightness_and_on_off);
}

void io_display_on(bool on) {
    if (on) {
        brightness_and_on_off |= 0x08;
    } else {
        brightness_and_on_off &= 0xF7;
    }
    tm1638_write_cmd(TM1638_CMD3 | brightness_and_on_off);
}

uint32_t io_key(void) {
    uint32_t keys = 0;

    TM1638_STB = 0;
    tm1638_write_byte(0x42); // 读取按键命令

    for (uint8_t i = 0; i < 4; i++) {
        uint8_t rec = receive();

        keys |= (
                // K1在第2位和第6位，需要变成第0位和第1位。
                (((rec &           0b100) >> 2) | ((rec & 0b1000000) >> 5)) |
                // K2在第1位和第5位，需要变成第0位和第1位。
                ((((rec &          0b10) >> 1)  | ((rec &  0b100000) >> 4)) << 8) |
                // K3在第0位和第4位，需要变成第0位和第1位。
                ((uint32_t)((rec & 0b1)         | ((rec &   0b10000) >> 3)) << 16)
            ) << (i << 1);
    }

    TM1638_STB = 1;

    // 特殊处理K4：
    keys |= ((~P3) & (1 << 2)) << 1;

    return keys;
}

void io_power_on(bool on) {
    if (on) {
        P3_7 = 1;
    } else {
        P3_7 = 0;
    }
}

void io_buzzer(bool on) {
    P3_3 = on ? 0 : 1;  // 低电平有效
}

static volatile unsigned int timestamp_ms = 0;

unsigned int io_millis(void) __critical {
    return timestamp_ms;
}

void timer2_isr(void) __interrupt (12) {
    timestamp_ms ++;
}
