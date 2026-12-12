#ifndef __APP_W25Q128_H__
#define __APP_W25Q128_H__
#include "main.h"

#include "w25q128.h"
#include "APP_FLASH.h"

extern bool W25Q128_Init(void); // ³õÊ¼»¯W25Q128´æ´¢Æ÷
extern bool W25Q128_EraseSector(uint32_t addr);
extern bool W25Q128_WritePage(uint32_t addr, const uint8_t *data, uint16_t len);
extern bool W25Q128_WriteByte(uint32_t addr, uint8_t data);
extern bool W25Q128_WriteBufferNoErase(uint32_t addr, const uint8_t *data, uint16_t len);
extern bool W25Q128_WriteBuffer(uint32_t addr, const uint8_t *data, uint16_t len);
extern bool W25Q128_ReadBuffer(uint32_t addr, uint8_t *data, uint16_t len);
extern bool W25Q128_SaveParams(const SaveParams_t *p);
extern bool W25Q128_LoadParams(SaveParams_t *p);
extern void W25Q128_SaveAlarmLog(uint8_t *new_log);
extern void W25Q128_Params_Test(void);

extern void CRC_CompareTest(void);
extern uint32_t crc32_hardware(const SaveParams_t *p);

#endif
