#ifndef _W5500_CONF_H_
#define _W5500_CONF_H_

// #include "stm32f10x.h"
#include "stm32f1xx_hal.h"
#include "stdio.h"
#include "usertype.h"

#define __GNUC__

typedef void (*pFunction)(void);

extern u8 remote_ip[4]; /* Զ��IP��ַ                   */
extern u16 remote_port; /* Զ�˶˿ں�                   */
extern u16 local_port;  /* ���屾�ض˿�                 */
extern u8 use_dhcp;     /* �Ƿ�ʹ��DHCP��ȡIP           */
extern u8 use_eeprom;   /* �Ƿ�ʹ��EEPROM�е�IP������Ϣ */

#define WIZ_CS_PIN GPIO_PIN_12
#define WIZ_CS_PORT GPIOB
#define WIZ_INT_PIN GPIO_PIN_11
#define WIZ_INT_PORT GPIOB
#define WIZ_RST_PIN GPIO_PIN_10
#define WIZ_RST_PORT GPIOB
#define WIZ_CS_LOW (WIZ_CS_PORT->BRR = WIZ_CS_PIN)      /* ���ͣ�ѡ�� */
#define WIZ_CS_HIGH (WIZ_CS_PORT->BSRR = WIZ_CS_PIN)    /* ���ߣ��ͷ� */
#define WIZ_RST_LOW (WIZ_RST_PORT->BRR = WIZ_RST_PIN)   /* ���ͣ���λ */
#define WIZ_RST_HIGH (WIZ_RST_PORT->BSRR = WIZ_RST_PIN) /* ���ߣ����� */
#define WIZ_INT_STATE (WIZ_INT_PORT->IDR & WIZ_INT_PIN) /* �� INT ��ƽ */

#if 0
#define WIZ_SPI SPI1 /* ����W5500���õ�SPI�ӿ�       */
#define WIZ_SPI_CLK_ENABLE() __HAL_RCC_SPI1_CLK_ENABLE()
#define WIZ_SPI_GPIO_CLK_ENABLE() __HAL_RCC_GPIOA_CLK_ENABLE()
#define WIZ_SPI_SCLK_PIN GPIO_PIN_5
#define WIZ_SPI_SCLK_PORT GPIOA
#define WIZ_SPI_MISO_PIN GPIO_PIN_6
#define WIZ_SPI_MISO_PORT GPIOA
#define WIZ_SPI_MOSI_PIN GPIO_PIN_7
#define WIZ_SPI_MOSI_PORT GPIOA
#else
#define WIZ_SPI SPI2
#define WIZ_SPI_CLK_ENABLE() __HAL_RCC_SPI2_CLK_ENABLE()
#define WIZ_SPI_GPIO_CLK_ENABLE() __HAL_RCC_GPIOB_CLK_ENABLE()
#define WIZ_SPI_SCLK_PIN GPIO_PIN_13 // 3
#define WIZ_SPI_SCLK_PORT GPIOB
#define WIZ_SPI_MISO_PIN GPIO_PIN_14 // 4
#define WIZ_SPI_MISO_PORT GPIOB
#define WIZ_SPI_MOSI_PIN GPIO_PIN_15 // 5
#define WIZ_SPI_MOSI_PORT GPIOB
#endif
#define WIZ_SPI_SCLK_LOW (WIZ_SPI_SCLK_PORT->BRR = WIZ_SPI_SCLK_PIN)   /* ���ͣ�ѡ�� */
#define WIZ_SPI_SCLK_HIGH (WIZ_SPI_SCLK_PORT->BSRR = WIZ_SPI_SCLK_PIN) /* ���ߣ��ͷ� */
#define WIZ_SPI_MISO_LOW (WIZ_SPI_MISO_PORT->BRR = WIZ_SPI_MISO_PIN)   /* ���ͣ�ѡ�� */
#define WIZ_SPI_MISO_HIGH (WIZ_SPI_MISO_PORT->BSRR = WIZ_SPI_MISO_PIN) /* ���ߣ��ͷ� */
#define WIZ_SPI_MOSI_LOW (WIZ_SPI_MOSI_PORT->BRR = WIZ_SPI_MOSI_PIN)   /* ���ͣ�ѡ�� */
#define WIZ_SPI_MOSI_HIGH (WIZ_SPI_MOSI_PORT->BSRR = WIZ_SPI_MOSI_PIN) /* ���ߣ��ͷ� */


#define FW_VER_HIGH 1
#define FW_VER_LOW 0
#define ON 1
#define OFF 0
#define HIGH 1
#define LOW 0

