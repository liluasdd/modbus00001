/*
**************************************************************************************************
* @file    		w5500_conf.c
* @author  		WIZnet Software Team
* @version 		V1.0
* @date    		2015-02-14
* @brief  		W5500 配置文件：完成 MCU 与 W5500 的底层连接，并负责 W5500 的 MAC/IP 等网络参数设置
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
#define MB_TCP_SOCKET 0 /* Modbus TCP 使用 Socket 0 */

#endif

SPI_HandleTypeDef g_w5500_spi;
u32 g_wiz_spi_err = 0; /* SPI 通信累计错误次数，用于诊断底层链路质量 */

static uint8_t SPI_SendByte(uint8_t byte)
{
  uint8_t rx_byte = 0xFF;

  /* 单字节收发：若出现超时或 OVR 溢出，必须把 HAL 状态机复位回 READY，
   * 否则后续 IINCHIP_READ/WRITE 会一直返回 HAL_BUSY，导致整个 W5500 通信瘫痪。
   * 这里返回 0xFF 表示本次读取结果无效，由上层做重试与判错。 */
  if (HAL_SPI_TransmitReceive(&g_w5500_spi, &byte, &rx_byte, 1, 10) != HAL_OK)
  {
    __HAL_SPI_CLEAR_OVRFLAG(&g_w5500_spi);
    g_w5500_spi.State = HAL_SPI_STATE_READY;
    g_wiz_spi_err++;
    return 0xFF;
  }
  return rx_byte;
}

/* 向 W5500 指定地址写一个字节，addrbsb 为 24 位地址 + BSB + 读写位，例如 SIPR0 */
void IINCHIP_WRITE(u32 addrbsb, u8 data)
{
  WIZ_CS_LOW;
  __NOP();
  __NOP();
  __NOP();
  SPI_SendByte((u8)((addrbsb >> 16) & 0xFF)); /* 地址高字节 */
  SPI_SendByte((u8)((addrbsb >> 8) & 0xFF));  /* 地址中字节 */
  SPI_SendByte((u8)(addrbsb & 0xF8) | 0x04);  /* 控制字节：BSB + 写 + VDM */
  SPI_SendByte(data);
  WIZ_CS_HIGH;
}

/* 从 W5500 指定地址读一个字节 */
uint8_t IINCHIP_READ(u32 addrbsb)
{
  uint8_t data;
  WIZ_CS_LOW;
  __NOP();
  __NOP();
  __NOP();
  SPI_SendByte((u8)((addrbsb >> 16) & 0xFF));
  SPI_SendByte((u8)((addrbsb >> 8) & 0xFF));
  SPI_SendByte((u8)(addrbsb & 0xF8)); /* 控制字节：BSB + 读 + VDM */
  data = SPI_SendByte(0xFF);
  WIZ_CS_HIGH;
  return data;
}

CONFIG_MSG ConfigMsg;      /* 网络参数配置结构体 */
EEPROM_MSG_STR EEPROM_MSG; /* EEPROM 中存储的配置信息 */

/* 本机 MAC 地址，同一网段内必须唯一，多台设备同时接入时不可重复 */
u8 mac[6] = {0x00, 0x08, 0xdc, 0x11, 0x11, 0x11};

/* 默认静态 IP 参数 */
// u8 local_ip[4] = {192, 168, 1, 88};      /* W5500 本机 IP 地址 */
// u8 subnet[4] = {255, 255, 255, 0};       /* W5500 子网掩码 */
// u8 gateway[4] = {192, 168, 1, 1};        /* W5500 默认网关 */
// u8 dns_server[4] = {114, 114, 114, 114}; /* W5500 使用的 DNS 服务器 */
u8 local_ip[4] = {192, 168, 18, 88};     /* W5500 本机 IP 地址 */
u8 subnet[4] = {255, 255, 255, 0};       /* W5500 子网掩码 */
u8 gateway[4] = {192, 168, 18, 1};       /* W5500 默认网关 */
u8 dns_server[4] = {114, 114, 114, 114}; /* W5500 使用的 DNS 服务器 */

u16 local_port = 502; /* 本地监听端口，运行时可被 w5500_apply_params 修改 */

