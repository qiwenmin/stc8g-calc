/* Forth 字典行为测试：在主机上编译 src/forth.c + calc_math.c + display_fmt.c，
   经 forth_press() 模拟按键（页/key_id 布局见 forth.c 的 key_words 表）。
   运行：
     gcc -O1 -Wall -I. -I../../src test_forth.c ../../src/forth.c \
         ../../src/calc_math.c ../../src/display_fmt.c mock_io.c -lm -o /tmp/tf && /tmp/tf */
#include <stdio.h>
#include <math.h>
#include <string.h>
#include "forth.h"
#include "calc_math.h"
#include "mock_io.h"

static int fails = 0, count = 0;

static void chk(const char *name, float got, float want, float tol) {
    count++;
    if (fabsf(got - want) > tol) {
        printf("  FAIL %-28s got %.9g want %.9g\n", name, (double)got, (double)want);
        fails++;
    }
}
static void chk_true(const char *name, int cond) {
    count++;
    if (!cond) { printf("  FAIL %-28s expected true\n", name); fails++; }
}

static void D(const char *s) {           /* Page 0 数字/小数点 */
    for (; *s; s++) {
        if (*s == '.') forth_press(0, 17);
        else if (*s >= '0' && *s <= '9') {
            int d = *s - '0';
            forth_press(0, d == 0 ? 16 : d <= 3 ? 11 + d : d <= 6 ? 4 + d : d - 3);
        }
    }
}
#define P0(k) forth_press(0, k)
#define P1(k) forth_press(1, k)
#define P2(k) forth_press(2, k)
#define X() forth_stack(0)
#define Y() forth_stack(1)
#define Z() forth_stack(2)
#define T() forth_stack(3)
#define R() do { forth_init(); math_set_angle(ANG_DEG); } while (0)

int main(void) {
    /* 输入规则 */
    R(); D("123"); P0(18); chk("123 Enter", X(), 123, 0);
    R(); D("007"); P0(18); chk("007 -> 7", X(), 7, 0);
    R(); D("0.00000012345678"); P0(18); chk("7 sig digits", X(), 1.234567e-7f, 1e-12f);
    R(); D("1.3"); P0(1); D("12"); P0(18); chk("1.3 EE 12", X(), 1.3e12f, 1e6f);
    R(); D("12"); P0(3); P0(18); chk("12 DEL -> 1", X(), 1, 0);
    R(); D("12"); P1(3); chk_true("C clears input", !forth_input_active());
    R(); D("5"); P0(2); P0(18); chk("CHS input", X(), -5, 0);
    R(); D("5"); P0(18); P0(2); chk("CHS no input", X(), -5, 0);

    /* Page 0 四则与栈 */
    R(); D("2"); P0(18); D("3"); P0(19); chk("2 Enter 3 +", X(), 5, 0);
    R(); D("2"); P0(18); D("3"); P0(15); chk("2 Enter 3 -", X(), -1, 0);
    R(); D("2"); P0(18); D("3"); P0(11); chk("2 Enter 3 x", X(), 6, 0);
    R(); D("6"); P0(18); D("3"); P0(7);  chk("6 Enter 3 /", X(), 2, 0);
    R(); D("5"); P0(18); P0(18); chk("Enter dup X", X(), 5, 0); chk("Enter dup Y", Y(), 5, 0);
    R(); D("5"); P0(18); D("0"); P0(7); chk_true("div0 err", forth_err_flag()); chk("div0 X kept", X(), 5, 0);
    R(); D("2"); P0(19); chk_true("no err on +", !forth_err_flag());

    /* Page 1 函数 */
    R(); D("30"); P1(4); chk("SIN 30 DEG", X(), 0.5f, 1e-6f);
    R(); D("60"); P1(5); chk("COS 60 DEG", X(), 0.5f, 1e-6f);
    R(); D("16"); P1(16); chk("SQRT 16", X(), 4, 1e-5f);
    R(); D("2"); P0(18); D("3"); P1(15); chk("2^3", X(), 8, 1e-5f);
    R(); D("27"); P0(18); D("3"); P1(19); chk("27^(1/3)", X(), 3, 1e-5f);
    R(); D("8"); P0(18); D("3"); P1(19); chk("-8 cbrt path (8)", X(), 2, 1e-5f);
    P1(1); chk("pi", X(), 3.14159265f, 1e-6f);
    P1(2); chk("e", X(), 2.71828183f, 1e-6f);
    R(); D("100"); P1(18); chk("LOG 100", X(), 2, 1e-5f);
    R(); D("2"); P1(13); chk("EXP 2", X(), 7.389056f, 1e-4f);
    R(); D("2"); P1(14); chk("10^2", X(), 100, 1e-4f);
    R(); D("4"); P1(12); chk("4^2", X(), 16, 1e-5f);
    R(); D("4"); P1(11); chk("1/4", X(), 0.25f, 1e-6f);
    R(); D("0"); P1(11); chk_true("1/0 err", forth_err_flag()); chk("1/0 X kept", X(), 0, 0);
    R(); D("2"); P1(8); chk_true("ASIN 2 domain err", forth_err_flag()); chk("ASIN err X kept", X(), 2, 0);
    R(); D("0.5"); P1(8); chk("ASIN 0.5", X(), 30, 1e-4f);
    R(); D("1"); P1(7); chk_true("DRG -> RAD", math_get_angle() == ANG_RAD);
    P0(18); D("1.5708"); P1(4); chk("SIN(pi/2) RAD", X(), 1, 1e-3f);

    /* Page 2 栈操作 */
    R(); D("1"); P0(18); D("2"); P2(1); chk("SWAP X", X(), 1, 0); chk("SWAP Y", Y(), 2, 0);
    R(); D("1"); P0(18); D("2"); P0(18); D("3"); P2(2); chk("DROP X", X(), 2, 0); chk("DROP Y", Y(), 1, 0);
    R(); D("1"); P0(18); D("2"); P0(18); D("3"); P0(18); D("4"); P2(3);
    chk("ROLL X", X(), 3, 0); chk("ROLL Y", Y(), 2, 0); chk("ROLL Z", Z(), 1, 0); chk("ROLL T", T(), 4, 0);
    R(); D("5"); P0(18); D("6"); P0(18); D("3"); P2(4); chk("CLX X", X(), 0, 0); chk("CLX Y", Y(), 5, 0);
    R(); D("5"); P0(18); D("3"); P2(5); chk("CLST X", X(), 0, 0); chk("CLST Y", Y(), 0, 0);
    R(); D("3.75"); P2(6); chk("INT 3.75", X(), 3, 0);
    R(); D("3.75"); P2(7); chk("FRAC 3.75", X(), 0.75f, 1e-6f);
    R(); D("5"); P0(2); P2(8); chk("ABS -5", X(), 5, 0);
    R(); D("5"); P2(9); chk("5!", X(), 120, 0);
    R(); D("35"); P2(9); chk_true("35! overflow err", forth_err_flag());

    printf("\n%d checks, %d failures\n", count, fails);
    return fails != 0;
}
