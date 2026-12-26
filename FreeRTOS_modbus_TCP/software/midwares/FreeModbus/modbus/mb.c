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
#include "usertype.h"
#include "gpio.h"

#include "stdlib.h"
#include "string.h"

/* ----------------------- Platform includes --------------------------------*/
#include "port.h"

/* ----------------------- Modbus includes ----------------------------------*/
#include "mb.h"
#include "mbconfig.h"
#include "mbframe.h"
#include "mbproto.h"
#include "mbfunc.h"
/* ----------------------- added content 新加 ----------------------------------*/
#include "modbus_diag.h"

#include "mbport.h"
#if MB_RTU_ENABLED == 1
#include "mbrtu.h"
#endif
#if MB_ASCII_ENABLED == 1
#include "mbascii.h"
#endif
#if MB_TCP_ENABLED == 1
#include "mbtcp.h"
#endif

#ifndef MB_PORT_HAS_CLOSE
#define MB_PORT_HAS_CLOSE 0
#endif

/* ----------------------- Static variables ---------------------------------*/

static UCHAR ucMBAddress;
static eMBMode eMBCurrentMode;

/*
 * Modbus ??
 */
static enum {
    STATE_ENABLED,
    STATE_DISABLED,
    STATE_NOT_INITIALIZED
} eMBState = STATE_NOT_INITIALIZED;

/* Functions pointer which are initialized in eMBInit( ). Depending on the
 * mode (RTU or ASCII) the are set to the correct implementations.
 */
static peMBFrameSend peMBFrameSendCur;
static pvMBFrameStart pvMBFrameStartCur;
static pvMBFrameStop pvMBFrameStopCur;
static peMBFrameReceive peMBFrameReceiveCur;
static pvMBFrameClose pvMBFrameCloseCur;

/* Callback functions required by the porting layer. They are called when
 * an external event has happend which includes a timeout or the reception
 * or transmission of a character.
 */
BOOL (*pxMBFrameCBByteReceived)(void);
BOOL (*pxMBFrameCBTransmitterEmpty)(void);
BOOL (*pxMBPortCBTimerExpired)(void);

BOOL (*pxMBFrameCBReceiveFSMCur)(void);
BOOL (*pxMBFrameCBTransmitFSMCur)(void);

/* An array of Modbus functions handlers which associates Modbus function
 * codes with implementing functions.
 */
static xMBFunctionHandler xFuncHandlers[MB_FUNC_HANDLERS_MAX] = {
#if MB_FUNC_OTHER_REP_SLAVEID_ENABLED > 0
    {MB_FUNC_OTHER_REPORT_SLAVEID, eMBFuncReportSlaveID}, /*17,报告从站ID*/
#endif
#if MB_FUNC_READ_INPUT_ENABLED > 0
    {MB_FUNC_READ_INPUT_REGISTER, eMBFuncReadInputRegister}, /*04,读取输入寄存器*/
#endif
#if MB_FUNC_READ_HOLDING_ENABLED > 0
    {MB_FUNC_READ_HOLDING_REGISTER, eMBFuncReadHoldingRegister}, /*03,读取保持寄存器*/
#endif
#if MB_FUNC_WRITE_MULTIPLE_HOLDING_ENABLED > 0
    {MB_FUNC_WRITE_MULTIPLE_REGISTERS, eMBFuncWriteMultipleHoldingRegister}, /*16,写入多个保持寄存器*/
#endif
#if MB_FUNC_WRITE_HOLDING_ENABLED > 0
    {MB_FUNC_WRITE_REGISTER, eMBFuncWriteHoldingRegister}, /*06,写入保持寄存器*/
#endif
#if MB_FUNC_READWRITE_HOLDING_ENABLED > 0
    {MB_FUNC_READWRITE_MULTIPLE_REGISTERS, eMBFuncReadWriteMultipleHoldingRegister}, /*23,读取多个保持寄存器*/
#endif
#if MB_FUNC_READ_COILS_ENABLED > 0
    {MB_FUNC_READ_COILS, eMBFuncReadCoils}, /*01,读取线圈*/
#endif
#if MB_FUNC_WRITE_COIL_ENABLED > 0
    {MB_FUNC_WRITE_SINGLE_COIL, eMBFuncWriteCoil}, /*05,写入线圈*/
#endif
#if MB_FUNC_WRITE_MULTIPLE_COILS_ENABLED > 0
    {MB_FUNC_WRITE_MULTIPLE_COILS, eMBFuncWriteMultipleCoils}, /*15,写入多个线圈*/
#endif
#if MB_FUNC_READ_DISCRETE_INPUTS_ENABLED > 0
    {MB_FUNC_READ_DISCRETE_INPUTS, eMBFuncReadDiscreteInputs}, /*02,读取离散输入*/
#endif
#if MB_FUNC_DIAG_ENABLED > 0
    {MB_FUNC_DIAG_DIAGNOSTIC, eMBFuncDiagnostics}, /*08,诊断*/
#endif
};

