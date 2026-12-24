#ifndef __GPIO_H__
#define __GPIO_H__

#ifdef __cplusplus
extern "C"
{
#endif

/* USER CODE END Private defines */
#include "main.h"
#define ADC_DMA_OPEN 1                  /* 1 开启ADC DMA模式 */
#define DEBUG_UART_ENABLE 0             // 1 开启调试串口打印关闭
#define UART_ENABLE 1                 // 1 开启串口关闭
#define DEBUG_UART_TaskGetTick_ENABLE 0 // 时间戳关闭
#define DEBUG_UART_LOG_ENABLE 1         // 串口日志关闭
#define CONFIG_NEED_MESSAGESMG 0        // 1 开启消息管理关闭
#define CONFIG_NEED_PWM 0               // 1 开启PWM关闭
#define Flash_ENABLE 1             // 1 开启Flash关闭
#define g_spiMutex_on 1          // 1 开启SPI互斥锁
#define g_modbusMutex_on 1      // 1 开启Modbus互斥锁
#define g_uart_Mutex_on 0       // 1 开启串口1互斥锁
#define adc_dma_max 12
#define freertos_modbus 1
#define freertos_modbus_rtu 0
#define freertos_modbus_rtu_DE 1 /* ← 改：原为 0，导致 RS485_DE_LOW_OFF 被裁掉，复位时无法真正释放 485 总线 */
#define freertos_modbus_tcp 1
#define LWIP_TCP_KEEPALIVE  1
#define FreeRTOS_W25Q_Bus_Unlock_ONOFF 1
#define W25Q_ENABLE_SELF_TEST 0         // 1 上电跑一次 W25Q128 读写自检（会覆盖参数区，量产必须为 0）
#define freertos_canopen 0
#define BKP_Unlock_ONOFF 1
#define TASK_COUNT 3
#define TASK_WAIT_TIMEOUT_MS 1000


#define ADC_GROUP_PER_HALF 8
#define ADC_CH_NUM 3
#define ADC_BUF_LEN (2 * ADC_GROUP_PER_HALF * ADC_CH_NUM)
    // extern volatile uint16_t adc_result[2 * ADC_GROUP_PER_HALF * ADC_CH_NUM];
    extern volatile uint16_t adc_result[2 * ADC_GROUP_PER_HALF][ADC_CH_NUM];
    // 函数声明
    extern void APPGPIO_INIT(void);
    extern void SWDIO_INIT(void);

    /* USER CODE BEGIN Prototypes */
    /* USER CODE END Private defines */

#define Led1_pin GPIO_PIN_8
#define Led1_port GPIOB
// LED1 操作宏定义（直接操作寄存器）
#define Led1_on Led1_port->BRR = Led1_pin      // 拉低引脚（低电平点亮）
#define Led1_off Led1_port->BSRR = Led1_pin    // 拉高引脚
#define Led1_toggle Led1_port->ODR ^= Led1_pin // 翻转引脚状态
#define Led1_state (Led1_port->IDR & Led1_pin) // 读取引脚状态
// LED1 上拉/下拉配置宏（直接操作PUPDR寄存器）
/*led1_pin = GPIO_PIN_8, PUPDR[17:16]控制引脚8
低位??2n,高位??2n+1
00 无上拉下拉
01 上拉
10 下拉
11 保留（未使用）
*/
#define LED1_PULL_UP                    \
    {                                   \
        led1_port->PUPDR &= ~(1 << 17); \
        led1_port->PUPDR |= (1 << 16);  \
    } // 上拉
#define LED1_PULL_DOWN                  \
    {                                   \
        led1_port->PUPDR |= (1 << 17);  \
        led1_port->PUPDR &= ~(1 << 16); \
    } // 下拉
#define LED1_PULL_NONE                  \
    {                                   \
        led1_port->PUPDR &= ~(1 << 17); \
        led1_port->PUPDR &= ~(1 << 16); \
    } // 无上拉下??

// LED1 HAL库模式配???? - 输入模式
#define LED1_T_Int                                  \
    {                                               \
        GPIO_InitTypeDef GPIO_InitStruct = {0};     \
        GPIO_InitStruct.Pin = Led1_pin;             \
        GPIO_InitStruct.Mode = GPIO_MODE_INPUT;     \
        GPIO_InitStruct.Pull = GPIO_NOPULL;         \
        HAL_GPIO_Init(Led1_port, &GPIO_InitStruct); \
    }
// LED1 HAL库模式配???? - 模拟模式
#define LED1_T_Ang                                  \
    {                                               \
        GPIO_InitTypeDef GPIO_InitStruct = {0};     \
        GPIO_InitStruct.Pin = Led1_pin;             \
        GPIO_InitStruct.Mode = GPIO_MODE_ANALOG;    \
        HAL_GPIO_Init(Led1_port, &GPIO_InitStruct); \
    }
// LED1 HAL库模式配???? - 推挽输出
#define LED1_T_Out                                    \
    {                                                 \
        GPIO_InitTypeDef GPIO_InitStruct = {0};       \
        GPIO_InitStruct.Pin = Led1_pin;               \
        GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;   \
        GPIO_InitStruct.Pull = GPIO_NOPULL;           \
        GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH; \
        HAL_GPIO_Init(Led1_port, &GPIO_InitStruct);   \
    }

#define Led2_pin GPIO_PIN_9
#define Led2_port GPIOB
// LED2 操作宏定义（直接操作寄存????
#define Led2_on Led2_port->BRR = Led2_pin      // 拉低引脚（低电平点亮??
#define Led2_off Led2_port->BSRR = Led2_pin    // 拉高引脚
#define Led2_toggle Led2_port->ODR ^= Led2_pin // 翻转引脚状??
#define Led2_state (Led2_port->IDR & Led2_pin) // 读取引脚状??
    // LED2 上拉/下拉配置宏（直接操作PUPDR寄存????
    // Led2_pin = GPIO_PIN_9, PUPDR[19:18]控制引脚9   低位??2n,高位??2n+1

#define key1_pin GPIO_PIN_0
#define key1_port GPIOA
// KEY1 读取??
#define READ_KEY1_STATE (key1_port->IDR & key1_pin)
#define KEY1_PRESSED (!READ_KEY1_STATE) // 假???按??按下为低电平

#define key2_pin GPIO_PIN_1
#define key2_port GPIOA
// KEY2 读取??
#define READ_KEY2_STATE (key2_port->IDR & key2_pin)
#define KEY2_PRESSED (!READ_KEY2_STATE) // 假???按??按下为低电平

#define USART1_TX_pin GPIO_PIN_9
#define USART1_TX_port GPIOA
#define USART1_RX_pin GPIO_PIN_10
#define USART1_RX_port GPIOA

#define USART2_TX_pin GPIO_PIN_2
#define USART2_TX_port GPIOA
#define USART2_RX_pin GPIO_PIN_3
#define USART2_RX_port GPIOA

#define RS485_DE_pin GPIO_PIN_8 // Modbus 485收发控制??
#define RS485_DE_port GPIOA
#define RS485_DE_HIGH_ON RS485_DE_port->BSRR = RS485_DE_pin // 发送模?? (DE/RE 高电平使能发??)
#define RS485_DE_LOW_OFF RS485_DE_port->BRR = RS485_DE_pin  // 接收模式 (DE/RE 低电平使能接??)
#define RS485_DE_state (RS485_DE_port->IDR & RS485_DE_pin)  // 读取引脚状??

#define PT10_ADC_pin GPIO_PIN_0
#define PT10_ADC_port GPIOB
#define PT100_ADC_pin GPIO_PIN_1
#define PT100_ADC_port GPIOB

#define USART3_TX_pin GPIO_PIN_10
#define USART3_TX_port GPIOB
#define USART3_RX_pin GPIO_PIN_11
#define USART3_RX_port GPIOB

#define SWDIO_pin GPIO_PIN_13
#define SWDIO_port GPIOA
#define SWCLK_pin GPIO_PIN_14
#define SWCLK_port GPIOA

#if 1
#define I2C_SCL_PORT GPIOA
#define I2C_SCL_PIN GPIO_PIN_6
#define scl_high I2C_SCL_PORT->BSRR = I2C_SCL_PIN // 高电??
#define scl_low I2C_SCL_PORT->BRR = I2C_SCL_PIN  // 低电??
#define scl_state (I2C_SCL_PORT->IDR & I2C_SCL_PIN)  // 读取引脚状??
#define I2C_SDA_PORT GPIOA
#define I2C_SDA_PIN GPIO_PIN_7
#define sda_high I2C_SDA_PORT->BSRR = I2C_SDA_PIN // 高电??
#define sda_low I2C_SDA_PORT->BRR = I2C_SDA_PIN  // 低电??
#define sda_state (I2C_SDA_PORT->IDR & I2C_SDA_PIN)  // 读取引脚状??
// #define sda_state ((I2C_SDA_PORT->IDR & I2C_SDA_PIN) ? 1 : 0)
// #define scl_state ((I2C_SCL_PORT->IDR & I2C_SCL_PIN) ? 1 : 0)

#endif

/* 外部flash 片选引脚定义 */
#define w25q128_CS_pin GPIO_PIN_4
#define w25q128_CS_port GPIOA
#define w25q128_CS_low w25q128_CS_port->BRR = w25q128_CS_pin      // 拉低
#define w25q128_CS_high w25q128_CS_port->BSRR = w25q128_CS_pin    // 拉高
#define w25q128_CS_high_toggle w25q128_CS_port->ODR ^= w25q128_CS_pin // 翻转引脚状态
#define w25q128_CS_state (w25q128_CS_port->IDR & w25q128_CS_pin) // 读取引脚状态

#if 1 //////屏幕 电???屏
////////////*屏幕 电???屏 13?? 不接 *///en
// #define SPI_cs_pin GPIO_PIN_12 // ??1  CS
// #define SPI_cs_port GPIOB
#define SPI_cs_pin GPIO_PIN_15 // ??1  CS
#define SPI_cs_port GPIOA
#define SPI_cs_HIGH_ON SPI_cs_port->BSRR = SPI_cs_pin //
#define SPI_cs_LOW_OFF SPI_cs_port->BRR = SPI_cs_pin  //

// #define SPI_reset_pin GPIO_PIN_13 // ??2  RESET
// #define SPI_reset_port GPIOB
#define SPI_reset_pin GPIO_PIN_3 // ??2  RESET
#define SPI_reset_port GPIOB
#define SPI_reset_HIGH_ON SPI_reset_port->BSRR = SPI_reset_pin //
#define SPI_reset_LOW_OFF SPI_reset_port->BRR = SPI_reset_pin  //

// #define SPI_dc_pin GPIO_PIN_4 // ??3  DC
#define SPI_dc_pin GPIO_PIN_4 // ??3  DC
#define SPI_dc_port GPIOB
#define SPI_dc_HIGH_ON SPI_dc_port->BSRR = SPI_dc_pin //
#define SPI_dc_LOW_OFF SPI_dc_port->BRR = SPI_dc_pin  //

#define SPI_sdi_pin GPIO_PIN_5 // B1 ??4 SDI_MOSI
#define SPI_sdi_port GPIOB
#define SPI_sdi_HIGH_ON SPI_sdi_port->BSRR = SPI_sdi_pin //
#define SPI_sdi_LOW_OFF SPI_sdi_port->BRR = SPI_sdi_pin  //
#define SPI_sdi_state (SPI_sdi_port->IDR & SPI_sdi_pin)  // 读取引脚状??

// #define SPI_scK_pin GPIO_PIN_12 // ??5  SCK
// #define SPI_scK_port GPIOB
#define SPI_scK_pin GPIO_PIN_6 // ??5  SCK
#define SPI_scK_port GPIOB
#define SPI_scK_HIGH_ON SPI_scK_port->BSRR = SPI_scK_pin //
#define SPI_scK_LOW_OFF SPI_scK_port->BRR = SPI_scK_pin  //

// #define SPI_led_pin GPIO_PIN_13 // B13 ??6  LED 背光
// #define SPI_led_port GPIOB
#define SPI_led_pin GPIO_PIN_7 // B13 ??6  LED 背光
#define SPI_led_port GPIOB
#define SPI_led_HIGH_ON SPI_led_port->BSRR = SPI_led_pin // ??背光
#define SPI_led_LOW_OFF SPI_led_port->BRR = SPI_led_pin  // 熄背??

// #define SPI_sdo_pin GPIO_PIN_14 // B14 ??7  SDO_MISO
// #define SPI_sdo_port GPIOB
#define SPI_sdo_pin GPIO_PIN_13 // B14 ??7  SDO_MISO
#define SPI_sdo_port GPIOC
#define SPI_sdo_HIGH_ON SPI_sdo_port->BSRR = SPI_sdo_pin // 发送模?? (DE/RE 高电平使能发??)
#define SPI_sdo_LOW_OFF SPI_sdo_port->BRR = SPI_sdo_pin  // 接收模式 (DE/RE 低电平使能接??)
#define SPI_sdo_state (SPI_sdo_port->IDR & SPI_sdo_pin)  // 读取引脚状??

#define OLED_chumo_bufen 0   
////////电???屏电???触摸部??  ??前不??
// #define T_CLK_pin GPIO_PIN_10 // ??8  T_CLK
#define T_CLK_pin GPIO_PIN_11 // ??8  T_CLK
#define T_CLK_port GPIOB
#define T_CLK_HIGH_ON T_CLK_port->BSRR = T_CLK_pin //
#define T_CLK_LOW_OFF T_CLK_port->BRR = T_CLK_pin  //

// #define T_CS_pin GPIO_PIN_12 // ??9  T_CS
// #define T_CS_port GPIOB
#define T_CS_pin GPIO_PIN_8 // ??9  T_CS
#define T_CS_port GPIOA
#define T_CS_HIGH_ON T_CS_port->BSRR = T_CS_pin //
#define T_CS_LOW_OFF T_CS_port->BRR = T_CS_pin  //

// #define T_SDI_pin GPIO_PIN_11 // ??10  T_SDI_MOSI
#define T_SDI_pin GPIO_PIN_13 // ??10  T_SDI_MOSI
#define T_SDI_port GPIOB
#define T_SDI_HIGH_ON T_SDI_port->BSRR = T_SDI_pin //
#define T_SDI_LOW_OFF T_SDI_port->BRR = T_SDI_pin  //
#define T_SDI_state (T_SDI_port->IDR & T_SDI_pin)  // 读取引脚状??
#define T_SDA_IN()                                       \
    {                                                    \
        GPIO_InitTypeDef GPIO_InitStruct = {0};          \
        GPIO_InitStruct.Pin = T_SDI_pin;                 \
        GPIO_InitStruct.Mode = GPIO_MODE_INPUT;          \
        GPIO_InitStruct.Pull = GPIO_NOPULL; /*??空输??*/ \
        HAL_GPIO_Init(T_SDI_port, &GPIO_InitStruct);     \
    }
#define T_SDA_OUT()                                              \
    {                                                            \
        GPIO_InitTypeDef GPIO_InitStruct = {0};                  \
        GPIO_InitStruct.Pin = T_SDI_pin;                         \
        GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP; /*推挽输出*/ \
        GPIO_InitStruct.Pull = GPIO_NOPULL;                      \
        GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;             \
        HAL_GPIO_Init(T_SDI_port, &GPIO_InitStruct);             \
    }

#define T_SDO_pin GPIO_PIN_13 // ??11  //电???屏，不接???脚
#define T_SDO_port GPIOB
#define T_SDO_HIGH_ON T_SDO_port->BSRR = T_SDO_pin //
#define T_SDO_LOW_OFF T_SDO_port->BRR = T_SDO_pin  //
#define T_SDO_state (T_SDO_port->IDR & T_SDO_pin)  // 读取引脚状??

#define T_IRQ_pin GPIO_PIN_14 // ??12  T_IRQ
#define T_IRQ_port GPIOB
#define T_IRQ_HIGH_ON T_IRQ_port->BSRR = T_IRQ_pin //
#define T_IRQ_LOW_OFF T_IRQ_port->BRR = T_IRQ_pin  //
#define T_IRQ_state (T_IRQ_port->IDR & T_IRQ_pin)  // 读取引脚状??

#endif

// // Modbus 485收发控制??
// #define RS485_EN_PIN GPIO_PIN_4
// #define RS485_EN_PORT GPIOA
// #define RS485_TX_EN RS485_EN_PORT->BSRR = RS485_EN_PIN
// #define RS485_RX_EN RS485_EN_PORT->BRR = RS485_EN_PIN
// // 485推挽输出初???化??
// #define RS485_EN_OUT_INIT                               \
//     {                                                   \
//         GPIO_InitTypeDef GPIO_InitStruct = {0};         \
//         GPIO_InitStruct.Pin = RS485_EN_PIN;             \
//         GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;     \
//         GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;   \
//         GPIO_InitStruct.Pull = GPIO_NOPULL;             \
//         HAL_GPIO_Init(RS485_EN_PORT, &GPIO_InitStruct); \
//     }

// ADC通道定义（HAL库???格??- STM32F103C8T6
#define AP_CHN_VBAT ADC_CHANNEL_VREFINT    // 内部参考电压通道
#define AP_CHN_TEMP ADC_CHANNEL_TEMPSENSOR // 内部温度传感器通道
#define USB_ADC ADC_CHANNEL_5              // PA5
#define PT10_ADC ADC_CHANNEL_8             // PA4
#define PT100_ADC ADC_CHANNEL_9            // PA5
#define AP_CIRCUIT ADC_CHANNEL_3           // PA3
#define AP_CIRCUIT2 ADC_CHANNEL_7          // PA7
#define ADC_CHANNEL_BATT ADC_CHANNEL_VREFINT

// // 标准库完整配??
// #define led1_pin GPIO_Pin_8
// #define led1_port GPIOB
// //// 模式配置??
// // #def ine  LED1_T_Int                                            \
// //    {                                                         \
// //        GPIO_InitTypeDef GPIO_InitStructure;                  \
// //        GPIO_InitStructure.GPIO_Pin = led1_pin;               \
// //        GPIO_InitStructure.GPIO_Mode = GPIO_Mode_IN_FLOATING; \
// //        GPIO_Init(led1_port, &GPIO_InitStructure);            \
// //    }
// // #def ine  LED1_T_Out                                        \
// //    {                                                     \
// //        GPIO_InitTypeDef GPIO_InitStructure;              \
// //        GPIO_InitStructure.GPIO_Pin = led1_pin;           \
// //        GPIO_InitStructure.GPIO_Mode = GPIO_Mode_Out_PP;  \
// //        GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz; \
// //        GPIO_Init(led1_port, &GPIO_InitStructure);        \
// //    }
// //  操作??
// #define LED1_ON GPIO_ResetBits(led1_port, led1_pin)
// #define LED1_OFF GPIO_SetBits(led1_port, led1_pin)
// #define LED1_TOGGLE GPIO_WriteBit(led1_port, led1_pin, \
//                                   (BitAction)(1 - GPIO_ReadOutputDataBit(led1_port, led1_pin)))
// #define PT100_ADC ADC_CHANNEL_5
/* USER CODE BEGIN Prototypes */
#ifdef __cplusplus
}
#endif
#endif
