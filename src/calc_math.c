#include "compat.h"
#include "calc_math.h"
#include <stdint.h>

/* 常数（float 字面量） */
#define PI      3.14159265f
#define TWO_PI  6.2831855f
#define TWO_PI_HI 6.28125f        /* 2π 的高位部分：二进制尾数低位为 0，乘整数 q 无舍入 */
#define TWO_PI_LO 0.001935307f    /* 2π − TWO_PI_HI */
#define HALF_PI 1.5707963f
#define QUARTER_PI 0.7853982f
#define LN2     0.69314718f
#define LN2_HI  0.693145751953125f   /* ln2 的高 16 位尾数（低位为 0） */
#define LN2_LO  0.0000014286067271f  /* ln2 − LN2_HI */
#define LN10    2.3025851f
#define DEG2RAD 0.017453292f
#define GRAD2RAD 0.015707963f
#define RAD2DEG 57.2957795f
#define RAD2GRAD 63.6619772f

static angle_mode cur_angle = ANG_DEG;
static math_err last_err;

bool math_finite(float x) {
    /* 阈值取 3.402823e38f（≈ FLT_MAX）：NaN 不等于自身，Inf 超过阈值 */
    return (x == x) && (x < 3.402823e38f) && (x > -3.402823e38f);
}

float math_absf(float x) { return (x < 0.0f) ? -x : x; }

/* x 是否为 16 位可表示的整数（|x| < 32768 且无小数部分） */
bool math_is_int(float x) { return x == (float)(int)x; }
/* x 的整数部分（调用方须先 math_is_int） */
int math_trunc(float x) { return (int)x; }

float math_scale10(float x, int n) {
    int i;
    for (i = 0; i < n; i++) x = x * 10.0f;
    for (i = 0; i > n; i--) x = x / 10.0f;
    return x;
}

/* √x = EXP(0.5·LN(x))：复用 LN/EXP 核，省掉独立的牛顿迭代（约 0.8 KB）。
   精度约 5e-6（4 位显示无感）。x ≤ 0 返回 0（调用方负责域检查）。 */
float math_sqrt(float x) {
    float l;
    last_err = M_OK;
    if (x < 0.0f) { last_err = M_DOMAIN; return 0.0f; }
    if (x == 0.0f) return 0.0f;
    l = math_ln(x);
    if (last_err != M_OK) return 0.0f;
    return math_exp(l * 0.5f);
}

void math_set_angle(angle_mode m) { cur_angle = m; }
angle_mode math_get_angle(void) { return cur_angle; }

/* ---------------- 内部核（弧度） ---------------- */

/* sin 核：|x| <= pi/2，泰勒 7 项（最高 x^13） */
static float sin_core(float x) {
    float x2, term, sum;
    int n;
    x2 = x * x;
    term = x;
    sum = x;
    for (n = 1; n <= 6; n++) {
        term = -term * x2 / ((float)(2 * n) * (float)(2 * n + 1));
        sum = sum + term;
    }
    return sum;
}

/* cos 核：|x| <= pi/4，泰勒 6 项（最高 x^10），余项 < 1e-11 */
static float cos_core(float x) {
    float x2, term, sum;
    int n;
    x2 = x * x;
    term = 1.0f;
    sum = 1.0f;
    for (n = 1; n <= 5; n++) {
        term = -term * x2 / ((float)(2 * n - 1) * (float)(2 * n));
        sum = sum + term;
    }
    return sum;
}

/* atan 核（弧度）：
   1. |x| > 1 时 atan(x) = pi/2 − atan(1/x)
   2. 半角公式 atan(x) = 2·atan(x / (1 + sqrt(1+x²))) 迭代 2 次压到 |x| ≤ 0.3
   3. 泰勒 6 项，再乘 4。sqrt 复用 math_sqrt（LN+EXP），比内联牛顿除法便宜 */
static float atan_core(float x) {
    bool neg = false, invert = false;
    float x2, term, sum, r;
    int n;
    if (x < 0.0f) { neg = true; x = -x; }
    if (x > 1.0f) { x = 1.0f / x; invert = true; }
    for (n = 0; n < 2; n++) {
        x = x / (1.0f + math_sqrt(1.0f + x * x));
    }
    x2 = x * x;
    term = x;
    sum = x;
    for (n = 1; n <= 5; n++) {
        term = -term * x2;
        sum = sum + term / (float)(2 * n + 1);
    }
    r = 4.0f * sum;
    if (invert) r = HALF_PI - r;
    return neg ? -r : r;
}

