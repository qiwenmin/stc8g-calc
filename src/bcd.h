/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net>
 *
 * BCD 浮点（设计 06）：公开格式 bcd_t（9 位有效数字）与工作格式
 * wbcd_t（13 位 = 9 位 + 4 位保护位），以及 + − × ÷ 等基础原语。
 * 公开位数 9：显示最多 7 位，9 位足够；输入上限与精度一致（9 位，无舍入位）。
 *
 * 8051/SDCC 下的调用约定（为省 Flash 而定，见设计 06 §4/§10）：
 *   - 工作寄存器 t[R0..R3] + t[RC]（RC 固定作常数/临时寄存器）都在 XRAM；
 *   - 二元运算/传送用单字节编码 wop(code)/wmov(code)，调用点仅 4 B；
 *   - 常数只经 wldc(idx) 装入 RC（常数在 code 空间，不能被 xdata 指针寻址）；
 *   - 其余原语至多一个字节参数（走 dpl），调用点 2～6 B。
 * 避免指针参数（每个调用点 17～27 B）与结构体传值。 */

#pragma once

#include "compat.h"
#include <stdbool.h>
#include <stdint.h>

/* ---------------- 公开格式：栈、存储器 M、输入结果 ---------------- */

#define PDIG 9              /* 公开有效数字 */
#define PM   5              /* 尾数字节数：4 字节 + 1 nibble（m[4] 低 nibble 恒 0） */

typedef struct {
    uint8_t e;        /* 十进制指数 E 的偏置表示：e = E + 99，合法 0..198 */
    uint8_t m[PM];    /* 9 位压缩 BCD：每字节高 nibble 在前；d1 在 m[0] 高 nibble */
    uint8_t s;        /* 符号：0 正、1 负 */
    uint8_t pad;      /* 补到 8 B（2 的幂，&fstack[i] 免乘法） */
} bcd_t;

/* 数值 = (-1)^s × D × 10^(e − 99 − 8)，D 为 m[] 的 9 位整数，首位 1..9（非零时）。
 * 零的规范形式：e = 99、m 全 0、s = 0。 */
#define BCD_BIAS 99

#define BCD_DIG(x, i) ((((i) & 1) ? (x)->m[(i) >> 1] : ((x)->m[(i) >> 1] >> 4)) & 0x0F)

/* ---------------- 错误码（与 02 §2.5 一致） ---------------- */

typedef enum {
    M_OK = 0,
    M_DIV0,         /* 除零类：E-D0 */
    M_DOMAIN,       /* 域错误：E-B0 */
    M_OVERFLOW      /* 溢出：E-0F */
} math_err;

/* 最近一次运算的错误码。所有 bcd_* 公开函数入口清零；出错时目标不变。 */
extern math_err bcd_last_err;
#define BCD_ERR(e) do { bcd_last_err = (e); } while (0)

/* ---------------- 工作格式：运算中间值 ---------------- */

#define WDIG 13

typedef struct {
    uint8_t  b[WDIG];   /* 每字节一位数字 0..9；b[0] 为首位（非零时 1..9） */
    int8_t   e;         /* 十进制指数：值 = ±b[0].b[1]…b[15] × 10^e。中间结果用饱和运算：
                          |e| ≥ 127 的值最终必然溢出/下溢，由 wto_bcd 正确报告 */
    uint8_t  s;         /* 0 正 1 负 */
} wbcd_t;               /* 18 B */

#define NR      5       /* 工作寄存器数 */
#define R0      0
#define R1      1
#define R2      2
#define R3      3
#define RC      4       /* 常数/临时寄存器：wldc、wseti 的目标 */

extern __xdata wbcd_t t[NR];

/* 二元运算：t[a] = t[a] OP t[b]。code = OP | (a << 3) | b。 */
#define OP_ADD  0x00
#define OP_SUB  0x40
#define OP_MUL  0x80
#define OP_DIV  0xC0
void wop(uint8_t code);
#define WADD(a, b)  wop(OP_ADD | ((a) << 3) | (b))
#define WSUB(a, b)  wop(OP_SUB | ((a) << 3) | (b))
#define WMUL(a, b)  wop(OP_MUL | ((a) << 3) | (b))
#define WDIV(a, b)  wop(OP_DIV | ((a) << 3) | (b))

#define WMOV(a, b)  wmov(((a) << 3) | (b))      /* t[a] = t[b] */
void wmov(uint8_t code);

void wldc(uint8_t idx);                 /* t[RC] = bcd_k[idx] */
#define WADDC(i)  do { wldc(i); WADD(R0, RC); } while (0)   /* t[R0] += 常数 */
void wseti(int16_t k);                  /* t[RC] = k（整数） */
#define WSETI(a, k) do { wseti(k); WMOV(a, RC); } while (0) /* t[a] = k */
void wzero(uint8_t a);                  /* t[a] = 0 */
void wneg(uint8_t a);                   /* t[a] = −t[a]（零不变） */
void whalve(uint8_t a);                 /* t[a] /= 2（精确到 13 位，ties 远离零） */
void wtrunc(uint8_t a);                 /* t[a] = trunc(t[a])（向零） */
bool wis_int(uint8_t a);                /* t[a] 是否整数（零是） */
bool wis_zero(uint8_t a);
bool wis_neg(uint8_t a);
int8_t wgete(uint8_t a);                /* 指数 e */
void wexp(uint8_t a, int8_t e);         /* 置指数（相当于 ×10^(e − 旧 e)） */
void wexpadd(uint8_t a, int8_t d);      /* 指数加 d（饱和；相当于 ×10^d） */
int16_t wtoi_round(uint8_t a);          /* 四舍五入（ties 远离零）为 int16，调用方保证 |t[a]| < 32767 */
int8_t wcmp(uint8_t code);              /* t[code>>3] 与 t[code&7] 的带符号比较，返回 −1/0/1 */
int8_t wcmp_abs(uint8_t code);          /* 绝对值比较 */
void whorner(uint8_t start, uint8_t n); /* t[R0] = Horner(bcd_k[start..start+n−1], 乘子 t[R3]) */

/* 公开格式 ↔ 工作格式 */
void wfrom_bcd(const __xdata bcd_t *x);   /* t[R0] = x（保护位补 0） */
void wto_bcd(__xdata bcd_t *r);           /* *r = round12(t[R0])；E > 99 报 M_OVERFLOW 且不写；
                                            E < −99 静默归 0 */

/* 高位在前的 n 位数字（每字节一位）加 1；返回 true 表示溢出进位（数字已全 0）。
   forth.c 的输入舍入与 bcd.c 内部共用 */
bool wb_inc_digits(__xdata uint8_t *d, uint8_t n);

/* bcd_t 级小函数 */
void bcd_zero(__xdata bcd_t *r);
void bcd_copy(__xdata bcd_t *d, const __xdata bcd_t *s);
bool bcd_is_zero(const __xdata bcd_t *x);
bool bcd_is_neg(const __xdata bcd_t *x);
