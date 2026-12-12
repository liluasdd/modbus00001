#include "app_w25q128.h"
#include "APP_FLASH.h"
#include "stm32f1xx.h"
#include <string.h>
#include <stdio.h>
#include "main.h"

#define W25Q_PAGE_SIZE 256u
#define W25Q_SECTOR_SIZE 4096u
#define W25Q_MEM_SIZE (16u * 1024u * 1024u)
#define W25Q_LOG_START 0x00001000u
#define W25Q_LOG_RECORD 10u
#define W25Q_LOG_MAX (W25Q_SECTOR_SIZE / W25Q_LOG_RECORD)

bool W25Q128_Init(void)
{
    w25q128_spi_init();
    return (w25q128_read_id() == 0xEF17u); // 检查设备ID是否为W25Q128
}
/**
 * @brief 擦除扇区
 *
 * @param addr 扇区地址
 * @return true 擦除成功
 * @return false 擦除失败
 */
bool W25Q128_EraseSector(uint32_t addr)
{
    if (addr >= W25Q_MEM_SIZE)
    {
        return false;
    }

    w25q128_erase_sector(addr & ~(W25Q_SECTOR_SIZE - 1u));
    return true;
}
/**
 * @brief 写入页
 *
 * @param addr 页地址
 * @param data 数据指针
 * @param len 数据长度
 * @return true 写入成功
 * @return false 写入失败
 */
bool W25Q128_WritePage(uint32_t addr, const uint8_t *data, uint16_t len)
{
    if (len == 0u)
    {
        return true;
    }

    if (len > W25Q_PAGE_SIZE)
    {
        return false;
    }

    if ((uint32_t)addr + len > W25Q_MEM_SIZE)
    {
        return false;
    }

    if (((addr & (W25Q_PAGE_SIZE - 1u)) + len) > W25Q_PAGE_SIZE)
    {
        return false;
    }

    w25q128_write_page(addr, (uint8_t *)data, len);
    return true;
}

/**
 * @brief 写入单字节
 *
 * @param addr 写入地址
 * @param data 数据
 * @return true 写入成功
 * @return false 写入失败
 */
bool W25Q128_WriteByte(uint32_t addr, uint8_t data)
{
    return W25Q128_WritePage(addr, &data, 1u);
}

/**
 * @brief 按页拆分连续写入，不擦除（要求目标区域已擦除）
 *
 * @param addr 写入地址
 * @param data 数据指针
 * @param len 数据长度
 * @return true 写入成功
 * @return false 写入失败
 */
bool W25Q128_WriteBufferNoErase(uint32_t addr, const uint8_t *data, uint16_t len)
{
    if ((uint32_t)addr + len > W25Q_MEM_SIZE)
    {
        return false;
    }

    while (len > 0u)
    {
        uint16_t page_left = W25Q_PAGE_SIZE - (addr & (W25Q_PAGE_SIZE - 1u));
        uint16_t chunk = (len < page_left) ? len : page_left;

        if (!W25Q128_WritePage(addr, data, chunk))
        {
            return false;
        }

        addr += chunk;
        data += chunk;
        len -= chunk;
    }

    return true;
}

/**
 * @brief 先擦除覆盖到的扇区再写入
 *
 * @param addr 写入地址
 * @param data 数据指针
 * @param len 数据长度
 * @return true 写入成功
 * @return false 写入失败
 */
bool W25Q128_WriteBuffer(uint32_t addr, const uint8_t *data, uint16_t len)
{
    if (len == 0u)
    {
        return true;
    }

    if ((uint32_t)addr + len > W25Q_MEM_SIZE)
    {
        return false;
    }
    /* 计算需要擦除的扇区范围 */
    uint32_t start = addr & ~(W25Q_SECTOR_SIZE - 1u);
    /* 计算需要擦除的扇区范围 */
    uint32_t end = (addr + len - 1u) & ~(W25Q_SECTOR_SIZE - 1u);
    /* 擦除需要擦除的扇区 */
    for (uint32_t sec = start; sec <= end; sec += W25Q_SECTOR_SIZE)
    {
        if (!W25Q128_EraseSector(sec)) /* 擦除扇区 */
        {
            return false;
        }
    }
    /* 写入数据 按页拆分连续写入，不擦除（要求目标区域已擦除）*/
    return W25Q128_WriteBufferNoErase(addr, data, len);
}

/**
 * @brief 连续读取
 *
 * @param addr 读取地址
 * @param data 数据指针
 * @param len 数据长度
 * @return true 读取成功
 * @return false 读取失败
 */
