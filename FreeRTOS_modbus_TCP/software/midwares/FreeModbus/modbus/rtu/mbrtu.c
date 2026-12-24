/*
 * FreeModbus Libary: A portable Modbus implementation for Modbus ASCII/RTU.
 * Copyright (c) 2006-2018 Christian Walter <cwalter@embedded-solutions.at>
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. The name of the author may not be used to endorse or promote products
 *    derived from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 *
 */

/* ----------------------- System includes ----------------------------------*/
#include "stdlib.h"
#include "string.h"

/* ----------------------- Platform includes --------------------------------*/
#include "port.h"
#include "main.h"

/* ----------------------- Modbus includes ----------------------------------*/
#include "mb.h"
#include "mbrtu.h"
#include "mbframe.h"

#include "mbcrc.h"
#include "mbport.h"

/* ----------------------- Defines ------------------------------------------*/
#define MB_SER_PDU_SIZE_MIN 4                                             /*!< Minimum size of a Modbus RTU frame. */
#define MB_SER_PDU_SIZE_MAX 256                                           /*!< Maximum size of a Modbus RTU frame. */
#define MB_SER_PDU_SIZE_CRC 2                                             /*!< Size of CRC field in PDU. */
#define MB_SER_PDU_ADDR_OFF 0 /*!< Offset of slave address in Ser-PDU. */ /* 从站地址偏移量（0）  */
#define MB_SER_PDU_PDU_OFF 1 /*!< Offset of Modbus-PDU in Ser-PDU. */     /* Modbus数据偏移量 */
ULONG usTimerT15_50us;
ULONG usTimerT35_50us;
// extern ULONG eCurrentTimerState;

/* ----------------------- Type definitions ---------------------------------*/
typedef enum
{
    STATE_RX_INIT, /*!< Receiver is in initial state. */
    STATE_RX_IDLE, /*!< Receiver is in idle state. */
    STATE_RX_RCV,  /*!< Frame is beeing received. */
    STATE_RX_ERROR /*!< If the frame is invalid. */
} eMBRcvState;

typedef enum
{
    STATE_TX_IDLE, /*!< Transmitter is in idle state. */
    STATE_TX_XMIT  /*!< Transmitter is in transfer state. */
} eMBSndState;

/* ----------------------- Static variables ---------------------------------*/
static volatile eMBSndState eSndState;
static volatile eMBRcvState eRcvState;

volatile UCHAR ucRTUBuf[MB_SER_PDU_SIZE_MAX];

static volatile UCHAR *pucSndBufferCur; // 发送缓冲区当前指针
static volatile USHORT usSndBufferCount;

// static volatile USHORT usRcvBufferPos;
volatile USHORT usRcvBufferPos;

/* ----------------------- Start implementation -----------------------------*/

// Modbus RTU ?????
eMBErrorCode
eMBRTUInit(UCHAR ucSlaveAddress, UCHAR ucPort, ULONG ulBaudRate, eMBParity eParity)
{
    eMBErrorCode eStatus = MB_ENOERR;
    //    ULONG usTimerT35_50us;
    //    ULONG usTimerT15_50us;
    (void)ucSlaveAddress;
    ENTER_CRITICAL_SECTION(); // Modbus协议栈初始化临界区

    /* Modbus RTU uses 8 Databits. */
    if (xMBPortSerialInit(ucPort, ulBaudRate, 8, eParity) != TRUE)
    {
        eStatus = MB_EPORTERR;
    }
    else
    {
/* If baudrate > 19200 then we should use the fixed timer values
 * t35 = 1750us. Otherwise t35 must be 3.5 times the character time.
 */
#if freertos_modbus == 0
        if (ulBaudRate > 19200)
        {
            usTimerT15_50us = 15; // 750us
            usTimerT35_50us = 35; // 1750us
        }
        else
        {
            // /* 公式 */
            usTimerT35_50us = (7UL * 10000000UL) / (2UL * ulBaudRate);
            usTimerT15_50us = (3UL * 10000000UL) / (2UL * ulBaudRate);
        }

        eCurrentTimerState = usTimerT15_50us;
        if (xMBPortTimersInit((USHORT)eCurrentTimerState) != TRUE) // 初始化定时器
        {
            eStatus = MB_EPORTERR;
        }
#else
        if (ulBaudRate > 19200)
        {
            usTimerT35_50us = 35; // 1750us
        }
        else
        {
            /*  usTimerT15_50us = (3UL * 10000000UL) / (2UL * ulBaudRate);*/
            usTimerT35_50us = (7UL * 10000000UL) / (2UL * ulBaudRate);
        }
        if (xMBPortTimersInit((USHORT)usTimerT35_50us) != TRUE) // 初始化定时器
        {
            eStatus = MB_EPORTERR;
        }
#endif
        // if (xMBPortT15Init((USHORT)usTimerT15_50us) != TRUE) // 初始化定时器
        // {
        //     eStatus = MB_EPORTERR;
        // }
    }
    EXIT_CRITICAL_SECTION(); // Modbus协议栈初始化临界区退出

    return eStatus;
}

