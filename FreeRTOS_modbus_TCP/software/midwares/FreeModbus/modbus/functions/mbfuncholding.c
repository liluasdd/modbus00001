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

/* ----------------------- Modbus includes ----------------------------------*/
#include "mb.h"
#include "mbframe.h"
#include "mbproto.h"
#include "mbconfig.h"
/* ----------------------- added content 新加 ----------------------------------*/
#include "modbus_diag.h"

// volatile uint16_t modbusbuff_error[MODBUS_BUFF_SIZE]; // 全0初始化

void vDiag_Uptime_Update(void)
{
    // 必须加临界区保护，防止Modbus中断/任务读取时被打断导致数据错乱
    taskENTER_CRITICAL();

    uint32_t sec = ((uint32_t)usSRegHoldBuf[DIAG_UPTIME_H] << 16) | usSRegHoldBuf[DIAG_UPTIME_L];
    sec++;
    usSRegHoldBuf[DIAG_UPTIME_L] = sec & 0xFFFF;
    usSRegHoldBuf[DIAG_UPTIME_H] = (sec >> 16) & 0xFFFF;

    taskEXIT_CRITICAL();
}

/* ----------------------- Defines ------------------------------------------*/
#define MB_PDU_FUNC_READ_ADDR_OFF (MB_PDU_DATA_OFF + 0)
#define MB_PDU_FUNC_READ_REGCNT_OFF (MB_PDU_DATA_OFF + 2)
#define MB_PDU_FUNC_READ_SIZE (4)
#define MB_PDU_FUNC_READ_REGCNT_MAX (0x007D) // 125

#define MB_PDU_FUNC_WRITE_ADDR_OFF (MB_PDU_DATA_OFF + 0)
#define MB_PDU_FUNC_WRITE_VALUE_OFF (MB_PDU_DATA_OFF + 2)
#define MB_PDU_FUNC_WRITE_SIZE (4)

#define MB_PDU_FUNC_WRITE_MUL_ADDR_OFF (MB_PDU_DATA_OFF + 0)
#define MB_PDU_FUNC_WRITE_MUL_REGCNT_OFF (MB_PDU_DATA_OFF + 2)
#define MB_PDU_FUNC_WRITE_MUL_BYTECNT_OFF (MB_PDU_DATA_OFF + 4)
#define MB_PDU_FUNC_WRITE_MUL_VALUES_OFF (MB_PDU_DATA_OFF + 5)
#define MB_PDU_FUNC_WRITE_MUL_SIZE_MIN (5)
#define MB_PDU_FUNC_WRITE_MUL_REGCNT_MAX (0x0078)

#define MB_PDU_FUNC_READWRITE_READ_ADDR_OFF (MB_PDU_DATA_OFF + 0)
#define MB_PDU_FUNC_READWRITE_READ_REGCNT_OFF (MB_PDU_DATA_OFF + 2)
#define MB_PDU_FUNC_READWRITE_WRITE_ADDR_OFF (MB_PDU_DATA_OFF + 4)
#define MB_PDU_FUNC_READWRITE_WRITE_REGCNT_OFF (MB_PDU_DATA_OFF + 6)
#define MB_PDU_FUNC_READWRITE_BYTECNT_OFF (MB_PDU_DATA_OFF + 8)
#define MB_PDU_FUNC_READWRITE_WRITE_VALUES_OFF (MB_PDU_DATA_OFF + 9)
#define MB_PDU_FUNC_READWRITE_SIZE_MIN (9)

/* ----------------------- Static functions ---------------------------------*/
eMBException prveMBError2Exception(eMBErrorCode eErrorCode);

/* ----------------------- Start implementation -----------------------------*/

#if MB_FUNC_WRITE_HOLDING_ENABLED > 0

/*
 * @brief 写入保持寄存器  FC06
 * @param pucFrame Modbus PDU数据指针
 * @param usLen Modbus PDU数据长度指针
 * @return eMBException Modbus异常码
 */
