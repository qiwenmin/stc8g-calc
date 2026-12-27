/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */

#include "io.h"
uint8_t cap_buf[8];
void io_display_clear(void) { int i; for (i = 0; i < 8; i++) cap_buf[i] = 0; }
void io_display_put_char(uint8_t pos, uint8_t ch) { cap_buf[pos & 7] = ch; }
void io_display_put_dot(uint8_t pos) { cap_buf[pos & 7] |= 0x80; }
void io_display_update(void) { }

static unsigned int fake_ms = 0;
unsigned int io_millis(void) { return fake_ms += 1; }   /* 每次调用前进 1 ms，wait_ms 可返回 */
void io_beep(void) { }
