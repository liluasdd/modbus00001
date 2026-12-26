#ifndef __MODBUS_DIAG_H__
#define __MODBUS_DIAG_H__

#include "FreeRTOS.h"
#include "task.h" 
#include "user_mb_app.h"

/* ========== 1. 诊断区下标（对应 Modbus 地址 40100 起） ========== */
#define DIAG_BASE 99 // 40100 = 数组下标99

#define DIAG_CONN_DISCONNECT (DIAG_BASE + 0) // 40100 断线重连次数
#define DIAG_ILLEGAL_FUNC (DIAG_BASE + 1)    // 40101 非法功能码
#define DIAG_ILLEGAL_ADDR (DIAG_BASE + 2)    // 40102 非法地址
#define DIAG_MALFORMED_PKT (DIAG_BASE + 3)   // 40103 畸形包
#define DIAG_TID_MISMATCH (DIAG_BASE + 4)    // 40104 事务ID失配
#define DIAG_LAST_ERRCODE (DIAG_BASE + 5)    // 40105 最近错误码
#define DIAG_UPTIME_L (DIAG_BASE + 6)        // 40106 运行秒数低16
#define DIAG_UPTIME_H (DIAG_BASE + 7)        // 40107 运行秒数高16

/* ========== 2. 声明 modbusbuff 数组（本体在某个 .c 里定义） ========== */
// #define MODBUS_BUFF_SIZE 128
// extern volatile uint16_t modbusbuff_error[MODBUS_BUFF_SIZE];
extern USHORT usSRegHoldBuf[];

// /* ========== 3. 两个内联函数（写在这就到处能用） ========== */

// /* 原子 +1，到 0xFFFF 不回绕 */
// static inline void diag_inc(uint16_t idx)
// {
//     taskENTER_CRITICAL();
//     if (usSRegHoldBuf[idx] < 0xFFFF)
//         usSRegHoldBuf[idx]++;
//     taskEXIT_CRITICAL();
// }

// /* 原子赋值 */
// /* modbus ERROR           DIAG_LAST_ERRCODE 最近错误码
// 0x01 请求长度不对 0x02 读取数量非法  0x03 写段失败  0x04 读段失败
// 0x05 非法功能码  0x06 非法地址  0x07 非法数据值  0x08 设备故障
// */
// static inline void diag_set(uint16_t idx, uint16_t val)
// {
//     taskENTER_CRITICAL();
//     usSRegHoldBuf[idx] = val;
//     taskEXIT_CRITICAL();
// }

void vDiag_Uptime_Update(void);
void diag_inc(uint16_t idx);
void diag_set(uint16_t idx, uint16_t val);

#endif /* __MODBUS_DIAG_H__ */
