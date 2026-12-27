/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */

#pragma once

#include "compat.h"

#include <stdint.h>
#include <stdbool.h>

void io_init(void);

void io_enable_interrupts(void);

void io_display_put_char(uint8_t pos, uint8_t ch);
void io_display_put_dot(uint8_t pos);

void io_display_clear(void);
void io_display_update(void);

void io_display_brightness(uint8_t val);
void io_display_on(bool on);

uint8_t io_key(void);   /* 第一个按下键的索引 0..19，无键 0xFF */

void io_power_on(bool on);

void io_beep(void);      /* 无源蜂鸣器鸣叫 100 ms（阻塞） */

unsigned int io_millis(void);
void timer2_isr(void) __interrupt (12);
