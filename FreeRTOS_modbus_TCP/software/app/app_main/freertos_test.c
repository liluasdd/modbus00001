#include "FreeRTOS.h"
#include "task.h"
#include "main.h"
#include "key.h"
#include "freertos_test.h"
#include "log_queue.h"
// #include "queue.h"
#include "porttcp.h"
#include <string.h> // ← 提供 strlen
#include "touch.h"
#include "APP_FLASH.h"
#include "gpio.h"
#include "app_w25q128.h"
/* ----------------------- added content 新加 ----------------------------------*/
#include "modbus_diag.h"

extern BOOL xMBTCPPortPollRequest(void);
extern UART_HandleTypeDef huart1;

TaskHandle_t task1_handle;
TaskHandle_t task2_handle;
TaskHandle_t task3_handle;

QueueHandle_t queue;

char str_stack_high[10] = {0};
// 任务心跳时间戳数组
uint32_t task_heartbeat[TASK_COUNT] = {0, 0, 0};
extern u8 s_tim_500ms;
u8 read_val = 0;
u8 Flash_have = 0;
uint8_t remote_mubiao_ip;
extern u8 led_num;
extern u8 w5500_ver;
extern SPI_HandleTypeDef g_w5500_spi;
extern u16 Count_num;
char task_info_buffer[30];

// 在文件顶部定义一个全局变量，方便在 Watch 窗口监视
uint32_t debug_state = 0;
uint32_t stack_hightask = 0;
uint32_t stack_high_min = 0xFFFFFFFF;

// 心跳监控与喂狗函数（建议放在主循环或100ms定时器中调用）
void Watchdog_Monitor(void)
{
    uint32_t current_tick = HAL_GetTick();
    uint8_t all_alive = 1;

    // if ((current_tick - task_heartbeat[0]) > 1000) // 检查任务1的心跳是否超时
    // {
    //     all_alive = 0; // 发现任务1心跳超时
    // }
    if ((current_tick - task_heartbeat[1]) > 1000) // 检查任务2的心跳是否超时
    {
        all_alive = 0; // 发现任务2心跳超时
    }
    // if ((current_tick - task_heartbeat[2]) > 1000) // 检查任务3的心跳是否超时
    // {
    //     all_alive = 0; // 发现任务3心跳超时
    // }

    // 只有所有任务都活着，才真正喂狗
    if (all_alive)
    {
        feed_watchdog();
    }
}

void task1(void *pvParams)
{
    //    eMBEnable(); /* 加这一行，协议栈使能，只调一次 main.c已调用 */
    while (1)
    {
        task_heartbeat[0] = HAL_GetTick(); // 更新心跳
#if freertos_modbus_rtu
        /* ← 新增：在任务上下文执行中断里请求的接收状态机复位（ISR 不能调临界区 API） */
        Modbus_ResetRx_Process();
        /* 发送超时故障处理 */
        eMBsend_Error();
        /* 轮询Modbus从站 */
        eMBPoll();
#endif
#if freertos_modbus_tcp
#if LWIP_TCP_KEEPALIVE // 开启TCP保活
                       /* 本工程用 W5500 硬件保活（porttcp.c 中 Sn_KPALVTR=2），
                        * 此宏为 lwIP 遗留配置，本工程未使用 lwIP，块内无需任何代码。 */
#endif
#if MB_TCP_ENABLED > 0
        xMBTCPPortPollRequest(); // 轮询TCP端口，处理数据接收和发送
#endif
        eMBPoll(); // 核心：轮询处理 Modbus TCP 请求和响应
#endif
        // #if freertos_canopen // 开启CANopen协议栈
        // #endif

        // stack_high_min = uxTaskGetStackHighWaterMark(NULL);// 获取任务栈高水位线，单位为字节

        vTaskDelay(pdMS_TO_TICKS(9)); // 9ms，轮询一次Modbus从站，处理数据交换
        // // /*周期延时：保证从 xLastWakeTime 开始，每隔 1000ms 唤醒一次*/
        // vTaskDelayUntil(&xLastWakeTime, pdMS_TO_TICKS(1000));
    }
}