eMBException
eMBFuncWriteHoldingRegister(UCHAR *pucFrame, USHORT *usLen) // 写入保持寄存器
{
    USHORT usRegAddress;
    eMBException eStatus = MB_EX_NONE;
    eMBErrorCode eRegStatus;

    if (*usLen == (MB_PDU_FUNC_WRITE_SIZE + MB_PDU_SIZE_MIN))
    {
        usRegAddress = (USHORT)(pucFrame[MB_PDU_FUNC_WRITE_ADDR_OFF] << 8); // 高8位
        usRegAddress |= (USHORT)(pucFrame[MB_PDU_FUNC_WRITE_ADDR_OFF + 1]); // 低8位
        usRegAddress++;

        /* Make callback to update the value. */
        eRegStatus = eMBRegHoldingCB(&pucFrame[MB_PDU_FUNC_WRITE_VALUE_OFF],
                                     usRegAddress, 1, MB_REG_WRITE);

        /* If an error occured convert it into a Modbus exception. */
        if (eRegStatus != MB_ENOERR)
        {
            /* added content  地址越界/回调报错 → 非法地址计数 +1 */
            diag_inc(DIAG_ILLEGAL_ADDR);
            diag_set(DIAG_LAST_ERRCODE, 0x02);

            eStatus = prveMBError2Exception(eRegStatus);
        }
    }
    else
    {
        /*added content 请求长度不对 → 畸形包计数 +1 */
        diag_inc(DIAG_MALFORMED_PKT);
        diag_set(DIAG_LAST_ERRCODE, 0x01);
        /* Can't be a valid request because the length is incorrect. */
        eStatus = MB_EX_ILLEGAL_DATA_VALUE;
    }
    return eStatus;
}
#endif

#if MB_FUNC_WRITE_MULTIPLE_HOLDING_ENABLED > 0
/*
 * @brief 写入多个保持寄存器  FC16  0x10
 * @param pucFrame Modbus PDU数据指针
 * @param usLen Modbus PDU数据长度指针
 * @return eMBException Modbus异常码
 */
eMBException
eMBFuncWriteMultipleHoldingRegister(UCHAR *pucFrame, USHORT *usLen) // 写入多个保持寄存器
{
    USHORT usRegAddress;
    USHORT usRegCount;
    UCHAR ucRegByteCount;

    eMBException eStatus = MB_EX_NONE;
    eMBErrorCode eRegStatus;

    if (*usLen >= (MB_PDU_FUNC_WRITE_MUL_SIZE_MIN + MB_PDU_SIZE_MIN))
    {
        usRegAddress = (USHORT)(pucFrame[MB_PDU_FUNC_WRITE_MUL_ADDR_OFF] << 8);
        usRegAddress |= (USHORT)(pucFrame[MB_PDU_FUNC_WRITE_MUL_ADDR_OFF + 1]);
        usRegAddress++;

        usRegCount = (USHORT)(pucFrame[MB_PDU_FUNC_WRITE_MUL_REGCNT_OFF] << 8);
        usRegCount |= (USHORT)(pucFrame[MB_PDU_FUNC_WRITE_MUL_REGCNT_OFF + 1]);

        ucRegByteCount = pucFrame[MB_PDU_FUNC_WRITE_MUL_BYTECNT_OFF];

        if ((usRegCount >= 1) &&
            (usRegCount <= MB_PDU_FUNC_WRITE_MUL_REGCNT_MAX) &&
            (ucRegByteCount == (UCHAR)(2 * usRegCount)) &&
            (*usLen == (USHORT)(MB_PDU_FUNC_WRITE_MUL_VALUES_OFF + ucRegByteCount)) /* ← 新增：帧长必须等于帧头声明的数据量 */
        )
        {
            /* Make callback to update the register values. */
            eRegStatus =
                eMBRegHoldingCB(&pucFrame[MB_PDU_FUNC_WRITE_MUL_VALUES_OFF],
                                usRegAddress, usRegCount, MB_REG_WRITE);

            /* If an error occured convert it into a Modbus exception. */
            if (eRegStatus != MB_ENOERR)
            {
                // added content   长度不对的
                diag_inc(DIAG_ILLEGAL_ADDR);
                diag_set(DIAG_LAST_ERRCODE, 0x02);
                eStatus = prveMBError2Exception(eRegStatus);
            }
            else
            {

                /* The response contains the function code, the starting
                 * address and the quantity of registers. We reuse the
                 * old values in the buffer because they are still valid.
                 */
                *usLen = MB_PDU_FUNC_WRITE_MUL_BYTECNT_OFF;
            }
        }
        else
        {
            // added content   数量非法的
            diag_inc(DIAG_MALFORMED_PKT);
            diag_set(DIAG_LAST_ERRCODE, 0x03);

            eStatus = MB_EX_ILLEGAL_DATA_VALUE;
        }
    }
    else
    {
        // added content  eMBRegHoldingCB 报错
        diag_inc(DIAG_MALFORMED_PKT);
        diag_set(DIAG_LAST_ERRCODE, 0x01);
        /* Can't be a valid request because the length is incorrect. */
        eStatus = MB_EX_ILLEGAL_DATA_VALUE;
    }
    return eStatus;
}
#endif

