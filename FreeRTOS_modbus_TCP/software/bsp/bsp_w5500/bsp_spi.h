#ifndef __BSP_SPI_H
#define __BSP_SPI_H
// #include "stm32f10x.h"
#include "stm32f1xx_hal.h"

#define SPIx                    SPI1        // °´Äã°å×Ó¸Ä
#define SPIx_CLK                RCC_APB2Periph_SPI1

void GPIO_ResetBits(GPIO_TypeDef* GPIOx, uint16_t GPIO_Pin);
void GPIO_SetBits(GPIO_TypeDef* GPIOx, uint16_t GPIO_Pin);


void     SPI_Init_Config(void);
uint8_t  SPI_Send_Byte(uint8_t txData);
uint8_t  SPI_ReadByte(void);
void     SPI_Read_Buf(uint8_t *buf, uint16_t len);
void     SPI_Write_Buf(uint8_t *buf, uint16_t len);

#endif
