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
#include "porttcp.h"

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
#include "dhcp.h"
#include "gpio.h"

#ifndef MB_TCP_SOCKET
#define MB_TCP_SOCKET 0 // 使用 Socket 0

#endif

SPI_HandleTypeDef g_w5500_spi;

static uint8_t SPI_SendByte(uint8_t byte)
{
  uint8_t rx_byte = 0xFF;
  HAL_SPI_TransmitReceive(&g_w5500_spi, &byte, &rx_byte, 1, 10); /* 100 → 10 */
  return rx_byte;
}

/* 写单字节：addrbsb 为 24 位寄存器宏，如 SIPR0 */
void IINCHIP_WRITE(u32 addrbsb, u8 data)
{
  WIZ_CS_LOW;
  __NOP();
  __NOP();
  __NOP();
  SPI_SendByte((u8)((addrbsb >> 16) & 0xFF)); /* 地址高 */
  SPI_SendByte((u8)((addrbsb >> 8) & 0xFF));  /* 地址低 */
  SPI_SendByte((u8)(addrbsb & 0xF8) | 0x04);  /* BSB + 写 + VDM */
  SPI_SendByte(data);
  WIZ_CS_HIGH;
}

/* 读单字节 */
uint8_t IINCHIP_READ(u32 addrbsb)
{
  uint8_t data;
  WIZ_CS_LOW;
  __NOP();
  __NOP();
  __NOP();
  SPI_SendByte((u8)((addrbsb >> 16) & 0xFF));
  SPI_SendByte((u8)((addrbsb >> 8) & 0xFF));
  SPI_SendByte((u8)(addrbsb & 0xF8)); /* BSB + 读 + VDM */
  data = SPI_SendByte(0xFF);
  WIZ_CS_HIGH;
  return data;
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
u8 local_ip[4] = {192, 168, 18, 88};     /*定义W5500默认IP地址*/
u8 subnet[4] = {255, 255, 255, 0};       /*定义W5500默认子网掩码*/
u8 gateway[4] = {192, 168, 18, 1};       /*定义W5500默认网关*/
u8 dns_server[4] = {114, 114, 114, 114}; /*定义W5500默认DNS*/

u16 local_port = 502; /* 本地监听端口，可由 w5500_apply_params 更新 */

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
  uint8_t phycfgr = IINCHIP_READ(PHYCFGR);
  // printf("\r\n[硬件状态] PHYCFGR=0x%02X %s\r\n",
  //        phycfgr, (phycfgr & 0x01) ? "Link UP" : "Link DOWN");

  if (ip_from == IP_FROM_DEFINE)
  {
    // printf(" 使用定义IP配置W5500\r\n");
  }
  if (ip_from == IP_FROM_DHCP && dhcp_ok == 1)
  {
    memcpy(ConfigMsg.lip, DHCP_GET.lip, 4);
    memcpy(ConfigMsg.sub, DHCP_GET.sub, 4);
    memcpy(ConfigMsg.gw, DHCP_GET.gw, 4);
    memcpy(ConfigMsg.dns, DHCP_GET.dns, 4);
    // printf(" IP from DHCP\r\n");
  }

  ConfigMsg.sw_ver[0] = FW_VER_HIGH;
  ConfigMsg.sw_ver[1] = FW_VER_LOW;

  // printf("[D] before SUBR\r\n");
  setSUBR(ConfigMsg.sub);
  // printf("[D] after SUBR\r\n");
  // printf("[D] before GAR\r\n");
  setGAR(ConfigMsg.gw);
  // printf("[D] after GAR\r\n");
  // printf("[D] before SIPR\r\n");
  setSIPR(ConfigMsg.lip);
  // printf("[D] after SIPR\r\n");

  HAL_Delay(100);

  uint8_t rd_ip[4], rd_sub[4], rd_gw[4], rd_mac[6];
  getSIPR(rd_ip);
  getSUBR(rd_sub);
  getGAR(rd_gw);
  getSHAR(rd_mac);

  // printf("IP  = %u.%u.%u.%u\r\n", rd_ip[0], rd_ip[1], rd_ip[2], rd_ip[3]);
  // printf("SN  = %u.%u.%u.%u\r\n", rd_sub[0], rd_sub[1], rd_sub[2], rd_sub[3]);
  // printf("GW  = %u.%u.%u.%u\r\n", rd_gw[0], rd_gw[1], rd_gw[2], rd_gw[3]);
  // printf("MAC = %02X:%02X:%02X:%02X:%02X:%02X\r\n",
  //        rd_mac[0], rd_mac[1], rd_mac[2], rd_mac[3], rd_mac[4], rd_mac[5]);

  HAL_Delay(500);
  phycfgr = IINCHIP_READ(PHYCFGR);
  // printf("[写后] PHYCFGR=0x%02X %s\r\n",
  //        phycfgr, (phycfgr & 0x01) ? "Link UP" : "Link DOWN");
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
  // memcpy(DHCP_GET.mac, mac, 6);
  // #ifdef _DHCP_
  //   memcpy(DHCP_GET.mac, mac, 6); /* 仅当工程启用 DHCP 时才编译 */
  // #endif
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
  gpio_initstruct.Pin = WIZ_SPI_SCLK_PIN | WIZ_SPI_MOSI_PIN; // GPIO_PIN_13 | GPIO_PIN_15; /* SCK, MOSI 复用推挽 */
  gpio_initstruct.Mode = GPIO_MODE_AF_PP;
  gpio_initstruct.Pull = GPIO_NOPULL;
  gpio_initstruct.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(GPIOB, &gpio_initstruct);
  gpio_initstruct.Pin = WIZ_SPI_MISO_PIN; // GPIO_PIN_14;      /* MISO 复用输入 */
  gpio_initstruct.Mode = GPIO_MODE_INPUT; /* 或 GPIO_MODE_AF_INPUT */
  gpio_initstruct.Pull = GPIO_PULLUP;     /* 上拉，避免浮空 */
  HAL_GPIO_Init(GPIOB, &gpio_initstruct);
  /* 4. CS：PB12 推挽输出，空闲高 */
  gpio_initstruct.Pin = WIZ_CS_PIN; // GPIO_PIN_12;
  gpio_initstruct.Mode = GPIO_MODE_OUTPUT_PP;
  gpio_initstruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOB, &gpio_initstruct);
  HAL_GPIO_WritePin(GPIOB, WIZ_CS_PIN, GPIO_PIN_SET); /* CS 高 */
  /* 5. RST：PB10 推挽输出，空闲高 */
  gpio_initstruct.Pin = WIZ_RST_PIN; // GPIO_PIN_10;
  HAL_GPIO_Init(GPIOB, &gpio_initstruct);
  HAL_GPIO_WritePin(GPIOB, WIZ_RST_PIN, GPIO_PIN_SET); /* RST 高 */
  /* PB11：W5500 INT 输入，上拉，下降沿触发 */
  gpio_initstruct.Pin = WIZ_INT_PIN;           // GPIO_PIN_11;
  gpio_initstruct.Mode = GPIO_MODE_IT_FALLING; /* 中断模式，下降沿触发 */
  gpio_initstruct.Pull = GPIO_PULLUP;          /* 上拉，W5500 开漏输出需要 */
  HAL_GPIO_Init(GPIOB, &gpio_initstruct);
  WIZ_CS_HIGH;
  WIZ_RST_HIGH;

  /* 初始化 SPI 外设 */
  g_w5500_spi.Instance = WIZ_SPI;
  g_w5500_spi.Init.Mode = SPI_MODE_MASTER;           // 主模式
  g_w5500_spi.Init.Direction = SPI_DIRECTION_2LINES; // 2线模式
  g_w5500_spi.Init.DataSize = SPI_DATASIZE_8BIT;     // 8位数据
  g_w5500_spi.Init.CLKPolarity = SPI_POLARITY_LOW;   // 低电平有效
  g_w5500_spi.Init.CLKPhase = SPI_PHASE_1EDGE;       // 第一个边沿有效
  g_w5500_spi.Init.NSS = SPI_NSS_SOFT;               // 软件控制
  // g_w5500_spi.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_128;
  // g_w5500_spi.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_32; // 36MHz/32 = 1.MHz
  g_w5500_spi.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_16; // 36MHz/16 = 2.25MHz
  g_w5500_spi.Init.FirstBit = SPI_FIRSTBIT_MSB;                  // 最高位先发送
  g_w5500_spi.Init.TIMode = SPI_TIMODE_DISABLE;                  // 禁用TIM模式
  g_w5500_spi.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;  // 禁用CRC校验
  g_w5500_spi.Init.CRCPolynomial = 7;                            // 即使关闭了CRC，也建议写上默认值，保持结构体完整

  if (HAL_SPI_Init(&g_w5500_spi) != HAL_OK)
    while (1)
      ;
  __HAL_SPI_ENABLE(&g_w5500_spi);
}