/* 弧度 → 当前角度单位 */
static float rad_to_angle(float r) {
    if (cur_angle == ANG_RAD) return r;
    return r * ((cur_angle == ANG_GRAD) ? RAD2GRAD : RAD2DEG);
}
/* 当前角度单位 → 弧度 */
static float angle_to_rad(float a) {
    if (cur_angle == ANG_RAD) return a;
    return a * ((cur_angle == ANG_GRAD) ? GRAD2RAD : DEG2RAD);
}
/* 当前单位的直角（π/2） */
static float angle_right_angle(void) {
    if (cur_angle == ANG_RAD) return HALF_PI;
    return (cur_angle == ANG_GRAD) ? 100.0f : 90.0f;
}

static uint8_t red_q;
static bool red_neg;

/* 周期/直角/转弧度系数表：按 cur_angle 索引 */
static __code const float ang_period[3]  = { 360.0f, TWO_PI, 400.0f };
static __code const float ang_quarter[3] = { 90.0f,  HALF_PI, 100.0f };
static __code const float ang_torad[3]   = { DEG2RAD, 1.0f, GRAD2RAD };

static float reduce_angle(float x) {
    float period, quarter;
    int q;
    uint8_t a = (uint8_t)cur_angle;
    if (x < 0.0f) { red_neg = true; x = -x; } else red_neg = false;
    period = ang_period[a];
    quarter = ang_quarter[a];
    /* 1. 归约到一个周期 [0, period)：整数商粗减，再修正舍入。
       DEG/GRAD 的 period 是精确 float，q*period 在 q < 2^16 时无舍入；
       RAD 用 Cody-Waite（2π 拆 hi+lo）抵消舍入 */
    {
        int qi = (int)(x / period);
        if (a == ANG_RAD) {
            x = x - (float)qi * TWO_PI_HI;
            x = x - (float)qi * TWO_PI_LO;
        } else {
            x = x - (float)qi * period;
        }
        if (x >= period) x = x - period;
        if (x < 0.0f) x = x + period;
    }
    /* 2. 以 quarter 计象限：x = q*pi/2 + r, r ∈ [0, pi/2]（最多循环 3 次） */
    q = 0;
    while (x >= quarter) { x = x - quarter; q++; }
    x = x * ang_torad[a];
    /* 3. 折回 [−pi/4, pi/4]：r > pi/4 时 r ← r − pi/2（负数），q ← q + 1 */
    if (x > QUARTER_PI) { x = x - HALF_PI; q++; }
    red_q = (uint8_t)(q & 3);
    return x;
}

/* sin(q*pi/2 + r)，r ∈ [−pi/4, pi/4] */
static float sin_qr(float r, uint8_t q) {
    switch (q & 3) {
        case 0:  return  sin_core(r);
        case 1:  return  cos_core(r);      /* cos 是偶函数，r 可负 */
        case 2:  return -sin_core(r);
        default: return -cos_core(r);
    }
}
static float cos_qr(float r, uint8_t q) {
    return sin_qr(r, (uint8_t)((q + 1) & 3));     /* cos(x) = sin(x + pi/2) */
}

float math_sin(float x) {
    float r, v;
    last_err = M_OK;
    r = reduce_angle(x);
    v = sin_qr(r, red_q);
    return red_neg ? -v : v;              /* sin(−x) = −sin(x) */
}

float math_cos(float x) {
    float r;
    last_err = M_OK;
    r = reduce_angle(x);
    return cos_qr(r, red_q);              /* cos(−x) = cos(x) */
}

float math_tan(float x) {
    float r, c, sv;
    last_err = M_OK;
    r = reduce_angle(x);
    c = cos_qr(r, red_q);
    if (math_absf(c) < 1e-6f) { last_err = M_DIV0; return 0.0f; }      /* 奇点：90° 奇数倍等 */
    sv = sin_qr(r, red_q);
    return (red_neg ? -sv : sv) / c;
}

float math_atan(float x) {
    last_err = M_OK;
    return rad_to_angle(atan_core(x));
}

static float asin_rad(float x) {
    /* asin(x) = atan(x / sqrt(1 - x^2))；|x| 接近 1 时直接取 pi/2 */
    if (x >= 1.0f) return HALF_PI;
    if (x <= -1.0f) return -HALF_PI;
    return atan_core(x / math_sqrt(1.0f - x * x));
}

float math_asin(float x) {
    last_err = M_OK;
    if (x < -1.0f || x > 1.0f) { last_err = M_DOMAIN; return 0.0f; }
    return rad_to_angle(asin_rad(x));
}

float math_acos(float x) {
    last_err = M_OK;
    if (x < -1.0f || x > 1.0f) { last_err = M_DOMAIN; return 0.0f; }
    return angle_right_angle() - rad_to_angle(asin_rad(x));
}

/* ---------------- 对数 / 指数 ---------------- */

