/*
 * FreeModbus Libary: BARE Port
 * Copyright (C) 2006 Christian Walter <wolti@sil.at>
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * File: $Id$
 */

/* ----------------------- Modbus includes ----------------------------------*/
#include "mb.h"
#include "gpio.h"
#include "mbport.h"
/* ----------------------- FreeRTOS includes --------------------------------*/
#include "FreeRTOS.h"
#include "queue.h"

/* ----------------------- Variables ----------------------------------------*/
#if freertos_modbus_rtu
// 使用 FreeRTOS 队列替代原来的单变量
static QueueHandle_t xEventQueue;
#endif
#if freertos_modbus_tcp
static QueueHandle_t xEventQueue = NULL;
// static eMBEventType eQueuedEvent;
// static BOOL xEventInQueue;
#endif
#if freertos_canopen

#endif
/* ----------------------- Start implementation -----------------------------*/

// 事件队列初始化
BOOL xMBPortEventInit(void)
{
#if freertos_modbus_rtu
    // 创建深度为 6 的事件队列，大小为 eMBEventType 的大小
    xEventQueue = xQueueCreate(6, sizeof(eMBEventType));
    if (xEventQueue != NULL)
    {
        return TRUE;
    }
    return FALSE;
#endif
#if freertos_modbus_tcp
    if (xEventQueue == NULL)
    {
        xEventQueue = xQueueCreate(4, sizeof(eMBEventType));
    }
    return (xEventQueue != NULL) ? TRUE : FALSE;

    // xEventInQueue = FALSE; /* 初始化事件队列为空 */
    // return TRUE;
#endif
}

// 事件队列发送事件
BOOL xMBPortEventPost(eMBEventType eEvent)
{
#if freertos_modbus_rtu
    // 判断是否在中断上下文中
    if (xPortIsInsideInterrupt())
    {
        BaseType_t xHigherPriorityTaskWoken = pdFALSE;

        // 在 ISR 中使用 FromISR 版本的 API
        xQueueSendFromISR(xEventQueue, &eEvent, &xHigherPriorityTaskWoken);

        // 如果发送事件唤醒了更高优先级的任务，退出中断时需要进行任务切换
        portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
    }
    else
    {
        // 在任务上下文中，使用普通版 API，不阻塞等待（超时为0）
        xQueueSend(xEventQueue, &eEvent, 0);
    }

    return TRUE;
#endif
#if freertos_modbus_tcp
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;
    BaseType_t xResult;
    // 判断是否在中断中（W5500的SPI中断或定时器可能会触发）
    if (xPortIsInsideInterrupt())
    {
        xResult = xQueueSendFromISR(xEventQueue, &eEvent, &xHigherPriorityTaskWoken);
        portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
    }
    else
    {
        // 任务上下文中，超时设为0，绝不阻塞
        xResult = xQueueSend(xEventQueue, &eEvent, 0);
    }
    return (xResult == pdPASS) ? TRUE : FALSE;

    // xEventInQueue = TRUE;
    // eQueuedEvent = eEvent;
    // // 事件队列发送事件
    // if (eEvent == EV_EXECUTE) // 执行事件
    // {
    //     // 通知任务执行事件
    //     // xTaskNotify(xMBTaskHandle, (uint32_t)eEvent, eSetValueWithOverwrite);
    // }
    // else if (eEvent == EV_FRAME_RECEIVED) // 帧接收事件
    // {
    //     // BaseType_t xHigherPriorityTaskWoken;
    //     // BaseType_t sendStatus;
    //     // sendStatus = xTaskNotifyFromISR(xMBTaskHandle, (uint32_t)eEvent, &xHigherPriorityTaskWoken);
    //     // portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
    // }
    // return TRUE;
#endif
}
// 事件队列获取事件
BOOL xMBPortEventGet(eMBEventType *eEvent)
{
#if freertos_modbus_rtu
    // 阻塞等待事件，如果队列为空，当前任务会被挂起（让出 CPU）
    // portMAX_DELAY 表示无限等待，直到有事件到来
    if (xQueueReceive(xEventQueue, eEvent, portMAX_DELAY) == pdTRUE)
    // 超时等待事件，如果队列为空，当前任务会被挂起（让出 CPU）  //会导致通讯异常
    // if (xQueueReceive(xEventQueue, &eEvent, pdMS_TO_TICKS(TASK_WAIT_TIMEOUT_MS)) == pdTRUE)
    {
        // Log_Printf("eEvent:%d\r\n",
        //    *eEvent);
        return TRUE;
    }
    return FALSE;
#endif
#if freertos_modbus_tcp
    return (xQueueReceive(xEventQueue, eEvent, 0) == pdPASS) ? TRUE : FALSE;
    // BOOL xEventHappened = FALSE;
    // if (xEventInQueue)
    // {
    //     *eEvent = eQueuedEvent;
    //     xEventInQueue = FALSE;
    //     xEventHappened = TRUE;
    // }
    // return xEventHappened;
#endif
#if freertos_canopen

#endif
}
