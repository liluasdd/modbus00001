#ifndef __SYS_H__
#define __SYS_H__

#include "stm32f1xx.h"
// #include "main.h"

#define BITBAND(addr, bitnum) ((addr & 0xF0000000) + 0x2000000 + ((addr & 0xFFFFF) << 5) + (bitnum << 2))
#define MEM_ADDR(addr) *((volatile unsigned long *)(addr))
#define BIT_ADDR(addr, bitnum) MEM_ADDR(BITBAND(addr, bitnum))
// IO口地址映射
#define GPIOA_ODR_Addr (GPIOA_BASE + 12)     // 0x4001080C
#define GPIOA_IDR_Addr    (GPIOA_BASE+8)  // 0x40010808 输入地址
#define PAout(n) BIT_ADDR(GPIOA_ODR_Addr, n) // 输出
#define PAin(n) BIT_ADDR(GPIOA_IDR_Addr, n)  // 输入


void stm32_clock_init(uint32_t plln); /* 初始化时钟 */

#endif
