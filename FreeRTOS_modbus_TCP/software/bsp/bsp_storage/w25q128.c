#include "w25q128.h"

SPI_HandleTypeDef spi_w25qxx_handle = {0};
void w25q128_spi_init(void)
{
    spi_w25qxx_handle.Instance = SPI1;                                   // SPI1实例
    spi_w25qxx_handle.Init.Mode = SPI_MODE_MASTER;                       // 主模式
    spi_w25qxx_handle.Init.Direction = SPI_DIRECTION_2LINES;             // 双线模式
    spi_w25qxx_handle.Init.DataSize = SPI_DATASIZE_8BIT;                 // 8位数据大小
    spi_w25qxx_handle.Init.CLKPolarity = SPI_POLARITY_LOW;               /* CPOL = 0 */
    spi_w25qxx_handle.Init.CLKPhase = SPI_PHASE_1EDGE;                   /* CPHA = 0 */
    spi_w25qxx_handle.Init.NSS = SPI_NSS_SOFT;                           // 软件控制NSS
    spi_w25qxx_handle.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_16; // 16分频
    // spi_w25qxx_handle.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_64; // 64分频
    // spi_w25qxx_handle.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_256; // 256分频
    spi_w25qxx_handle.Init.FirstBit = SPI_FIRSTBIT_MSB;                 // 最高位先发送
    spi_w25qxx_handle.Init.TIMode = SPI_TIMODE_DISABLE;                 // 禁用TIM模式
    spi_w25qxx_handle.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE; // 禁用CRC校验
    spi_w25qxx_handle.Init.CRCPolynomial = 7;                           // CRC多项式
    HAL_SPI_Init(&spi_w25qxx_handle);
}

#define W25Q_WAIT_BUSY_TIMEOUT_PAGE_MS 10u   /* 页编程最大 3ms */
#define W25Q_WAIT_BUSY_TIMEOUT_ERASE_MS 500u /* 扇区擦除最大 400ms */
#define W25Q_WAIT_BUSY_TIMEOUT_READ_MS 20u   /* 读前确认空闲：芯片无响应时快速失败，不拖住启动 */

volatile u32 g_w25q_spi_err_cnt = 0; // SPI 通信错误计数
/**
 * @brief 发送并接收一个字节数据
 *
 * @param data 要发送的字节数据
 * @return uint8_t 接收的字节数据
 */
uint8_t w25q128_spi_swap_byte(uint8_t data)
{
    uint8_t recv_data = FLASH_DummyByte;

    for (uint8_t retry = 0; retry < 3u; retry++)
    {
        /* 发送并接收一个字节数据 */
        if (HAL_SPI_TransmitReceive(&spi_w25qxx_handle, &data, &recv_data, 1, 3) == HAL_OK)
            return recv_data;

        __HAL_SPI_CLEAR_OVRFLAG(&spi_w25qxx_handle);   /* 清脏数据/溢出 */
        spi_w25qxx_handle.State = HAL_SPI_STATE_READY; /* 兜底，防卡 BUSY */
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
 * @return W25Q_OK 已空闲；W25Q_ERR_SPI SPI 通信出错；W25Q_ERR_TIMEOUT 超时
 */
w25q_err_t w25q128_wait_busy(uint32_t timeout_ms)
{
    uint32_t start = HAL_GetTick();
    uint32_t err0 = g_w25q_spi_err_cnt;

    /* 判断调度器是否已启动，决定使用哪种延时策略 */
    bool scheduler_running = (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED);
    /* 等待 WIP 位清零 */
    while ((w25q128_read_sr1() & 0x01u) != 0u)
    {
        /* 1. SPI 硬件故障检测 */
        if (g_w25q_spi_err_cnt != err0)
            return W25Q_ERR_SPI; // SPI 通信出错

        /* 2. 超时检测 (无符号相减防回绕) */
        if ((HAL_GetTick() - start) >= timeout_ms)
            return W25Q_ERR_TIMEOUT; // 超时

        /* 3. 调度策略：调度器运行则挂起 1ms 省电，未运行则死等 */
        if (scheduler_running)
        {
            vTaskDelay(pdMS_TO_TICKS(1));
        }
        else
        {
            /* 调度器未启动时，使用 HAL_Delay 或空循环防止死锁 */
            HAL_Delay(1);
        }
    }
    return W25Q_OK; // 已空闲
}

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
w25q_err_t w25q128_read_data(uint32_t address, uint8_t *data, uint32_t size)
{

    uint32_t i = 0;
    uint32_t err0 = g_w25q_spi_err_cnt;
    w25q_err_t w = w25q128_wait_busy(W25Q_WAIT_BUSY_TIMEOUT_READ_MS);
    if (w != W25Q_OK)
        return w;

    w25q128_CS_low;
    w25q128_spi_swap_byte(FLASH_ReadData);
    w25q128_send_address(address);
    for (i = 0; i < size; i++)
        data[i] = w25q128_spi_swap_byte(FLASH_DummyByte);
    w25q128_CS_high;

    return (g_w25q_spi_err_cnt == err0) ? W25Q_OK : W25Q_ERR_SPI;
}

/**
 * @brief 写入页
 *
 * @param address 要写入的地址
 * @param data 要写入的数据指针
 * @param size 要写入的数据大小
 */
w25q_err_t w25q128_write_page(uint32_t address, uint8_t *data, uint16_t size)
{
    uint16_t i = 0;
    uint32_t err0 = g_w25q_spi_err_cnt;
    w25q_err_t w;

    /* 写前先确认空闲，否则 WREN 会被芯片直接忽略 */
    w = w25q128_wait_busy(W25Q_WAIT_BUSY_TIMEOUT_ERASE_MS);
    if (w != W25Q_OK)
        return w;

    w25q128_writ_enable(); // 写使能/* 0x06 */

    w25q128_CS_low;
    w25q128_spi_swap_byte(FLASH_PageProgram); // 写页/* 0x02 */
    w25q128_send_address(address);            // 发送地址/*4字节 */
    for (i = 0; i < size; i++)
        w25q128_spi_swap_byte(data[i]); // 发送数据/*size字节 */
    w25q128_CS_high;

    w = w25q128_wait_busy(W25Q_WAIT_BUSY_TIMEOUT_PAGE_MS); // 等待写入完成/* 10ms */
    if (w != W25Q_OK)
        return w;

    return (g_w25q_spi_err_cnt == err0) ? W25Q_OK : W25Q_ERR_SPI;
}

/**
 * @brief 扇区擦除
 *
 * @param address 要擦除的扇区地址
 */
w25q_err_t w25q128_erase_sector(uint32_t address)
{
    uint32_t err0 = g_w25q_spi_err_cnt;
    w25q_err_t w = w25q128_wait_busy(W25Q_WAIT_BUSY_TIMEOUT_ERASE_MS);
    if (w != W25Q_OK)
        return w;

    w25q128_writ_enable();
    w25q128_CS_low;
    w25q128_spi_swap_byte(FLASH_SectorErase);
    w25q128_send_address(address);
    w25q128_CS_high;

    w = w25q128_wait_busy(W25Q_WAIT_BUSY_TIMEOUT_ERASE_MS);
    if (w != W25Q_OK)
        return w;

    return (g_w25q_spi_err_cnt == err0) ? W25Q_OK : W25Q_ERR_SPI;
}
