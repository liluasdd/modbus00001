#include "w25q128.h"

SPI_HandleTypeDef spi_handle = {0};
void w25q128_spi_init(void)
{
    spi_handle.Instance = SPI1;                                   // SPI1实例
    spi_handle.Init.Mode = SPI_MODE_MASTER;                       // 主模式
    spi_handle.Init.Direction = SPI_DIRECTION_2LINES;             // 双线模式
    spi_handle.Init.DataSize = SPI_DATASIZE_8BIT;                 // 8位数据大小
    spi_handle.Init.CLKPolarity = SPI_POLARITY_LOW;               /* CPOL = 0 */
    spi_handle.Init.CLKPhase = SPI_PHASE_1EDGE;                   /* CPHA = 0 */
    spi_handle.Init.NSS = SPI_NSS_SOFT;                           // 软件控制NSS
    spi_handle.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_16; // 16分频
    // spi_handle.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_64; // 64分频
    // spi_handle.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_256; // 256分频
    spi_handle.Init.FirstBit = SPI_FIRSTBIT_MSB;                 // 最高位先发送
    spi_handle.Init.TIMode = SPI_TIMODE_DISABLE;                 // 禁用TIM模式
    spi_handle.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE; // 禁用CRC校验
    spi_handle.Init.CRCPolynomial = 7;                           // CRC多项式
    HAL_SPI_Init(&spi_handle);
}
u32 g_w25q_spi_err_cnt = 0;
/**
 * @brief 发送并接收一个字节数据
 *
 * @param data 要发送的字节数据
 * @return uint8_t 接收的字节数据
 */
uint8_t w25q128_spi_swap_byte(uint8_t data)
{
    uint8_t recv_data = FLASH_DummyByte;
    uint32_t retry;
    for (retry = 0; retry < 3u; retry++)
    {
        if (HAL_SPI_TransmitReceive(&spi_handle, &data, &recv_data, 1, 2) == HAL_OK)
            return recv_data;
        if ((spi_handle.ErrorCode & HAL_SPI_ERROR_OVR) == 0u)
            break; /* MODF / 其它错误，重试无意义，立即退出 */

        // if (HAL_SPI_TransmitReceive(&spi_handle, &data, &recv_data, 1, 10) == HAL_OK)
        //     return recv_data;
        __HAL_SPI_CLEAR_OVRFLAG(&spi_handle); // 清除溢出标志位
    }
    g_w25q_spi_err_cnt++;

    return FLASH_DummyByte;
}

uint16_t w25q128_read_id(void)
{
    uint16_t device_id = 0;
    // W25Q128_CS(0);
    w25q128_CS_low;
    w25q128_spi_swap_byte(FLASH_ManufactDeviceID);
    w25q128_spi_swap_byte(0x00);
    w25q128_spi_swap_byte(0x00);
    w25q128_spi_swap_byte(0x00);
    device_id = w25q128_spi_swap_byte(FLASH_DummyByte) << 8;
    device_id |= w25q128_spi_swap_byte(FLASH_DummyByte);

    // W25Q128_CS(1);
    w25q128_CS_high;
    return device_id;
}
/**
 * @brief 写使能
 *
 * @param data 要发送的字节数据
 */
void w25q128_writ_enable(void)
{
    w25q128_CS_low;
    w25q128_spi_swap_byte(FLASH_WriteEnable);
    w25q128_CS_high;
}

/**
 * @brief 读取状态寄存器1
 *
 * @return uint8_t 状态寄存器1的值
 */
uint8_t w25q128_read_sr1(void)
{
    uint8_t recv_data = 0;

    w25q128_CS_low;
    w25q128_spi_swap_byte(FLASH_ReadStatusReg1);
    recv_data = w25q128_spi_swap_byte(FLASH_DummyByte);
    w25q128_CS_high;

    return recv_data;
}


/**
 * @brief 等待芯片空闲（WIP 位清零）
 * @param timeout_ms 最长等待时间(ms)
 * @return true 已空闲；false 超时或 SPI 通信出错
 */