/* ----------------------- Start implementation -----------------------------*/
/*
 * @brief  初始化Modbus协议栈
 * @param  eMode  Modbus模式
 * @param  ucSlaveAddress 从站地址
 * @param  ucPort 端口号
 * @param  ulBaudRate 波特率
 * @param  eParity 校验位
 * @retval eMBErrorCode 初始化状态
 */
eMBErrorCode
eMBInit(eMBMode eMode, UCHAR ucSlaveAddress, UCHAR ucPort, ULONG ulBaudRate, eMBParity eParity)
{
    eMBErrorCode eStatus = MB_ENOERR; // 初始化状态

    /* check preconditions */
    /* 检查从站地址是否有效 */
    if ((ucSlaveAddress == MB_ADDRESS_BROADCAST) ||
        (ucSlaveAddress < MB_ADDRESS_MIN) || (ucSlaveAddress > MB_ADDRESS_MAX))
    {
        eStatus = MB_EINVAL;
    }
    else // 从站地址有效时
    {
        ucMBAddress = ucSlaveAddress; // 设置从站地址

        switch (eMode) // 选择Modbus模式
        {
#if MB_RTU_ENABLED > 0
        case MB_RTU:
            pvMBFrameStartCur = eMBRTUStart;                             // 启用Modbus协议栈
            pvMBFrameStopCur = eMBRTUStop;                               // 停用Modbus协议栈
            peMBFrameSendCur = eMBRTUSend;                               // 发送Modbus数据
            peMBFrameReceiveCur = eMBRTUReceive;                         // 接收Modbus数据
            pvMBFrameCloseCur = MB_PORT_HAS_CLOSE ? vMBPortClose : NULL; // 关闭Modbus端口
            pxMBFrameCBByteReceived = xMBRTUReceiveFSM;                  // 接收Modbus数据状态机
            pxMBFrameCBTransmitterEmpty = xMBRTUTransmitFSM;             // 发送Modbus数据为空状态机
            pxMBPortCBTimerExpired = xMBRTUTimerT35Expired;              // 定时器超时回调函数

            eStatus = eMBRTUInit(ucMBAddress, ucPort, ulBaudRate, eParity); // 初始化Modbus协议栈
            break;
#endif
#if MB_ASCII_ENABLED > 0
        case MB_ASCII:
            pvMBFrameStartCur = eMBASCIIStart;
            pvMBFrameStopCur = eMBASCIIStop;
            peMBFrameSendCur = eMBASCIISend;
            peMBFrameReceiveCur = eMBASCIIReceive;
            pvMBFrameCloseCur = MB_PORT_HAS_CLOSE ? vMBPortClose : NULL;
            pxMBFrameCBByteReceived = xMBASCIIReceiveFSM;
            pxMBFrameCBTransmitterEmpty = xMBASCIITransmitFSM;
            pxMBPortCBTimerExpired = xMBASCIITimerT1SExpired;

            eStatus = eMBASCIIInit(ucMBAddress, ucPort, ulBaudRate, eParity);
            break;
#endif
        default:
            eStatus = MB_EINVAL;
        }

        if (eStatus == MB_ENOERR) /* 初始化成功 */
        {
            if (!xMBPortEventInit()) // 初始化Modbus端口事件模块，队列初始化
            {
                /* port dependent event module initalization failed. */
                eStatus = MB_EPORTERR; // 初始化Modbus端口事件模块失败
            }
            else
            {
                eMBCurrentMode = eMode;
                eMBState = STATE_DISABLED; // Modbus协议栈已初始化
            }
        }
    }
    return eStatus;
}

