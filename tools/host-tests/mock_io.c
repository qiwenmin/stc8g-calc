/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */

#include "io.h"
uint8_t cap_buf[8];
void io_display_clear(void) { int i; for (i = 0; i < 8; i++) cap_buf[i] = 0; }
uint8_t cap_oflow;     /* 曾出现越界位置：与 io.c 一样丢弃，但记下来供测试断言 */
void io_display_put_char(uint8_t pos, uint8_t ch) { if (pos < 8) cap_buf[pos] = ch; else cap_oflow = 1; }
void io_display_put_dot(uint8_t pos) { if (pos < 8) cap_buf[pos] |= 0x80; else cap_oflow = 1; }
void io_display_update(void) { }

static unsigned int fake_ms = 0;
unsigned int io_millis(void) { return fake_ms += 1; }   /* 每次调用前进 1 ms，wait_ms 可返回 */
void io_beep(void) { }