#if MB_FUNC_READ_HOLDING_ENABLED > 0
/*
 * @brief 读取保持寄存器  FC03
 * @param pucFrame Modbus PDU数据指针
 * @param usLen Modbus PDU数据长度指针
 * @return eMBException Modbus异常码
 */
eMBException
eMBFuncReadHoldingRegister(UCHAR *pucFrame, USHORT *usLen) // 读取保持寄存器
{
    USHORT usRegAddress;
    USHORT usRegCount;
    UCHAR *pucFrameCur;

    eMBException eStatus = MB_EX_NONE;
    eMBErrorCode eRegStatus;

    if (*usLen == (MB_PDU_FUNC_READ_SIZE + MB_PDU_SIZE_MIN))
    {
        usRegAddress = (USHORT)(pucFrame[MB_PDU_FUNC_READ_ADDR_OFF] << 8);
        usRegAddress |= (USHORT)(pucFrame[MB_PDU_FUNC_READ_ADDR_OFF + 1]);
        usRegAddress++;

        // usRegCount = (USHORT)(pucFrame[MB_PDU_FUNC_READ_REGCNT_OFF] << 8);
        // usRegCount = (USHORT)(pucFrame[MB_PDU_FUNC_READ_REGCNT_OFF + 1]);
        usRegCount = (USHORT)(pucFrame[MB_PDU_FUNC_READ_REGCNT_OFF] << 8);
        usRegCount |= (USHORT)(pucFrame[MB_PDU_FUNC_READ_REGCNT_OFF + 1]);

        /* Check if the number of registers to read is valid. If not
         * return Modbus illegal data value exception.
         */
        if ((usRegCount >= 1) && (usRegCount <= MB_PDU_FUNC_READ_REGCNT_MAX)) // 响应 PDU 上限 253 字节 = 1(func) + 1(bytecount) + 2×125
        {
            /* Set the current PDU data pointer to the beginning. */
            pucFrameCur = &pucFrame[MB_PDU_FUNC_OFF];
            *usLen = MB_PDU_FUNC_OFF;

            /* First byte contains the function code. */
            *pucFrameCur++ = MB_FUNC_READ_HOLDING_REGISTER;
            *usLen += 1;

            /* Second byte in the response contain the number of bytes. */
            *pucFrameCur++ = (UCHAR)(usRegCount * 2);
            *usLen += 1;

            /* Make callback to fill the buffer. */
            eRegStatus = eMBRegHoldingCB(pucFrameCur, usRegAddress, usRegCount, MB_REG_READ);
            /* If an error occured convert it into a Modbus exception. */
            if (eRegStatus != MB_ENOERR)
            {
                /*  added content 地址越界/回调报错 → 非法地址计数 +1 */
                diag_inc(DIAG_MALFORMED_PKT);
                diag_set(DIAG_LAST_ERRCODE, 0x02);

                eStatus = prveMBError2Exception(eRegStatus);
            }
            else
            {
                *usLen += usRegCount * 2;
            }
        }
        else
        {
            /* added content 读取数量非法（<1 或 >125）→ 非法数据值 */
            diag_inc(DIAG_ILLEGAL_ADDR);
            diag_set(DIAG_LAST_ERRCODE, 0x03);

            eStatus = MB_EX_ILLEGAL_DATA_VALUE;
        }
    }
    else
    {
        /* added content 请求长度不对 → 畸形包计数 +1 */
        diag_inc(DIAG_MALFORMED_PKT);
        diag_set(DIAG_LAST_ERRCODE, 0x01);
        /* Can't be a valid request because the length is incorrect. */
        eStatus = MB_EX_ILLEGAL_DATA_VALUE;
    }
    return eStatus;
}

#endif

#if MB_FUNC_READWRITE_HOLDING_ENABLED > 0
/*  
 * @brief 读取多个保持寄存器  FC23  0x17
 * @param pucFrame Modbus PDU数据指针
 * @param usLen Modbus PDU数据长度指针
 * @return eMBException Modbus异常码
 */