/* 远端 IP 参数 */
u8 remote_ip[4] = {192, 168, 1, 102}; /* 远端 IP 地址 */
u16 remote_port = 5000;               /* 远端端口 */

/* IP 来源选择：使用默认静态配置或 DHCP 动态获取 */
u8 ip_from = IP_FROM_DEFINE;

u8 dhcp_ok = 0;    /* DHCP 是否成功获取到 IP */
u32 ms = 0;        /* 毫秒计数 */
u32 dhcp_time = 0; /* DHCP 超时计时 */
u8 ntptimer = 0;   /* NTP 计时 */
// vu8 ntptimer = 0;     /* NTP 计时 */

/**
 *@brief		设置 W5500 的 IP 等网络参数
 *@param		无
 *@return		无
 */
void set_w5500_ip(void)
{
  uint8_t phycfgr = IINCHIP_READ(PHYCFGR);
  // printf("\r\n[调试] PHYCFGR=0x%02X %s\r\n",
  //        phycfgr, (phycfgr & 0x01) ? "Link UP" : "Link DOWN");

  if (ip_from == IP_FROM_DEFINE)
  {
    // printf(" 使用默认静态 IP 配置 W5500\r\n");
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
  // printf("[回读] PHYCFGR=0x%02X %s\r\n",
  //        phycfgr, (phycfgr & 0x01) ? "Link UP" : "Link DOWN");
}

/**
 *@brief		设置 W5500 的 MAC 地址
 *@param		无
 *@return		无
 */
void set_w5500_mac(void)
{
  memcpy(ConfigMsg.mac, mac, 6);
  setSHAR(ConfigMsg.mac); /**/
  // memcpy(DHCP_GET.mac, mac, 6);
  // #ifdef _DHCP_
  //   memcpy(DHCP_GET.mac, mac, 6); /* DHCP 请求时也要带上本机 MAC */
  // #endif
}
/**
 *@brief		配置 W5500 所用 GPIO 与 HAL 版本 SPI
 *@param		无
 *@return		无
 */
void gpio_for_w5500_config(void)
{
  GPIO_InitTypeDef gpio_initstruct = {0};
  /* 1. 使能时钟 */
  WIZ_SPI_CLK_ENABLE();         /* SPI2 时钟 */
  __HAL_RCC_GPIOB_CLK_ENABLE(); /* PB 端口时钟 */
  // __HAL_RCC_AFIO_CLK_ENABLE(); /* AFIO 时钟 */
  /* 2. 关闭 JTAG，释放 PB13/14/15 的复用功能；仅关闭 JTAG，保留 SWD */
  __HAL_AFIO_REMAP_SWJ_NOJTAG();
  /* 3. SPI2 引脚：PB13=SCK, PB14=MISO, PB15=MOSI */
  gpio_initstruct.Pin = WIZ_SPI_SCLK_PIN | WIZ_SPI_MOSI_PIN; // GPIO_PIN_13 | GPIO_PIN_15; /* SCK, MOSI 配置为复用推挽 */
  gpio_initstruct.Mode = GPIO_MODE_AF_PP;
  gpio_initstruct.Pull = GPIO_NOPULL;
  gpio_initstruct.Speed = GPIO_SPEED_FREQ_HIGH;
  HAL_GPIO_Init(GPIOB, &gpio_initstruct);
  gpio_initstruct.Pin = WIZ_SPI_MISO_PIN; // GPIO_PIN_14;      /* MISO 配置为输入 */
  gpio_initstruct.Mode = GPIO_MODE_INPUT; /* 也可用 GPIO_MODE_AF_INPUT */
  gpio_initstruct.Pull = GPIO_PULLUP;     /* 上拉，避免悬空误读 */
  HAL_GPIO_Init(GPIOB, &gpio_initstruct);
  /* 4. CS：PB12，普通推挽输出，由软件控制片选 */
  gpio_initstruct.Pin = WIZ_CS_PIN; // GPIO_PIN_12;
  gpio_initstruct.Mode = GPIO_MODE_OUTPUT_PP;
  gpio_initstruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOB, &gpio_initstruct);
  HAL_GPIO_WritePin(GPIOB, WIZ_CS_PIN, GPIO_PIN_SET); /* CS 拉高，默认不选中 */
  /* 5. RST：PB10，普通推挽输出，由软件控制复位 */
  gpio_initstruct.Pin = WIZ_RST_PIN; // GPIO_PIN_10;
  HAL_GPIO_Init(GPIOB, &gpio_initstruct);
  HAL_GPIO_WritePin(GPIOB, WIZ_RST_PIN, GPIO_PIN_SET); /* RST 拉高，释放复位 */
  /* PB11：W5500 INT 中断输入，下降沿触发 */
  gpio_initstruct.Pin = WIZ_INT_PIN;           // GPIO_PIN_11;
  gpio_initstruct.Mode = GPIO_MODE_IT_FALLING; /* 下降沿触发中断 */
  gpio_initstruct.Pull = GPIO_PULLUP;          /* 上拉，W5500 中断为低电平有效 */
  HAL_GPIO_Init(GPIOB, &gpio_initstruct);
  WIZ_CS_HIGH;
  WIZ_RST_HIGH;

  /* 配置 SPI 外设参数 */
  g_w5500_spi.Instance = WIZ_SPI;
  g_w5500_spi.Init.Mode = SPI_MODE_MASTER;           // 主机模式
  g_w5500_spi.Init.Direction = SPI_DIRECTION_2LINES; // 2 线全双工
  g_w5500_spi.Init.DataSize = SPI_DATASIZE_8BIT;     // 8 位数据
  g_w5500_spi.Init.CLKPolarity = SPI_POLARITY_LOW;   // 时钟空闲为低电平
  g_w5500_spi.Init.CLKPhase = SPI_PHASE_1EDGE;       // 第一个边沿采样
  g_w5500_spi.Init.NSS = SPI_NSS_SOFT;               // 软件片选
  // g_w5500_spi.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_128;
  // g_w5500_spi.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_32; // 36MHz/32 = 1.MHz
  g_w5500_spi.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_16; // 36MHz/16 = 2.25MHz
  g_w5500_spi.Init.FirstBit = SPI_FIRSTBIT_MSB;                  // 高位先行
  g_w5500_spi.Init.TIMode = SPI_TIMODE_DISABLE;                  // 关闭 TI 模式
  g_w5500_spi.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;  // 关闭 CRC 校验
  g_w5500_spi.Init.CRCPolynomial = 7;                            // CRC 多项式，仅启用 CRC 时才有效，本工程未使用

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
    // 时钟使能
    __HAL_RCC_GPIOA_CLK_ENABLE(); // 使能 GPIOA 时钟
    __HAL_RCC_SPI1_CLK_ENABLE();

    // 配置 GPIO 引脚
    /* 先写 ODR 再配置引脚模式，保证上电瞬间 CS 保持高电平，避免误选中 Flash */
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
    // 时钟使能
    __HAL_RCC_GPIOB_CLK_ENABLE(); // 使能 GPIOB 时钟
    __HAL_RCC_SPI2_CLK_ENABLE();

    /* PB12 -> CS，配置为推挽输出 */
    gpio_initstruct.Pin = GPIO_PIN_12;
    gpio_initstruct.Mode = GPIO_MODE_OUTPUT_PP;
    gpio_initstruct.Pull = GPIO_PULLUP;
    gpio_initstruct.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOB, &gpio_initstruct);

    /* PB13(SCK) + PB15(MOSI) -> 复用推挽输出 */
    gpio_initstruct.Pin = GPIO_PIN_13 | GPIO_PIN_15;
    gpio_initstruct.Mode = GPIO_MODE_AF_PP;
    gpio_initstruct.Pull = GPIO_NOPULL;
    gpio_initstruct.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOB, &gpio_initstruct);

    /* PB14(MISO) -> F1 系列 MISO 建议配置为复用输入 */
    gpio_initstruct.Pin = GPIO_PIN_14;
    gpio_initstruct.Mode = GPIO_MODE_AF_INPUT; // 也可用 GPIO_MODE_INPUT
    gpio_initstruct.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOB, &gpio_initstruct);
  }
}

