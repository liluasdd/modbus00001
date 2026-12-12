#if 1 /*外部Flash*/
#ifndef _APP_FLASH_H_
#define _APP_FLASH_H_

#include "gpio.h"


#if freertos_modbus_tcp
typedef struct __attribute__((packed))
{
    /* ===== 公共头部 ===== */
    uint16_t magic;   // 0xA55A，上电校验用
    uint16_t version; // 参数版本号，升级兼容用

    /* ===== 采集参数 ===== */
    uint16_t temperature; // 定点温度 ×100
    uint16_t _reserved1;  // 预留扩展
    uint16_t _reserved2;  // 预留扩展

    /* ===== RTU 参数（原有） ===== */
    uint8_t rtu_slave_addr; // Modbus-RTU 从机地址
    uint8_t rtu_parity;     // 0=None, 1=Odd, 2=Even
    uint32_t rtu_baudrate;  // 波特率

    /* ===== TCP 参数（新增） ===== */
    uint8_t tcp_ip[4];            // IP地址，如 {192,168,1,100}
    uint16_t tcp_port;            // 端口号，默认502
    uint8_t tcp_unit_id;          // Modbus TCP Unit Identifier（替代RTU从机地址）
    uint8_t tcp_mode;             // 0=从站(Slave), 1=主站(Master)
    uint16_t tcp_connect_timeout; // 连接超时，单位ms，默认3000
    uint16_t tcp_read_timeout;    // 读超时，单位ms，默认2000
    uint8_t tcp_retry_times;      // 失败重试次数，默认3
    uint8_t tcp_enabled;          // TCP功能使能，0=关，1=开

    /* ===== 网络接口参数 ===== */
    uint8_t mac_addr[6];    // MAC地址
    uint8_t subnet_mask[4]; // 子网掩码
    uint8_t gateway[4];     // 网关
    uint8_t dhcp_enabled;   // 0=静态IP，1=DHCP

    // /* ===== MQTT/云端参数（为后续扩展预留） ===== */
    // uint8_t  mqtt_server[32]; // MQTT服务器域名/IP
    // uint16_t mqtt_port;      // MQTT端口，默认1883
    // uint8_t  mqtt_client_id[20];
    // uint8_t  mqtt_user[16];
    // uint8_t  mqtt_pass[16];
    // uint8_t  mqtt_enabled;   // 0=关，1=开
    // /* ===== OTA参数 ===== */
    // uint8_t  ota_server[32]; // OTA服务器地址
    // uint16_t ota_port;       // OTA端口
    // uint8_t  ota_auto_check; // 是否自动检查更新
    // /* ===== 预留扩展区 ===== */
    // uint8_t  _reserved[32];  // 以后加新功能用

    /* ===== 校验（必须放最后） ===== */
    uint32_t crc; // CRC32，覆盖前面所有字段
} SaveParams_t;
#else
typedef struct __attribute__((packed))
{
    uint16_t magic;       // 0xA55A
    uint16_t temperature; // 定点温度 ×100
    uint8_t slave_addr;   // Modbus 从机地址
    uint8_t _reserved1;   // 预留
    uint16_t _reserved2;  // 再留 2 字节，方便以后扩
    uint32_t baudrate;    // 波特率
    uint32_t crc;         // CRC32，放最后
} SaveParams_t;

#endif

typedef union
{
    volatile u8 R_Flash8[1024];
    volatile u16 R_Flash16[512];
    volatile u32 R_Flash32[256];
    volatile u64 R_Flash64[128];
} FLASH_Power_typedef;

#define d_VERSION 0x0100u /* 参数版本号：必须 ≤ 0xFFFF（PS_Header.version / SaveParams_t.version 都是 uint16_t），改结构体字段就 +1 */
#define d_HEADER_SIZE 16u
#define d_BASE_ADDR 0x00010000u /* 参数区起点，与 APP_FLASH.c 的 PS_BASE_ADDR 保持一致 */

/* ---------- 返回码 ---------- */
typedef enum
{
    PS_OK = 0,
    PS_MIGRATED = 1,
    PS_ERR_ERASE = -1,
    PS_ERR_WRITE = -2,
    PS_ERR_READ = -3,
    PS_ERR_MAGIC = -4,
    PS_ERR_CRC = -5,
    PS_ERR_PARAM = -6,
    PS_ERR_VERSION = -7, /* 新增：版本/结构体不兼容 */
} PS_Result;

/* ================= EEPROM 配置 ================= */




void PS_Init(void);
void PS_LoadDefaults(SaveParams_t *p);

/* 自动轮换（推荐用法） */
PS_Result PS_Save(const SaveParams_t *params);
PS_Result PS_Load(SaveParams_t *params);

/* 指定槽位（高级用法 / 调试） */
PS_Result PS_SaveToSlot(uint8_t slot, const SaveParams_t *params);
PS_Result PS_LoadFromSlot(uint8_t slot, SaveParams_t *params);

/* 擦除所有槽位（恢复出厂 / 结构体大改后强制重来） */
PS_Result PS_EraseAll(void);


/*定义数据属性---------------------*/

extern u8 R_Flash_WB;

#endif
#endif

#if 0 /*内部Flash*/
#ifndef _APP_FLASH_
#define _APP_FLASH_
#include "main.h"

typedef union
{
	volatile	u8	R_Flash8[1024];
	volatile	u16	R_Flash16[512];
	volatile	u32	R_Flash32[256];
    volatile	u64	R_Flash64[128];
}FLASH_Power_typedef;

//Flash	数据区
#define d_Flash_Sector 1024                              // 一页FLASH大小
#define FLASH_Power_down_save_ADDR ((uint32_t)0x800F000) /* 掉电保存区域 1024*/
  	
/*定义数据属性---------------------*/		
extern 	u8 R_Flash_WB;
extern void Data_retention(void);
extern void Rflash(void);
#endif
#endif