#if MB_TCP_ENABLED > 0 /* 初始化Modbus_TCP从站 */
eMBErrorCode
eMBTCPInit(USHORT ucTCPPort)
{
    eMBErrorCode eStatus = MB_ENOERR;
    // 初始化Modbus_TCP端站
    if ((eStatus = eMBTCPDoInit(ucTCPPort)) != MB_ENOERR)
    {
        eMBState = STATE_DISABLED;
    }
    else if (!xMBPortEventInit()) // 初始化Modbus端口事件模块失败
    {
        /* Port dependent event module initalization failed. */
        eStatus = MB_EPORTERR;
    }
    else // 初始化成功
    {
        pvMBFrameStartCur = eMBTCPStart;     // 启用Modbus_TCP从站
        pvMBFrameStopCur = eMBTCPStop;       // 停用Modbus_TCP从站
        peMBFrameReceiveCur = eMBTCPReceive; // 接收Modbus_TCP数据
        peMBFrameSendCur = eMBTCPSend;       // 发送Modbus_TCP数据
        // 关闭Modbus_TCP端口
        pvMBFrameCloseCur = MB_PORT_HAS_CLOSE ? vMBTCPPortClose : NULL;
        ucMBAddress = MB_TCP_PSEUDO_ADDRESS; // Modbus_TCP伪站地址
        eMBCurrentMode = MB_TCP;             // Modbus_TCP模式
        eMBState = STATE_DISABLED;           // Modbus_TCP从站已初始化
    }
    return eStatus;
}
#endif

/**
 * @brief 注册Modbus函数处理回调
 * @param ucFunctionCode Modbus函数码
 * @param pxHandler Modbus函数处理回调
 * @retval eMBErrorCode 注册状态
 */
eMBErrorCode
eMBRegisterCB(UCHAR ucFunctionCode, pxMBFunctionHandler pxHandler)
{
    int i;
    eMBErrorCode eStatus;

    if ((0 < ucFunctionCode) && (ucFunctionCode <= 127))
    {
        ENTER_CRITICAL_SECTION();
        if (pxHandler != NULL)
        {
            for (i = 0; i < MB_FUNC_HANDLERS_MAX; i++)
            {
                if ((xFuncHandlers[i].pxHandler == NULL) ||
                    (xFuncHandlers[i].pxHandler == pxHandler))
                {
                    xFuncHandlers[i].ucFunctionCode = ucFunctionCode;
                    xFuncHandlers[i].pxHandler = pxHandler;
                    break;
                }
            }
            eStatus = (i != MB_FUNC_HANDLERS_MAX) ? MB_ENOERR : MB_ENORES;
        }
        else
        {
            for (i = 0; i < MB_FUNC_HANDLERS_MAX; i++)
            {
                if (xFuncHandlers[i].ucFunctionCode == ucFunctionCode)
                {
                    xFuncHandlers[i].ucFunctionCode = 0;
                    xFuncHandlers[i].pxHandler = NULL;
                    break;
                }
            }
            /* Remove can't fail. */
            eStatus = MB_ENOERR;
        }
        EXIT_CRITICAL_SECTION();
    }
    else
    {
        eStatus = MB_EINVAL;
    }
    return eStatus;
}
/**
 * @brief 关闭Modbus端口
 * @retval eMBErrorCode 关闭状态
 */
eMBErrorCode
eMBClose(void)
{
    eMBErrorCode eStatus = MB_ENOERR;

    if (eMBState == STATE_DISABLED)
    {
        if (pvMBFrameCloseCur != NULL)
        {
            pvMBFrameCloseCur();
        }
    }
    else
    {
        eStatus = MB_EILLSTATE;
    }
    return eStatus;
}

// 启用Modbus协议栈
eMBErrorCode
eMBEnable(void)
{
    eMBErrorCode eStatus = MB_ENOERR;

    if (eMBState == STATE_DISABLED) // Modbus协议栈未初始化
    {

#if MB_FUNC_OTHER_REP_SLAVEID_ENABLED > 0
        /* ← 新增：FC17 报告从站ID 的静态内容，必须在启用前配置好
         * 参数：站号（跟随当前模式）、运行中标志、无附加数据 */
        eMBSetSlaveID(ucMBAddress, TRUE, NULL, 0);
#endif

        /* Activate the protocol stack. */
        pvMBFrameStartCur();      // 启用Modbus协议栈
        eMBState = STATE_ENABLED; // 启用Modbus协议栈
    }
    else
    {
        eStatus = MB_EILLSTATE; // Modbus协议栈已启用
    }
    return eStatus;
}
/**
 * @brief 禁用Modbus协议栈
 * @retval eMBErrorCode 禁用状态
 */