/**
 *@brief		片选拉低，选中 W5500（SCSn 有效）
 *@param		无
 *@return		无
 */
void iinchip_csoff(void)
{
  WIZ_CS_LOW;
}

/**
 *@brief		片选拉高，取消选中 W5500（SCSn 无效）
 *@param		无
 *@return		无
 */
void iinchip_cson(void)
{
  WIZ_CS_HIGH;
}

/**
 *@brief		W5500 硬复位
 *@param		无
 *@return		无
 */
void reset_w5500(void)
{
  /* 复位前先拉高 CS，避免复位过程中 SPI 线上出现无效时序 */
  WIZ_CS_HIGH;
  WIZ_RST_LOW;
  delay_ms(10); /* 复位低电平需 >500us，这里取 10ms 留足 RC 充放电余量 */
  WIZ_RST_HIGH;
  delay_ms(100); /* 等待内部 PLL / PHY 稳定，之后才可进行 SPI 访问 */
}

/**
 *@brief  芯片在线判定：读取 VERSIONR，校验 SPI 通路与复位是否有效
 *@return 1 = 在线(VERSIONR=0x04)，0 = 离线
 */
u8 w5500_chip_alive(void)
{
  return (IINCHIP_READ(VERSIONR) == 0x04) ? 1 : 0;
}

