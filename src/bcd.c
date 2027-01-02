/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2025-2026 BG1REN <bg1ren@qsl.net>
 *
 * BCD 浮点基础原语（设计 06 §3、§5）。全部为纯 C，不写汇编，主机侧
 * 直接用 gcc 编译测试。
 *
 *   加/减：按指对齐后逐位加减，超过第 13 位的数字直接丢弃（误差 < 1 ulp13）。
 *   乘：学校乘法，行序自最低位起，使每行的终进位落在尚未写入的格子里；
 *       取高 13 位，按第 14 位舍入（ties 远离零，下同）。
 *   除：恢复长除法，商 14 位（13 位 + 舍入位），每位商用重复减求得。
 *   指数：int8 饱和运算。中间指数 |e| ≥ 127 的值最终必然溢出或下溢
 *       （函数内部没有把 ≥ 10^127 再除回来的路径），由 wto_bcd 正确报告。
 *
 * 为省 Flash（8051 上 16 位运算比 8 位贵数倍，整型 / % * 会拉入运行库）：
 * 全部用 uint8 循环与指针递增，除 10 用 (unsigned char)/(unsigned char) 内联 DIV AB，
 * 寄存器/常数表地址用手工 8×8 乘法（内联 MUL AB）。 */

#include "compat.h"
#include "bcd.h"
#include "bcd_consts.h"

__xdata wbcd_t t[NR];
__xdata static wbcd_t wtmp;             /* add/mul/div 的结果暂存 */
__xdata static uint8_t wsh[WDIG];       /* add：对齐后的较小操作数 */
__xdata static uint8_t wprod[32];       /* mul：32 位积 */
__xdata static uint8_t wrem[17];        /* div：余数 R（17 位整数） */
static __xdata wbcd_t *gpa, *gpb;       /* wop 分派后的操作数 */
math_err bcd_last_err;

#define U8(x)      ((unsigned char)(x))
#define DIV10(v)   ((uint8_t)(U8(v) / U8(10)))
#define MOD10(v)   ((uint8_t)(U8(v) % U8(10)))
/* 寄存器/常数表的地址：SDCC 下用 8×8 乘法手工算（数组下标乘 sizeof 会调 __mulint） */
#if defined(__SDCC)
#define REGP(a)    ((__xdata wbcd_t *)(PTR2INT(t) + (unsigned int)(U8(a) * U8(sizeof(wbcd_t)))))
#define KP(i)      (PTR2INT(bcd_k) + (unsigned int)(U8(i) * U8(sizeof(wbcd_t))))
#else
#define REGP(a)    (&t[a])
#define KP(i)      ((unsigned long)&bcd_k[i])
#endif

/* 饱和加法：|结果| ≥ 128 时停在 ±127 */
static int8_t sat_add(int8_t a, int8_t b) {
    uint8_t r = (uint8_t)((uint8_t)a + (uint8_t)b);
    if (((uint8_t)a ^ r) & ((uint8_t)b ^ r) & 0x80) return (a < 0) ? -127 : 127;
    return (int8_t)r;
}

static void zero_w(__xdata wbcd_t *w) {
    uint8_t i;
    for (i = 0; i < WDIG; i++) w->b[i] = 0;
    w->e = 0; w->s = 0;
}

static void copy_w(__xdata wbcd_t *d, __xdata wbcd_t *s) {
    uint8_t i;
    for (i = 0; i < sizeof(wbcd_t); i++) ((__xdata uint8_t *)d)[i] = ((__xdata uint8_t *)s)[i];
}

/* 高位在前的 n 位数字加 1；返回 true 表示溢出进位（此时数字已全 0） */
bool wb_inc_digits(__xdata uint8_t *d, uint8_t n) {
    while (n) {
        n--;
        if (++d[n] < 10) return false;
        d[n] = 0;
    }
    return true;
}

/* 绝对值比较（已归一化；零首位为 0）：−1/0/1。操作数取 gpa/gpb：
   不在函数间传指针（SDCC 第二个指针参数走栈，每次访问 8 B）。 */
