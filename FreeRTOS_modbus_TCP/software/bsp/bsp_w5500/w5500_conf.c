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

SPI_HandleTypeDef g_w5500_spi;

uint8_t SPI_SendByte(uint8_t byte)
{
  uint8_t rx_byte = 0xFF;
  HAL_SPI_TransmitReceive(&g_w5500_spi, &byte, &rx_byte, 1, 100);
  return rx_byte;

  // /* Loop while DR register in not emplty */
  // while (SPI_I2S_GetFlagStatus(WIZ_SPIx, SPI_I2S_FLAG_TXE) == RESET);
  // /* Send byte through the SPI1 peripheral */
  // SPI_I2S_SendData(WIZ_SPIx, byte);
  // /* Wait to receive a byte */
  // while (SPI_I2S_GetFlagStatus(WIZ_SPIx, SPI_I2S_FLAG_RXNE) == RESET);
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

void IINCHIP_WRITE(u32 addrbsb, u8 data) // 写入W5500寄存器
{
  WIZ_CS_LOW;
  SPI_SendByte((addrbsb & 0x00FF0000) >> 16);
  SPI_SendByte((addrbsb & 0x0000FF00) >> 8);
  SPI_SendByte((addrbsb & 0x000000F8) + 4);
  SPI_SendByte(data);
  WIZ_CS_HIGH;
}
uint8_t IINCHIP_READ(u32 addrbsb) // 读取W5500寄存器
{
  uint8_t data;
  WIZ_CS_LOW;
  SPI_SendByte((addrbsb >> 16) & 0xFF); /* 地址高 8 位 */
  SPI_SendByte((addrbsb >> 8) & 0xFF);  /* 地址中 8 位 */
  SPI_SendByte(addrbsb & 0xFF);         /* 地址低 8 位（含 BSB） */
  SPI_SendByte(0x00);                   /* 控制字节：读、可变长度 */
  data = SPI_SendByte(0xFF);            /* 读数据 */
  WIZ_CS_HIGH;
  return data;

  // uint8_t data;
  // WIZ_CS_LOW;
  // SPI_SendByte((addrbsb & 0x00FF0000) >> 16);
  // SPI_SendByte((addrbsb & 0x0000FF00) >> 8);
  // SPI_SendByte((addrbsb & 0x000000F8));
  // data = SPI_SendByte(0xFF);
  // WIZ_CS_HIGH;
  // return data;
}

CONFIG_MSG ConfigMsg;      /*配置结构体*/
EEPROM_MSG_STR EEPROM_MSG; /*EEPROM存储信息结构体*/

/*定义MAC地址,如果多块W5500网络适配板在同一现场工作，请使用不同的MAC地址*/
u8 mac[6] = {0x00, 0x08, 0xdc, 0x11, 0x11, 0x11};

/*定义默认IP信息*/
// u8 local_ip[4] = {192, 168, 1, 88};      /*定义W5500默认IP地址*/
// u8 subnet[4] = {255, 255, 255, 0};       /*定义W5500默认子网掩码*/
// u8 gateway[4] = {192, 168, 1, 1};        /*定义W5500默认网关*/
// u8 dns_server[4] = {114, 114, 114, 114}; /*定义W5500默认DNS*/
u8 local_ip[4] = {192, 168, 10, 88};      /*定义W5500默认IP地址*/
u8 subnet[4] = {255, 255, 255, 0};       /*定义W5500默认子网掩码*/
u8 gateway[4] = {192, 168, 10, 1};        /*定义W5500默认网关*/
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
void gpio_for_w5500_config(void)
{
  GPIO_InitTypeDef gpio_initstruct = {0};

  /* 1. 开时钟 */
  WIZ_SPI_CLK_ENABLE();         /* SPI2 时钟 */
  __HAL_RCC_GPIOB_CLK_ENABLE(); /* PB 口时钟 */
  // __HAL_RCC_AFIO_CLK_ENABLE(); /* AFIO 时钟 */

  /* 2. 释放 JTAG（保险，PB13/14/15 本身不是 JTAG，但 PB3/4/PA15 是） */
  __HAL_AFIO_REMAP_SWJ_NOJTAG();

  /* 3. SPI2 引脚：PB13=SCK, PB14=MISO, PB15=MOSI */
  gpio_initstruct.Pin = GPIO_PIN_13 | GPIO_PIN_15; /* SCK, MOSI 复用推挽 */
  gpio_initstruct.Mode = GPIO_MODE_AF_PP;
  gpio_initstruct.Pull = GPIO_NOPULL;
  gpio_initstruct.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(GPIOB, &gpio_initstruct);

  gpio_initstruct.Pin = GPIO_PIN_14;      /* MISO 复用输入 */
  gpio_initstruct.Mode = GPIO_MODE_INPUT; /* 或 GPIO_MODE_AF_INPUT */
  gpio_initstruct.Pull = GPIO_PULLUP;     /* 上拉，避免浮空 */
  HAL_GPIO_Init(GPIOB, &gpio_initstruct);

  /* 4. CS：PB12 推挽输出，空闲高 */
  gpio_initstruct.Pin = GPIO_PIN_12;
  gpio_initstruct.Mode = GPIO_MODE_OUTPUT_PP;
  gpio_initstruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOB, &gpio_initstruct);
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_12, GPIO_PIN_SET); /* CS 高 */

  /* 5. RST：PB10 推挽输出，空闲高 */
  gpio_initstruct.Pin = GPIO_PIN_10;
  HAL_GPIO_Init(GPIOB, &gpio_initstruct);
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_10, GPIO_PIN_SET); /* RST 高 */

  /* PB11：W5500 INT 输入，上拉，下降沿触发 */
  gpio_initstruct.Pin = GPIO_PIN_11;
  gpio_initstruct.Mode = GPIO_MODE_IT_FALLING; /* 中断模式，下降沿触发 */
  gpio_initstruct.Pull = GPIO_PULLUP;          /* 上拉，W5500 开漏输出需要 */
  HAL_GPIO_Init(GPIOB, &gpio_initstruct);

  WIZ_CS_HIGH;
  WIZ_RST_HIGH;

  // /* 6. 最后初始化 SPI 外设 */
  // g_w5500_spi.Instance = WIZ_SPI;                    // SPI2
  // g_w5500_spi.Init.Mode = SPI_MODE_MASTER;           // 主模式
  // g_w5500_spi.Init.Direction = SPI_DIRECTION_2LINES; // 2线模式
  // g_w5500_spi.Init.DataSize = SPI_DATASIZE_8BIT;     // 8位数据
  // g_w5500_spi.Init.CLKPolarity = SPI_POLARITY_LOW;   // 低电平有效
  // g_w5500_spi.Init.CLKPhase = SPI_PHASE_1EDGE;       // 第一个边沿
  // g_w5500_spi.Init.NSS = SPI_NSS_SOFT;               // 软件控制
  // // g_w5500_spi.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_8;// 8分频
  // g_w5500_spi.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_32; // 32分频
  // g_w5500_spi.Init.FirstBit = SPI_FIRSTBIT_MSB;
  // g_w5500_spi.Init.TIMode = SPI_TIMODE_DISABLE;
  // g_w5500_spi.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  // g_w5500_spi.Init.CRCPolynomial = 7;// 7位多项式
  // HAL_SPI_Init(&g_w5500_spi);

  /* 初始化 SPI 外设 */
  g_w5500_spi.Instance = WIZ_SPI;
  g_w5500_spi.Init.Mode = SPI_MODE_MASTER;
  g_w5500_spi.Init.Direction = SPI_DIRECTION_2LINES;
  g_w5500_spi.Init.DataSize = SPI_DATASIZE_8BIT;
  g_w5500_spi.Init.CLKPolarity = SPI_POLARITY_LOW; // Mode 0
  g_w5500_spi.Init.CLKPhase = SPI_PHASE_1EDGE;     // Mode 0
  g_w5500_spi.Init.NSS = SPI_NSS_SOFT;
  g_w5500_spi.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_16; // 36MHz/16 = 2.25MHz
  g_w5500_spi.Init.FirstBit = SPI_FIRSTBIT_MSB;
  g_w5500_spi.Init.TIMode = SPI_TIMODE_DISABLE;
  g_w5500_spi.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  g_w5500_spi.Init.CRCPolynomial = 7; // 即使关闭了CRC，也建议写上默认值，保持结构体完整

  if (HAL_SPI_Init(&g_w5500_spi) != HAL_OK)
    while (1)
      ;
  __HAL_SPI_ENABLE(&g_w5500_spi);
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

