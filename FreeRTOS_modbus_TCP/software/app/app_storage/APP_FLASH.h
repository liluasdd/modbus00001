#if 1  /*w25q128 外部Flash*/

#ifndef _APP_FLASH_H_
#define _APP_FLASH_H_

#include "gpio.h"
#include "ota_layout.h" /* OTA 区边界：参数区/日志区必须与它隔离 */
#include <stdbool.h>

#if freertos_modbus_tcp
typedef struct __attribute__((packed))
{
    /* ===== 公共头部 ===== */
    uint16_t magic;   // 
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

/* 精简日志记录：主站 + 从站 + 报错码，全部整数（无浮点，需要显示时再换算）。
 * 10 字节/条 -> 每个 4KB 扇区可存 409 条，4 扇区共 1636 条。 */
typedef struct __attribute__((packed))
{
    uint32_t seq;   /* 全局递增序号，掉电后靠它找最新一条 */
    uint16_t err;   /* 报错码：0x0000=无错，0xFFFF=空槽 */
    uint8_t master; /* 主站地址 */
    uint8_t slave;  /* 从站地址 */
    uint16_t crc16; /* 覆盖前 8 字节的 CRC16-CCITT */
} AlarmLogRec_t;

/* ============================================================
 *  一、Flash 统一分区表（#5）
 *  所有区域起止/扇区数只在这一处派生；改大小后编译期断言先报错，
 *  杜绝到现场把别的区写花。
 * ============================================================ */
#define W25Q_SECTOR_SIZE 4096u
#define W25Q_MEM_TOTAL_SIZE (16u * 1024u * 1024u) /* W25Q128 总容量 */

/* ---------- 参数区：主区(第1、2扇区) + 备份区(第3、4扇区)，各 2 扇区追加式 ---------- */
#define PS_SECTOR_COUNT 2u                                          /* 每区 2 个扇区，追加式写入 */
#define PS_RECORD_SIZE 68u                                          /* sizeof(PS_Header)=16 + sizeof(SaveParams_t)=49 */
#define PS_RECORDS_PER_SECTOR (W25Q_SECTOR_SIZE / PS_RECORD_SIZE)   /* 60 条/扇区 */
#define PS_TOTAL_RECORDS (PS_SECTOR_COUNT * PS_RECORDS_PER_SECTOR)  /* 每区 120 条历史 */

#define PS_SECTOR0_RESERVED 0x00000000u  /* 第 0 扇区（0x0000~0x0FFF）保留，不做任何分配 */
#define d_BASE_ADDR 0x00001000u          /* 参数区主：第 1、2 扇区（0x1000~0x2FFF） */
#define PS_TOTAL_SIZE (PS_SECTOR_COUNT * W25Q_SECTOR_SIZE)
#define PS_END_ADDR (d_BASE_ADDR + PS_TOTAL_SIZE)   /* 0x3000 */

#define PS_BACKUP_ADDR 0x00003000u       /* 参数备份区：第 3、4 扇区（0x3000~0x4FFF） */
#define PS_BACKUP_END_ADDR (PS_BACKUP_ADDR + PS_TOTAL_SIZE) /* 0x5000 */

typedef char _ps_record_fits[(PS_RECORD_SIZE * PS_RECORDS_PER_SECTOR <= W25Q_SECTOR_SIZE) ? 1 : -1];

/* ---------- 告警日志区（多扇区环形，磨损均衡）：第 5~8 扇区 ---------- */
#define LOG_SECTOR_COUNT 4u /* 可按需增大，寿命与扇区数成正比 */
#define LOG_RECORD_SIZE 10u                                       /* = sizeof(AlarmLogRec_t) */
#define LOG_RECORDS_PER_SEC (W25Q_SECTOR_SIZE / LOG_RECORD_SIZE) /* 409 条/扇区 */
typedef char _alarm_rec_size[(sizeof(AlarmLogRec_t) == LOG_RECORD_SIZE) ? 1 : -1];
#define LOG_START PS_BACKUP_END_ADDR                             /* 紧跟参数备份区，不与 OTA 区重叠 */
#define LOG_TOTAL_SIZE (LOG_SECTOR_COUNT * W25Q_SECTOR_SIZE)
#define LOG_END (LOG_START + LOG_TOTAL_SIZE)

/* ---------- 旧版日志区（app_w25q128.c 遗留实现专用）：挪到日志区之后 ---------- */
#define LEGACY_LOG_START 0x00009000u
#define LEGACY_LOG_SECTOR_COUNT 1u
#define LEGACY_LOG_END (LEGACY_LOG_START + LEGACY_LOG_SECTOR_COUNT * W25Q_SECTOR_SIZE)

#define d_VERSION 0x0100u /* 参数版本号：必须 ≤ 0xFFFF（PS_Header.version / SaveParams_t.version 都是 uint16_t），改结构体字段就 +1 */
#define d_HEADER_SIZE 16u

/* ============================================================
 *  分区隔离编译期断言：任一断言不成立即编译失败，
 *  从源头杜绝参数区/备份区/日志区/OTA 区互相写花。
 * ============================================================ */
/* 1. 第 0 扇区必须留空：参数区起点不得早于第 1 扇区 */
typedef char _sector0_reserved[(d_BASE_ADDR >= W25Q_SECTOR_SIZE) ? 1 : -1];
/* 2. 备份区必须紧跟主区之后 */
typedef char _ps_backup_after_ps[(PS_BACKUP_ADDR >= PS_END_ADDR) ? 1 : -1];
/* 3. 参数区（含备份）不得进入 OTA A 槽 */
typedef char _ps_before_ota[(PS_BACKUP_END_ADDR <= EXT_SLOT_A_ADDR) ? 1 : -1];
/* 4. 日志区必须在备份区之后 */
typedef char _log_after_ps[(LOG_START >= PS_BACKUP_END_ADDR) ? 1 : -1];
/* 5. 日志区不得越过 Flash 容量 */
typedef char _log_in_flash[(LOG_END <= W25Q_MEM_TOTAL_SIZE) ? 1 : -1];
/* 6. 旧版日志区必须在日志区之后，且不进入 OTA A 槽 */
typedef char _legacy_log_isolated[(LEGACY_LOG_START >= LOG_END && LEGACY_LOG_END <= EXT_SLOT_A_ADDR) ? 1 : -1];
/* 7. OTA 三个区彼此不得重叠 */
typedef char _ota_a_b_isolated[(EXT_SLOT_B_ADDR >= (EXT_SLOT_A_ADDR + EXT_SLOT_SIZE)) ? 1 : -1];
typedef char _ota_b_meta_isolated[(EXT_META_ADDR >= (EXT_SLOT_B_ADDR + EXT_SLOT_SIZE)) ? 1 : -1];
typedef char _ota_meta_bak_isolated[(EXT_META_BAK_ADDR >= (EXT_META_ADDR + 0x1000u)) ? 1 : -1];

/* ---------- 返回码 ---------- */
typedef enum
{
    PS_OK = 0,// 成功
    PS_MIGRATED = 1,// 升级成功
    PS_ERR_ERASE = -1,// 擦除错误
    PS_ERR_WRITE = -2,// 写入错误
    PS_ERR_READ = -3,// 读取错误
    PS_ERR_MAGIC = -4,// 魔数错误
    PS_ERR_CRC = -5,// CRC 错误
    PS_ERR_PARAM = -6,// 参数错误
    PS_ERR_VERSION = -7,// 新增：版本/结构体不兼容
} PS_Result;

/* ================= EEPROM 配置 ================= */
extern void Flash_have_req(void);
extern void PS_Init(void);
/* 全局参数（RAM 副本），上电由 PS_Load 填充，业务代码只操作它 */
extern SaveParams_t g_save_params;
void PS_LoadDefaults(SaveParams_t *p);
/* 恢复出厂：擦除参数主备两区并写入默认值；成功返回 true */
bool Params_FactoryReset(void);
/* 周期调用：g_b_factory_reset_req 为 1 时执行恢复出厂并清零 */
void Params_PollFactoryReset(void);

/* 自动轮换（推荐用法） */
PS_Result PS_Save(const SaveParams_t *params);
PS_Result PS_Load(SaveParams_t *params);
/* 查询当前生效参数的 Flash 物理地址/序号/所在区(0=主区,1=备份区)；addr=0 表示用默认值 */
void PS_GetActiveInfo(uint32_t *addr, uint32_t *seq, uint8_t *zone);

/* 指定槽位（高级用法 / 调试） */
PS_Result PS_SaveToSlot(uint8_t slot, const SaveParams_t *params);
PS_Result PS_LoadFromSlot(uint8_t slot, SaveParams_t *params);

/* 擦除所有槽位（恢复出厂 / 结构体大改后强制重来） */
PS_Result PS_EraseAll(void);

/* ================= 告警日志接口（实现在 APP_FLASH.c） ================= */
void AL_LogInit(void);
bool AL_LogAppend(const AlarmLogRec_t *in);
uint16_t AL_LogReadRecent(AlarmLogRec_t *out, uint16_t n);
bool AL_LogClear(void);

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
