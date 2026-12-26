#pragma once
#include <stdint.h>
#include <stdbool.h>
extern uint8_t cap_buf[8];
void io_display_clear(void);
void io_display_put_char(uint8_t pos, uint8_t ch);
void io_display_put_dot(uint8_t pos, uint8_t dot);
void io_display_update(void);
