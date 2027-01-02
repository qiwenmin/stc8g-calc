/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */

#pragma once

/* 指针 → 16 位地址（bcd.c 用它做 8×8 乘法的地址计算，省去 __mulint） */
#if defined(__GNUC__)
#define PTR2INT(p) ((unsigned int)(unsigned long)(p))
#else
#define PTR2INT(p) ((unsigned int)(p))
#endif

#if defined(__GNUC__)
#define __sfr volatile unsigned char
#define __sbit volatile bit
#define __at(x)
#define __interrupt(x)
#define __code
#define __xdata
#define __critical
#endif
