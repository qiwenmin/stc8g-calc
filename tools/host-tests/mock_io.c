#include "io.h"
uint8_t cap_buf[8];
void io_display_clear(void) { int i; for (i = 0; i < 8; i++) cap_buf[i] = 0; }
void io_display_put_char(uint8_t pos, uint8_t ch) { cap_buf[pos & 7] = ch; }
void io_display_put_dot(uint8_t pos, uint8_t dot) {
    if (dot) cap_buf[pos & 7] |= 0x80; else cap_buf[pos & 7] &= 0x7F;
}
void io_display_update(void) { }
