#ifndef __APP_W25Q128_H__
#define __APP_W25Q128_H__
#include "main.h"

#include "w25q128.h"
#include "APP_FLASH.h"
#include <stdbool.h>
#include <stdint.h>

/* ======================= 底层读写 ======================= */
extern bool W25Q128_Init(void);                    /* 初始化 W25Q128 存储器 */
extern bool W25Q128_EraseSector(uint32_t addr);    /* 擦除一个扇区（4KB） */
extern bool W25Q128_WritePage(uint32_t addr, const uint8_t *data, uint16_t len);
extern bool W25Q128_WriteBufferNoErase(uint32_t addr, const uint8_t *data, uint16_t len);
extern bool W25Q128_WriteBuffer(uint32_t addr, const uint8_t *data, uint16_t len);
extern bool W25Q128_ReadBuffer(uint32_t addr, uint8_t *data, uint16_t len);

/* ======================= 总线互斥与硬件 CRC ======================= */
extern void W25Q_Bus_Init(void);
extern void W25Q_Bus_Lock(void);
extern void W25Q_Bus_Unlock(void);
extern bool W25Q_Bus_EraseSector(uint32_t addr);
extern bool W25Q_Bus_ReadBuffer(uint32_t addr, uint8_t *data, uint16_t len);
extern uint32_t crc32_hardware(const SaveParams_t *p);

/* ======================= 参数区 / 日志区（实现在 APP_FLASH.c） ======================= */
bool W25Q128_LogRecover(void);

/* ======================= 存储层自检（破坏性，仅调试用） ======================= */
/* 8 条 TC，会覆盖参数区与日志区；量产通过 W25Q_ENABLE_SELF_TEST=0 关闭 */
extern void W25Q128_Test_Run(void);

/* ======================= 分区宏（唯一来源见 APP_FLASH.h） ======================= */
// typedef struct
// {
//     uint32_t magic;       /* 槽位有效魔数 */
//     uint16_t version;     /* 存储格式版本 */
//     uint16_t payload_len; /* 紧随其后的 SaveParams_t 字节数 */
//     uint32_t seq;         /* 写序号，越大越新（挑最新槽） */
//     uint32_t payload_crc; /* 对 SaveParams_t 载荷计算 */
//     uint32_t header_crc;  /* 对本头除自身外字段计算（头自校验） */
// } PS_Header_t;

/* 旧版日志区地址与扇区数统一由 APP_FLASH.h 的分区表给出，本文件不再重复定义，
 * 避免两处数值漂移后写到参数区/OTA 区里去。 */
#define W25Q_LOG_START LEGACY_LOG_START
#define W25Q_LOG_RECORD 10u
#define PS_START d_BASE_ADDR /* 参数区起点：与 APP_FLASH.c 的 PS_* 实现共用同一分区 */

#define W25Q_LOG_END (W25Q_LOG_START + W25Q_SECTOR_SIZE)  /* 0x2000 上界(不含) */
#define W25Q_LOG_CAP (W25Q_SECTOR_SIZE / W25Q_LOG_RECORD) /* 单扇区容量 = 409 条 */

#define W25Q_LOG_SECTOR_COUNT LEGACY_LOG_SECTOR_COUNT                 /* 参与轮转的扇区个数，见 APP_FLASH.h */
#define W25Q_LOG_AREA_SIZE (W25Q_LOG_SECTOR_COUNT * W25Q_SECTOR_SIZE) /* 多扇区日志区总字节数 */
#define W25Q_LOG_AREA_END (W25Q_LOG_START + W25Q_LOG_AREA_SIZE)       /* 多扇区区末(不含) */
#define W25Q_LOG_PER_SECTOR W25Q_LOG_CAP                              /* 每扇区能放多少条 */

#endif