bool w25q128_wait_busy(uint32_t timeout_ms)
{
    uint32_t start = HAL_GetTick();
    uint32_t err0 = g_w25q_spi_err_cnt;

    while ((w25q128_read_sr1() & 0x01u) == 0x01u)
    {
        if (g_w25q_spi_err_cnt != err0) /* SPI 已出错，读回的是假 0xFF，再等没意义 */
            return false;

        if ((HAL_GetTick() - start) >= timeout_ms) /* 无符号相减，天然处理 49 天回绕 */
        {
            g_w25q_spi_err_cnt++; /* 计入失败，上层靠它判错，见下文 */
            return false;
        }
    }
    return true;
}
// void w25q128_wait_busy(void)
// {
//     while ((w25q128_read_sr1() & 0x01) == 0x01);
// }

/**
 * @param address 要发送的地址
 */
void w25q128_send_address(uint32_t address)
{
    w25q128_spi_swap_byte(address >> 16);
    w25q128_spi_swap_byte(address >> 8);
    w25q128_spi_swap_byte(address); //
}

/**
 * @brief 读取数据
 *
 * @param address 要读取的地址
 * @param data 接收的数据指针
 * @param size 要读取的数据大小
 */
void w25q128_read_data(uint32_t address, uint8_t *data, uint32_t size)
{
    uint32_t i = 0;
    w25q128_CS_low;
    w25q128_spi_swap_byte(FLASH_ReadData); /* 发送读取指令 */
    w25q128_send_address(address);

    for (i = 0; i < size; i++)
        data[i] = w25q128_spi_swap_byte(FLASH_DummyByte);
    w25q128_CS_high;
    // (void)w25q128_wait_busy(W25Q_WAIT_BUSY_TIMEOUT_PAGE_MS);
}

/**
 * @brief 写入页
 *
 * @param address 要写入的地址
 * @param data 要写入的数据指针
 * @param size 要写入的数据大小
 */
void w25q128_write_page(uint32_t address, uint8_t *data, uint16_t size)
{
    uint16_t i = 0;
    w25q128_writ_enable(); // 写使能

    w25q128_CS_low;
    w25q128_spi_swap_byte(FLASH_PageProgram); ///* 发送页写入指令 */
    w25q128_send_address(address);            ///* 发送地址 */

    for (i = 0; i < size; i++)
        w25q128_spi_swap_byte(data[i]); ///* 发送数据 */

    w25q128_CS_high;
    // 等待空闲
    // w25q128_wait_busy();
    (void)w25q128_wait_busy(W25Q_WAIT_BUSY_TIMEOUT_PAGE_MS);
}

/**
 * @brief 扇区擦除
 *
 * @param address 要擦除的扇区地址
 */
void w25q128_erase_sector(uint32_t address)
{
    if (!w25q128_wait_busy(W25Q_WAIT_BUSY_TIMEOUT_ERASE_MS))   /* 先确认空闲 */
        return;                                                 /* 未空闲，别发 WREN */
    w25q128_writ_enable();                                      /* 空闲了，WREN 必被接受 */
    w25q128_CS_low;
    w25q128_spi_swap_byte(FLASH_SectorErase);
    w25q128_send_address(address);
    w25q128_CS_high;
    (void)w25q128_wait_busy(W25Q_WAIT_BUSY_TIMEOUT_ERASE_MS);
}
// void w25q128_erase_sector(uint32_t address)
// {
//     // 写使能
//     w25q128_writ_enable();
//     // 等待空闲
//     w25q128_wait_busy();
//     // 拉低片选
//     w25q128_CS_low;
//     // 发送扇区擦除指令
//     w25q128_spi_swap_byte(FLASH_SectorErase);
//     // 发送地址
//     w25q128_send_address(address);
//     // 拉高片选
//     w25q128_CS_high;
//     // 等待空闲
//     w25q128_wait_busy();
// }