// 以500ms频率闪烁LED2
void task2(void *pvParams)
{
    // BaseType_t ret = 0;
    // uint8_t num = 0;
    Flash_have = 1;
    LCD_Clear(BLACK); // 清屏
    ADC_DMA_scan();
    LogQueue_Init(); // 初始化日志队列
    // R_Flash_WB_tmp = 0xBB;
    while (1)
    {
        task_heartbeat[1] = HAL_GetTick(); // 更新心跳

        if (g_b_task_jtim == 1)
        {
            g_b_task_jtim = 0;
            // if (R_Task == 0)
            {
                TaskKey();
                Watchdog_Monitor();
                feed_watchdog(); // 喂狗
            }

            // a = KEY_R_ADD_SUB(&R_key_anxiaOpen, R_SetPower.ints, KEY_ADD, KEY_SUB, MaxPower, MinPower, bujin, 0, R_Key.LongCT);
            // if (a != R_SetPower.ints)
            // {
            //     R_SetPower.ints = a;
            // }
            if (g_b_1s_jtim == 1)
            {
                // xMBPortEventPost(EV_READY); // 塞入一个假事件
                g_b_1s_jtim = 0;
                // if (R_Task == 1)
                {
                    if (R_DisDuty == 0xFF) // 更新显示任务
                    {
                        R_DisDuty = 0;
                    }

                    Led_scan();
                    ADC_DMA_scan();
                    if (Count_num < 900)
                        Count_num++;
                    else
                        Count_num = 0;
                    read_val++;
                    if (read_val > 20)
                    {
                        if (Flash_have && Flash_have < 20)
                        {
                            Flash_have++;
                        }
                        else
                        {
                            Flash_have = 0;
                        }
                        read_val = 0;
                        // Log_Send(LOG_INFO, "BAT:%d", g_bat_v); // 发送给任务三，打印电池电压
                        Log_Send(LOG_INFO, "BAT:%d have:%d", g_bat_v, Flash_have); // 发送给任务三，打印电池电压
                        // BKP_Unlock_Save_CRC();
                        if (g_b_flash_have_req && !Flash_have)
                        {
                            Flash_have = 1;
                            g_b_flash_have_req = 0;
                            /*数据保存*/
                            g_save_params.tcp_ip[0] = 192u;
                            g_save_params.tcp_ip[1] = 168u;
                            g_save_params.tcp_ip[2] = 18u;
                            if (key_value1 == KEY_ADD && g_save_params.tcp_ip[3] > 10)
                            {
                                g_save_params.tcp_ip[3] -= 10u;
                            }
                            else if (key_value1 == KEY_SUB && g_save_params.tcp_ip[3] < 230)
                            {
                                g_save_params.tcp_ip[3] += 10u;
                            }
                            if (g_save_params.tcp_ip[3] == remote_mubiao_ip)
                            {
                                g_save_params.tcp_ip[3] = remote_mubiao_ip + 1;
                                if (remote_mubiao_ip > 250u)
                                {
                                    g_save_params.tcp_ip[3] = remote_mubiao_ip - 1;
                                }
                            }
                            else if (g_save_params.tcp_ip[3] < 2u)
                            {
                                g_save_params.tcp_ip[3] = 253u;
                                if (remote_mubiao_ip > 250u)
                                {
                                    g_save_params.tcp_ip[3] = remote_mubiao_ip - 1;
                                }
                            }
                            else if (g_save_params.tcp_ip[3] >= 253u)
                            {
                                g_save_params.tcp_ip[3] = 1u;
                                if (remote_mubiao_ip < 2u)
                                {
                                    g_save_params.tcp_ip[3] = remote_mubiao_ip + 1;
                                }
                            }

                            BKP_Unlock_Save_CRC();
                            W25Q_Bus_Lock();                       /* 与日志、OTA 等 Flash 访问互斥 */
                            PS_Result r = PS_Save(&g_save_params); /* 整包追加写：主区 + 备份区 */
                            W25Q_Bus_Unlock();

                            /*打印更新后的数据：从 Flash 回读校验，确认已持久化*/
                            {
                                SaveParams_t rb;
                                PS_Result lr;
                                W25Q_Bus_Lock();
                                lr = PS_Load(&rb); /* 读回最新一条记录 */
                                W25Q_Bus_Unlock();

                                if (lr == PS_OK || lr == PS_MIGRATED)
                                {
                                    /* 每次保存后打印一行最新地址，方便直接看出变化 */
                                    Log_Send(LOG_INFO, ">>> LATEST ADDR: %u.%u.%u.%u <<<",
                                             (unsigned)rb.tcp_ip[0], (unsigned)rb.tcp_ip[1],
                                             (unsigned)rb.tcp_ip[2], (unsigned)rb.tcp_ip[3]);

                                    Log_Send(LOG_INFO, "IP  : %u.%u.%u.%u",
                                             (unsigned)rb.tcp_ip[0], (unsigned)rb.tcp_ip[1],
                                             (unsigned)rb.tcp_ip[2], (unsigned)rb.tcp_ip[3]);
                                    Log_Send(LOG_INFO, "MASK: %u.%u.%u.%u GW: %u.%u.%u.%u",
                                             (unsigned)rb.subnet_mask[0], (unsigned)rb.subnet_mask[1],
                                             (unsigned)rb.subnet_mask[2], (unsigned)rb.subnet_mask[3],
                                             (unsigned)rb.gateway[0], (unsigned)rb.gateway[1],
                                             (unsigned)rb.gateway[2], (unsigned)rb.gateway[3]);
                                    Log_Send(LOG_INFO, "MAC : %02X:%02X:%02X:%02X:%02X:%02X PORT:%u",
                                             (unsigned)rb.mac_addr[0], (unsigned)rb.mac_addr[1],
                                             (unsigned)rb.mac_addr[2], (unsigned)rb.mac_addr[3],
                                             (unsigned)rb.mac_addr[4], (unsigned)rb.mac_addr[5],
                                             (unsigned)rb.tcp_port);
                                }
                                else
                                {
                                    Log_Send(LOG_ERROR, "PS load back FAIL r=%d", (int)lr);
                                }
                                /*打印保存结果*/
                                if (r == PS_OK)
                                {
                                    uint32_t addr = 0u, seq = 0u;
                                    uint8_t zone = 0u;
                                    PS_GetActiveInfo(&addr, &seq, &zone); // 获取当前活动记录的地址、序号和备份区
                                    Log_Send(LOG_INFO, "PS save OK seq=%lu zone=%s addr=0x%06lX",
                                             (unsigned long)seq, zone ? "bak" : "main",
                                             (unsigned long)addr);
                                }
                                else
                                {
                                    Log_Send(LOG_ERROR, "PS save FAIL r=%d", (int)r);
                                }
                            }
                        }

#if W25Q_ENABLE_SELF_TEST
                        {
                            static bool s_w25q_tested = false; // 存储测试只跑一次，避免反复擦写
                            if (!s_w25q_tested)
                            {
                                s_w25q_tested = true;
                                W25Q128_Test_Run(); // TC1~TC7，结果见串口
                            }
                        }
#endif
                    }
                }
                // if (R_Task == 2)
                {
                    u16_to_4digits(str_stack_high, Count_num, 0);
                    Show_Str(5, 30, (u8 *)str_stack_high, 16, 0);
                    u16_to_4digits(str_stack_high, w5500_ver, 0);
                    Show_Str(50, 30, (u8 *)str_stack_high, 16, 0);
                }
                if (R_DisDuty < 0XF0)
                {
                    R_DisDuty++;
                }

                vDiag_Uptime_Update();
                Params_PollFactoryReset(); /* 检测恢复出厂请求标志，置 1 时执行并清零 */
            }

            if (R_key_anxiaOpen == 1)
            {
                led_num = 0;
            }
            if (R_key_anxiaOpen == 2)
            {
                led_num = 1;
            }

            if (R_Task < 0xF0) // 任务循环
                R_Task++;
            key_value1 = 0;
        }

        vTaskDelay(pdMS_TO_TICKS(9));
    }
}

