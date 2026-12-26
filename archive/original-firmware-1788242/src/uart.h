#pragma once

void uart_init(void);
void uart_send(unsigned char dat);
void uart_send_string(char *str);
int8_t uart_available(void);
unsigned char uart_read(void);

void uart_isr(void) __interrupt(4);
