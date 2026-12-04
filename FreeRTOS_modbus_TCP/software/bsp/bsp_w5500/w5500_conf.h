#ifndef _W5500_CONF_H_
#define _W5500_CONF_H_

// #include "stm32f10x.h"
#include "stm32f1xx_hal.h"
#include "stdio.h"
#include "types.h"
#include "usertype.h"

#define __GNUC__

typedef void (*pFunction)(void);

extern u8 remote_ip[4]; /* 远端IP地址                   */
extern u16 remote_port; /* 远端端口号                   */
extern u16 local_port;  /* 定义本地端口                 */
extern u8 use_dhcp;     /* 是否使用DHCP获取IP           */
extern u8 use_eeprom;   /* 是否使用EEPROM中的IP配置信息 */

/*使用野火ISO-V3开发板*/
#define STM32F103C8T6
#define WIZ_SPI_SEL 1

/*定义SPI1作为W5500的硬件接口*/
#define WIZ_SPIx SPI1                          /* 定义W5500所用的SPI接口       */

#ifdef STM32F103C8T6
#define WIZ_CS_PIN GPIO_PIN_4
#define WIZ_CS_PORT GPIOA
#define WIZ_RST_PIN GPIO_PIN_3
#define WIZ_RST_PORT GPIOA
#define WIZ_INT_PIN GPIO_PIN_2
#define WIZ_INT_PORT GPIOA

#if (WIZ_SPI_SEL == 1)
/* ---------- SPI1：PA5=SCK  PA6=MISO  PA7=MOSI ---------- */
#define WIZ_SPIx SPI1
#define WIZ_SPIx_CLK_ENABLE() __HAL_RCC_SPI1_CLK_ENABLE()
#define WIZ_SPIx_GPIO_CLK_ENABLE() __HAL_RCC_GPIOA_CLK_ENABLE()

#define WIZ_SPI_SCLK_PIN GPIO_PIN_5
#define WIZ_SPI_SCLK_PORT GPIOA
#define WIZ_SPI_MISO_PIN GPIO_PIN_6
#define WIZ_SPI_MISO_PORT GPIOA
#define WIZ_SPI_MOSI_PIN GPIO_PIN_7
#define WIZ_SPI_MOSI_PORT GPIOA

#elif (WIZ_SPI_SEL == 2)
/* ---------- SPI2：PB13=SCK  PB14=MISO  PB15=MOSI ---------- */
#define WIZ_SPIx SPI2
#define WIZ_SPIx_CLK_ENABLE() __HAL_RCC_SPI2_CLK_ENABLE()
#define WIZ_SPIx_GPIO_CLK_ENABLE() __HAL_RCC_GPIOB_CLK_ENABLE()

#define WIZ_SPIx_SCLK_PIN GPIO_PIN_13 // 3
#define WIZ_SPIx_SCLK_PORT GPIOB
#define WIZ_SPIx_MISO_PIN GPIO_PIN_14 // 4
#define WIZ_SPIx_MISO_PORT GPIOB
#define WIZ_SPIx_MOSI_PIN GPIO_PIN_15 // 5
#define WIZ_SPIx_MOSI_PORT GPIOB
#endif
#define WIZ_SPI_SCLK_LOW (WIZ_SPI_SCLK_PORT->BRR = WIZ_SPI_SCLK_PIN)   /* 拉低：选中 */
#define WIZ_SPI_SCLK_HIGH (WIZ_SPI_SCLK_PORT->BSRR = WIZ_SPI_SCLK_PIN) /* 拉高：释放 */
#define WIZ_SPI_MISO_LOW (WIZ_SPI_MISO_PORT->BRR = WIZ_SPI_MISO_PIN)   /* 拉低：选中 */
#define WIZ_SPI_MISO_HIGH (WIZ_SPI_MISO_PORT->BSRR = WIZ_SPI_MISO_PIN) /* 拉高：释放 */
#define WIZ_SPI_MOSI_LOW (WIZ_SPI_MOSI_PORT->BRR = WIZ_SPI_MOSI_PIN)   /* 拉低：选中 */
#define WIZ_SPI_MOSI_HIGH (WIZ_SPI_MOSI_PORT->BSRR = WIZ_SPI_MOSI_PIN) /* 拉高：释放 */