/**
 *@brief  读取 PHY 链路状态
 *@return 1 = LINK UP，0 = LINK DOWN
 */
u8 w5500_link_up(void)
{
  return (IINCHIP_READ(PHYCFGR) & 0x01) ? 1 : 0;
}

/**
 *@brief  重启 PHY 与以太网接口
 *@note   PHYCFGR bit7 = PHY 复位位，0 复位 / 1 释放复位
 *        bit5:3 = OPMDC(111 = 全部能力协商)
 *        某些劣质变压器或网线会让 PHY 卡在"有电但无链路"的假死状态，
 *        此时需要把 RST 由 0 拉回 1，重新触发一次自协商
 */
void w5500_phy_restart(void)
{
  IINCHIP_WRITE(PHYCFGR, 0x38); /* RST=0，PHY 进入复位并关闭以太网接口 */
  delay_ms(20);
  IINCHIP_WRITE(PHYCFGR, 0xB8); /* RST=1，释放复位并重新开启以太网接口 */
  delay_ms(20);
}

/**
 *@brief  打开 socket + 初始化缓冲区 + 进入 LISTEN 状态，供快速自愈调用
 *@param  port 监听端口
 *@return 1 = 成功进入 LISTEN，0 = 失败
 *@note   OPEN 之后需要等待状态机走到 SOCK_INIT 才能调用 LISTEN；
 *        若 listen() 返回 0，socket 会停在 INIT 状态，需要上层重试
 */
u8 w5500_open_listen(u16 port)
{
  u16 t;

  if (socket(MB_TCP_SOCKET, Sn_MR_TCP, port, 0x00) != 1)
    return 0;

  /* 关闭 W5500 硬件自动保活：开启后若网络中间设备丢弃 keepalive 包，
   * W5500 会重传 10 次后主动把 socket 置为 CLOSED，表现就是周期性断连。
   * Modbus 主站本身会周期性发请求，链路是活跃的，不需要芯片级保活。 */
  IINCHIP_WRITE(Sn_KPALVTR(MB_TCP_SOCKET), 0);

  t = 0;
  while (getSn_SR(MB_TCP_SOCKET) != SOCK_INIT && ++t < 200)
    delay_us(50); /* 最长等待约 10ms */

  if (getSn_SR(MB_TCP_SOCKET) != SOCK_INIT)
    return 0;

  if (listen(MB_TCP_SOCKET) != 1)
    return 0;

  return 1;
}

/**
 *@brief  快速重新初始化：硬复位 W5500 + 重写 MAC/IP + 重建缓冲区 + 重开 socket
 *@return 1 = 初始化成功，0 = 芯片无响应
 *@note   整个过程约 100~330ms，最多尝试 3 次硬复位
 *        用于运行期间检测到芯片失联时的自愈，不需要重新上电
 */
