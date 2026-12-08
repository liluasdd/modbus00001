#ifndef _MB_PORTTCP_H
#define _MB_PORTTCP_H

#include "mb.h"     // FreeModbus 核心库
//#include "w5500.h"  // W5500 驱动库

// 定义 Modbus TCP 使用的 Socket 编号（0~7）
#define MB_TCP_SOCKET 0
// 定义接收缓冲区大小（Modbus TCP 帧最大 256 字节，建议开大点）
#define MB_TCP_BUF_SIZE 512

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
