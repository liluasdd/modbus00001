#ifndef __APP_W25Q128_H__
#define __APP_W25Q128_H__

#include <string.h>
#include "APP_FLASH.h"
#include "w25q128.h"
#include <string.h>
#include <stdbool.h> // ★ 提供 bool / true / false（关键）
    
extern    bool W25Q128_Init(void); // 初始化W25Q128存储器
extern    bool W25Q128_EraseSector(uint32_t addr);
extern    bool W25Q128_WritePage(uint32_t addr, const uint8_t *data, uint16_t len);
extern    bool W25Q128_WriteByte(uint32_t addr, uint8_t data);
extern    bool W25Q128_WriteBufferNoErase(uint32_t addr, const uint8_t *data, uint16_t len);
extern    bool W25Q128_WriteBuffer(uint32_t addr, const uint8_t *data, uint16_t len);
extern    bool W25Q128_ReadBuffer(uint32_t addr, uint8_t *data, uint16_t len);
extern    bool W25Q128_SaveParams(const SaveParams_t *p);
extern    bool W25Q128_LoadParams(SaveParams_t *p);
extern    void W25Q128_SaveAlarmLog(uint8_t *new_log);
extern    void W25Q128_Params_Test(void);
    
#endif