void HAL_SPI_MspInit(SPI_HandleTypeDef *hspi)
{
  GPIO_InitTypeDef gpio_initstruct = {0};
  if (hspi->Instance == SPI1 && WIZ_SPI == SPI2)
  {
    // 打开时钟
    __HAL_RCC_GPIOA_CLK_ENABLE(); // 使能GPIOA时钟
    __HAL_RCC_SPI1_CLK_ENABLE();

    // 调用GPIO初始化函数
    /*  先把 ODR 置高，再切输出模式，避免复位瞬间 CS 被拉低误选中 Flash */
    HAL_GPIO_WritePin(GPIOA, GPIO_PIN_4, GPIO_PIN_SET);
    gpio_initstruct.Pin = GPIO_PIN_4;
    gpio_initstruct.Mode = GPIO_MODE_OUTPUT_PP;
    gpio_initstruct.Pull = GPIO_PULLUP;
    gpio_initstruct.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOA, &gpio_initstruct);

    gpio_initstruct.Pin = GPIO_PIN_5 | GPIO_PIN_7;
    gpio_initstruct.Mode = GPIO_MODE_AF_PP;
    HAL_GPIO_Init(GPIOA, &gpio_initstruct);

    gpio_initstruct.Pin = GPIO_PIN_6;
    gpio_initstruct.Mode = GPIO_MODE_INPUT;
    HAL_GPIO_Init(GPIOA, &gpio_initstruct);
  }

  if (hspi->Instance == SPI2 && WIZ_SPI == SPI1)
  {
    // 打开时钟
    __HAL_RCC_GPIOB_CLK_ENABLE(); // 使能GPIOB时钟
    __HAL_RCC_SPI2_CLK_ENABLE();

    /*  PB12 -> CS 片选，软件控制，推挽输出 */
    gpio_initstruct.Pin = GPIO_PIN_12;
    gpio_initstruct.Mode = GPIO_MODE_OUTPUT_PP;
    gpio_initstruct.Pull = GPIO_PULLUP;
    gpio_initstruct.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOB, &gpio_initstruct);

    /*  PB13(SCK) + PB15(MOSI) -> 复用推挽输出 */
    gpio_initstruct.Pin = GPIO_PIN_13 | GPIO_PIN_15;
    gpio_initstruct.Mode = GPIO_MODE_AF_PP;
    gpio_initstruct.Pull = GPIO_NOPULL;
    gpio_initstruct.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOB, &gpio_initstruct);

    /*  PB14(MISO) -> 复用输入（F1 上 MISO 配成输入即可） */
    gpio_initstruct.Pin = GPIO_PIN_14;
    gpio_initstruct.Mode = GPIO_MODE_AF_INPUT; // 或 GPIO_MODE_INPUT
    gpio_initstruct.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOB, &gpio_initstruct);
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
}