eMBErrorCode
eMBDisable(void)
{
    eMBErrorCode eStatus;

    if (eMBState == STATE_ENABLED)
    {
        pvMBFrameStopCur();
        eMBState = STATE_DISABLED;
        eStatus = MB_ENOERR;
    }
    else if (eMBState == STATE_DISABLED)
    {
        eStatus = MB_ENOERR;
    }
    else
    {
        eStatus = MB_EILLSTATE;
    }
    return eStatus;
}

/**
 * @brief 轮询Modbus从站
 * @retval eMBErrorCode 轮询状态
 */
eMBErrorCode
eMBPoll(void)
{
    static UCHAR *ucMBFrame;        /* Modbus数据帧指针变量 */
    static UCHAR ucRcvAddress;      /* Modbus接收地址变量 */
    static UCHAR ucFunctionCode;    /* Modbus功能码变量 */
    static USHORT usLength;         /* Modbus数据帧长度变量 */
    static eMBException eException; /* Modbus异常变量 */
    UCHAR ucFuncFound;              /* ← 新增：是否查到功能码处理函数 */
    int i;
    eMBErrorCode eStatus = MB_ENOERR;
    eMBEventType eEvent;

    /* Check if the protocol stack is ready. */
    if (eMBState != STATE_ENABLED) // Modbus协议栈是否已启用
    {
        return MB_EILLSTATE;
    }
    // // ============================================================
    // xMBTCPPortGetRequest(&ucMBFrame, &usLength);
    // // ============================================================
    /* Check if there is a event available. If not return control to caller.
     * Otherwise we will handle the event. */
    if (xMBPortEventGet(&eEvent) == TRUE)
    {
        // printf("event=%d\r\n", eEvent);
        switch (eEvent)
        {
        case EV_READY: // Modbus协议栈准备就绪事件
            break;
        case EV_FRAME_RECEIVED:                                                  // Modbus数据帧接收事件
            eStatus = peMBFrameReceiveCur(&ucRcvAddress, &ucMBFrame, &usLength); // 接收Modbus数据帧
            // printf("接收事件 frame addr=0x%02X len=%u myAddr=0x%02X\r\n",
            // ucRcvAddress, usLength, ucMBAddress);
            if (eStatus == MB_ENOERR)
            {
                /* Check if the frame is for us. If not ignore the frame. */
                // 接收地址是否为Modbus地址或广播地址
                if ((ucRcvAddress == ucMBAddress) || (ucRcvAddress == MB_ADDRESS_BROADCAST))
                {
                    (void)xMBPortEventPost(EV_EXECUTE);
                }
                // else
                // {
                //     printf("Addr mismatch drop\r\n");
                // }
            }
            break;
        case EV_EXECUTE:                                 // Modbus执行事件
            ucFunctionCode = ucMBFrame[MB_PDU_FUNC_OFF]; // 获取Modbus功能码
            eException = MB_EX_ILLEGAL_FUNCTION;
            ucFuncFound = FALSE; /* ← 新增：先假定没查到 */
            for (i = 0; i < MB_FUNC_HANDLERS_MAX; i++)
            {
                /* No more function handlers registered. Abort. */
                if (xFuncHandlers[i].ucFunctionCode == 0) // 没有注册Modbus功能码处理函数
                {
                    break;
                }
                else if (xFuncHandlers[i].ucFunctionCode == ucFunctionCode) // 功能码匹配
                {
                    ucFuncFound = TRUE; /* ← 新增：查到 */
                    // 调用Modbus功能码处理函数
                    eException = xFuncHandlers[i].pxHandler(ucMBFrame, &usLength);
                    break;
                }
            }
            /* added content 非法功能码打点  */
            if (ucFuncFound == FALSE) /* ← 改：只在"查表没命中"时才计数 */
            {
                diag_inc(DIAG_ILLEGAL_FUNC);                 // 非法功能码计数 +1
                diag_set(DIAG_LAST_ERRCODE, ucFunctionCode); // 记下是哪个功能码
            }

            /* If the request was not sent to the broadcast address we
             * return a reply. */
            // 接收地址是否为Modbus地址或广播地址
            if (ucRcvAddress != MB_ADDRESS_BROADCAST)
            {
                if (eException != MB_EX_NONE)
                {
                    /* An exception occured. Build an error frame. */
                    usLength = 0;
                    // 第一个字节：原功能码 | 0x80
                    ucMBFrame[usLength++] = (UCHAR)(ucFunctionCode | MB_FUNC_ERROR);
                    ucMBFrame[usLength++] = eException; // 第二个字节：错误码（比如 0x01
                }
#ifdef MB_ASCII_ENABLED
                if ((eMBCurrentMode == MB_ASCII) && MB_ASCII_TIMEOUT_WAIT_BEFORE_SEND_MS) // ASCII模式发送超时时间
                {
                    vMBPortTimersDelay(MB_ASCII_TIMEOUT_WAIT_BEFORE_SEND_MS); // 等待ASCII模式发送超时时间
                }
#endif

                eStatus = peMBFrameSendCur(ucMBAddress, ucMBFrame, usLength); // 发送Modbus数据帧当前帧
            }
            break;
        case EV_FRAME_SENT: // Modbus数据帧发送事件
            break;
        }
    }

    /* ← 改：原为 return MB_ENOERR;（恒报成功，接收/发送失败被吞掉）
     * 注意：MB_EIO 只代表"本轮没拿到有效帧"（TCP 半帧/分段、CRC 错、
     * 客户端断开等常态），不代表设备故障。调用方不得据此触发重连或计数，
     * 否则 9ms 轮询会造成误报风暴。 */
    return eStatus;
}

