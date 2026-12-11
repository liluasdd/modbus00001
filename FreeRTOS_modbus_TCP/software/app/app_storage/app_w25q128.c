#include "app_w25q128.h"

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
    CRC->CR |= CRC_CR_RESET;
    const uint8_t *buf = (const uint8_t *)p;
    size_t crc_len = offsetof(SaveParams_t, crc); /* 计算 CRC 长度 */
    for (size_t i = 0; i < crc_len; i++)
    {
        CRC->DR = buf[i];
    }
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
    tmp.magic = EEPROM_MAGIC_CODE;
    tmp.crc = params_calc_crc(&tmp);
    /* 写入参数 */
    return W25Q128_WriteBuffer(EEPROM_START_ADDR, (const uint8_t *)&tmp, sizeof(SaveParams_t));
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

    if (!W25Q128_ReadBuffer(EEPROM_START_ADDR, raw, sizeof(SaveParams_t)))
    {
        return false;
    }

    SaveParams_t tmp;
    memcpy(&tmp, raw, sizeof(SaveParams_t));

    if (tmp.magic != EEPROM_MAGIC_CODE)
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

/* ================= 自测 ================= */
/**
 * @brief 参数读写验证
 *
 * @return true 验证通过
 * @return false 验证失败
 */
void W25Q128_Params_Test(void)
{
    debug_printf("===== W25Q128 参数读写验证 =====\r\n");

    SaveParams_t wp = {0};
    wp.temperature = 250;
    wp.slave_addr = 5;
    wp.baudrate = 9600;

    if (!W25Q128_SaveParams(&wp))
    {
        debug_printf("[写入失败] 检查 SPI 接线/CS/供电\r\n");
        return;
    }
    debug_printf("[写入成功] 温度=%d 地址=%d 波特率=%lu\r\n",
                 wp.temperature, wp.slave_addr, wp.baudrate);

    SaveParams_t rp = {0};
    if (!W25Q128_LoadParams(&rp))
    {
        debug_printf("[FAIL] 读取或校验失败（magic/CRC 不匹配）\r\n");
        return;
    }

    debug_printf("[读取+校验成功] 温度=%d 地址=%d 波特率=%lu\r\n",
                 rp.temperature, rp.slave_addr, rp.baudrate);

    if (rp.temperature == wp.temperature &&
        rp.slave_addr == wp.slave_addr &&
        rp.baudrate == wp.baudrate)
    {
        debug_printf("[PASS] 读写数据完全一致，驱动验证通过\r\n");
    }
    else
    {
        debug_printf("[FAIL] 数据不一致\r\n");
    }
}