/**
 *@brief		设置W5500的片选端口SCSn为高
 *@param		无
 *@return	无
 */
void iinchip_cson(void)
{
  WIZ_CS_HIGH;
}

/**
 *@brief		W5500复位设置函数
 *@param		无
 *@return	无
 */
void reset_w5500(void)
{
  WIZ_RST_LOW;
  delay_ms(1);
  // delay_us(2);
  WIZ_RST_HIGH;
  delay_ms(50);
  // delay_ms(1600);

  // GPIO_ResetBits(WIZ_RST_PORT, WIZ_RST_PIN);
  // delay_us(2);
  // GPIO_SetBits(WIZ_RST_PORT, WIZ_RST_PIN);
  // delay_ms(1600);
}

#define WIZ_SPI_TIMEOUT_MS 10u /* 单次 burst 超时，64 字节 @2.25MHz 约 228us */
#define WIZ_SPI_BURST_MAX 64u  /* 单次 burst 最大字节数 */

/* 分块 burst 传输：tx 为 NULL 表示只收，rx 为 NULL 表示只发 */
static u8 wiz_spi_burst(const u8 *tx, u8 *rx, u16 len)
{
  u16 done = 0;
  u16 n;
  HAL_StatusTypeDef st;

  while (done < len)
  {
    n = (u16)(len - done);
    if (n > WIZ_SPI_BURST_MAX)
      n = WIZ_SPI_BURST_MAX;

    /* 按 tx / rx 是否为空选传输方式：NULL 表示该方向不参与本次事务 */
    if ((tx != NULL) && (rx != NULL)) /* 双向：发收同步，本工程暂未使用 */
      st = HAL_SPI_TransmitReceive(&g_w5500_spi, (uint8_t *)(tx + done), (uint8_t *)(rx + done), n, WIZ_SPI_TIMEOUT_MS);
    else if (tx != NULL) /* 只发：写帧头/写寄存器/写 TX 缓冲，时钟由发送产生 */
      st = HAL_SPI_Transmit(&g_w5500_spi, (uint8_t *)(tx + done), n, WIZ_SPI_TIMEOUT_MS);
    else if (rx != NULL) /* 只收：读寄存器/读 RX 缓冲，主机 2LINES 下 HAL 内部会转成 TransmitReceive 以产生时钟 */
      st = HAL_SPI_Receive(&g_w5500_spi, (uint8_t *)(rx + done), n, WIZ_SPI_TIMEOUT_MS);
    else
      return 0; /* 两个指针都为空：非法调用，直接失败 */

    if (st != HAL_OK)
    {
      __HAL_SPI_CLEAR_OVRFLAG(&g_w5500_spi);   /* 补坑 1：无论哪种失败都清 OVR */
      g_w5500_spi.State = HAL_SPI_STATE_READY; /* 补坑 2：无论哪种失败都复位 State */
      return 0;
    }
    done = (u16)(done + n);
  }
  return 1;
}