u8 w5500_reinit_fast(void)
{
  u8 i;
  u8 ok;
  u8 tx_size[MAX_SOCK_NUM] = {2, 0, 0, 0, 0, 0, 0, 0};
  u8 rx_size[MAX_SOCK_NUM] = {2, 0, 0, 0, 0, 0, 0, 0};

  /* 1. 硬复位后校验版本号，最多重试 3 次，读到 0x04 才认为芯片在线 */
  ok = 0;
  for (i = 0; i < 3; i++)
  {
    reset_w5500();
    if (w5500_chip_alive())
    {
      ok = 1;
      break;
    }
  }
  if (!ok)
    return 0;

  /* 2. 写入 MAC / 子网掩码 / 网关 / IP，数据来自 MCU 侧保存的参数 */
  memcpy(ConfigMsg.lip, local_ip, 4);
  memcpy(ConfigMsg.sub, subnet, 4);
  memcpy(ConfigMsg.gw, gateway, 4);
  memcpy(ConfigMsg.mac, mac, 6);

  setSHAR(ConfigMsg.mac);
  setSUBR(ConfigMsg.sub);
  setGAR(ConfigMsg.gw);
  setSIPR(ConfigMsg.lip);

  /* 3. 重建 socket 缓冲区，硬复位后缓冲区配置会被清空 */
  socket_buf_init(tx_size, rx_size);

  /* 4. 重开 socket 并进入监听 */
  if (!w5500_open_listen(local_port))
    return 0;

  return 1;
}

#define WIZ_SPI_TIMEOUT_MS 10u /* 单次 burst 超时，最长 64 字节 @2.25MHz 约 228us */
#define WIZ_SPI_BURST_MAX 64u  /* 单次 burst 最多传输的字节数 */

/* SPI 批量传输：tx 为 NULL 表示只读，rx 为 NULL 表示只写 */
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

    /* 根据 tx / rx 是否为空选择全双工、只写或只读三种方式 */
    if ((tx != NULL) && (rx != NULL)) /* 同时收发，命令头阶段使用 */
      st = HAL_SPI_TransmitReceive(&g_w5500_spi, (uint8_t *)(tx + done), (uint8_t *)(rx + done), n, WIZ_SPI_TIMEOUT_MS);
    else if (tx != NULL) /* 只写：发送命令头或写 TX 缓冲区数据 */
      st = HAL_SPI_Transmit(&g_w5500_spi, (uint8_t *)(tx + done), n, WIZ_SPI_TIMEOUT_MS);
    else if (rx != NULL) /* 只读：读取 RX 缓冲区数据，2LINES 模式下用 HAL 接收接口 */
      st = HAL_SPI_Receive(&g_w5500_spi, (uint8_t *)(rx + done), n, WIZ_SPI_TIMEOUT_MS);
    else
      return 0; /* 两者都为空属于非法调用，直接返回失败 */

    if (st != HAL_OK)
    {
      __HAL_SPI_CLEAR_OVRFLAG(&g_w5500_spi);   /* 步骤 1：清除可能残留的 OVR 标志 */
      g_w5500_spi.State = HAL_SPI_STATE_READY; /* 步骤 2：把状态机强制复位为 READY */
      return 0;
    }
    done = (u16)(done + n);
  }
  return 1;
}

/* 批量写 */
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
  // 发送命令头
  if (wiz_spi_burst(hdr, NULL, 3) && wiz_spi_burst(buf, NULL, len))
  {
    WIZ_CS_HIGH;
    return len;
  }

  WIZ_CS_HIGH;
  return 0;
}

/* 批量读 */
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
  // 发送命令头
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

  /* 1. 校验版本号，确认 SPI 通路正常 */
  ver = IINCHIP_READ(VERSIONR); /* VERSIONR 正常值固定为 0x04 */
  // printf("[SPI] VERSIONR = 0x%02X (应为 0x04)\r\n", ver);
  if (ver != 0x04)
  {
    // printf("[SPI] 版本号异常，请检查 SPI 接线/供电/复位\r\n");
    return;
  }

  /* 2. 读取 PHYCFGR */
  IINCHIP_READ(PHYCFGR);
  //  phy = IINCHIP_READ(PHYCFGR);
  // printf("[PHY] PHYCFGR = 0x%02X\r\n", phy);

  // if (phy & 0x01)
  //   printf("[PHY] Link UP\r\n");
  // else
  //   printf("[PHY] Link DOWN，请检查网线/变压器/对端设备\r\n");
}

