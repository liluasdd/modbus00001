/*
**************************************************************************************************
* @file    		w5500_conf.c
* @author  		WIZnet Software Team
* @version 		V1.0
* @date    		2015-02-14
* @brief  		配置MCU，移植W5500程序需要修改的文件，配置W5500的MAC和IP地址
**************************************************************************************************
*/
#include <stdio.h>
#include <string.h>

#include "main.h"
#include "stm32f1xx_hal.h"
#include "w5500.h"
#include "socket.h"
#include <string.h>

// #include "stm32f10x.h"
#include "w5500_conf.h"
#include "utility.h"
#include "w5500.h"
#include "bsp_spi.h"

SPI_HandleTypeDef hspi1; /* 用 SPI2 时改叫 hspi2，或统一叫 hspi_w5500 */

void W5500_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};

  /* 1. 开 SPI 所在端口的时钟 */
  WIZ_SPIx_GPIO_CLK_ENABLE();
  /* CS / RST / INT 若和 SPI 不同口，这里补开对应时钟 */
  __HAL_RCC_GPIOA_CLK_ENABLE();

  /* 2. CS：推挽输出，默认高 */
  HAL_GPIO_WritePin(WIZ_CS_PORT, WIZ_CS_PIN, GPIO_PIN_SET);
  GPIO_InitStruct.Pin = WIZ_CS_PIN;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(WIZ_CS_PORT, &GPIO_InitStruct);

  /* 3. RST：推挽输出，默认高 */
  HAL_GPIO_WritePin(WIZ_RST_PORT, WIZ_RST_PIN, GPIO_PIN_SET);
  GPIO_InitStruct.Pin = WIZ_RST_PIN;
  HAL_GPIO_Init(WIZ_RST_PORT, &GPIO_InitStruct);

  /* 4. SCK / MOSI：复用推挽 */
  GPIO_InitStruct.Pin = WIZ_SPI_SCLK_PIN | WIZ_SPI_MOSI_PIN;
  GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(WIZ_SPI_SCLK_PORT, &GPIO_InitStruct);

  /* 5. MISO：浮空输入 */
  GPIO_InitStruct.Pin = WIZ_SPI_MISO_PIN;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(WIZ_SPI_MISO_PORT, &GPIO_InitStruct);

  /* 6. INT：上拉输入（不用中断可删） */
  GPIO_InitStruct.Pin = WIZ_INT_PIN;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(WIZ_INT_PORT, &GPIO_InitStruct);
}

void W5500_SPI_Init(void)
{
  WIZ_SPIx_CLK_ENABLE();

  hspi1.Instance = WIZ_SPIx;
  hspi1.Init.Mode = SPI_MODE_MASTER;
  hspi1.Init.Direction = SPI_DIRECTION_2LINES;
  hspi1.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi1.Init.CLKPolarity = SPI_POLARITY_LOW; /* Mode 0 */
  hspi1.Init.CLKPhase = SPI_PHASE_1EDGE;     /* Mode 0 */
  hspi1.Init.NSS = SPI_NSS_SOFT;
  hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_8;
  hspi1.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi1.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi1.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi1.Init.CRCPolynomial = 7;
  HAL_SPI_Init(&hspi1);
}

uint8_t SPI_SendByte(uint8_t byte)
{
  uint8_t rx_byte = 0xFF;
  HAL_SPI_TransmitReceive(&hspi1, &byte, &rx_byte, 1, 100);
  return rx_byte;

  // /* Loop while DR register in not emplty */
  // while (SPI_I2S_GetFlagStatus(WIZ_SPIx, SPI_I2S_FLAG_TXE) == RESET)
  //   ;
  // /* Send byte through the SPI1 peripheral */
  // SPI_I2S_SendData(WIZ_SPIx, byte);
  // /* Wait to receive a byte */
  // while (SPI_I2S_GetFlagStatus(WIZ_SPIx, SPI_I2S_FLAG_RXNE) == RESET)
  //   ;
  // /* Return the byte read from the SPI bus */
  // return SPI_I2S_ReceiveData(WIZ_SPIx);
}

void W5500_Reset(void)
{
  WIZ_RST_LOW;
  HAL_Delay(2);
  WIZ_RST_HIGH;
  HAL_Delay(100);
}

