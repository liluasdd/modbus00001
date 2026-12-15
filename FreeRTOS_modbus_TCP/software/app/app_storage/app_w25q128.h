#ifndef __APP_W25Q128_H__
#define __APP_W25Q128_H__
#include "main.h"

#include "w25q128.h"
#include "APP_FLASH.h"
#include <stdbool.h>
#include <stdint.h>

extern bool W25Q128_Init(void); // 初始化W25Q128存储器
extern bool W25Q128_EraseSector(uint32_t addr);
extern bool W25Q128_WritePage(uint32_t addr, const uint8_t *data, uint16_t len);
extern bool W25Q128_WriteByte(uint32_t addr, uint8_t data);
extern bool W25Q128_WriteBufferNoErase(uint32_t addr, const uint8_t *data, uint16_t len);
extern bool W25Q128_WriteBuffer(uint32_t addr, const uint8_t *data, uint16_t len);
extern bool W25Q128_ReadBuffer(uint32_t addr, uint8_t *data, uint16_t len);
extern bool W25Q128_SaveParams(const SaveParams_t *p);
extern bool W25Q128_LoadParams(SaveParams_t *p);
// extern void W25Q128_SaveAlarmLog(uint8_t *new_log);
// extern bool W25Q128_SaveAlarmLog(const uint8_t *new_log);
extern void W25Q128_Params_Test(void);
/* 存储层读写测试用例集（7 条 TC，破坏性：会覆盖参数区与日志区） */
extern void W25Q128_Test_Run(void);
extern bool W25Q_Bus_EraseSector(uint32_t addr);

extern void W25Q_Bus_Init(void);
extern bool W25Q_Bus_ReadBuffer(uint32_t addr, uint8_t *data, uint16_t len);
extern void CRC_CompareTest(void);
extern uint32_t crc32_hardware(const SaveParams_t *p);
// extern void W25Q128_LogRecover(void);
bool W25Q128_LogRecover(void);
extern void W25Q_Bus_Lock(void);
extern void W25Q_Bus_Unlock(void);

/* ======================= 新增/修正宏 ======================= */
typedef struct
{
    uint32_t magic;       /* 槽位有效魔数 */
    uint16_t version;     /* 存储格式版本 */
    uint16_t payload_len; /* 紧随其后的 SaveParams_t 字节数 */
    uint32_t seq;         /* 写序号，越大越新（挑最新槽） */
    uint32_t payload_crc; /* 对 SaveParams_t 载荷计算 */
    uint32_t header_crc;  /* 对本头除自身外字段计算（头自校验） */
} PS_Header_t;

/* 旧版日志区地址与扇区数统一由 APP_FLASH.h 的分区表给出，本文件不再重复定义，
 * 避免两处数值漂移后写到参数区/OTA 区里去。 */
#define W25Q_LOG_START LEGACY_LOG_START
#define W25Q_LOG_RECORD 10u
#define PS_START d_BASE_ADDR /* 参数区起点：与 APP_FLASH.c 的 PS_* 实现共用同一分区 */
/* --- 单扇区版本：日志区严格锁死在一个扇区内，末条不跨扇区 --- */
#define W25Q_LOG_END (W25Q_LOG_START + W25Q_SECTOR_SIZE)  /* 0x2000 上界(不含) */
#define W25Q_LOG_CAP (W25Q_SECTOR_SIZE / W25Q_LOG_RECORD) /* 单扇区容量 = 409 条 */

/* --- 多扇区磨损均衡版本（推荐量产使用） ---
 * 用连续 N 个扇区轮转写日志，写满一个就擦下一个，
 * 擦写寿命直接放大 W25Q_LOG_SECTOR_COUNT 倍。
 */
#define W25Q_LOG_SECTOR_COUNT LEGACY_LOG_SECTOR_COUNT                 /* 参与轮转的扇区个数，见 APP_FLASH.h */
#define W25Q_LOG_AREA_SIZE (W25Q_LOG_SECTOR_COUNT * W25Q_SECTOR_SIZE) /* 多扇区日志区总字节数       */
#define W25Q_LOG_AREA_END (W25Q_LOG_START + W25Q_LOG_AREA_SIZE)       /* 多扇区区末(不含)           */
#define W25Q_LOG_PER_SECTOR W25Q_LOG_CAP                              /* 每扇区能放多少条           */

/* ======================= 对外接口 ======================= */

/* 上电初始化：扫描日志区恢复写指针（掉电不丢）。必须在任何写日志前调用。 */
void W25Q128_LogInit(void);

/* 追加保存一条报警日志（单扇区版，原方案三修正）。
 * new_log 指向长度 W25Q_LOG_RECORD 字节。返回 true 成功。 */
bool W25Q128_SaveAlarmLog(uint8_t *new_log);

/* 追加保存一条报警日志（多扇区磨损均衡版，推荐量产）。 */
bool W25Q128_SaveAlarmLog_WS(uint8_t *new_log);

/* 读取最近 n 条日志到 buf（倒序，buf 容量需 >= n*W25Q_LOG_RECORD）。返回实际条数。 */
uint32_t W25Q128_ReadRecentLogs(uint8_t *buf, uint32_t n);

#endif