// Modbus RTU 启动
void eMBRTUStart(void)
{
    ENTER_CRITICAL_SECTION(); // Modbus协议栈启动临界区
    /* Initially the receiver is in the state STATE_RX_INIT. we start
     * the timer and if no character is received within t3.5 we change
     * to STATE_RX_IDLE. This makes sure that we delay startup of the
     * modbus protocol stack until the bus is free.
     */
    eRcvState = STATE_RX_INIT;        // Modbus协议栈启动状态为初始状态
    vMBPortSerialEnable(TRUE, FALSE); // 启用串口接收中断
    vMBPortTimersEnable();            // 启用定时器

    EXIT_CRITICAL_SECTION(); // Modbus协议栈启动临界区退出
}

// Modbus RTU 停止
void eMBRTUStop(void)
{
    ENTER_CRITICAL_SECTION();
    vMBPortSerialEnable(FALSE, FALSE);
    vMBPortTimersDisable();
    EXIT_CRITICAL_SECTION();
}

/* Modbus RTU 接收
 * @param pucRcvAddress 从站地址
 * @param pucFrame Modbus PDU的起始地址
 * @param pusLength Modbus PDU的长度
 * @return eMBErrorCode 接收状态
 */
eMBErrorCode
eMBRTUReceive(UCHAR *pucRcvAddress, UCHAR **pucFrame, USHORT *pusLength)
{
    BOOL xFrameReceived = FALSE;
    eMBErrorCode eStatus = MB_ENOERR;

    ENTER_CRITICAL_SECTION();                     // Modbus协议栈接收临界区
    assert(usRcvBufferPos < MB_SER_PDU_SIZE_MAX); // 检查接收缓冲区是否已满

    /* Length and CRC check */ // 检查接收缓冲区位置是否大于最小长度且CRC校验是否通过
    if ((usRcvBufferPos >= MB_SER_PDU_SIZE_MIN) && (usMBCRC16((UCHAR *)ucRTUBuf, usRcvBufferPos) == 0))
    {
        /* Save the address field. All frames are passed to the upper layed
         * and the decision if a frame is used is done there.
         */
        *pucRcvAddress = ucRTUBuf[MB_SER_PDU_ADDR_OFF]; // 保存从站地址

        /* Total length of Modbus-PDU is Modbus-Serial-Line-PDU minus
         * size of address field and CRC checksum.
         */
        // 总长度 = 接收缓冲区位置 - 数据偏移量 - CRC长度
        *pusLength = (USHORT)(usRcvBufferPos - MB_SER_PDU_PDU_OFF - MB_SER_PDU_SIZE_CRC);

        /* Return the start of the Modbus PDU to the caller. */
        *pucFrame = (UCHAR *)&ucRTUBuf[MB_SER_PDU_PDU_OFF]; // 返回Modbus PDU的起始地址
        xFrameReceived = TRUE;
    }
    else
    {
        eStatus = MB_EIO;
    }

    EXIT_CRITICAL_SECTION(); // Modbus协议栈接收临界区退出
    // Log_Printf("eStatus:%d\r\n",
    //            eStatus);

    return eStatus;
}

extern volatile u8 g_485_send_tim;
/* Modbus RTU 发送
 * @param ucSlaveAddress 从站地址
 * @param pucFrame Modbus PDU的起始地址
 * @param usLength Modbus PDU的长度
 * @return eMBErrorCode 发送状态
 */