bool W25Q128_ReadBuffer(uint32_t addr, uint8_t *data, uint16_t len)
{
    if (len == 0u)
    {
        return true;
    }

    if ((uint32_t)addr + len > W25Q_MEM_SIZE)
    {
        return false;
    }

    w25q128_read_data(addr, data, len); ///* 读取数据 */
    return true;
}

/* ================= 参数保存 / 读取 ================= */

/* 对结构体 crc 字段之前的内容计算 CRC（硬件 CRC，标准 CRC-32） */
static uint32_t params_calc_crc(const SaveParams_t *p)
{
    // uint32_t len = offsetof(SaveParams_t, crc);
    // uint32_t buf[(sizeof(SaveParams_t) + 3) / 4];
    // memset(buf, 0, sizeof(buf));
    // memcpy(buf, p, len);
    // CRC->CR |= CRC_CR_RESET;
    // uint32_t words = (len + 3) / 4;
    // for (uint32_t i = 0; i < words; i++)
    //     CRC->DR = buf[i]; // ? 写 32 位 word
    // return CRC->DR;
    enum
    {
        LEN = offsetof(SaveParams_t, crc)
    }; /* 45，编译期常量 */
    enum
    {
        WORDS = (LEN + 3) / 4
    }; /* 12，向上取整到 word */

    uint32_t buf[WORDS] = {0}; /* 栈上，全清 0，尾部 3 字节天然补 0 */
    memcpy(buf, p, LEN);       /* 只拷 45 字节有效数据，尾部保持 0 */

    CRC->CR |= CRC_CR_RESET; /* 每次计算前复位 */
    for (unsigned i = 0; i < WORDS; i++)
        CRC->DR = buf[i]; /* 按 32 位 word 喂硬件 */

    return CRC->DR;
}

/**
 * @brief 保存参数
 *
 * @param p 参数指针
 * @return true 保存成功
 * @return false 保存失败
 */
bool W25Q128_SaveParams(const SaveParams_t *p)
{
    SaveParams_t tmp = *p;
    tmp.magic = g_d_Magic;
    tmp.crc = params_calc_crc(&tmp);
    /* 写入参数 */
    return W25Q128_WriteBuffer(g_d_Magic, (const uint8_t *)&tmp, sizeof(SaveParams_t));
}
/**
 * @brief 读取参数
 *
 * @param p 参数指针
 * @return true 读取成功
 * @return false 读取失败
 */
bool W25Q128_LoadParams(SaveParams_t *p)
{
    uint8_t raw[sizeof(SaveParams_t)];

    if (!W25Q128_ReadBuffer(g_d_Magic, raw, sizeof(SaveParams_t)))
    {
        return false;
    }

    SaveParams_t tmp;
    memcpy(&tmp, raw, sizeof(SaveParams_t));

    if (tmp.magic != g_d_Magic)
    {
        return false;
    }

    if (tmp.crc != params_calc_crc(&tmp))
    {
        return false;
    }

    *p = tmp;
    return true;
}

/* ================= 告警日志 ================= */

static uint32_t log_addr = W25Q_LOG_START;
/**
 * @brief 保存告警日志
 *
 * @param new_log 告警日志指针
 */
void W25Q128_SaveAlarmLog(uint8_t *new_log)
{
    /* 首次写或当前扇区写满，先擦除日志扇区再从扇区头开始 */
    if (log_addr == W25Q_LOG_START ||
        (log_addr + W25Q_LOG_RECORD) > (W25Q_LOG_START + W25Q_SECTOR_SIZE))
    {
        W25Q128_EraseSector(W25Q_LOG_START);
        log_addr = W25Q_LOG_START;
    }

    /* 区域已擦除，直接追加写入 */
    W25Q128_WriteBufferNoErase(log_addr, new_log, W25Q_LOG_RECORD);
    log_addr += W25Q_LOG_RECORD;
}

/* ============ 公共：计算有效数据长度（crc 字段之前） ============ */
static inline uint32_t param_len(const SaveParams_t *p)
{
    // return (uint32_t)(&p->crc - (const uint32_t *)p);
    return (uint32_t)offsetof(SaveParams_t, crc); // ? 45
}

/* ============================================================
 *  版本一：软件 CRC32（查表法，IEEE802.3，多项式 0xEDB88320）
 * ============================================================ */
// static uint32_t g_crc32_table[256];
// static uint8_t g_table_ready = 0;

// static void crc32_sw_init_table(void)
// {
//     for (uint32_t i = 0; i < 256; i++)
//     {
//         uint32_t crc = i;
//         for (int j = 0; j < 8; j++)
//             crc = (crc & 1) ? (0xEDB88320UL ^ (crc >> 1)) : (crc >> 1);
//         g_crc32_table[i] = crc;
//     }
// }

