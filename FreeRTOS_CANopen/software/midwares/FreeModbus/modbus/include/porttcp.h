#ifndef _MB_PORTTCP_H
#define _MB_PORTTCP_H

#include "mb.h"     // FreeModbus 核心库
//#include "w5500.h"  // W5500 驱动库

/* FreeModbus 底层要求实现的 5 个接口 */
extern BOOL xMBTCPPortInit( USHORT usTCPPort );
extern void vMBTCPPortClose( void );
extern void vMBTCPPortDisable( void );
extern BOOL xMBTCPPortGetRequest( UCHAR ** ppucMBTCPFrame, USHORT * usTCPLength );
extern BOOL xMBTCPPortSendResponse( const UCHAR * pucMBTCPFrame, USHORT usTCPLength );

/* 你自己添加的 W5500 网络状态监测函数 */
extern void W5500_CheckLinkStatus(void);

#endif