/* 连续写 */
u16 wiz_write_buf(u32 addrbsb, u8 *buf, u16 len)
{
  u8 hdr[3];

  if (len == 0)
    return 0;

  hdr[0] = (u8)((addrbsb >> 16) & 0xFF);
  hdr[1] = (u8)((addrbsb >> 8) & 0xFF);
  hdr[2] = (u8)((addrbsb & 0xF8) | 0x04);

  WIZ_CS_LOW;
  __NOP();
  __NOP();
  __NOP();
  // 先发帧头，再收数据
  if (wiz_spi_burst(hdr, NULL, 3) && wiz_spi_burst(buf, NULL, len))
  {
    WIZ_CS_HIGH;
    return len;
  }

  WIZ_CS_HIGH;
  return 0;
}

/* 连续读 */
u16 wiz_read_buf(u32 addrbsb, u8 *buf, u16 len)
{
  u8 hdr[3];

  if (len == 0)
    return 0;

  hdr[0] = (u8)((addrbsb >> 16) & 0xFF);
  hdr[1] = (u8)((addrbsb >> 8) & 0xFF);
  hdr[2] = (u8)(addrbsb & 0xF8);

  WIZ_CS_LOW;
  __NOP();
  __NOP();
  __NOP();
  // 先发帧头，再收数据
  if (wiz_spi_burst(hdr, NULL, 3) && wiz_spi_burst(NULL, buf, len))
  {
    WIZ_CS_HIGH;
    return len;
  }

  WIZ_CS_HIGH;
  return 0;
}

void W5500_PHY_Check(void)
{
  //  u8 ver, phy;
  u8 ver;

  /* 1. 先读版本号，验证 SPI 读通路 */
  ver = IINCHIP_READ(VERSIONR); /* VERSIONR 宏，正常 0x04 */
  // printf("[SPI] VERSIONR = 0x%02X (应为0x04)\r\n", ver);
  if (ver != 0x04)
  {
    // printf("[SPI] 读版本号失败，先查SPI帧/片选/复位\r\n");
    return;
  }

  /* 2. 读 PHYCFGR */
  IINCHIP_READ(PHYCFGR);
  //  phy = IINCHIP_READ(PHYCFGR);
  // printf("[PHY] PHYCFGR = 0x%02X\r\n", phy);

  // if (phy & 0x01)
  //   printf("[PHY] Link UP\r\n");
  // else
  //   printf("[PHY] Link DOWN，查网线/网口灯/网卡强制速率\r\n");
}

/**
 * @brief  读取 W5500 版本号（VERSIONR = 0x0039）
 * @return 版本号，正常应为 0x04
 */
uint8_t W5500_ReadVersion(void)
{
  uint8_t ver = IINCHIP_READ(VERSIONR);
#if UART_ENABLE
  printf("[SPI] VERSIONR=0x%02X\r\n", ver);
#endif
  return ver;
  //   uint8_t ver;
  //   /* 1. 硬件复位 W5500 */
  //   WIZ_RST_LOW;
  //   HAL_Delay(10); // 拉低 10ms，满足 >500us 的要求
  //   WIZ_RST_HIGH;
  //   HAL_Delay(50); // 释放后等待 50ms，确保芯片内部时钟和逻辑稳定
  //   printf("RST released, reading version...\r\n");
  //   /* 2. 选中 W5500 */
  //   WIZ_CS_LOW;
  //   __NOP();
  //   __NOP();
  //   __NOP();
  //   /* 3. 发送 16位偏移地址：0x0039 (VERSIONR) */
  //   SPI_Send_Byte(0x00); /* 地址高字节 */
  //   SPI_Send_Byte(0x39); /* 地址低字节 (注意：这里必须是 0x39，不是 0x2F！) */
  //   /* 4. 发送 8位控制字节：0x00
  //      (BSB=00000通用寄存器, RWB=0读操作, OM=00可变数据长度模式) */
  //   SPI_Send_Byte(0x00);
  //   /* 5. 发送哑数据 0xFF，产生时钟，读回版本号 */
  //   ver = SPI_Send_Byte(0xFF);
  //   /* 6. 释放 W5500 */
  //   WIZ_CS_HIGH;
  //   return ver;
}

