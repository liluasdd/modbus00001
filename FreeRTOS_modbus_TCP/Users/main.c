/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "touch.h"
#include "w5500_conf.h"
#include "app_w25q128.h"
#include "APP_FLASH.h" /* g_save_params / PS_Init */

/* Private includes ----------------------------------------------------------*/

// volatile uint16_t adc_result[2 * ADC_GROUP_PER_HALF * ADC_CH_NUM] = {0}; // [20][2]
volatile uint16_t adc_result[2 * ADC_GROUP_PER_HALF][ADC_CH_NUM];
/* Private user code ---------------------------------------------------------*/

volatile bit_flag flag1 = {0}, flag2 = {0}, flag3 = {0}, flag4 = {0}, flag5 = {0}, flag6 = {0}, flag7 = {0};

/* 离散输入缓冲区（只读） */
extern UCHAR ucSDiscInBuf[];
/* 线圈缓冲区（读写） */
extern UCHAR ucSCoilBuf[];
/* 输入寄存器缓冲区（只读） */
extern USHORT usSRegInBuf[];
/* 保持寄存器缓冲区（读写） */
extern USHORT usSRegHoldBuf[];

u8 adc_value = 0;
u8 w5500_ver = 0;
CRC_HandleTypeDef hcrc; //

extern u8 mac[6];
extern u8 local_ip[4];
extern u8 subnet[4];
extern u8 gateway[4];
extern u8 dns_server[4];
extern CONFIG_MSG ConfigMsg;
u8 data_read = 0;

int main(void)
{
    HAL_Init();           /* 初始化HAL */
    SystemClock_Config(); /* 初始化时钟为72Mhz */

    delay_init(); // 初始化延时
    DWT_Init();   // 初始化 DWT

    /* 初始化GPIO */
    APPGPIO_INIT();

#if UART_ENABLE
    g_b_freertos_fputc_gonging = 0;
    uart1_init(230400);             // 初始化串口1
    printf("hello world 小路\r\n"); // 无线串口激活波特率使用。
#endif

    {
        uint32_t rst_csr = RCC->CSR;
        printf("[RST] CSR=0x%08lX IWDG=%u SFTRST=%u POR=%u PIN=%u\r\n",
               (unsigned long)rst_csr,
               (unsigned)((rst_csr & RCC_CSR_IWDGRSTF) ? 1u : 0u),
               (unsigned)((rst_csr & RCC_CSR_SFTRSTF) ? 1u : 0u),
               (unsigned)((rst_csr & RCC_CSR_PORRSTF) ? 1u : 0u),
               (unsigned)((rst_csr & RCC_CSR_PINRSTF) ? 1u : 0u));
        BKP_Crash_Report();
        __HAL_RCC_CLEAR_RESET_FLAGS();
    }

#if BKP_Unlock_ONOFF
    CRC_Reg_Init();
    if (BKP_Unlock_Read_CRC())
    {
        BKP_Unlock_OK(); // 校验通过，不解锁备份域
    }
    else
    {
        BKP_Unlock_moren(); // 校验失败或首次运行，解锁备份域
    }

#endif

    Mutex_Init(); // 创建互斥锁
#if ADC_DMA_OPEN
    adc_dma_init((uint16_t *)&adc_result); // 初始化ADC DMA模式
#else
    MX_ADC1_Init(); // ADC初始化
#endif

#if 1
    PS_Init(); /* 先读 Flash 参数（内部完成 W25Q128 初始化） */
#endif

/* 定时器4初始化 */
#if MB_RTU_ENABLED
    MX_TIM4_Init();
#endif
    /* 定时器3初始化 - 100us定时 */
    MX_TIM2_Init();
    MX_TIM3_Init();
#if ADC_DMA_OPEN
    start_adc();
#endif
    /*  Modbus_RTU从站初始化
    MB_SAMPLE_TEST_SLAVE_ADDR 从站地址为0x01    MB_MASTER_USARTx 串口2   MB_MASTER_USART_BAUDRATE 波特率
    MB_PAR_NONE 校验选择    MB_PAR_NONE 无校验 MB_PAR_ODD奇校验 MB_PAR_EVEN偶校验 */
#if MB_RTU_ENABLED
    eMBInit(MB_RTU, MB_SAMPLE_TEST_SLAVE_ADDR, MB_MASTER_USARTx, 115200, MB_PAR_NONE);
    eMBEnable(); /* 启用Modbus_RTU从站 */
#elif esp8266_01s_ON
    uart2_init(115200); // 初始化串口2
#endif
#if MB_TCP_ENABLED
    eMBTCPInit(g_save_params.tcp_port); /* 初始化Modbus_TCP从站（端口来自 Flash 参数） */
    eMBEnable();                        /* 启用Modbus_TCP从站 */
#endif
    LCD_Init();                      // 初始化LCD
    tp_dev.touchtype |= USE_TP_TYPE; //// 电屏容触摸&电阻触摸

    LCD_Display_Dir(1);  // 屏幕方向    // LCD_Display_Dir(USE_LCM_DIR);	幕方向
    POINT_COLOR = WHITE; // 设置字体为白色
    BACK_COLOR = BLACK;  // 背景色
    LCD_Clear(BLACK);    // 清屏

    bsp_iwdgconfig(); // 初始化看门狗
    feed_watchdog();  // 刷新看门狗

    stack_overflow_flag(); // 检查栈溢出标志位

    HAL_Delay(200);
    freertos_test(); // 初始化FreeRTOS
    g_b_freertos_fputc_gonging = 1;
    vTaskStartScheduler(); // 启动任务调度器
    while (1)
    {
    }
}