#define MAX_BUF_SIZE 1460  /*����ÿ�����ݰ��Ĵ�С*/
#define KEEP_ALIVE_TIME 30 // 30sec
#define TX_RX_MAX_BUF_SIZE 2048
#define EEPROM_MSG_LEN sizeof(EEPROM_MSG)

#define IP_FROM_DEFINE 0 /*ʹ�ó�ʼ�����IP��Ϣ*/
#define IP_FROM_DHCP 1   /*ʹ��DHCP��ȡIP��Ϣ*/
#define IP_FROM_EEPROM 2 /*ʹ��EEPROM�����IP��Ϣ*/
extern u8 ip_from;       /*ѡ��IP��Ϣ����Դ*/
#pragma pack(1)
/*�˽ṹ�嶨����W5500�ɹ����õ���Ҫ����*/
typedef struct _CONFIG_MSG
{
  u8 mac[6];    /*MAC��ַ*/
  u8 lip[4];    /*local IP����IP��ַ*/
  u8 sub[4];    /*��������*/
  u8 gw[4];     /*����*/
  u8 dns[4];    /*DNS��������ַ*/
  u8 rip[4];    /*remote IPԶ��IP��ַ*/
  u8 sw_ver[2]; /*����汾��*/

} CONFIG_MSG;
#pragma pack()

#pragma pack(1)
/*�˽ṹ�嶨����eepromд��ļ����������ɰ����޸�*/
typedef struct _EEPROM_MSG
{
  u8 mac[6]; /*MAC��ַ*/
  u8 lip[4]; /*local IP����IP��ַ*/
  u8 sub[4]; /*��������*/
  u8 gw[4];  /*����*/
} EEPROM_MSG_STR;
#pragma pack()

extern EEPROM_MSG_STR EEPROM_MSG;
extern CONFIG_MSG ConfigMsg;
extern u8 dhcp_ok;    /*DHCP��ȡ�ɹ�*/
extern u32 dhcp_time; /*DHCP���м���*/
extern u8 ntptimer;   /*NPT�����*/

/*MCU������غ���*/
void gpio_for_w5500_config(void);   /*SPI�ӿ�reset ���ж�����*/
void timer2_init(void);             /*STM32��ʱ��2��ʼ��*/
void timer2_isr(void);              /*��ʱ���ж�ִ�еĺ���*/
void reboot(void);                  /*STM32���λ*/
void write_config_to_eeprom(void);  /*д������Ϣ��EEPROM��*/
void read_config_from_eeprom(void); /*��EEPROM�ж�����Ϣ*/

/*W5500SPI��غ���*/
void IINCHIP_WRITE(u32 addrbsb, u8 data);         /*д��һ��8λ���ݵ�W5500*/
u8 IINCHIP_READ(u32 addrbsb);                     /*��W5500����һ��8λ����*/
u16 wiz_write_buf(u32 addrbsb, u8 *buf, u16 len); /*��W5500д��len�ֽ�����*/
u16 wiz_read_buf(u32 addrbsb, u8 *buf, u16 len);  /*��W5500����len�ֽ�����*/

/*W5500����������غ���*/
void reset_w5500(void);   /*Ӳ��λW5500*/
void set_w5500_mac(void); /*����W5500��MAC��ַ*/
void set_w5500_ip(void);  /*����W5500��IP��ַ*/

/*��Ҫ�ö�ʱ�ĵ�Ӧ�ú���*/
void dhcp_timer_init(void); /*dhcp�õ��Ķ�ʱ����ʼ��*/
void ntp_timer_init(void);  /*npt�õ��Ķ�ʱ����ʼ��*/

void W5500_GPIO_Init(void);
void W5500_SPI_Init(void);
void W5500_Configuration(void);

uint8_t W5500_ReadVersion(void);

uint8_t SPI_SendByte(uint8_t byte);
void w5500_init(void);
/* ���²������� W5500������ȫ�� IP/����/����/MAC �����³�ʼ������λ + �������� + �ؿ� socket + listen�� */
void w5500_apply_params(const u8 *ip, const u8 *sub, const u8 *gw, const u8 *mac_addr, u16 port);

/* W5500 �Լ��������ӿڣ��ֳ�"ֻ�к����/������"ʱ����Щ�����Ȼ����� */
extern u32 g_wiz_spi_err;      /* ���ֽ� SPI ����ʧ�ܴ��� */
u8 w5500_chip_alive(void);     /* �� VERSIONR���ж�оƬ�Ƿ����� */
u8 w5500_link_up(void);        /* �� PHYCFGR �� LINK λ */
void w5500_phy_restart(void);  /* ���� PHY ��Э�� */
u8 w5500_open_listen(u16 port); /* �� socket + ���� + LISTEN��������ֵУ�� */
u8 w5500_reinit_fast(void);    /* ��������������λ + �������� + �ؿ����� */


#endif
