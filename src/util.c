#include "util.h"

// TODO 不是很准确，需要重构一下。
void delay_us(uint16_t us) {
    while (us--) {
        __asm__("nop");
        __asm__("nop");
        __asm__("nop");
        __asm__("nop");
    }
}

// TODO 可以用系统tick来重写
void delay_100ms(void) { //@11.0592MHz
	unsigned char i, j, k;

	__asm__("nop");
	i = 6;
	j = 157;
	k = 59;
	do {
		do {
			while (--k);
		} while (--j);
	} while (--i);
}

// TODO 可以用系统tick来重写
void delay_50ms(void) { //@11.0592MHz
	unsigned char i, j, k;

	i = 3;
	j = 207;
	k = 28;
	do {
		do {
			while (--k);
		} while (--j);
	} while (--i);
}