void IINCHIP_WRITE(u32 addrbsb, u8 data) //写入W5500寄存器
{
  WIZ_CS_LOW;
  SPI_SendByte((addrbsb & 0x00FF0000) >> 16);
  SPI_SendByte((addrbsb & 0x0000FF00) >> 8);
  SPI_SendByte((addrbsb & 0x000000F8) + 4);
  SPI_SendByte(data);
  WIZ_CS_HIGH;
}
uint8_t IINCHIP_READ(u32 addrbsb) //读取W5500寄存器
{
  uint8_t data;
  WIZ_CS_LOW;
  SPI_SendByte((addrbsb & 0x00FF0000) >> 16);
  SPI_SendByte((addrbsb & 0x0000FF00) >> 8);
  SPI_SendByte((addrbsb & 0x000000F8));
  data = SPI_SendByte(0xFF);
  WIZ_CS_HIGH;
  return data;
}

CONFIG_MSG ConfigMsg;      /*配置结构体*/
EEPROM_MSG_STR EEPROM_MSG; /*EEPROM存储信息结构体*/

/*定义MAC地址,如果多块W5500网络适配板在同一现场工作，请使用不同的MAC地址*/
u8 mac[6] = {0x00, 0x08, 0xdc, 0x11, 0x11, 0x11};

/*定义默认IP信息*/
u8 local_ip[4] = {192, 168, 1, 88};      /*定义W5500默认IP地址*/
u8 subnet[4] = {255, 255, 255, 0};       /*定义W5500默认子网掩码*/
u8 gateway[4] = {192, 168, 1, 1};        /*定义W5500默认网关*/
u8 dns_server[4] = {114, 114, 114, 114}; /*定义W5500默认DNS*/

u16 local_port = 5000; /*定义本地端口*/

/*定义远端IP信息*/
u8 remote_ip[4] = {192, 168, 1, 102}; /*远端IP地址*/
u16 remote_port = 5000;               /*远端端口号*/

/*IP配置方法选择，请自行选择*/
u8 ip_from = IP_FROM_DEFINE;

u8 dhcp_ok = 0;    /*dhcp成功获取IP*/
u32 ms = 0;        /*毫秒计数*/
u32 dhcp_time = 0; /*DHCP运行计数*/
u8 ntptimer = 0;   /*NPT秒计数*/
// vu8 ntptimer = 0;     /*NPT秒计数*/

/**
 *@brief		配置W5500的IP地址
 *@param		无
 *@return	无
 */
void set_w5500_ip(void)
{

  /*复制定义的配置信息到配置结构体*/
  memcpy(ConfigMsg.mac, mac, 6);
  memcpy(ConfigMsg.lip, local_ip, 4);
  memcpy(ConfigMsg.sub, subnet, 4);
  memcpy(ConfigMsg.gw, gateway, 4);
  memcpy(ConfigMsg.dns, dns_server, 4);
  if (ip_from == IP_FROM_DEFINE)
    printf(" 使用定义的IP信息配置W5500\r\n");

  /*使用EEPROM存储的IP参数*/
  if (ip_from == IP_FROM_EEPROM)
  {

    /*从EEPROM中读取IP配置信息*/
    // read_config_from_eeprom();

    /*如果读取EEPROM中MAC信息,如果已配置，则可使用*/
    if (*(EEPROM_MSG.mac) == 0x00 && *(EEPROM_MSG.mac + 1) == 0x08 && *(EEPROM_MSG.mac + 2) == 0xdc)
    {
      printf(" IP from EEPROM\r\n");
      /*复制EEPROM配置信息到配置的结构体变量*/
      memcpy(ConfigMsg.lip, EEPROM_MSG.lip, 4);
      memcpy(ConfigMsg.sub, EEPROM_MSG.sub, 4);
      memcpy(ConfigMsg.gw, EEPROM_MSG.gw, 4);
    }
    else
    {
      printf(" EEPROM未配置,使用定义的IP信息配置W5500,并写入EEPROM\r\n");
      // write_config_to_eeprom(); /*使用默认的IP信息，并初始化EEPROM中数据*/
    }
  }

  /*使用DHCP获取IP参数，需调用DHCP子函数*/
  if (ip_from == IP_FROM_DHCP)
  {
    //		/*复制DHCP获取的配置信息到配置结构体*/
    //		if(dhcp_ok==1)
    //		{
    //			printf(" IP from DHCP\r\n");
    //			memcpy(ConfigMsg.lip,DHCP_GET.lip, 4);
    //			memcpy(ConfigMsg.sub,DHCP_GET.sub, 4);
    //			memcpy(ConfigMsg.gw,DHCP_GET.gw, 4);
    //			memcpy(ConfigMsg.dns,DHCP_GET.dns,4);
    //		}
    //		else
    //		{
    //			printf(" DHCP子程序未运行,或者不成功\r\n");
    //			printf(" 使用定义的IP信息配置W5500\r\n");
    //		}
  }

  /*以下配置信息，根据需要选用*/
  ConfigMsg.sw_ver[0] = FW_VER_HIGH;
  ConfigMsg.sw_ver[1] = FW_VER_LOW;

  /*将IP配置信息写入W5500相应寄存器*/
  setSUBR(ConfigMsg.sub);
  setGAR(ConfigMsg.gw);
  setSIPR(ConfigMsg.lip);

  getSIPR(local_ip);
  printf(" W5500 IP地址   : %d.%d.%d.%d\r\n", local_ip[0], local_ip[1], local_ip[2], local_ip[3]);
  getSUBR(subnet);
  printf(" W5500 子网掩码 : %d.%d.%d.%d\r\n", subnet[0], subnet[1], subnet[2], subnet[3]);
  getGAR(gateway);
  printf(" W5500 网关     : %d.%d.%d.%d\r\n", gateway[0], gateway[1], gateway[2], gateway[3]);
}