eMBErrorCode
eMBRTUSend(UCHAR ucSlaveAddress, const UCHAR *pucFrame, USHORT usLength)
{
    eMBErrorCode eStatus = MB_ENOERR;
    USHORT usCRC16;

    ENTER_CRITICAL_SECTION(); // Modbus协议栈发送临界区

    /* Check if the receiver is still in idle state. If not we where to
     * slow with processing the received frame and the master sent another
     * frame on the network. We have to abort sending the frame.
     */
    if (eRcvState == STATE_RX_IDLE) // 检查接收状态是否为闲状态
    {
        /* First byte before the Modbus-PDU is the slave address. */
        pucSndBufferCur = (UCHAR *)pucFrame - 1;
        usSndBufferCount = 1; // 发送缓冲区计数器初始化为1，因为第一个字节是从站地址

        /* Now copy the Modbus-PDU into the Modbus-Serial-Line-PDU. */
        pucSndBufferCur[MB_SER_PDU_ADDR_OFF] = ucSlaveAddress; // 复制从站地址到发送缓冲区
        usSndBufferCount += usLength;                          // 发送缓冲区计数器增加，将Modbus PDU的长度添加到计数器中

        /* Calculate CRC16 checksum for Modbus-Serial-Line-PDU. */
        usCRC16 = usMBCRC16((UCHAR *)pucSndBufferCur, usSndBufferCount); // 计算Modbus PDU的CRC16校验和
        ucRTUBuf[usSndBufferCount++] = (UCHAR)(usCRC16 & 0xFF);          // 发送缓冲区计数器增加，将低字节写入缓冲区
        ucRTUBuf[usSndBufferCount++] = (UCHAR)(usCRC16 >> 8);            // 发送缓冲区计数器增加，将高字节写入缓冲区

        /* Activate the transmitter. */
        eSndState = STATE_TX_XMIT;        // 发送状态机状态切换为发送状态
        vMBPortSerialEnable(FALSE, TRUE); // 启用串口发送中断
    }
    else
    {
        eStatus = MB_EIO; // 发送状态机状态切换为错误状态
    }
    EXIT_CRITICAL_SECTION(); // Modbus协议栈发送临界区退出
                             // Log_Printf("usCRC16:%d\r\n",
                             //        usCRC16);
    return eStatus;
}

// Modbus RTU 接收状态机
BOOL xMBRTUReceiveFSM(void)
{
    BOOL xTaskNeedSwitch = FALSE;
    UCHAR ucByte;

    assert(eSndState == STATE_TX_IDLE);

    // /* Always read the character. */ // 从串口接收一个字节
    // (void)xMBPortSerialGetByte((CHAR *)&ucByte);
    ucByte = (uint8_t)(huart2.Instance->DR); // 从串口接收一个字节（直接读寄存器速度快）

    switch (eRcvState) // Modbus协议栈接收状态机状态
    {
        /* If we have received a character in the init state we have to
         * wait until the frame is finished.
         */
    case STATE_RX_INIT:        // 接收状态机状态为初始化状态
        vMBPortTimersEnable(); // 启用定时器
        break;

        /* In the error state we wait until all characters in the
         * damaged frame are transmitted.
         */
    case STATE_RX_ERROR:           // 接收状态机状态为错误状态
        vMBPortTimersEnable();     // 启用定时器
        g_b_485_receive_Error = 1; // 接收错误标志置1
        break;

        /* In the idle state we wait for a new character. If a character
         * is received the t1.5 and t3.5 timers are started and the
         * receiver is in the state STATE_RX_RECEIVCE.
         */
    case STATE_RX_IDLE: // 接收状态机状态为空闲状态
        usRcvBufferPos = 0;
        ucRTUBuf[usRcvBufferPos++] = ucByte; // 接收缓冲区位置增加，将新字符写入缓冲区
        eRcvState = STATE_RX_RCV;            // 接收状态机状态切换为接收状态

        /* Enable t3.5 timers. */
        vMBPortTimersEnable(); // 启用定时器
        break;

        /* We are currently receiving a frame. Reset the timer after
         * every character received. If more than the maximum possible
         * number of bytes in a modbus frame is received the frame is
         * ignored.
         */
    case STATE_RX_RCV:                            // 接收状态机状态为接收状态
        if (usRcvBufferPos < MB_SER_PDU_SIZE_MAX) // 接收缓冲区位置小于最大长度
        {
            ucRTUBuf[usRcvBufferPos++] = ucByte; // 接收缓冲区位置增加，将新字符写入缓冲区
        }
        else
        {
            eRcvState = STATE_RX_ERROR; // 接收状态机状态切换为错误状态
        }
        vMBPortTimersEnable(); // 启用定时器
        break;
    }
    return xTaskNeedSwitch; // 是否需要切换任务
}

/*
 *Modbus RTU 发送状态机
 */
BOOL xMBRTUTransmitFSM(void)
{
    BOOL xNeedPoll = FALSE; // 是否需要轮询

    assert(eRcvState == STATE_RX_IDLE); // 接收状态机状态必须为空闲状态

    switch (eSndState) // 发送状态机状态
    {
        /* We should not get a transmitter event if the transmitter is in
         * idle state.  */
    case STATE_TX_IDLE: // 发送状态机状态为空闲状态
        /* enable receiver/disable transmitter. */
        vMBPortSerialEnable(TRUE, FALSE);
        break;

    case STATE_TX_XMIT: // 发送状态机状态为发送状态
        /* check if we are finished. */
        if (usSndBufferCount != 0) // 发送缓冲区计数器不为0
        {
            xMBPortSerialPutByte((CHAR)*pucSndBufferCur); // 发送一个字符
            pucSndBufferCur++;                            /* next byte in sendbuffer. */
            ;                                             // 发送下一个字符
            usSndBufferCount--;
        }
        else
        {
            xNeedPoll = xMBPortEventPost(EV_FRAME_SENT); // 发送完成，发送 EV_FRAME_SENT 事件
            vMBPortSerialEnable(TRUE, FALSE);            // 禁用发送器
            eSndState = STATE_TX_IDLE;                   // 发送状态机状态切换为空闲状态
        }
        break;
    }

    return xNeedPoll;
}

