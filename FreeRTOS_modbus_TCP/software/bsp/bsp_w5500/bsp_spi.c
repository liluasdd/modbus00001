#include "bsp_spi.h"
#include "stm32f1xx_hal.h"      /* ??????? HAL ???? */
//#include "spi.h"                /* ?? hspi1 ? spi.h ? extern ???,???? */

extern SPI_HandleTypeDef g_w5500_spi;
void GPIO_SetBits(GPIO_TypeDef *GPIOx, uint16_t GPIO_Pin)
{
    GPIOx->BSRR = GPIO_Pin; // 设置指定的位为1
}

/**
 * @brief  Clears the selected data port bits.
 * @param  GPIOx: where x can be (A..G) to select the GPIO peripheral.
 * @param  GPIO_Pin: specifies the port bits to be written.
 *   This parameter can be any combination of GPIO_Pin_x where x can be (0..15).
 * @retval None
 */
void GPIO_ResetBits(GPIO_TypeDef *GPIOx, uint16_t GPIO_Pin)
{
    GPIOx->BRR = GPIO_Pin;
}

void SPI_Init_Config(void) // 或叫 SPIx_Init / SPI_Configuration
{
    // 1. 开 SPI 和 GPIO 时钟
    // 2. 配 SCK/MOSI 为复用推挽，MISO 为浮空输入
    // 3. SPI_Init()：主机模式、8位、CPOL=0/CPHA=0、软件NSS、分频先给 8 或 16
    // 4. SPI_Cmd(ENABLE)
}

uint8_t SPI_Send_Byte(uint8_t txData) // 名字必须和 w5500_conf.c 里的一致
{
    uint8_t rxData = 0xFF;
    
    // // 1. 发送前，先清空可能存在的脏数据
    // while (__HAL_SPI_GET_FLAG(&g_w5500_spi, SPI_FLAG_RXNE)) {
    //     (void)g_w5500_spi.Instance->DR; 
    // }

    HAL_SPI_TransmitReceive(&g_w5500_spi, &txData, &rxData, 1, 100);

    return rxData;
    /* // 等待发送缓冲区空闲  标准库实现
        while (SPI_I2S_GetFlagStatus(SPIx, SPI_I2S_FLAG_TXE) == RESET)
            ;
        SPI_I2S_SendData(SPIx, txData);
        while (SPI_I2S_GetFlagStatus(SPIx, SPI_I2S_FLAG_RXNE) == RESET)
            ;
        return SPI_I2S_ReceiveData(SPIx);
    */
}

uint8_t SPI_ReadByte(void)
{
    return SPI_Send_Byte(0xFF); // 发哑数据换回读值
}

// 可选：突发读写，接 FreeModbus 后提速用
void SPI_Read_Buf(uint8_t *buf, uint16_t len)
{
    while (len--)
        *buf++ = SPI_Send_Byte(0xFF);
}

void SPI_Write_Buf(uint8_t *buf, uint16_t len)
{
    while (len--)
        SPI_Send_Byte(*buf++);
}