eMBException /* 读取多个保持寄存器 */
eMBFuncReadWriteMultipleHoldingRegister(UCHAR *pucFrame, USHORT *usLen)
{
    USHORT usRegReadAddress;
    USHORT usRegReadCount;
    USHORT usRegWriteAddress;
    USHORT usRegWriteCount;
    UCHAR ucRegWriteByteCount;
    UCHAR *pucFrameCur;

    eMBException eStatus = MB_EX_NONE;
    eMBErrorCode eRegStatus;

    if (*usLen >= (MB_PDU_FUNC_READWRITE_SIZE_MIN + MB_PDU_SIZE_MIN))
    {
        usRegReadAddress = (USHORT)(pucFrame[MB_PDU_FUNC_READWRITE_READ_ADDR_OFF] << 8U);
        usRegReadAddress |= (USHORT)(pucFrame[MB_PDU_FUNC_READWRITE_READ_ADDR_OFF + 1]);
        usRegReadAddress++;

        usRegReadCount = (USHORT)(pucFrame[MB_PDU_FUNC_READWRITE_READ_REGCNT_OFF] << 8U);
        usRegReadCount |= (USHORT)(pucFrame[MB_PDU_FUNC_READWRITE_READ_REGCNT_OFF + 1]);

        usRegWriteAddress = (USHORT)(pucFrame[MB_PDU_FUNC_READWRITE_WRITE_ADDR_OFF] << 8U);
        usRegWriteAddress |= (USHORT)(pucFrame[MB_PDU_FUNC_READWRITE_WRITE_ADDR_OFF + 1]);
        usRegWriteAddress++;

        usRegWriteCount = (USHORT)(pucFrame[MB_PDU_FUNC_READWRITE_WRITE_REGCNT_OFF] << 8U);
        usRegWriteCount |= (USHORT)(pucFrame[MB_PDU_FUNC_READWRITE_WRITE_REGCNT_OFF + 1]);

        ucRegWriteByteCount = pucFrame[MB_PDU_FUNC_READWRITE_BYTECNT_OFF];

        if ((usRegReadCount >= 1) && (usRegReadCount <= 0x7D) &&
            (usRegWriteCount >= 1) && (usRegWriteCount <= 0x79) &&
            ((2 * usRegWriteCount) == ucRegWriteByteCount) &&
            (*usLen == (USHORT)(MB_PDU_FUNC_READWRITE_WRITE_VALUES_OFF + ucRegWriteByteCount)) /* ← 新增：帧长必须等于帧头声明的数据量 */
        )
        {
            /* Make callback to update the register values. */
            eRegStatus = eMBRegHoldingCB(&pucFrame[MB_PDU_FUNC_READWRITE_WRITE_VALUES_OFF],
                                         usRegWriteAddress, usRegWriteCount, MB_REG_WRITE);

            if (eRegStatus == MB_ENOERR)
            {
                /* Set the current PDU data pointer to the beginning. */
                pucFrameCur = &pucFrame[MB_PDU_FUNC_OFF];
                *usLen = MB_PDU_FUNC_OFF;

                /* First byte contains the function code. */
                *pucFrameCur++ = MB_FUNC_READWRITE_MULTIPLE_REGISTERS;
                *usLen += 1;

                /* Second byte in the response contain the number of bytes. */
                *pucFrameCur++ = (UCHAR)(usRegReadCount * 2);
                *usLen += 1;

                /* Make the read callback. */
                eRegStatus =
                    eMBRegHoldingCB(pucFrameCur, usRegReadAddress, usRegReadCount, MB_REG_READ);
                if (eRegStatus == MB_ENOERR)
                {
                    *usLen += 2 * usRegReadCount;
                }
            }
            if (eRegStatus != MB_ENOERR) // ← 新增
            {
                diag_inc(DIAG_ILLEGAL_ADDR);                 // ← 新增
                diag_set(DIAG_LAST_ERRCODE, 0x02);           // ← 新增
                eStatus = prveMBError2Exception(eRegStatus); // ← 新增
            }
        }
        else
        {
            diag_inc(DIAG_MALFORMED_PKT);      // ← 新增
            diag_set(DIAG_LAST_ERRCODE, 0x03); // ← 新增
            eStatus = MB_EX_ILLEGAL_DATA_VALUE;
        }
    }
    else
    {
        diag_inc(DIAG_MALFORMED_PKT);       // ← 新增
        diag_set(DIAG_LAST_ERRCODE, 0x01);  // ← 新增
        eStatus = MB_EX_ILLEGAL_DATA_VALUE; // ← 新增
    }
    return eStatus;
}

#endif
