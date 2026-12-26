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

#include "mb.h"
#include "mbframe.h"
#include "mbproto.h"
#include "mbconfig.h"
#include "modbus_diag.h"

#define MB_PDU_FUNC_DIAG_SUBFUNC_OFF (MB_PDU_DATA_OFF + 0) /* 1 */
#define MB_PDU_FUNC_DIAG_DATA_OFF (MB_PDU_DATA_OFF + 2)    /* 3 */
#define MB_PDU_FUNC_DIAG_SIZE (4)                          /* 子功能2 + 数据2 */

#define MB_DIAG_SUB_RETURN_QUERY_DATA (0x0000)
#define MB_DIAG_SUB_RET_EXCEPT_CNT (0x000D)

void vDiag_Uptime_Update(void)
{
    // 必须加临界区保护，防止Modbus中断/任务读取时被打断导致数据错乱
    taskENTER_CRITICAL();
    uint32_t sec = ((uint32_t)usSRegHoldBuf[DIAG_UPTIME_H] << 16) | usSRegHoldBuf[DIAG_UPTIME_L];
    sec++;
    usSRegHoldBuf[DIAG_UPTIME_L] = sec & 0xFFFF;// 低16位秒数
    usSRegHoldBuf[DIAG_UPTIME_H] = (sec >> 16) & 0xFFFF;// 高16位秒数
    taskEXIT_CRITICAL();
}

/* 原子 +1，到 0xFFFF 不回绕 */
// static inline void diag_inc(uint16_t idx)
void diag_inc(uint16_t idx)
{
    taskENTER_CRITICAL();
    if (usSRegHoldBuf[idx] < 0xFFFF)
        usSRegHoldBuf[idx]++;
    taskEXIT_CRITICAL();
}

/* 原子赋值 */
/* modbus ERROR           DIAG_LAST_ERRCODE 最近错误码
0x01 请求长度不对 0x02 读取数量非法  0x03 写段失败  0x04 读段失败
0x05 非法功能码  0x06 非法地址  0x07 非法数据值  0x08 设备故障
*/
// static inline void diag_set(uint16_t idx, uint16_t val)
void diag_set(uint16_t idx, uint16_t val)
{
    taskENTER_CRITICAL();
    usSRegHoldBuf[idx] = val;
    taskEXIT_CRITICAL();
}

#if MB_FUNC_DIAG_ENABLED > 0
/*  FC08  0x08  诊断
 * Modbus diagnostics function handler.
 */
eMBException
eMBFuncDiagnostics(UCHAR *pucFrame, USHORT *usLen)
{
    USHORT usSubFunc;
    eMBException eStatus = MB_EX_NONE;

    if (*usLen != (MB_PDU_FUNC_DIAG_SIZE + MB_PDU_SIZE_MIN))
    {
        diag_inc(DIAG_MALFORMED_PKT);
        diag_set(DIAG_LAST_ERRCODE, 0x01);
        return MB_EX_ILLEGAL_DATA_VALUE;
    }

    usSubFunc = (USHORT)(pucFrame[MB_PDU_FUNC_DIAG_SUBFUNC_OFF] << 8);
    usSubFunc |= (USHORT)(pucFrame[MB_PDU_FUNC_DIAG_SUBFUNC_OFF + 1]);

    switch (usSubFunc)
    {
    case MB_DIAG_SUB_RETURN_QUERY_DATA:
        /* 纯回显：响应 PDU 与请求完全相同，*usLen 保持 5 不变 */
        break;

    case MB_DIAG_SUB_RET_EXCEPT_CNT:
    {
        /* 三个异常计数器之和 = 规范定义的 Bus Exception Error Count */
        uint32_t ulSum = (uint32_t)usSRegHoldBuf[DIAG_ILLEGAL_FUNC] + (uint32_t)usSRegHoldBuf[DIAG_ILLEGAL_ADDR] + (uint32_t)usSRegHoldBuf[DIAG_MALFORMED_PKT];
        if (ulSum > 0xFFFFu)
            ulSum = 0xFFFFu;
        pucFrame[MB_PDU_FUNC_DIAG_DATA_OFF] = (UCHAR)(ulSum >> 8);
        pucFrame[MB_PDU_FUNC_DIAG_DATA_OFF + 1] = (UCHAR)(ulSum & 0xFF);
        break;
    }

    default:
        /* 未实现的子功能：按规范返回非法数据值，而不是非法功能码 */
        eStatus =  MB_EX_ILLEGAL_FUNCTION;
        // eStatus = MB_EX_ILLEGAL_DATA_VALUE;
        break;
    }
    return eStatus;
}
#endif