#if MB_RTU_ENABLED
extern u8 g_485_receive_Error_num;
// Modbus RTU 接收状态机定时器 T35 事件处理
BOOL xMBRTUTimerT35Expired(void)
{
    BOOL xNeedPoll = FALSE;

    switch (eRcvState)
    {
        /* Timer t35 expired. Startup phase is finished. */
    case STATE_RX_INIT:                         // 接收状态机状态为初始化状态
        xNeedPoll = xMBPortEventPost(EV_READY); //
        break;

        /* A frame was received and t35 expired. Notify the listener that
         * a new frame was received. */
    case STATE_RX_RCV:
        xNeedPoll = xMBPortEventPost(EV_FRAME_RECEIVED); // 接收完成，发送 EV_FRAME_RECEIVED 事件
        break;

        /* An error occured while receiving the frame. */
    case STATE_RX_ERROR:
        g_b_485_receive_Error = 0; // 超时结束此针，立即清除，不让标志残留到下一帧
        if (g_485_receive_Error_num < 255)
            g_485_receive_Error_num++;
        break;

        /* Function called in an illegal state. */
    default:
        assert((eRcvState == STATE_RX_INIT) ||
               (eRcvState == STATE_RX_RCV) || (eRcvState == STATE_RX_ERROR));
    }

    vMBPortTimersDisable();    // 禁用定时器
    eRcvState = STATE_RX_IDLE; // 接收状态机状态切换为空闲状态

    return xNeedPoll; // 是否需要轮询
}
#endif

void Modbus_ResetRx(void) // 重置接收状态机
{
    ENTER_CRITICAL_SECTION(); // 进入临界区
#if freertos_modbus_rtu_DE
    RS485_DE_LOW_OFF; // 二次强制拉低DE，避免一直占用主线
#endif
    eRcvState = STATE_RX_IDLE;                  // ① 接收状态机复位
    usRcvBufferPos = 0;                         // ② 接收缓冲区清零
    vMBPortTimersDisable();                     // ③ 关定时器
    eSndState = STATE_TX_IDLE;                  // ④ 发送状态机复位
    usSndBufferCount = 0;                       // ⑤ 发送缓冲区清零
    vMBPortSerialEnable(TRUE, FALSE);           // ⑥ 开RXNE + 关TXE + 开TC
    __HAL_UART_DISABLE_IT(&huart2, UART_IT_TC); // ← 再关一次，保险
    EXIT_CRITICAL_SECTION();                    // 退出临界区
}

/* ← 新增：中断里只置这个标志，真正的复位动作留给任务上下文执行
 *   原因：Modbus_ResetRx 内部调用了 taskENTER_CRITICAL()，而 taskENTER_CRITICAL
 *   是任务级 API，在中断服务函数里调用会触发 configASSERT 断言失败并死锁 */
static volatile BOOL g_b_modbus_resetRx_req = FALSE;

/* ← 新增：ISR 安全版，只置标志，不做任何临界区/耗时操作 */
void Modbus_ResetRx_Request(void)
{
    g_b_modbus_resetRx_req = TRUE;
}

/* ← 新增：任务上下文版，有请求才真正复位，没请求立即返回（无额外开销） */
void Modbus_ResetRx_Process(void)
{
    if (g_b_modbus_resetRx_req)
    {
        g_b_modbus_resetRx_req = FALSE;
        Modbus_ResetRx();
    }
}

/* 必须引入 FreeModbus 内部的变量声明，如果是在 mbrtu.c 本身加的，直接写即可 */
void vMBRTUReceiveBufferFlush(void)
{
    /* 1. 接收字节计数器清零：下次新数据从下标 0 开始存 */
    usRcvBufferPos = 0;

    /* 2. 接收状态机强制切回空闲状态：告诉协议栈，之前的半截帧我不要了 */
    eRcvState = STATE_RX_IDLE;
}

// extern uint8_t mb_box_idx;
// extern uint8_t mb_blackbox[10][3];
// void eMBBlackbox2(void)
// {
//     // 默默记录，耗时不到 1 微秒，完全不影响 T3.5
//     if (mb_box_idx < 20)
//     {
//         mb_blackbox[mb_box_idx][1] = (uint8_t)eRcvState; // 接收状态
//         mb_blackbox[mb_box_idx][2] = (uint8_t)eSndState; // 发送状态

//         Log_Printf("RcvState:%d | SndState:%d\r\n",
//                    eRcvState, eSndState);

//         mb_box_idx++;
//     }
// }
