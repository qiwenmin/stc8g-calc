#include "compat.h"

#include <stc15.h>
#include <stdint.h>

// 发送繁忙标志
static volatile uint8_t busy = 0;

// ==== 串口缓冲区 ====
#define RX_BUF_SIZE 4
static volatile unsigned char rx_buffer[RX_BUF_SIZE];
static volatile unsigned char rx_head = 0;
static volatile unsigned char rx_tail = 0;

// UART初始化（9600bps，使用定时器1）
void uart_init(void) {
    SCON = 0x50;		//8 bits and variable baudrate
	AUXR |= 0x40;		//Timer clock is 1T mode
	AUXR &= 0xFE;		//UART 1 use Timer1 as baudrate generator
	TMOD &= 0x0F;		//Set timer work mode
	TL1 = 0xE0;			//Initial timer value
	TH1 = 0xFE;			//Initial timer value
	ET1 = 0;			//Disable Timer%d interrupt
	TR1 = 1;			//Timer1 start run
    ES   = 1;			//Enable UART1 interrupt
}

// 发送一个字节
void uart_send(unsigned char dat) {
    while (busy) ;

    busy = 1;
    SBUF = dat;
}

// 发送字符串
void uart_send_string(char *str) {
    while (*str) {
        uart_send(*str++);
    }
}

// 串口中断服务程序
void uart_isr(void) __interrupt(4)
{
    if (TI) {
        TI = 0;
        busy = 0;
    }

    if (RI) {
        RI = 0;
        unsigned char data = SBUF;

        // 写入环形缓冲区
        unsigned char next_head = (rx_head + 1) & (RX_BUF_SIZE - 1);
        if (next_head != rx_tail) { // 缓冲区未满
            rx_buffer[rx_head] = data;
            rx_head = next_head;
        }
        // 如果 next_head == rx_tail，缓冲区满（此处默认丢弃新数据）
    }
}

// ==== 从缓冲区读取一个字节 ====
int8_t uart_available(void) {
    return rx_head != rx_tail;
}

unsigned char uart_read(void) {
    unsigned char data = 0;
    if (rx_head != rx_tail) {
        data = rx_buffer[rx_tail];
        rx_tail = (rx_tail + 1) & (RX_BUF_SIZE - 1);
    }
    return data;
}
