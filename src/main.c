/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */

#include "compat.h"

#include <stdint.h>
#include <stdbool.h>
#include "io.h"
#include "display_fmt.h"
#include "calc_math.h"
#include "forth.h"

/* 主循环只负责：上电初始化、按键扫描、Fn/S4 长按（切页/全精度预览/关机）、
   空闲关机。其余一切按键动作都是 forth.c 字典中的词条。 */

#define FW_VER 61            /* 开机右上角显示 "b61" 0.6 s；每次改固件递增，用于确认烧录版本 */
#define LONG_PRESS_MS 800
#define IDLE_MS 60000            /* 空闲 60 s 关机；io_millis 为 16 位（65.5 s 回绕），
                                  无符号减法在回绕时仍正确，但阈值不能超过 65535 */

static uint8_t first_key = 1;  /* 开机后尚未按过键：第一次按键时混入随机数种子（设计 04） */

uint8_t page;                 /* 0 主页面，1 Fn 页 1，2 Fn 页 2。
                                 非 static：模拟器 GUI 经 .map 的 _page 符号读 IRAM 得到当前页，
                                 键帽布局直接跟随固件，不在 Python 里重复切页规则 */

static void power_off(void) {
    io_power_on(false);
    for (;;) { }
}

static void show_page_banner(void) {
    io_display_clear();
    io_display_put_char(0, 'F');
    io_display_put_char(1, (uint8_t)('0' + page));
    io_display_update();
}

/* Fn：短按切到下一个 Fn 页（一次性：下一键执行后自动回 Page 0）；
   长按（≥ LONG_PRESS_MS）期间显示 7 位有效数字，松开后恢复，不切页。 */
static void handle_fn(void) {
    unsigned int press_start = io_millis();
    bool held = false;
    while (io_key() != 0xFF) {
        if (!held && io_millis() - press_start >= LONG_PRESS_MS) {
            held = true;
            forth_preview_full();
        }
    }
    wait_ms(20);                          /* 去抖 */
    if (held) {
        if (page != 0) show_page_banner();  /* Fn 页上长按预览：松开后恢复页横幅 */
        else forth_refresh();
        return;
    }
    if (++page >= 3) page = 0;
    if (page != 0) {
        show_page_banner();              /* Fn 页：横幅 F1/F2 持续显示，直到下一键执行完回 Page 0 */
        return;
    }
    forth_refresh();                     /* 回 Page 0：直接恢复正常显示 */
}

void main(void) {
    unsigned int press_start;

    io_init();
    io_enable_interrupts();
    io_display_update();
    wait_ms(100);

    io_display_brightness(3);
    io_display_on(true);

    forth_init();
    page = 0;

    /* 版本标识：右上角显示 2 位版本号 0.6 s，用于确认烧录的是哪一版。
       上电首屏直接显示版本，不先 forth_refresh() 一次初始值（" 0.000 00"）。 */
    io_display_clear();
    io_display_put_char(0, 'b');
    io_display_put_char(1, (uint8_t)('0' + FW_VER / 10));
    io_display_put_char(2, (uint8_t)('0' + FW_VER % 10));
    io_display_update();
    wait_ms(600);
    forth_refresh();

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
        if (first_key) {                           /* 开机后第一次按键：时刻混入随机数状态 */
            first_key = 0;
            math_random_mix(io_millis());
        }

        if (first == 3) {                         /* S4：长按关机 / 短按走当前页的 DEL/C/ROLL 词条 */
            press_start = io_millis();
            while (io_key() != 0xFF) {
                if (io_millis() - press_start >= LONG_PRESS_MS) {
                    fmt_str("0FF");               /* O 与 0 同段码 */
                    wait_ms(400);
                    power_off();
                }
            }
            wait_ms(20);                          /* 去抖 */
            forth_clear_err();
            forth_press(page, 3);
            if (page != 0) page = 0;              /* Fn 页一次性：S4 执行后自动回 Page 0 */
        } else if (first == 0) {                  /* Fn：切页 / 长按预览 */
            forth_clear_err();
            handle_fn();
        } else {
            forth_press(page, first);
            if (page != 0) page = 0;              /* Fn 页一次性：执行后自动回 Page 0 */
            while (io_key() != 0xFF) { }          /* 等待按键释放 */
            wait_ms(20);
        }
    }
}
