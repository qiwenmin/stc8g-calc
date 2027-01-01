/* Hardware register storage for test_io.c; unused by firmware builds. */
#include <stdint.h>

volatile unsigned char P3, P3M0, P3M1, AUXR, IE2, T2L, T2H, EA;
volatile uint8_t P3_2, P3_3, P3_4, P3_5, P3_6, P3_7;

void delay_us(uint16_t us) {
    (void)us;
}