#define WIZ_CS_LOW (WIZ_CS_PORT->BRR = WIZ_CS_PIN)      /* 拉低：选中 */
#define WIZ_CS_HIGH (WIZ_CS_PORT->BSRR = WIZ_CS_PIN)    /* 拉高：释放 */
#define WIZ_RST_LOW (WIZ_RST_PORT->BRR = WIZ_RST_PIN)   /* 拉低：复位 */
#define WIZ_RST_HIGH (WIZ_RST_PORT->BSRR = WIZ_RST_PIN) /* 拉高：正常 */
#define WIZ_INT_STATE (WIZ_INT_PORT->IDR & WIZ_INT_PIN) /* 读 INT 电平 */

#endif

#define FW_VER_HIGH 1
#define FW_VER_LOW 0
#define ON 1
#define OFF 0
#define HIGH 1
#define LOW 0

#define MAX_BUF_SIZE 1460  /*定义每个数据包的大小*/
#define KEEP_ALIVE_TIME 30 // 30sec
#define TX_RX_MAX_BUF_SIZE 2048
#define EEPROM_MSG_LEN sizeof(EEPROM_MSG)

#define IP_FROM_DEFINE 0 /*使用初始定义的IP信息*/
#define IP_FROM_DHCP 1   /*使用DHCP获取IP信息*/
#define IP_FROM_EEPROM 2 /*使用EEPROM定义的IP信息*/
extern u8 ip_from;    /*选择IP信息配置源*/
#pragma pack(1)
/*此结构体定义了W5500可供配置的主要参数*/
typedef struct _CONFIG_MSG
{
  u8 mac[6];    /*MAC地址*/
  u8 lip[4];    /*local IP本地IP地址*/
  u8 sub[4];    /*子网掩码*/
  u8 gw[4];     /*网关*/
  u8 dns[4];    /*DNS服务器地址*/
  u8 rip[4];    /*remote IP远程IP地址*/
  u8 sw_ver[2]; /*软件版本号*/

} CONFIG_MSG;
#pragma pack()

#pragma pack(1)
/*此结构体定义了eeprom写入的几个变量，可按需修改*/
typedef struct _EEPROM_MSG
{
  u8 mac[6]; /*MAC地址*/
  u8 lip[4]; /*local IP本地IP地址*/
  u8 sub[4]; /*子网掩码*/
  u8 gw[4];  /*网关*/
} EEPROM_MSG_STR;
#pragma pack()

extern EEPROM_MSG_STR EEPROM_MSG;
extern CONFIG_MSG ConfigMsg;
extern u8 dhcp_ok;    /*DHCP获取成功*/
extern u32 dhcp_time; /*DHCP运行计数*/
extern u8 ntptimer;   /*NPT秒计数*/

/*MCU配置相关函数*/
void gpio_for_w5500_config(void);   /*SPI接口reset 及中断引脚*/
void timer2_init(void);             /*STM32定时器2初始化*/
void timer2_isr(void);              /*定时器中断执行的函数*/
void reboot(void);                  /*STM32软复位*/
void write_config_to_eeprom(void);  /*写配置信息到EEPROM中*/
void read_config_from_eeprom(void); /*从EEPROM中读出信息*/

/*W5500SPI相关函数*/
void IINCHIP_WRITE(u32 addrbsb, u8 data);               /*写入一个8位数据到W5500*/
u8 IINCHIP_READ(u32 addrbsb);                           /*从W5500读出一个8位数据*/
u16 wiz_write_buf(u32 addrbsb, u8 *buf, u16 len); /*向W5500写入len字节数据*/
u16 wiz_read_buf(u32 addrbsb, u8 *buf, u16 len);  /*从W5500读出len字节数据*/

/*W5500基本配置相关函数*/
void reset_w5500(void);   /*硬复位W5500*/
void set_w5500_mac(void); /*配置W5500的MAC地址*/
void set_w5500_ip(void);  /*配置W5500的IP地址*/

/*需要用定时的的应用函数*/
void dhcp_timer_init(void); /*dhcp用到的定时器初始化*/
void ntp_timer_init(void);  /*npt用到的定时器初始化*/

void W5500_GPIO_Init(void);
void W5500_SPI_Init(void);
void W5500_Reset(void);
void W5500_Configuration(void);

uint8_t SPI_SendByte(uint8_t byte);

#endif