static int8_t cmp_abs(void) {
    int8_t ea = gpa->e, eb = gpb->e;
    uint8_t i, ca, cb;
    if (gpa->b[0] == 0) return (gpb->b[0] == 0) ? 0 : -1;
    if (gpb->b[0] == 0) return 1;
    if (ea != eb) return (ea > eb) ? 1 : -1;
    for (i = 0; i < WDIG; i++) {
        ca = gpa->b[i]; cb = gpb->b[i];
        if (ca != cb) return (ca > cb) ? 1 : -1;
    }
    return 0;
}

/* 舍入进位后的右移：数字变为 1.000…，指数 +1 */
static void carry_shift(__xdata wbcd_t *w) {
    uint8_t i;
    for (i = WDIG - 1; i > 0; i--) w->b[i] = w->b[i - 1];
    w->b[0] = 1;
    w->e = sat_add(w->e, 1);
}

/* 把 small 右移 d 位放到 wsh（超出第 13 位的数字丢弃） */
static void shift_small(__xdata uint8_t *sb, uint8_t d) {
    uint8_t i;
    for (i = 0; i < WDIG && i < d; i++) wsh[i] = 0;
    for (; i < WDIG; i++) wsh[i] = sb[i - d];
}

static __xdata uint8_t *gbig;           /* 大者的数字串（add_mag/sub_mag 用） */

/* wtmp.b = gbig + wsh，进位溢出时右移 */
static void add_mag(void) {
    uint8_t i, c = 0;
    for (i = WDIG; i-- > 0;) {
        uint8_t v = (uint8_t)((uint8_t)(gbig[i] + wsh[i]) + c);
        c = (v >= 10);
        wtmp.b[i] = c ? (uint8_t)(v - 10) : v;
    }
    if (c) carry_shift(&wtmp);
}

/* wtmp.b = gbig − wsh（gbig ≥ wsh），去前导零 */
static void sub_mag(void) {
    uint8_t i, j; int8_t c = 0;
    for (i = WDIG; i-- > 0;) {
        int8_t v = (int8_t)(gbig[i] - wsh[i]) - c;
        c = (v < 0);
        wtmp.b[i] = c ? (uint8_t)(v + 10) : (uint8_t)v;
    }
    for (i = 0; i < WDIG - 1 && wtmp.b[i] == 0; i++) { }
    if (i == WDIG - 1 && wtmp.b[i] == 0) { zero_w(&wtmp); return; }
    while (i--) {                        /* 左移一位，指数 −1 */
        for (j = 0; j < WDIG - 1; j++) wtmp.b[j] = wtmp.b[j + 1];
        wtmp.b[WDIG - 1] = 0;
        wtmp.e = sat_add(wtmp.e, -1);
    }
}

/* *gpa = *gpa ± *gpb（sub = 1 为减）。符号相同加绝对值，不同则大减小、
   符号取大者；指数差 ≥ 13 时小者贡献 < 1 ulp13，直接丢弃。 */
static void add_core(uint8_t sub) {
    uint8_t same = (gpa->s == (uint8_t)(gpb->s ^ sub));
    if (gpb->b[0] == 0) return;
    if (gpa->b[0] == 0) {
        copy_w(gpa, gpb);
        if (sub) gpa->s ^= 1;             /* 0 − b = −b（b 非零） */
        return;
    }
    if (cmp_abs() >= 0) {
        wtmp.s = gpa->s;
        wtmp.e = gpa->e;
        gbig = gpa->b;
        shift_small(gpb->b, (uint8_t)(gpa->e - gpb->e));
    } else {
        wtmp.s = gpb->s ^ sub;            /* 结果符号取大者（含减法） */
        wtmp.e = gpb->e;
        gbig = gpb->b;
        shift_small(gpa->b, (uint8_t)(gpb->e - gpa->e));
    }
    if (same) add_mag(); else sub_mag();
    copy_w(gpa, &wtmp);
}