#if MB_RTU_ENABLED
extern UART_HandleTypeDef huart2;
u8 g_485_send_Error_num = 0;    // 4485发送超时故障次数
u8 g_485_receive_Error_num = 0; // 485接收超限故障次数

void eMBsend_Error(void)
{
    //============485发送超时故障处理============
    if (g_b_485_send_Error == 1)
    {
// // 1.强制释放485总线
#if freertos_modbus_rtu_DE
        RS485_DE_LOW_OFF;
#endif
        // g_485_tx_busy = 0;// 485总线释放
        // 2.关闭所有发送相关中断（超时可能发生在发送中途）
        __HAL_UART_DISABLE_IT(&huart2, UART_IT_TXE); // ← 新增！防止TXE还在触发
        __HAL_UART_DISABLE_IT(&huart2, UART_IT_TC);

        // 3.恢复接收能力
        __HAL_UART_ENABLE_IT(&huart2, UART_IT_RXNE); // ← 新增！准备接收下一帧

        // 4.Modbus协议状态复位
        Modbus_ResetRx();
        // 5发送标志位清零
        g_b_485_send_tick = 0;
        // 6.??必须把错误标记清零，否则会一直重复进这个分支
        g_b_485_send_Error = 0;
        if (g_485_send_Error_num < 255)
            g_485_send_Error_num++; // 发送超时故障次数加1,最大255次
    }
    else if (g_b_485_receive_Error == 1) //============485接收错误处理============
    {
// // 1.强制释放485总线
#if freertos_modbus_rtu_DE
        RS485_DE_LOW_OFF; // 二次强制拉低DE，避免一直占用主线
#endif

        // 2.接收出错时也要确保发送中断关闭
        __HAL_UART_DISABLE_IT(&huart2, UART_IT_TXE); //
        __HAL_UART_DISABLE_IT(&huart2, UART_IT_TC);  //

        // 3.Modbus协议状态复位，丢弃半帧
        Modbus_ResetRx();

        if (g_485_receive_Error_num < 255)
            g_485_receive_Error_num++; // 发送接收超限故障次数加1,最大255次

        // 4.??必须把错误标记清零，否则会一直重复进这个分支
        g_b_485_receive_Error = 0;
    }
    // if (g_485_send_Error_num > 0 && g_485_receive_Error_num > 0)
    // {
    //     Log_Printf(" send_Error_num:%d | receive_Error_num:%d\r\n",
    //                g_485_send_Error_num, g_485_receive_Error_num);
    // }
}
#endif