#if SYS_MONITOR_ENABLE

void task3(void *pvParams)
{
#if DEBUG_UART_ENABLE
    TaskStatus_t info;
    TickType_t lastWakeTime = xTaskGetTickCount(); /* 记录起点 */

#endif
    LogMsg_t msg;
    const char *level_str[] = {"DEBUG", "INFO", "WARN", "ERROR"};

    while (1)
    {
        task_heartbeat[2] = HAL_GetTick(); // 更新心跳

#if Flash_ENABLE == 0
        if (xQueueReceive(eepromQueue, &temp_params, pdMS_TO_TICKS(5)) == pdTRUE)
        {
            if (AT24C64_WriteBuffer(0x0000, (uint8_t *)&temp_params, sizeof(SaveParams_t)))
            {
                // 写入成功（可选：加个打印，但不建议太频繁）
            }
            else
            {
                // 写入失败（处理错误）
                // 注意：失败时数据已经出队了，如果要重试，需要重新入队
            }
            continue; // 处理完 EEPROM，直接进入下一轮循环，避免影响后续打印
        }
#endif

#if DEBUG_UART_ENABLE
        vTaskDelay(pdMS_TO_TICKS(500)); /* 500ms，查一下Modbus任务的状态和栈水位 */

        /* 查 Modbus 任务的状态和栈水位 */
        vTaskGetInfo(task1_handle, &info, pdTRUE, eInvalid);

        Log_Printf("[DBG] Modbus: state=%s prio=%lu words\r\n",
                   task_state_str(info.eCurrentState),
                   (unsigned long)info.uxCurrentPriority);

        /* 查系统剩余堆，仪表跑久了最怕堆泄漏 */
        Log_Printf("[DBG] free_heap=%u bytes\r\n",
                   (unsigned)xPortGetFreeHeapSize());
#endif

#if DEBUG_UART_LOG_ENABLE
        // 从日志队列中获取日志消息，死等500ms // 会导致通讯异常，不合适
        // if (xQueueReceive(logQueue, &msg, pdMS_TO_TICKS(TASK_WAIT_TIMEOUT_MS)) == pdTRUE)
        if (xQueueReceive(logQueue, &msg, portMAX_DELAY) == pdPASS) // 从队列中获取日志消息
        {
#if DEBUG_UART_TaskGetTick_ENABLE // 打印时间戳
            Log_Printf("[%lu][%s] %s\r\n",
                       msg.tick_count, level_str[msg.level], msg.msg);
#else
            Log_Printf("[%s] %s\r\n", level_str[msg.level], msg.msg);
#endif
        }
        vTaskDelay(pdMS_TO_TICKS(9));
#endif

        // vTaskDelayUntil(&lastWakeTime, period);
    }
}
#endif