static void mul_core(void) {
    __xdata uint8_t *pp;
    uint8_t i, j, c, ai, v;
    if (gpa->b[0] == 0 || gpb->b[0] == 0) { zero_w(gpa); return; }
    for (i = 0; i < 32; i++) wprod[i] = 0;
    for (i = WDIG; i-- > 0;) {              /* 行序 12→0：终进位格尚未写入 */
        ai = gpa->b[i];
        if (ai == 0) continue;
        c = 0;
        pp = wprod + i + WDIG + 1;         /* &wprod[i + j + 2]，j = 12 */
        for (j = WDIG; j-- > 0;) {
            v = (uint8_t)(U8(ai * gpb->b[j]) + *--pp) + c;   /* ≤ 99 */
            *pp = MOD10(v);
            c = DIV10(v);
        }
        *--pp = c;                         /* wprod[i] */
    }
    i = (wprod[0] != 0) ? 0 : 1;            /* 31 位积有一个前导 0 */
    pp = wprod + i;
    for (j = 0; j < WDIG; j++) wtmp.b[j] = *pp++;
    wtmp.e = sat_add(sat_add(gpa->e, gpb->e), (i == 0) ? 1 : 0);
    wtmp.s = gpa->s ^ gpb->s;
    if (wprod[i + WDIG] >= 5 && wb_inc_digits(wtmp.b, WDIG)) carry_shift(&wtmp);
    copy_w(gpa, &wtmp);
}

/* 长除法把余数 R 当作 14 位整数 wrem[0..13]，除数 B′ 是 13 位整数 wsh[0..12]
   （先从 gpb 复制过来，之后都按固定地址访问）。不变式：每步开始时 R < 10·B′，
   商的一位 q = floor(R/B′) 用重复减求得（至多 9 次），再 R ← R×10。
   全部为恢复除法，无需试商估计。 */

/* q = floor(R/B′)，并把 R 化为 R − q·B′：逐次试减（13 位小数部分带借位），
   低 13 位借位而个位 R[0] > 0 时个位减 1 继续；个位也为 0 说明 R < B′，
   加回 B′ 结束。 */
static uint8_t qdigit(void) {
    uint8_t n = 0, i, v; int8_t c;
    for (;;) {
        c = 0;
        for (i = WDIG; i-- > 0;) {
            v = (uint8_t)((uint8_t)(wrem[i + 1] - wsh[i]) - (uint8_t)c);
            c = (wrem[i + 1] < (uint8_t)(wsh[i] + c));         /* 借位 */
            wrem[i + 1] = c ? (uint8_t)(v + 10) : v;
        }
        if (!c || wrem[0]) {
            if (c) wrem[0]--;
            n++;
            continue;
        }
        c = 0;                            /* R < B′：加回 */
        for (i = WDIG; i-- > 0;) {
            v = (uint8_t)((uint8_t)(wrem[i + 1] + wsh[i]) + (uint8_t)c);
            c = (v >= 10);
            wrem[i + 1] = c ? (uint8_t)(v - 10) : v;
        }
        return n;
    }
}

/* R ← R×10 */
static void rem_shift(void) {
    __xdata uint8_t *p = wrem, *q = wrem + 1;
    while (p != wrem + WDIG) *p++ = *q++;
    *p = 0;
}

static void div_core(void) {
    __xdata uint8_t *p, *q;
    uint8_t nq, r;
    if (gpb->b[0] == 0) { bcd_last_err = M_DIV0; return; }
    if (gpa->b[0] == 0) return;
    for (p = gpb->b, q = wsh; q != wsh + WDIG;) *q++ = *p++;           /* B′ → wsh */
    for (p = gpa->b, q = wrem + 1; q != wrem + WDIG + 1;) *q++ = *p++;  /* R = A′ */
    wrem[0] = 0;
    wtmp.e = sat_add(gpa->e, (int8_t)-gpb->e);
    r = qdigit();                         /* |a| ≥ |b| 时首位 ≥ 1 */
    if (r == 0) {                         /* 商 < 1：R×10 再取一位，指数 −1 */
        wtmp.e = sat_add(wtmp.e, -1);
        rem_shift();
        r = qdigit();
    }
    wtmp.b[0] = r;
    for (nq = 1; nq < WDIG; nq++) {
        rem_shift();
        wtmp.b[nq] = qdigit();
    }
    rem_shift();
    r = qdigit();                         /* 第 17 位：舍入位 */
    wtmp.s = gpa->s ^ gpb->s;
    if (r >= 5 && wb_inc_digits(wtmp.b, WDIG)) carry_shift(&wtmp);
    copy_w(gpa, &wtmp);
}

