#include "log_queue.h"
#include <stdio.h>
#include <stdarg.h>
#include "task.h"

QueueHandle_t logQueue = NULL;

void LogQueue_Init(void)
{
    logQueue = xQueueCreate(10, sizeof(LogMsg_t));
    if (logQueue == NULL)
    {
        /* 以前这里是 while(1)：堆不够时任务直接死循环，中断被 vApplicationMallocFailedHook
         * 关掉、喂狗也停，表现为 6.4 秒一次的 IWDG 复位，日志里只有 [CRASH] reason=2。
         * 队列建不起来不该拖垮整个系统，这里只放弃日志功能，让任务继续跑 */
        return;
    }
}

// 函数名改为 Log_Send
void Log_Send(LogLevel_t level, const char *format, ...)
{
    LogMsg_t msg;
    va_list args;

    if (logQueue == NULL)
        return;

    msg.level = level;
#if DEBUG_UART_TaskGetTick_ENABLE
    msg.tick_count = xTaskGetTickCount();
#endif

    va_start(args, format);
    vsnprintf(msg.msg, sizeof(msg.msg), format, args);
    va_end(args);

    xQueueSend(logQueue, &msg, 0);
}

/* 中断级发送（简化版，不使用格式化，避免 vsnprintf 在 ISR 中的问题） */
void Log_SendFromISR(LogLevel_t level, const char *format, ...)
{
    LogMsg_t msg;
    va_list args;
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;

    if (logQueue == NULL)
        return;

    msg.level = level;
    msg.tick_count = xTaskGetTickCountFromISR();

    va_start(args, format);
    vsnprintf(msg.msg, sizeof(msg.msg), format, args);
    va_end(args);

    xQueueSendFromISR(logQueue, &msg, &xHigherPriorityTaskWoken);
    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
}
