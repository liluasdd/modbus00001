#ifndef __OTA_LAYOUT_H__
#define __OTA_LAYOUT_H__

#include <stdint.h>
#include <stdbool.h>

/* ============ 内部 Flash 布局（STM32F103C8, 64KB, 页 1KB） ============ */
#define INT_FLASH_BASE        0x08000000u
#define INT_FLASH_PAGE        1024u

#define BOOT_ADDR             0x08000000u
#define BOOT_SIZE             (16u * 1024u)
#define APP_ADDR              0x08004000u
#define APP_SIZE              (48u * 1024u)

/* ============ 外部 W25Q128 布局（扇区 4KB, 页 256B） ============ */
#define EXT_SLOT_A_ADDR       0x00010000u
#define EXT_SLOT_B_ADDR       0x00020000u
#define EXT_SLOT_SIZE         (64u * 1024u)

#define EXT_META_ADDR         0x00030000u
#define EXT_META_BAK_ADDR     0x00031000u

#define SLOT_A                0u
#define SLOT_B                1u

#define OTA_META_MAGIC        0x4F54414Du
#define OTA_MAX_BOOT_ATTEMPT  3u

/* 元数据：A/B 各自记录 size 与 crc，回退时才能取到旧固件的真实信息 */
typedef struct __attribute__((packed))
{
    uint32_t magic;
    uint32_t seq;
    uint32_t fw_version;
    uint32_t boot_attempt;

    uint8_t  active_slot;
    uint8_t  pending;
    uint8_t  pending_slot;
    uint8_t  reserved;

    uint32_t slot_a_size;
    uint32_t slot_a_crc;
    uint8_t  slot_a_valid;
    uint8_t  pad_a[3];

    uint32_t slot_b_size;
    uint32_t slot_b_crc;
    uint8_t  slot_b_valid;
    uint8_t  pad_b[3];

    uint32_t meta_crc;
} OtaMeta_t;

/* ============ 公共 API（Bootloader 与 APP 共用） ============ */
uint32_t Ota_Crc32(const uint8_t *data, uint32_t len);
bool     Ota_Meta_Read(OtaMeta_t *m);
bool     Ota_Meta_Write(const OtaMeta_t *m);
uint32_t Ota_SlotBase(uint8_t slot);
bool     Ota_Ext_CrcOfSlot(uint8_t slot, uint32_t size, uint32_t *out_crc);
bool     Ota_Int_EraseApp(void);
bool     Ota_Int_CopyFromExt(uint8_t slot, uint32_t size);
bool     Ota_Int_CrcOfApp(uint32_t size, uint32_t *out_crc);
void     Ota_JumpToApp(void);

#endif
