/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */

#include "io.h"

#include <stc15.h>
#include "util.h"

// 引脚定义
#define TM1638_DIO P3_4
#define TM1638_CLK P3_5
#define TM1638_STB P3_6

/* 无源蜂鸣器（LS1）：P3.3 输出方波，低电平期间 Q1（PNP）导通。单一频率、单一时长，
   纯循环延时，不用定时器：内层空转一次迭代 = djnz + 2 nop = 6 个时钟，BUZZ_SPIN 次凑成
   半周期 125 µs（≈4 kHz）；外层固定 BUZZ_PERIODS 个周期 = 100 ms。 */
#define BUZZ_HALF_US   125
#define BUZZ_PERIODS   (100000UL / (2 * BUZZ_HALF_US))               /* 400 */
#define BUZZ_SPIN      ((F_CPU / 1000UL) * BUZZ_HALF_US / 6000UL)      /* 230 */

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
static uint8_t brightness_and_on_off;
__xdata static uint8_t display_buf[8];

/* 段码查表：覆盖 '-'(0x2D) .. 'R'(0x52)，共 38 项；表外字符显示空白。
   索引 = ch - '-'。顺序：-  .  /  0 1 2 3 4 5 6 7 8 9  : ; < = > ? @ A b C d E F  G  H I J K L M N  O  P Q R  */
static const uint8_t seg_table[0x63 - 0x2D] = {   /* '-'(0x2D) .. 'b'(0x62) */
    0x40, 0x00, 0x00,                                   /* -  .  /  */
    0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F,   /* 0-9 */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00,                 /* : ; < = > ? */
    0x00,                                               /* @ */
    0x77, 0x7C, 0x39, 0x5E, 0x79, 0x71,                 /* A b C d E F */
    0x7D,                                               /* G */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,           /* H I J K L M N */
    0x00, 0x00, 0x00,                                   /* O P Q (unused) */
    0x50,                                               /* R */
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,     /* S T U V W X Y Z */
    0x00,                                               /* [ */
    0x00, 0x00, 0x00, 0x00, 0x00,                       /* \ ] ^ _ ` */
    0x00,                                               /* a */
    0x7C                                                /* b */
};

static uint8_t get_segment(uint8_t ch) {
    if (ch < '-' || ch > 'b') return 0x00;
    return seg_table[ch - '-'];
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
    P3_3 = 1;       // 蜂鸣器静止（Q1 截止）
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

void io_display_put_dot(uint8_t pos) {
    display_buf[pos & 0x07] |= 0x80;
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

/* 扫描键盘，返回第一个被按下键的索引（0..19），无键返回 0xFF。
   TM1638 的 19 个矩阵键沿用原版编码：K1 列 → 位 0..7，K2 列 → 8..15，K3 列 → 16..19；
   S4 经 P3.2 为键 3。只返回"最低位"键，省去 32 位拼装。
   注意：必须在返回前释放 STB，否则 TM1638 停在读模式、显示错乱。 */
uint8_t io_key(void) {
    uint8_t i, rec, bit, col, found = 0xFF;

    TM1638_STB = 0;
    tm1638_write_byte(0x42);

    for (i = 0; i < 4; i++) {                    /* 必须读满 4 字节，TM1638 内部指针按 4 字节一组推进 */
        rec = receive();
        if (found != 0xFF) continue;
        for (col = 0; col < 3 && found == 0xFF; col++) {
            /* 该列的两个位合成 0..1：bit(2-col) → 0，bit(6-col) → 1 */
            bit = ((rec >> (2 - col)) & 1) | (((rec >> (6 - col)) & 1) << 1);
            if (bit & 1) found = (uint8_t)(col * 8 + i * 2);
            else if (bit & 2) found = (uint8_t)(col * 8 + i * 2 + 1);
        }
    }

    TM1638_STB = 1;                      /* 结束读模式 */

    if (found == 0xFF && !(P3 & (1 << 2))) return 3;   /* S4 */
    return found;
}

void io_power_on(bool on) {
    if (on) {
        P3_7 = 1;
    } else {
        P3_7 = 0;
    }
}

static void half_period(void) {
    uint8_t i;
    for (i = 0; i < BUZZ_SPIN; i++) { __asm__("nop"); __asm__("nop"); }
}

void io_beep(void) {
    uint16_t n;
    for (n = 0; n < BUZZ_PERIODS; n++) {
        P3_3 = 0;
        half_period();
        P3_3 = 1;
        half_period();
    }
}

static volatile unsigned int timestamp_ms = 0;

unsigned int io_millis(void) __critical {
    return timestamp_ms;
}

void timer2_isr(void) __interrupt (12) {
    timestamp_ms ++;
}
