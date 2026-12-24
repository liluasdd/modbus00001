/* ----------------------- System includes ----------------------------------*/
#include "stdlib.h"
#include "string.h"

/* ----------------------- Platform includes --------------------------------*/
#include "port.h"

/* ----------------------- Modbus includes ----------------------------------*/
#include "mb.h"
#include "mbconfig.h"
#include "mbtcp.h"
#include "mbframe.h"
#include "mbport.h"

#if MB_TCP_ENABLED > 0

/* ----------------------- Defines ------------------------------------------*/

/* ----------------------- MBAP Header --------------------------------------*/
/*
 *
 * <------------------------ MODBUS TCP/IP ADU(1) ------------------------->
 *              <----------- MODBUS PDU (1') ---------------->
 *  +-----------+---------------+------------------------------------------+
 *  | TID | PID | Length | UID  |Code | Data                               |
 *  +-----------+---------------+------------------------------------------+
 *  |     |     |        |      |
 * (2)   (3)   (4)      (5)    (6)
 *
 * (2)  ... MB_TCP_TID          = 0 (Transaction Identifier - 2 Byte)
 * (3)  ... MB_TCP_PID          = 2 (Protocol Identifier - 2 Byte)
 * (4)  ... MB_TCP_LEN          = 4 (Number of bytes - 2 Byte)
 * (5)  ... MB_TCP_UID          = 6 (Unit Identifier - 1 Byte)
 * (6)  ... MB_TCP_FUNC         = 7 (Modbus Function Code)
 *
 * (1)  ... Modbus TCP/IP Application Data Unit
 * (1') ... Modbus Protocol Data Unit
 */

#define MB_TCP_TID 0  // 交易标识符
#define MB_TCP_PID 2  // 协议标识符
#define MB_TCP_LEN 4  // 数据长度
#define MB_TCP_UID 6  // 单位标识符
#define MB_TCP_FUNC 7 // Modbus函数码

#define MB_TCP_PROTOCOL_ID 0 /* 0 = Modbus Protocol */

/* ----------------------- Start implementation -----------------------------*/
eMBErrorCode
eMBTCPDoInit(USHORT ucTCPPort) /* 初始化Modbus_TCP从站 */
{
    eMBErrorCode eStatus = MB_ENOERR;

    if (xMBTCPPortInit(ucTCPPort) == FALSE) /* 初始化Modbus_TCP从站端口 */
    {
        eStatus = MB_EPORTERR;
    }
    return eStatus;
}

void eMBTCPStart(void) // 启动Modbus_TCP从站
{
}

void eMBTCPStop(void)
{
    /* Make sure that no more clients are connected. */
    vMBTCPPortDisable(); // 禁用Modbus_TCP从站端口
}
/* ----------------------- Modbus TCP --------------------------------------*/
/**
 * @brief 接收Modbus_TCP数据
 * @param pucRcvAddress 接收地址
 * @param ppucFrame 接收数据指针
 * @param pusLength 接收数据长度指针
 * @return eMBErrorCode 状态码
 */
eMBErrorCode
eMBTCPReceive(UCHAR *pucRcvAddress, UCHAR **ppucFrame, USHORT *pusLength)
{
    eMBErrorCode eStatus = MB_EIO;
    UCHAR *pucMBTCPFrame;
    USHORT usLength;
    USHORT usPID;

    // 从Modbus_TCP从站端口获取数据
    if (xMBTCPPortGetRequest(&pucMBTCPFrame, &usLength) != FALSE) /* 拿到整帧 */
    {
        usPID = pucMBTCPFrame[MB_TCP_PID] << 8U; /* 校验 PID */
        usPID |= pucMBTCPFrame[MB_TCP_PID + 1];

        if (usPID == MB_TCP_PROTOCOL_ID) /* 必须为 0 */
        {
            *ppucFrame = &pucMBTCPFrame[MB_TCP_FUNC]; /* 指针 +7：指向功能码 */ // 指向Modbus函数码的指针
            *pusLength = usLength - MB_TCP_FUNC; /* 长度 -7：变成 PDU 长度 */   // 接收数据长度
            eStatus = MB_ENOERR;                                                // 无错误

            /* Modbus TCP does not use any addresses. Fake the source address such
             * that the processing part deals with this frame.
             */
            *pucRcvAddress = MB_TCP_PSEUDO_ADDRESS; /* 伪地址 1（TCP 无地址概念）*/
            // printf("TCP recv len=%u pid=%u pseudoAddr=0x%02X\r\n",
            //        *pusLength, usPID, *pucRcvAddress);
        }
    }
    else
    {
        eStatus = MB_EIO;
    }
    return eStatus;
}
/**
 * @brief 发送Modbus_TCP数据
 * @param _unused 未使用参数
 * @param pucFrame 发送数据指针
 * @param usLength 发送数据长度
 * @return eMBErrorCode 状态码
 */
eMBErrorCode
eMBTCPSend(UCHAR _unused, const UCHAR *pucFrame, USHORT usLength)
{
    eMBErrorCode eStatus = MB_ENOERR;
    UCHAR *pucMBTCPFrame = (UCHAR *)pucFrame - MB_TCP_FUNC; /* ① 指针回退 7 */
    USHORT usTCPLength = usLength + MB_TCP_FUNC;            /* ② 整帧长度 = PDU + 7 */

    /* The MBAP header is already initialized because the caller calls this
     * function with the buffer returned by the previous call. Therefore we
     * only have to update the length in the header. Note that the length
     * header includes the size of the Modbus PDU and the UID Byte. Therefore
     * the length is usLength plus one.
     */
    pucMBTCPFrame[MB_TCP_LEN] = (usLength + 1) >> 8U; /* ③ Length 高字节 */      // 数据长度高字节
    pucMBTCPFrame[MB_TCP_LEN + 1] = (usLength + 1) & 0xFF; /* ④ Length 低字节 */ // 数据长度低字节
    if (xMBTCPPortSendResponse(pucMBTCPFrame, usTCPLength) == FALSE)             // 发送数据
    {
        eStatus = MB_EIO;
    }
    return eStatus;
}

#endif
