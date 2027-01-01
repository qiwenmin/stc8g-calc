/* Host-test stub for the SFRs used by io.c; target uses include/stc15.h. */
#pragma once
#include <stdint.h>

#define F_CPU 11059200UL
#undef __sbit
#define __sbit volatile uint8_t

__sfr P3;
__sfr P3M0;
__sfr P3M1;
__sfr AUXR;
__sfr IE2;
__sfr T2L;
__sfr T2H;
__sfr EA;

__sbit P3_2;
__sbit P3_3;
__sbit P3_4;
__sbit P3_5;
__sbit P3_6;
__sbit P3_7;