/**
 *@brief		配置W5500的MAC地址
 *@param		无
 *@return	无
 */
void set_w5500_mac(void)
{
  memcpy(ConfigMsg.mac, mac, 6);
  setSHAR(ConfigMsg.mac); /**/

#ifdef _DHCP_
  memcpy(DHCP_GET.mac, mac, 6); /* 仅当工程启用 DHCP 时才编译 */
#endif
}
/**
 *@brief		配置W5500的GPIO接口（HAL库版本）
 *@param		无
 *@return	无
 */
SPI_HandleTypeDef g_w5500_spi; /* W5500 专用 SPI 句柄，全局保存 */

void gpio_for_w5500_config(void)
{
  // 初始化GPIO结构体
  GPIO_InitTypeDef gpio_initstruct = {0};

  /* 1. 开时钟 */
  __HAL_RCC_AFIO_CLK_ENABLE(); // 开启AFIO时钟
  __HAL_RCC_SPI1_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOC_CLK_ENABLE(); /* RESET/INT 所在端口按需打开，没用到可删 */

  /* 2. SPI 复用引脚：SCLK / MISO / MOSI 配成复用推挽+复用 */
  gpio_initstruct.Mode = GPIO_MODE_AF_PP;
  gpio_initstruct.Pull = GPIO_PULLUP;
  gpio_initstruct.Speed = GPIO_SPEED_FREQ_HIGH;

  gpio_initstruct.Pin = WIZ_SPI_SCLK_PIN; /* SCK  */
  HAL_GPIO_Init(WIZ_SPI_SCLK_PORT, &gpio_initstruct);
  gpio_initstruct.Pin = WIZ_SPI_MISO_PIN; /* MISO */
  HAL_GPIO_Init(WIZ_SPI_MISO_PORT, &gpio_initstruct);
  gpio_initstruct.Pin = WIZ_SPI_MOSI_PIN; /* MOSI */
  HAL_GPIO_Init(WIZ_SPI_MOSI_PORT, &gpio_initstruct);

  /* 3. CS 片选：普通推挽输出，初始化拉高（选中前默认不选中） */
  gpio_initstruct.Pin = WIZ_CS_PIN;
  gpio_initstruct.Mode = GPIO_MODE_OUTPUT_PP;
  gpio_initstruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(WIZ_CS_PORT, &gpio_initstruct);
  HAL_GPIO_WritePin(WIZ_CS_PORT, WIZ_CS_PIN, GPIO_PIN_SET);

  /* 4. RESET：推挽输出，初始化拉高 */
  gpio_initstruct.Pin = WIZ_RST_PIN;
  gpio_initstruct.Mode = GPIO_MODE_OUTPUT_PP;
  gpio_initstruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(WIZ_RST_PORT, &gpio_initstruct);
  HAL_GPIO_WritePin(WIZ_RST_PORT, WIZ_RST_PIN, GPIO_PIN_SET);

  /* 5. INT：上拉输入 */
  gpio_initstruct.Pin = WIZ_INT_PIN;
  gpio_initstruct.Mode = GPIO_MODE_INPUT;
  gpio_initstruct.Pull = GPIO_PULLUP;
  HAL_GPIO_Init(WIZ_INT_PORT, &gpio_initstruct);

  /* 6. SPI1 外设配置（对应原来 SPI_Init + SPI_Cmd） */
  g_w5500_spi.Instance = WIZ_SPIx; /* SPI1 */
  g_w5500_spi.Init.Mode = SPI_MODE_MASTER;
  g_w5500_spi.Init.Direction = SPI_DIRECTION_2LINES;
  g_w5500_spi.Init.DataSize = SPI_DATASIZE_8BIT;
  g_w5500_spi.Init.CLKPolarity = SPI_POLARITY_HIGH; /* 原 SPI_CPOL_High */
  g_w5500_spi.Init.CLKPhase = SPI_PHASE_2EDGE;      /* 原 SPI_CPHA_2Edge */
  g_w5500_spi.Init.NSS = SPI_NSS_SOFT;
  g_w5500_spi.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_4;
  g_w5500_spi.Init.FirstBit = SPI_FIRSTBIT_MSB;
  g_w5500_spi.Init.TIMode = SPI_TIMODE_DISABLE;
  g_w5500_spi.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  g_w5500_spi.Init.CRCPolynomial = 7;
  if (HAL_SPI_Init(&g_w5500_spi) != HAL_OK)
  {
    /* 初始化失败：现场可在此处点一个故障灯或打印，便于定位 */
  }
  __HAL_SPI_ENABLE(&g_w5500_spi); /* 对应原 SPI_Cmd(..., ENABLE) */
}