void vHeartbeatTask(void *pvParameters)
{
    /* 任务内部变量 */
    TickType_t xLastWakeTime;

    /* 初始化最后一次唤醒时间，确保周期准确 */
    xLastWakeTime = xTaskGetTickCount();

    for (;;)
    {

        Watchdog_Monitor(); // 监控看门狗状态

        /* 3. 阻塞延时 500ms，让出 CPU 给其他任务
              使用 vTaskDelayUntil 可以保证严格的 500ms 周期，
              不会因为任务执行时间的波动而累积误差 */
        vTaskDelayUntil(&xLastWakeTime, pdMS_TO_TICKS(500));
    }
}

void freertos_test(void)
{
    // queue = xQueueCreate(1, sizeof(ADC_Msg_t)); /* 长度必须是 1 */
    // xQueueOverwrite(queue, &msg);               /* 覆盖旧值，永不失败 */
    // queue = xQueueCreate(3, sizeof(uint8_t));   // 创建消息队列queue
    // if (queue != NULL)
    //     debug_printf("消息队列queue创建成功！\r\n");
    // else
    //     debug_printf("消息队列queue创建失败！\r\n");

    xTaskCreate(task1,          // 任务函数指针
                "task1",        // 任务名称
                128 * 6,        // 任务堆栈大小
                NULL,           // 传入任务函数的参数
                4,              // 任务优先级
                &task1_handle); // 任务句柄

    xTaskCreate(task2,          // 任务函数指针
                "task2",        // 任务名称
                128 * 4,        // 任务堆栈大小
                NULL,           // 传入任务函数的参数
                3,              // 任务优先级
                &task2_handle); // 任务句柄

    xTaskCreate(task3,          // 任务函数指针
                "task3",        // 任务名称
                128 * 4,        // 任务堆栈大小
                NULL,           // 传入任务函数的参数
                2,              // 任务优先级
                &task3_handle); // 任务句柄

    xTaskCreate(vHeartbeatTask,
                "HeartbeatTask",
                128,
                NULL,
                tskIDLE_PRIORITY + 1,
                NULL);
}
