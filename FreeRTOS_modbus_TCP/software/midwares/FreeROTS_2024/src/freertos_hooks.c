#include "FreeRTOS.h"
#include "task.h"
#include "stm32f1xx.h"
#include <string.h>   // strncpy
#include <stdio.h>    // printf：malloc 失败钩子里打印剩余堆

extern void BKP_Crash_Set(uint16_t code, const char *name, uint32_t detail);

#if configUSE_MALLOC_FAILED_HOOK
void vApplicationMallocFailedHook(void)
{
    /* pvPortMalloc 分配失败时进入这里。
     * 复位前先把剩余堆打出来，一条日志就能分清是哪一类问题：
     *   free 接近 0  → 堆真的被吃光了（任务栈/队列开太多，要减小或加大 configTOTAL_HEAP_SIZE）
     *   free 还有几 KB → 空闲块链表被越界写踩坏了（某个数组写飞/野指针，要查越界） */
    printf("[MALLOC FAIL] free=%u B task=%s\r\n",
           (unsigned)xPortGetFreeHeapSize(),
           pcTaskGetName(NULL));
    BKP_Crash_Set(2u, "malloc", (uint32_t)xPortGetFreeHeapSize());
    NVIC_SystemReset();
    taskDISABLE_INTERRUPTS();
    // for (;;);
    while (1)
    {
    }
}
#endif // 新增

#if configCHECK_FOR_STACK_OVERFLOW
// 定义一个全局变量，用于保存溢出任务的名字（方便重启后查看）
volatile char g_overflow_task_name[16] = {0};
volatile uint16_t g_stack_overflow_flag = 0;

// void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
// {
//     /* 任务栈溢出时进入这里 */
//     (void)xTask;
//     (void)pcTaskName;
//     taskDISABLE_INTERRUPTS();// 禁用中断，防止中断处理程序导致栈溢出
//     while (1)
//     {
//     }
// }

/**
 * @brief FreeRTOS 栈溢出钩子函数
 * @param xTask 发生溢出的任务句柄
 * @param pcTaskName 发生溢出的任务名称
 */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    // 1. 【极其重要】立即关闭全局中断！
    // 因为此时系统内存可能已经混乱，必须立刻停止一切运行，防止故障扩大
    BKP_Crash_Set(1u, pcTaskName, 0u);
    NVIC_SystemReset();
    __disable_irq();

    // 2. 记录是哪个任务溢出了（拷贝任务名）
    // 注意：这里不能用 printf 或 Log_Printf，因为栈已经崩了，打印函数可能也会崩溃
    strncpy((char *)g_overflow_task_name, pcTaskName, 15);
    g_stack_overflow_flag = 0xDEAD; // 设置一个魔术字，标记发生过溢出

    // 3. 点亮故障灯（直接操作寄存器，不要调用 HAL 库函数，因为 HAL 库可能依赖被破坏的栈）
    // 假设你的故障灯是 PC13，低电平点亮（请根据实际硬件修改）
    // GPIOC->ODR &= ~(1 << 13);

    // 4. 死循环等待看门狗复位，或者直接触发软件复位
    // 在工控设备中，栈溢出通常意味着程序逻辑已经失控，重启是最安全的恢复方式
    while (1)
    {
        // 可以在这里加一个空循环，让独立看门狗（IWDG）在几秒后触发硬件复位
        // 或者直接调用 NVIC_SystemReset();
    }
}

/**
 * @brief 栈溢出标志位检查函数
 * @details 检查栈溢出标志位是否被设置，若被设置则打印溢出任务名并清除标志位
 */
void stack_overflow_flag(void)
{
    if (g_stack_overflow_flag == 0xDEAD)// 栈溢出标志位被设置
    {
        // 通过 LCD 或 串口 打印出上次是哪个任务溢出了
        // 例如：debug_printf("上次系统因任务 [%s] 栈溢出而重启！\r\n", g_overflow_task_name);

        // 显示完毕后，清除标志位
        g_stack_overflow_flag = 0;
    }
}
#endif // 新增