/**
 *@brief		W5500片选信号设置函数
 *@param		val: 为“0”表示片选端口为低，为“1”表示片选端口为高
 *@return	无
 */
void wiz_cs(uint8_t val)
{
  if (val == LOW)
  {
    WIZ_CS_LOW;
    // 低电平选中
    // GPIO_ResetBits(WIZ_CS_PORT, WIZ_CS_PIN);
  }
  else if (val == HIGH)
  {
    WIZ_CS_HIGH;
    // GPIO_SetBits(WIZ_CS_PORT, WIZ_CS_PIN);
  }
}

/**
 *@brief		设置W5500的片选端口SCSn为低
 *@param		无
 *@return	无
 */
void iinchip_csoff(void)
{
  WIZ_CS_LOW;
  // wiz_cs(LOW);
}

/**
 *@brief		设置W5500的片选端口SCSn为高
 *@param		无
 *@return	无
 */
void iinchip_cson(void)
{
  WIZ_CS_HIGH;
  // wiz_cs(HIGH);
}

/**
 *@brief		W5500复位设置函数
 *@param		无
 *@return	无
 */
void reset_w5500(void)
{
  WIZ_RST_LOW;
  delay_us(2);
  WIZ_RST_HIGH;
  delay_ms(1600);

  // GPIO_ResetBits(WIZ_RST_PORT, WIZ_RST_PIN);
  // delay_us(2);
  // GPIO_SetBits(WIZ_RST_PORT, WIZ_RST_PIN);
  // delay_ms(1600);
}

/**
 *@brief  向W5500写入len字节数据
 *@param  addrbsb: 写入数据的地址（纯地址，不含 BSB）
 *@param  buf：写入数据
 *@param  len：数据长度
 *@return len：返回写入长度
 */
u16 wiz_write_buf(u32 addrbsb, u8 *buf, u16 len)
{
  u16 idx = 0;

  if (len == 0)
  {
    printf("Unexpected2 length 0\r\n");
    return 0;
  }

  iinchip_csoff();

  /* 3 字节地址 */
  SPI_Send_Byte((addrbsb >> 16) & 0xFF);
  SPI_Send_Byte((addrbsb >> 8) & 0xFF);
  SPI_Send_Byte(addrbsb & 0xFF);

  /* 控制字节：写 + 固定长度 */
  SPI_Send_Byte(0x1C);

  /* 长度 2 字节，先高后低 */
  SPI_Send_Byte((len >> 8) & 0xFF);
  SPI_Send_Byte(len & 0xFF);

  /* 数据 */
  for (idx = 0; idx < len; idx++)
  {
    SPI_Send_Byte(buf[idx]);
  }

  iinchip_cson();

  return len;
}

/**
 *@brief  从W5500读出len字节数据
 *@param  addrbsb: 读取数据的地址（纯地址，不含 BSB）
 *@param  buf：存放读取数据
 *@param  len：数据长度
 *@return len：返回读取长度
 */
