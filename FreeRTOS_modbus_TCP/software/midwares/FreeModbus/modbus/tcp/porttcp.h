#ifndef _MB_PORTTCP_H
#define _MB_PORTTCP_H

#include "mb.h"     // FreeModbus 核心库
//#include "w5500.h"  // W5500 驱动库

// 定义 Modbus TCP 使用的 Socket 编号（0~7）
#define MB_TCP_SOCKET 0
// 定义接收缓冲区大小（Modbus TCP 帧最大 256 字节，建议开大点）
#define MB_TCP_BUF_SIZE 512

/* ----------------------- MBAP 头公共定义 ---------------------------------*/
/* MBAP 头 = 7 字节：TID(2) + PID(2) + Length(2) + UID(1)
 * Length 字段的值 = UID(1) + PDU，它前面的 TID+PID+Length 共 6 字节不计入，
 * 所以 整帧长度 = Length 字段的值 + 6（写成 +7 会把 UID 数两遍）。
 * 与发送侧 mbtcp.c 互为验证：Length = PDU+1，整帧 = PDU+7 = 6+Length */
#define MB_TCP_OFF_TID    0    /* 交易标识符偏移 */
#define MB_TCP_OFF_PID    2    /* 协议标识符偏移 */
#define MB_TCP_OFF_LEN    4    /* 长度字段偏移 */
#define MB_TCP_OFF_UID    6    /* 单元标识符偏移 */
#define MB_TCP_OFF_FUNC   7    /* 功能码偏移 */
#define MB_TCP_MBAP_SIZE  7    /* MBAP 头字节数 */
#define MB_TCP_MIN_FRAME  8    /* 7(MBAP) + 1(最小 PDU = 功能码) */
#define MB_TCP_PID_MODBUS 0U   /* Modbus 协议标识符固定为 0 */

/* 由 MBAP 头算出整帧字节数
 * 调用前必须保证已收到至少 MB_TCP_MBAP_SIZE 字节，否则 Length 字段还没到 */
#define MB_TCP_FRAME_LEN(p) ((USHORT)((((USHORT)(p)[MB_TCP_OFF_LEN] << 8) | \
                                       ((USHORT)(p)[MB_TCP_OFF_LEN + 1])) + 6))

/* FreeModbus 底层要求实现的 5 个接口 */
extern BOOL xMBTCPPortInit( USHORT usTCPPort );
extern void vMBTCPPortClose( void );
extern void vMBTCPPortDisable( void );
extern BOOL xMBTCPPortGetRequest( UCHAR ** ppucMBTCPFrame, USHORT * usTCPLength );
extern BOOL xMBTCPPortSendResponse( const UCHAR * pucMBTCPFrame, USHORT usTCPLength );

/* 你自己添加的 W5500 网络状态监测函数 */
extern void W5500_CheckLinkStatus(void);
extern BOOL xMBTCPPortPollRequest(void);

#endif