// /**
//  *@brief		写配置信息到EEPROM
//  *@param		无
//  *@return	无
//  */
// void write_config_to_eeprom(void)
// {
// //  u16 dAddr = 0;
// //  //	ee_WriteBytes(ConfigMsg.mac,dAddr,(u8)EEPROM_MSG_LEN);			//写入配置信息到EEPROM
// //  delay_ms(10);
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
// /**
//  *@brief		dhcp用到的定时器初始化
//  *@param		无
//  *@return	无
//  */
// void dhcp_timer_init(void)
// {
//   // timer2_init();
// }
// /**
//  *@brief		ntp用到的定时器初始化
//  *@param		无
//  *@return	无
//  */
// void ntp_timer_init(void)
// {
//   // timer2_init();
// }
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

void w5500_init(void)
{
#if 1
  gpio_for_w5500_config();
  reset_w5500();
  // HAL_Delay(300);
  // W5500_ReadVersion();
  W5500_PHY_Check();

  // memcpy(ConfigMsg.mac, mac, 6);
  memcpy(ConfigMsg.lip, local_ip, 4);
  memcpy(ConfigMsg.sub, subnet, 4);
  memcpy(ConfigMsg.gw, gateway, 4);

  set_w5500_mac();
  set_w5500_ip();

  /* 关键：分配 socket 缓冲，只给 socket0 2K TX + 2K RX，其余全 0 */
  {
    u8 tx_size[MAX_SOCK_NUM] = {2, 0, 0, 0, 0, 0, 0, 0};
    u8 rx_size[MAX_SOCK_NUM] = {2, 0, 0, 0, 0, 0, 0, 0};
    socket_buf_init(tx_size, rx_size);
    // printf("[W5500] socket buf init: s0 tx=2K rx=2K\r\n");
  }

  /* 6. 动态等待 PHY 协商完成 (最多等待 3 秒) */
  // printf("[W5500] Waiting for PHY Link UP...\r\n");
  uint32_t timeout = 3000; // 30000 * 1ms = 30秒（根据你的HAL_Delay基准调整）
  uint8_t link_up = 0;

  while (timeout--)
  {
    // 读取 PHYCFGR 寄存器，检查最低位 LNK (Bit 0)
    if (IINCHIP_READ(PHYCFGR) & 0x01)
    {
      link_up = 1;
      break; // 协商成功，立刻跳出循环
    }
    HAL_Delay(1); // 每 1ms 检查一次
  }

  link_up = socket(MB_TCP_SOCKET, Sn_MR_TCP, local_port, 0x00);
  // printf("socket() ret=%d (SOCK_OK=%d)\r\n", link_up, 1);
  if (link_up == 1)
  {
    uint8_t ret2 = listen(MB_TCP_SOCKET);
    // printf("listen() ret=%d\r\n", ret2);
  }
  // else
  // {
  //   printf("Socket init failed!\r\n");
  // }
#endif
}

/* 用新参数重配 W5500
 * 恢复出厂、参数下发后调用，让新 IP/掩码/网关/MAC 立即生效，无需重启设备。
 * 注意：内部会复位 W5500 并重开 socket，当前 TCP 连接会被断开。 */
void w5500_apply_params(const u8 *ip, const u8 *sub, const u8 *gw, const u8 *mac_addr, u16 port)
{
  if (ip != 0 && sub != 0 && gw != 0 && mac_addr != 0)
  {
    memcpy(local_ip, ip, 4);
    memcpy(subnet, sub, 4);
    memcpy(gateway, gw, 4);
    memcpy(mac, mac_addr, 6);
  }

  if (port != 0u)
    local_port = port;

  w5500_init(); /* 复位芯片 + 重设 MAC/IP + 分配缓冲 + 重开 socket + listen */
}