/* ============ 软件版：匹配 STM32F1 硬件 CRC（非反射 0x04C11DB7，无最终异或） ============ */
// static void crc32_n_init_table(void)
// {
//     for (uint32_t i = 0; i < 256; i++)
//     {
//         uint32_t crc = i << 24;
//         for (int j = 0; j < 8; j++)
//             crc = (crc & 0x80000000UL) ? (0x04C11DB7UL ^ (crc << 1)) : (crc << 1);
//         g_crc32_table[i] = crc;
//     }
// }
// /* 按 word 喂，模拟硬件行为 */
// uint32_t crc32_software(const SaveParams_t *p)
// {
//     // if (!g_table_n_ready) { crc32_n_init_table(); g_table_n_ready = 1; }
//     crc32_n_init_table();
//     uint32_t len = offsetof(SaveParams_t, crc);
//     uint32_t buf[(sizeof(SaveParams_t) + 3) / 4];
//     memset(buf, 0, sizeof(buf));
//     memcpy(buf, p, len);
//     uint32_t words = (len + 3) / 4;
//     uint32_t crc = 0xFFFFFFFFUL;
//     for (uint32_t i = 0; i < words; i++)
//     {
//         uint32_t w = buf[i];
//         crc = (crc << 8) ^ g_crc32_table[((crc >> 24) ^ ((w >> 24) & 0xFF)) & 0xFF];
//         crc = (crc << 8) ^ g_crc32_table[((crc >> 24) ^ ((w >> 16) & 0xFF)) & 0xFF];
//         crc = (crc << 8) ^ g_crc32_table[((crc >> 24) ^ ((w >> 8)  & 0xFF)) & 0xFF];
//         crc = (crc << 8) ^ g_crc32_table[((crc >> 24) ^ ( w        & 0xFF)) & 0xFF];
//     }
//     return crc;   // 不异或，和硬件一致
// }

/* ============================================================
 *  版本二：硬件 CRC32（STM32F103 内置 CRC 外设）
 * ============================================================ */
void CRC_HW_Init(void)
{
    RCC->AHBENR |= RCC_AHBENR_CRCEN; // 开 CRC 时钟(AHB)
    CRC->CR |= CRC_CR_RESET;         // 复位，初值 0xFFFFFFFF
}

uint32_t crc32_hardware(const SaveParams_t *p)
{
    // CRC_HW_Init();
    uint32_t len = param_len(p);

    /* 拷贝到 4 字节对齐缓冲区，尾部补 0 到 word 整数倍 */
    uint32_t buf[(sizeof(SaveParams_t) + 3) / 4];
    memset(buf, 0, sizeof(buf));
    memcpy(buf, p, len);

    uint32_t word_cnt = (len + 3) / 4; // 向上取整

    CRC->CR |= CRC_CR_RESET; // ★ 每次计算前先复位
    for (uint32_t i = 0; i < word_cnt; i++)
    {
        CRC->DR = buf[i]; // 逐 word 喂硬件
    }
    // printf("硬件CRC32 = 0x%08lX\r\n", CRC->DR);
    return CRC->DR; // 硬件结果已是标准 CRC32，无需再 XOR
}

/* ============================================================
 *  对比测试：在 main 初始化后调用一次
 * ============================================================ */
void CRC_CompareTest(void)
{
    SaveParams_t test;
    memset(&test, 0, sizeof(test));

    /* 填一组固定的假数据，保证两次算的是同一份内容 */
    test.magic = 0xA55A;
    test.version = 1;
    test.temperature = 2500;
    test.rtu_slave_addr = 1;
    test.rtu_parity = 0;
    test.rtu_baudrate = 9600;
    test.tcp_port = 502;
    // 其余字段保持 0 即可，重点是两次算同样的数据

    CRC_HW_Init(); // 用硬件前先初始化一次

    // uint32_t sw = crc32_software(&test);// 软件版最后要取反
    uint32_t hw = crc32_hardware(&test);// 硬件版最后要取反

    // printf("数据长度(不含crc) = %lu 字节\r\n", param_len(&test));
    // printf("软件CRC32 = 0x%08lX\r\n", sw);
    printf("硬件CRC32 = 0x%08lX\r\n", hw);

    // if (sw == hw)
    //     printf("结果: ? 一致，可以放心用硬件CRC\r\n");
    // else
    //     printf("结果: ? 不一致，检查对齐/补0/复位\r\n");
}
