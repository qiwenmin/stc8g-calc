/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net> */

#pragma once

#if defined(__GNUC__)
#define __sfr volatile unsigned char
#define __sbit volatile bit
#define __at(x)
#define __interrupt(x)
#define __code
#define __xdata
#define __critical
#endif