/**
 * @brief  读取 W5500 版本号（VERSIONR = 0x0039）
 * @return 版本号，正常为 0x04
 */
uint8_t W5500_ReadVersion(void)
{
  uint8_t ver = IINCHIP_READ(VERSIONR);
#if UART_ENABLE
  printf("[SPI] VERSIONR=0x%02X\r\n", ver);
#endif
  return ver;
  //   uint8_t ver;
  //   /* 1. 释放复位引脚，唤醒 W5500 */
  //   WIZ_RST_LOW;
  //   HAL_Delay(10); // 复位至少 10ms，满足 >500us 的要求
  //   WIZ_RST_HIGH;
  //   HAL_Delay(50); // 等待 50ms，让内部电路完成初始化
  //   printf("RST released, reading version...\r\n");
  //   /* 2. 选中 W5500 */
  //   WIZ_CS_LOW;
  //   __NOP();
  //   __NOP();
  //   __NOP();
  //   /* 3. 发送 16 位地址，读取 0x0039 (VERSIONR) */
  //   SPI_Send_Byte(0x00); /* 地址高字节 */
  //   SPI_Send_Byte(0x39); /* 地址低字节 (VERSIONR 偏移 0x39，老版本为 0x2F) */
  //   /* 4. 发送控制字节 0x00
  //      (BSB=00000，公共寄存器区，RWB=0 读，OM=00 可变长度模式) */
  //   SPI_Send_Byte(0x00);
  //   /* 5. 发送 0xFF 读取一个字节，即版本号 */
  //   ver = SPI_Send_Byte(0xFF);
  //   /* 6. 取消选中 W5500 */
  //   WIZ_CS_HIGH;
  //   return ver;
}

// /**
//  *@brief		把配置参数写入 EEPROM
//  *@param		无
//  *@return		无
//  */
// void write_config_to_eeprom(void)
// {
// //  u16 dAddr = 0;
// //  //	ee_WriteBytes(ConfigMsg.mac,dAddr,(u8)EEPROM_MSG_LEN);			//把配置参数写入 EEPROM
// delay_ms(10);
// }
// /**
//  *@brief		从 EEPROM 读取配置参数
//  *@param		无
//  *@return		无
//  */
// void read_config_from_eeprom(void)
// {
//   ee_ReadBytes(EEPROM_MSG.mac, 0, EEPROM_MSG_LEN);
//   delay_us(10);
// }
// /**
//  *@brief		STM32 定时器 2 初始化
//  *@param		无
//  *@return		无
//  */
// void timer2_init(void)
// {
//   //	TIM2_Configuration();																		/* TIM2 基础参数配置 */
//   //	TIM2_NVIC_Configuration();															/* 中断优先级配置 */
//   //	RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2 , ENABLE);		/* TIM2 时钟使能 */
// }
// /**
//  *@brief		DHCP 定时器初始化
//  *@param		无
//  *@return		无
//  */
// void dhcp_timer_init(void)
// {
//   // timer2_init();
// }
// /**
//  *@brief		NTP 定时器初始化
//  *@param		无
//  *@return		无
//  */
// void ntp_timer_init(void)
// {
//   // timer2_init();
// }
// /**
//  *@brief		定时器 2 中断服务函数
//  *@param		无
//  *@return		无
//  */
// void timer2_isr(void)
// {
//   ms++;
//   if (ms >= 1000)
//   {
//     ms = 0;
//     dhcp_time++; /*DHCP 计时，每 1S 加 1*/
// #ifndef __NTP_H__
//     ntptimer++; /*NTP 计时，每 1S 加 1*/
// #endif
//   }
// }
// /**
//  *@brief		STM32 软复位重启
//  *@param		无
//  *@return		无
//  */
// void reboot(void)
// {
//   pFunction Jump_To_Application;
//   u32 JumpAddress;
//   printf(" 系统即将重启\r\n");
//   JumpAddress = *(vu32 *)(0x00000004);
//   Jump_To_Application = (pFunction)JumpAddress;
//   Jump_To_Application();
// }

