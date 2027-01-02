/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */

#pragma once
#include <stdint.h>
#include <stdbool.h>
extern uint8_t cap_buf[8];
extern uint8_t cap_oflow;   /* 1 = 有越界位置的写入被丢弃（被测代码不应触发） */
void io_display_clear(void);
void io_display_put_char(uint8_t pos, uint8_t ch);
void io_display_put_dot(uint8_t pos);
void io_display_update(void);
