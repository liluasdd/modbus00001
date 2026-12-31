#ifndef __USART_H__
#define __USART_H__

#include "stdio.h"
#include "sys.h"

#include <stdint.h> // 提供标准整型 uint8\_t/uint32\_t

#include "FreeRTOS.h"
#include "semphr.h" // 提供 SemaphoreHandle_t 类型

/* 错误代码 */
#define UART_EOK 0      /* 没有错误 */
#define UART_ERROR 1    /* 通用错误 */
#define UART_ETIMEOUT 2 /* 超时错误 */
#define UART_EINVAL 3   /* 参数错误 */

/* UART收发缓冲大小 */
#define UART1_RX_BUF_SIZE 256
#define UART1_TX_BUF_SIZE 64

#define debug_printf(format, args...) \
    do                                \
    {                                 \
        taskENTER_CRITICAL();         \
        printf(format, ##args);       \
        taskEXIT_CRITICAL();          \
    } while (0)

extern SemaphoreHandle_t g_spiMutex;    /* SPI 总线锁（Flash 用） */
extern SemaphoreHandle_t g_modbusMutex; /* Modbus RTU/TCP 共用锁 */
#if UART1_LOCK
extern SemaphoreHandle_t xLogMutex; /* UART1 打印锁 */
#endif

extern void uart1_init(uint32_t baudrate);      /* 串口初始化函数 */
extern void uart2_init(uint32_t baudrate);      /* 串口初始化函数 */
extern void Mutex_Init(void);                   /* 创建 g_spiMutex / g_modbusMutex / xLogMutex */
extern int Log_Printf(const char *format, ...); /* UART 打印函数 */

#endif