void w5500_init(void)
{
#if 1
  u8 i;
  u8 ok;
  u32 timeout;
  u8 tx_size[MAX_SOCK_NUM] = {2, 0, 0, 0, 0, 0, 0, 0};
  u8 rx_size[MAX_SOCK_NUM] = {2, 0, 0, 0, 0, 0, 0, 0};

  gpio_for_w5500_config();

  /* 1. 硬复位 + 版本号校验，最多重试 3 次
   *    只有读到 0x04 才说明 SPI/供电/复位都正常，否则后续 IP 配置没有意义 */
  ok = 0;
  for (i = 0; i < 3; i++)
  {
    reset_w5500();
    if (w5500_chip_alive())
    {
      ok = 1;
      break;
    }
  }
#if UART_ENABLE
  if (!ok)
    printf("[W5500] 初始化失败: VERSIONR=0x%02X (应为0x04)，请检查 SPI/供电/复位\r\n",
           IINCHIP_READ(VERSIONR));
#endif

  // memcpy(ConfigMsg.mac, mac, 6);
  memcpy(ConfigMsg.lip, local_ip, 4);
  memcpy(ConfigMsg.sub, subnet, 4);
  memcpy(ConfigMsg.gw, gateway, 4);

  set_w5500_mac();
  set_w5500_ip();

  /* 初始化 socket 缓冲区，本工程只用 socket0：2K TX + 2K RX，其余 socket 为 0 */
  {
    socket_buf_init(tx_size, rx_size);
    // printf("[W5500] socket buf init: s0 tx=2K rx=2K\r\n");
  }

  /* 2. 等待 PHY 以太网链路建立（最长 3 秒） */
  // printf("[W5500] Waiting for PHY Link UP...\r\n");
  timeout = 3000;
  while (timeout--)
  {
    // 读取 PHYCFGR 判断链路是否建立，LNK 为 Bit 0
    if (IINCHIP_READ(PHYCFGR) & 0x01)
      break; // 以太网链路已建立
    delay_ms(1); // 每次等待 1ms
  }

  /* 3. 3 秒内仍未建立链路，则重启 PHY 再等 1.5 秒
   * 某些情况下 PHY 会卡在"有电但无链路"的假死状态，需要重新触发自协商 */
  if (!(IINCHIP_READ(PHYCFGR) & 0x01))
  {
#if UART_ENABLE
    printf("[W5500] 3 秒内未 LINK，重启 PHY 重新协商...\r\n");
#endif
    w5500_phy_restart();
    timeout = 1500;
    while (timeout--)
    {
      if (IINCHIP_READ(PHYCFGR) & 0x01)
        break;
      delay_ms(1);
    }
  }

#if UART_ENABLE
  printf("[W5500] PHY %s (PHYCFGR=0x%02X VERSIONR=0x%02X SPIerr=%u)\r\n",
         (IINCHIP_READ(PHYCFGR) & 0x01) ? "LINK UP" : "LINK DOWN",
         IINCHIP_READ(PHYCFGR), IINCHIP_READ(VERSIONR), g_wiz_spi_err);
#endif

  /* 4. 打开 socket 并进入监听，失败则重试 3 次，避免"上电后连不上" */
  ok = 0;
  for (i = 0; i < 3; i++)
  {
    if (w5500_open_listen(local_port))
    {
      ok = 1;
      break;
    }
    delay_ms(20);
  }
  if (!ok)
  {
#if UART_ENABLE
    printf("[W5500] socket/listen 失败 SR=0x%02X\r\n", getSn_SR(MB_TCP_SOCKET));
#endif
  }
#endif
}

/* 运行期更新 W5500 网络参数
 * 用于上位机或配置命令下发新的 IP/掩码/网关/MAC 后立即生效，无需重启设备；
 * 参数更新后会重新初始化 W5500 并重建 socket，会短暂中断现有 TCP 连接 */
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

  w5500_init(); /* 硬复位 + 写入 MAC/IP + 重建缓冲区 + 重开 socket + listen */
}

