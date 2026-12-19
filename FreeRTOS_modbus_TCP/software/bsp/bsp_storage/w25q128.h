#ifndef __W25Q128_H__
#define __W25Q128_H__

#include "sys.h"
#include "gpio.h"

// #define W25Q128_CS(x)   do{ x ? \
//                                 HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4, GPIO_PIN_SET): \
//                                 HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4, GPIO_PIN_RESET); \
//                         }while(0)

/* 指令表 */
#define FLASH_ManufactDeviceID 0x90 // 读取制造商ID指令
#define FLASH_WriteEnable 0x06      // 写使使能指令
#define FLASH_ReadStatusReg1 0x05   // 读取状态寄存器1指令
#define FLASH_ReadData 0x03         // 读取数据指令
#define FLASH_PageProgram 0x02      // 页面编程指令
#define FLASH_SectorErase 0x20      // 擦除扇区指令
#define FLASH_DummyByte 0xFF        // 用于擦除时填充的字节
/* 统一错误码定义，方便上层统一处理 */
typedef enum
{
    W25Q_OK = 0,
    W25Q_ERR_SPI,     /* SPI 通信故障 */
    W25Q_ERR_TIMEOUT, /* 操作超时 */
    W25Q_ERR_PARAM,   /* 参数错误（如地址越界） */
    W25Q_ERR_WEL      /* 写使能未被芯片接受（WEL 位始终为 0） */
} w25q_err_t;

extern volatile u32 g_w25q_spi_err_cnt;

// void w25q128_init(void);//初始化W25Q128存储器
bool W25Q128_LogRecover(void);
void w25q128_spi_init(void);                                             // 初始化SPI接口
uint16_t w25q128_read_id(void);                                          // 读取W25Q128存储器的制造商ID
w25q_err_t  w25q128_read_data(uint32_t address, uint8_t *data, uint32_t size);  // 从W25Q128存储器读取数据
// void w25q128_write_page(uint32_t address, uint8_t *data, uint16_t size); // 向W25Q128存储器写入数据
// void w25q128_erase_sector(uint32_t address);                             // 擦除W25Q128存储器的扇区

/* 对外暴露的业务接口，不再暴露 wait_busy */
w25q_err_t w25q128_write_page(uint32_t address, uint8_t *data, uint16_t size);
w25q_err_t w25q128_erase_sector(uint32_t address);
// w25q_err_t W25Q128_Read(uint32_t addr, uint8_t *buf, uint32_t len);

#endif
