#ifndef		_APP_FLASH_
#define		_APP_FLASH_
#include	"main.h"
#include <stdbool.h>
#include <stdint.h>


// typedef union
// {
// 	volatile	u8	R_Flash8[1024];
// 	volatile	u16	R_Flash16[512];
// 	volatile	u32	R_Flash32[256];
//     volatile	u64	R_Flash64[128];
// }FLASH_Power_typedef;

// //Flash	数据区
// #define		d_Flash_Sector									 1024			               //一页FLASH大小
// #define 	FLASH_Power_down_save_ADDR   	                 ((uint32_t)0x800F000)   	/* 掉电保存区域 1024*/
  	
/* ================= EEPROM 配置 ================= */
#define EEPROM_START_ADDR   0x0000  // 起始地址
#define EEPROM_MAGIC_CODE   0x5A5A  // 魔数：用于判断EEPROM是否被初始化过

typedef struct __attribute__((packed)) {
    uint16_t magic;        // 0xA55A
    uint16_t temperature;  // 定点温度 ×100
    uint8_t  slave_addr;   // Modbus 从机地址
    uint8_t  _reserved1;   // 预留
    uint16_t _reserved2;   // 再留 2 字节，方便以后扩
    uint32_t baudrate;     // 波特率
    uint32_t crc;          // CRC32，放最后
} SaveParams_t;

///* 定义需要保存的参数结构体 */
//#pragma pack(push, 1) // 强制1字节对齐，防止不同编译器产生空隙，确保读写长度一致
//typedef struct {
//    uint16_t magic_code;    // 必须放在第一位：魔数校验 (0x5A5A)
//    uint16_t slave_addr;    // Modbus 从机地址
//    uint32_t baudrate;      // 波特率
//    float    target_temp;   // 目标温度
//    uint32_t run_time;      // 累计运行时间
//} SaveParams_t;
//#pragma pack(pop)

/*定义数据属性---------------------*/		

extern 	u8 R_Flash_WB;

extern void Data_retention(void);
extern void Rflash(void);
extern void soft_i2c_init(void);
extern bool AT24C64_WriteBuffer(uint16_t addr, const uint8_t *data, uint16_t len);
extern bool AT24C64_ReadBuffer(uint16_t addr, uint8_t *data, uint16_t len);
extern void EEPROM_Params_Test(void);
#endif



