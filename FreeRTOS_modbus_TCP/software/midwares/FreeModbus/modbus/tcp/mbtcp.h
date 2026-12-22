#ifndef _MB_TCP_H
#define _MB_TCP_H

#ifdef __cplusplus
PR_BEGIN_EXTERN_C
#endif

/* ----------------------- Defines ------------------------------------------*/
#define MB_TCP_PSEUDO_ADDRESS 1 // TCP_ID  1  255

/* ----------------------- Function prototypes ------------------------------*/
eMBErrorCode eMBTCPDoInit(USHORT ucTCPPort); // 初始化TCP服务器
void eMBTCPStart(void);                      // 启动TCP服务器
void eMBTCPStop(void);                       // 停止TCP服务器
eMBErrorCode eMBTCPReceive(UCHAR *pucRcvAddress, UCHAR **pucFrame,
                           USHORT *pusLength); // 接收TCP数据
eMBErrorCode eMBTCPSend(UCHAR _unused, const UCHAR *pucFrame,
                        USHORT usLength); // 发送TCP数据

#ifdef __cplusplus
PR_END_EXTERN_C
#endif
#endif