/* ln 核：f ∈ [1,2)，z = (f-1)/(f+1) ∈ [0, 1/3)，ln(f) = 2*(z + z^3/3 + ... + z^15/15) */
static float ln_core(float f) {
    float z, z2, term, sum;
    int n;
    z = (f - 1.0f) / (f + 1.0f);
    z2 = z * z;
    term = z;
    sum = z;
    for (n = 1; n <= 7; n++) {
        term = term * z2;
        sum = sum + term / (float)(2 * n + 1);
    }
    return 2.0f * sum;
}

float math_ln(float x) {
    union { float f; uint32_t u; } v;
    int k;
    last_err = M_OK;
    if (x <= 0.0f) { last_err = M_DOMAIN; return 0.0f; }
    /* 直接从 float 位模式取指数：x = m·2^k，m ∈ [1,2)。IEEE-754: 指数域 = k+127 */
    v.f = x;
    k = (int)((v.u >> 23) & 0xFF) - 127;
    v.u = (v.u & 0x807FFFFFu) | 0x3F800000u;      /* 保留符号位与尾数，指数置 127（即 2^0） */
    return (float)k * LN2 + ln_core(v.f);
}

/* exp 核：x = k*ln2 + r, r ∈ [-0.35, 0.35]；e^r 泰勒 10 项；再乘 2^k */
static float exp_core(float x) {
    float r, term, sum;
    int k;
    uint8_t i;
    k = (int)(x / LN2 + (x >= 0.0f ? 0.5f : -0.5f));     /* round */
    /* Cody-Waite：k*ln2 拆成 hi（尾数低位为 0，乘整数无舍入）+ lo 两次相减 */
    r = x - (float)k * LN2_HI;
    r = r - (float)k * LN2_LO;
    /* 泰勒 9 项（e^r = 1 + r + r²/2! + … + r⁹/9!）。
       循环变量用 uint8_t，除数从 __code 表读：SDCC 4.4 在 --stack-auto + --nogcse 下
       把 int 循环变量 n 与比较常量 9 分配到同一栈槽，(float)n 读到垃圾值使 sum 变 NaN。 */
    {
        static __code const float inv_n[9] = { 1.0f, 0.5f, 0.33333333f, 0.25f, 0.2f, 0.16666667f, 0.14285715f, 0.125f, 0.11111111f };
        uint8_t i;
        term = 1.0f;
        sum = 1.0f;
        for (i = 0; i < 9; i++) {
            term = term * r * inv_n[i];
            sum = sum + term;
        }
    }
    if (k > 127 || k < -127) { last_err = M_OVERFLOW; return 0.0f; }
    /* 2^k 直接构造 float 位模式（指数域 = k+127），一次乘法 */
    {
        union { float f; uint32_t u; } pk;
        pk.u = (uint32_t)(k + 127) << 23;
        return sum * pk.f;
    }
}

float math_exp(float x) {
    float r;
    last_err = M_OK;
    r = exp_core(x);
    if (last_err != M_OK) return 0.0f;
    if (!math_finite(r)) { last_err = M_OVERFLOW; return 0.0f; }
    return r;
}

float math_log10(float x) {
    float l;
    last_err = M_OK;
    l = math_ln(x);
    if (last_err != M_OK) return 0.0f;
    return l / LN10;
}

float math_pow10(float x) {
    last_err = M_OK;
    return math_exp(x * LN10);
}

/* y^x */
/* y^x。调用方负责：负底非整数次幂（E-B0）。此处处理 x=0 → 1（含 0^0），
   y=0 且 x<0 → E-D0，y=0 且 x>0 → 0，负底整数次幂按奇偶定号，其余 EXP(x·LN y)。 */
float math_pow(float y, float x) {
    float l, r;
    int xi;
    last_err = M_OK;
    if (x == 0.0f) return 1.0f;
    if (y == 0.0f) {
        if (x < 0.0f) { last_err = M_DIV0; return 0.0f; }
        return 0.0f;
    }
    if (y < 0.0f) {
        xi = math_trunc(x);
        l = math_ln(-y);
        if (last_err != M_OK) return 0.0f;
        r = math_exp((float)xi * l);
        if (last_err != M_OK) return 0.0f;
        return (xi & 1) ? -r : r;
    }
    l = math_ln(y);
    if (last_err != M_OK) return 0.0f;
    return math_exp(l * x);
}

/* x! 已实现并验证（见 git 历史 / 主机测试），Page 2 接入时恢复：
float math_factorial(float x) {
    int n, i;
    float r = 1.0f;
    last_err = M_OK;
    if (x < 0.0f || x != (float)(int)x) { last_err = M_DOMAIN; return 0.0f; }
    n = (int)x;
    if (n > 200) { last_err = M_OVERFLOW; return 0.0f; }
    for (i = 2; i <= n; i++) {
        r = r * (float)i;
        if (!math_finite(r)) { last_err = M_OVERFLOW; return 0.0f; }
    }
    return r;
}

*/

math_err math_err_last(void) { return last_err; }
void math_clear_err(void) { last_err = M_OK; }