//  __aeabi_assert 函数，用于断言检查
void __aeabi_assert(const char *expr, const char *file, int line)
{
    // 断言检查失败时循环等待
    while (1)
        ;
}

void Error_Handler(void)
{
    /* 初始化失败（最常见是 HSE 起振失败）。
     * 此时串口还没配置好，打不出任何信息，所以改用 LED1 快闪报警：
     * 看到 LED1 一直快速闪 = 卡在时钟/外设初始化，不是 Flash 的问题。
     * 直接操作寄存器，不依赖 HAL 和 GPIO 初始化是否成功。 */
    RCC->APB2ENR |= RCC_APB2ENR_IOPBEN; /* 打开 GPIOB 时钟 */
    GPIOB->CRH &= ~(0x0Fu << 0);        /* PB8: 通用推挽输出 50MHz */
    GPIOB->CRH |= (0x03u << 0);

    while (1)
    {
        GPIOB->BRR = GPIO_PIN_8; /* 点亮（低电平） */
        for (volatile uint32_t i = 0; i < 200000u; i++)
            ;
        GPIOB->BSRR = GPIO_PIN_8; /* 熄灭 */
        for (volatile uint32_t i = 0; i < 200000u; i++)
            ;
    }
}

/* 声明为 weak，防止和其他库冲突 */
__weak void vAssertCalled(const char *pcFile, int line)
{
    // 1.把错误打印出来
    // printf("FreeRTOS Assert Failed! File: %s, Line: %d\r\n", pcFile, line);

    // 2. 关闭中断
    BKP_Crash_Set(3u, pcFile, (uint32_t)line);
    NVIC_SystemReset();
    taskDISABLE_INTERRUPTS();

    // 3. 死循环，等待调试器接管或看门狗复位
    for (;;)
        ;
}

#ifdef USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line)
{
    while (1)
        ;
}
#endif

void HAL_GPIO_EXTI_Callback(uint16_t GPIO_Pin)
{
    if (GPIO_Pin == GPIO_PIN_11)
    {
        /* W5500 中断处理，例如置标志位 */
    }
}

////////////////////////////////////////////////////////////////////
//                          _ooOoo_                               //
//                         o8888888o                              //
//                         88" . "88                              //
//                         (| ^_^ |)                              //
//                         O\  =  /O                              //
//                      ____/`---'\____                           //
//                    .'  \\|     |//  `.                         //
//                   /  \\|||  :  |||//  \                        //
//                  /  _||||| -:- |||||-  \                       //
//                  |   | \\\  -  /// |   |                       //
//                  | \_|  ''\---/''  |   |                       //
//                  \  .-\__  `-`  ___/-. /                       //
//                ___`. .'  /--.--\  `. . ___                     //
//              ."" '<  `.___\_<|>_/___.'  >'"".                  //
//            | | :  `- \`.;`\ _ /`;.`/ - ` : | |                 //
//            \  \ `-.   \_ __\ /__ _/   .-` /  /                 //
//      ========`-.____`-.___\_____/___.-`____.-'========         //
//                           `=---='                              //
//      ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^        //
//         佛祖保佑       永无BUG     永不修改                      //
////////////////////////////////////////////////////////////////////