/**
 * @brief  读取 W5500 版本号（VERSIONR = 0x0039）
 * @return 版本号，正常应为 0x04
 */
uint8_t W5500_ReadVersion(void)
{
  uint8_t ver;

  /* 1. 硬件复位 W5500 */
  WIZ_RST_LOW;
  HAL_Delay(10); // 拉低 10ms，满足 >500us 的要求
  WIZ_RST_HIGH;
  HAL_Delay(50); // 释放后等待 50ms，确保芯片内部时钟和逻辑稳定
  printf("RST released, reading version...\r\n");

  /* 2. 选中 W5500 */
  WIZ_CS_LOW;
  __NOP();
  __NOP();
  __NOP();

  /* 3. 发送 16位偏移地址：0x0039 (VERSIONR) */
  SPI_Send_Byte(0x00); /* 地址高字节 */
  SPI_Send_Byte(0x39); /* 地址低字节 (注意：这里必须是 0x39，不是 0x2F！) */

  /* 4. 发送 8位控制字节：0x00
     (BSB=00000通用寄存器, RWB=0读操作, OM=00可变数据长度模式) */
  SPI_Send_Byte(0x00);

  /* 5. 发送哑数据 0xFF，产生时钟，读回版本号 */
  ver = SPI_Send_Byte(0xFF);

  /* 6. 释放 W5500 */
  WIZ_CS_HIGH;

  return ver;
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