void wop(uint8_t code) {
    gpa = REGP((code >> 3) & 7);
    gpb = REGP(code & 7);
    switch (code >> 6) {
    case 0: add_core(0); break;
    case 1: add_core(1); break;
    case 2: mul_core(); break;
    default: div_core(); break;
    }
}

void wmov(uint8_t code) { copy_w(REGP((code >> 3) & 7), REGP(code & 7)); }

void wldc(uint8_t idx) {
    __code const uint8_t *s = (__code const uint8_t *)KP(idx);
    __xdata uint8_t *d = (__xdata uint8_t *)&t[RC];
    uint8_t i;
    for (i = 0; i < sizeof(wbcd_t); i++) d[i] = s[i];
}

void wzero(uint8_t a) { zero_w(&t[a]); }

void wneg(uint8_t a) { if (t[a].b[0]) t[a].s ^= 1; }

void whalve(uint8_t a) {
    __xdata wbcd_t *w = &t[a];
    __xdata uint8_t *p = w->b;
    uint8_t i, c = 0, v;
    for (i = 0; i < WDIG; i++) {
        v = (uint8_t)(U8(c) * U8(10)) + *p;
        *p++ = (uint8_t)(v >> 1);
        c = v & 1;
    }
    if (c && wb_inc_digits(w->b, WDIG)) carry_shift(w);
}

void wtrunc(uint8_t a) {
    __xdata wbcd_t *w = &t[a];
    int8_t e = w->e;
    uint8_t i;
    if (e >= WDIG - 1) return;
    if (e < 0) { zero_w(w); return; }
    for (i = (uint8_t)e + 1; i < WDIG; i++) w->b[i] = 0;
}

bool wis_int(uint8_t a) {
    __xdata wbcd_t *w = &t[a];
    int8_t e = w->e;
    uint8_t i;
    if (e >= WDIG - 1) return true;
    if (e < 0) return w->b[0] == 0;
    for (i = (uint8_t)e + 1; i < WDIG; i++) if (w->b[i]) return false;
    return true;
}

bool wis_zero(uint8_t a) { return t[a].b[0] == 0; }
bool wis_neg(uint8_t a) { return t[a].s != 0; }

int8_t wgete(uint8_t a) { return t[a].e; }
void wexp(uint8_t a, int8_t e) { t[a].e = e; }
void wexpadd(uint8_t a, int8_t d) { t[a].e = sat_add(t[a].e, d); }

/* 用 10 的幂逐位提取，避开 SDCC 的 __divint/__modint 运行库 */
__code const uint16_t pow10_tab[5] = { 10000, 1000, 100, 10, 1 };

void wseti(int16_t k) {
    __xdata uint8_t *p = t[RC].b;
    uint16_t uk;
    uint8_t i, d, n = 0;

    for (i = 0; i < WDIG; i++) p[i] = 0;
    t[RC].s = (k < 0);
    uk = (uint16_t)k;
    if (k < 0) uk = (uint16_t)(~uk + 1);   /* |k|（-32768 亦正确） */
    for (i = 0; i < 5; i++) {              /* 用 10 的幂逐位提取，避开 __divint/__modint */
        uint16_t pw = pow10_tab[i];
        d = 0;
        while (uk >= pw) { uk = (uint16_t)(uk - pw); d++; }
        if (d || n) p[n++] = d;
    }
    t[RC].e = n ? (int8_t)(n - 1) : 0;
}

/* 调用方保证 |t[a]| < 1000（exp 的 k ≤ 333、象限号 ≤ 4）。
   至多取 3 位整数；k、p、e 跨循环用静态变量（SDCC 栈帧访问更贵）。 */