u16 wiz_read_buf(u32 addrbsb, u8 *buf, u16 len)
{
  u16 idx = 0;

  if (len == 0)
  {
    printf("Unexpected2 length 0\r\n");
    return 0;
  }

  iinchip_csoff();

  /* 3 字节地址 */
  SPI_Send_Byte((addrbsb >> 16) & 0xFF);
  SPI_Send_Byte((addrbsb >> 8) & 0xFF);
  SPI_Send_Byte(addrbsb & 0xFF);

  /* 控制字节：读 + 固定长度 */
  SPI_Send_Byte(0x18);

  /* 长度 2 字节，先高后低 */
  SPI_Send_Byte((len >> 8) & 0xFF);
  SPI_Send_Byte(len & 0xFF);

  /* 读数据 */
  for (idx = 0; idx < len; idx++)
  {
    buf[idx] = SPI_Send_Byte(0xFF);
  }

  iinchip_cson();

  return len;
}

#if 0
/*w5500.c 里传给 wiz_read_buf 的 addr 低 8 位确实带了 BSB。
那 HAL 版就是把你贴的 IINCHIP_SpiSendData 换成 SPI_Send_Byte*/
u16 wiz_write_buf(u32 addrbsb, u8 *buf, u16 len)
{
    u16 idx = 0;
    if (len == 0)
    {
        printf("Unexpected2 length 0\r\n");
        return 0;
    }
    iinchip_csoff();
    SPI_Send_Byte((addrbsb & 0x00FF0000) >> 16);
    SPI_Send_Byte((addrbsb & 0x0000FF00) >> 8);
    SPI_Send_Byte((addrbsb & 0x000000F8) + 4);
    for (idx = 0; idx < len; idx++)
    {
        SPI_Send_Byte(buf[idx]);
    }
    iinchip_cson();
    return len;
}
u16 wiz_read_buf(u32 addrbsb, u8 *buf, u16 len)
{
    u16 idx = 0;
    if (len == 0)
    {
        printf("Unexpected2 length 0\r\n");
        return 0;
    }
    iinchip_csoff();
    SPI_Send_Byte((addrbsb & 0x00FF0000) >> 16);
    SPI_Send_Byte((addrbsb & 0x0000FF00) >> 8);
    SPI_Send_Byte(addrbsb & 0x000000F8);
    for (idx = 0; idx < len; idx++)
    {
        buf[idx] = SPI_Send_Byte(0x00);
    }
    iinchip_cson();
    return len;
}
#endif

// /**
//  *@brief		写配置信息到EEPROM
//  *@param		无
//  *@return	无
//  */
// void write_config_to_eeprom(void)
// {
//   u16 dAddr = 0;
//   //	ee_WriteBytes(ConfigMsg.mac,dAddr,(u8)EEPROM_MSG_LEN);			//写入配置信息到EEPROM
//   delay_ms(10);
// }

// /**
//  *@brief		从EEPROM读配置信息
//  *@param		无
//  *@return	无
//  */
// void read_config_from_eeprom(void)
// {
//   ee_ReadBytes(EEPROM_MSG.mac, 0, EEPROM_MSG_LEN);
//   delay_us(10);
// }

// /**
//  *@brief		STM32定时器2初始化
//  *@param		无
//  *@return	无
//  */
// void timer2_init(void)
// {
//   //	TIM2_Configuration();																		/* TIM2 定时配置 */
//   //	TIM2_NVIC_Configuration();															/* 定时器的中断优先级 */
//   //	RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2 , ENABLE);		/* TIM2 重新开时钟，开始计时 */
// }

/**
 *@brief		dhcp用到的定时器初始化
 *@param		无
 *@return	无
 */
void dhcp_timer_init(void)
{
  // timer2_init();
}

/**
 *@brief		ntp用到的定时器初始化
 *@param		无
 *@return	无
 */
void ntp_timer_init(void)
{
  // timer2_init();
}

// /**
//  *@brief		定时器2中断函数
//  *@param		无
//  *@return	无
//  */
// void timer2_isr(void)
// {
//   ms++;
//   if (ms >= 1000)
//   {
//     ms = 0;
//     dhcp_time++; /*DHCP定时加1S*/
// #ifndef __NTP_H__
//     ntptimer++; /*NTP重试时间加1S*/
// #endif
//   }
// }
// /**
//  *@brief		STM32系统软复位函数
//  *@param		无
//  *@return	无
//  */
// void reboot(void)
// {
//   pFunction Jump_To_Application;
//   u32 JumpAddress;
//   printf(" 系统重启中……\r\n");
//   JumpAddress = *(vu32 *)(0x00000004);
//   Jump_To_Application = (pFunction)JumpAddress;
//   Jump_To_Application();
// }