int16_t wtoi_round(uint8_t a) {
    static uint16_t k;
    static __xdata uint8_t *p;
    int8_t e = t[a].e;
    uint8_t n, i;
    n = (e < 0) ? 0 : ((e > 2) ? 3 : (uint8_t)(e + 1));
    k = 0;
    p = t[a].b;
    for (i = 0; i < n; i++) k = (uint16_t)(((k << 3) + (k << 1)) + *p++);
    if (e >= -1 && *p >= 5) k++;           /* 首个丢弃位 ≥ 5 → ties 远离零 */
    return t[a].s ? -(int16_t)k : (int16_t)k;
}

int8_t wcmp(uint8_t code) {
    int8_t c;
    gpa = REGP((code >> 3) & 7);
    gpb = REGP(code & 7);
    if (gpa->s != gpb->s) return gpa->s ? -1 : 1;
    c = cmp_abs();
    return gpa->s ? (int8_t)-c : c;
}

int8_t wcmp_abs(uint8_t code) {
    gpa = REGP((code >> 3) & 7);
    gpb = REGP(code & 7);
    return cmp_abs();
}

/* Horner：t[R0] = c[0]·x^(n−1) + … + c[n−1]，x = t[R3]，系数 bcd_k[start..] */
void whorner(uint8_t start, uint8_t n) {
    uint8_t i;
    wldc(start);
    wmov((R0 << 3) | RC);
    for (i = 1; i < n; i++) {
        WMUL(R0, R3);
        wldc((uint8_t)(start + i));
        WADD(R0, RC);
    }
}

void wfrom_bcd(const __xdata bcd_t *x) {
    const __xdata uint8_t *m = x->m;
    __xdata uint8_t *p = t[R0].b;
    uint8_t i;
    for (i = 0; i < PM - 1; i++) {
        *p++ = (uint8_t)(m[i] >> 4);
        *p++ = (uint8_t)(m[i] & 0x0F);
    }
    *p++ = (uint8_t)(m[PM - 1] >> 4);       /* 第 9 位（低 nibble 恒 0） */
    for (i = PDIG; i < WDIG; i++) *p++ = 0;
    t[R0].e = (int8_t)((int16_t)x->e - BCD_BIAS);
    t[R0].s = x->s;
}

/* 13 位 → 9 位：第 10 位 ≥ 5 进位；E > 99 溢出（目标不变）；E < −99 归零 */
void wto_bcd(__xdata bcd_t *r) {
    int8_t e = t[R0].e;
    uint8_t i, j, v;

    if (bcd_last_err != M_OK) return;
    if (t[R0].b[0] == 0) { bcd_zero(r); return; }
    for (i = 0; i < PDIG; i++) wtmp.b[i] = t[R0].b[i];   /* 借 wtmp.b 放 9 位结果 */
    if (t[R0].b[PDIG] >= 5) {
        if (wb_inc_digits(wtmp.b, PDIG)) { wtmp.b[0] = 1; e++; }
    }
    if (e > BCD_BIAS) { bcd_last_err = M_OVERFLOW; return; }
    if (e < -BCD_BIAS) { bcd_zero(r); return; }
    r->e = (uint8_t)(e + BCD_BIAS);
    r->s = t[R0].s;
    for (i = 0, j = 0; i < PM - 1; i++, j += 2) {
        v = (uint8_t)(wtmp.b[j] << 4);
        r->m[i] = (uint8_t)(v | wtmp.b[j + 1]);
    }
    r->m[PM - 1] = (uint8_t)(wtmp.b[j] << 4);   /* 第 9 位，低 nibble 恒 0 */
}

void bcd_zero(__xdata bcd_t *r) {
    uint8_t i;
    r->e = BCD_BIAS; r->s = 0;
    for (i = 0; i < PM; i++) r->m[i] = 0;
}

void bcd_copy(__xdata bcd_t *d, const __xdata bcd_t *s) {
    uint8_t i;
    for (i = 0; i < sizeof(bcd_t); i++) ((__xdata uint8_t *)d)[i] = ((__xdata uint8_t *)s)[i];
}

bool bcd_is_zero(const __xdata bcd_t *x) {
    uint8_t i;
    for (i = 0; i < PM; i++) if (x->m[i]) return false;
    return true;
}

bool bcd_is_neg(const __xdata bcd_t *x) { return x->s != 0; }
