
/* Includes ------------------------------------------------------------------*/
// #include "stm32f1xx.h"
#include "main.h"
#include "touch.h"
#include "w5500_conf.h"
#include "app_w25q128.h"
#include "APP_FLASH.h" /* g_save_params / PS_Init */

/* Private includes ----------------------------------------------------------*/

// #include "mb.h"
// #include "mbport.h"
// #include "user_mb_app.h"

// volatile uint16_t adc_result[2 * ADC_GROUP_PER_HALF * ADC_CH_NUM] = {0}; // [20][2]
volatile uint16_t adc_result[2 * ADC_GROUP_PER_HALF][ADC_CH_NUM];
/* Private user code ---------------------------------------------------------*/

volatile bit_flag flag1 = {0}, flag2 = {0}, flag3 = {0}, flag4 = {0}, flag5 = {0}, flag6 = {0}, flag7 = {0};

/* 离散输入缓冲区（只读） */
extern UCHAR ucSDiscInBuf[S_DISCRETE_INPUT_NDISCRETES / 8];
/* 线圈缓冲区（读写） */
extern UCHAR ucSCoilBuf[S_COIL_NCOILS / 8];
/* 输入寄存器缓冲区（只读） */
extern USHORT usSRegInBuf[S_REG_INPUT_NREGS];
/* 保持寄存器缓冲区（读写） */
extern USHORT usSRegHoldBuf[S_REG_HOLDING_NREGS];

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

#if UART_ENABLE
    g_b_freertos_fputc_gonging = 0;
    uart_init(194000); // 初始化串口1
#endif
    Log_Init(); // 创建互斥锁
#if ADC_DMA_OPEN
    adc_dma_init((uint16_t *)&adc_result); // 初始化ADC DMA模式
#else
    MX_ADC1_Init(); // ADC初始化
#endif

#if 1
    PS_Init(); /* 先读 Flash 参数（内部完成 W25Q128 初始化） */
    /* 端口兜底：参数异常读到 0 时退回 502，保证打印/W5500/协议栈三处一致 */
    if (g_save_params.tcp_port == 0u)
        g_save_params.tcp_port = 502;

#if UART_ENABLE
    /* 打印本次上电实际生效的配置，便于对照 Flash 参数 */
    printf("===== params in use =====\r\n");
    printf("IP  : %d.%d.%d.%d / %d.%d.%d.%d\r\n",
           g_save_params.tcp_ip[0], g_save_params.tcp_ip[1],
           g_save_params.tcp_ip[2], g_save_params.tcp_ip[3],
           g_save_params.subnet_mask[0], g_save_params.subnet_mask[1],
           g_save_params.subnet_mask[2], g_save_params.subnet_mask[3]);
    // printf("GW  : %d.%d.%d.%d  dhcp=%d\r\n",
    //        g_save_params.gateway[0], g_save_params.gateway[1],
    //        g_save_params.gateway[2], g_save_params.gateway[3],
    //        (int)g_save_params.dhcp_enabled);
    // printf("MAC : %02X:%02X:%02X:%02X:%02X:%02X\r\n",
    //        g_save_params.mac_addr[0], g_save_params.mac_addr[1],
    //        g_save_params.mac_addr[2], g_save_params.mac_addr[3],
    //        g_save_params.mac_addr[4], g_save_params.mac_addr[5]);
    // printf("TCP : port=%d unit=%d mode=%d conn=%d read=%d retry=%d en=%d\r\n",
    //        (int)g_save_params.tcp_port, (int)g_save_params.tcp_unit_id,
    //        (int)g_save_params.tcp_mode, (int)g_save_params.tcp_connect_timeout,
    //        (int)g_save_params.tcp_read_timeout, (int)g_save_params.tcp_retry_times,
    //        (int)g_save_params.tcp_enabled);
    // printf("RTU : addr=%d parity=%d baud=%lu\r\n",
    //        (int)g_save_params.rtu_slave_addr, (int)g_save_params.rtu_parity,
    //        (unsigned long)g_save_params.rtu_baudrate);
    // printf("MISC: temp=%d (x100) ver=0x%04X\r\n",
    //        (int)g_save_params.temperature, (unsigned int)g_save_params.version);
    // printf("ADDR: resv=0x%06lX ps=0x%06lX bak=0x%06lX log=0x%06lX\r\n",
    //        (unsigned long)PS_SECTOR0_RESERVED, (unsigned long)d_BASE_ADDR,
    //        (unsigned long)PS_BACKUP_ADDR, (unsigned long)LOG_START);
    // printf("LAYOUT: ps %lu x %luB x %lu sec, bak same, log %lu sec x %lu rec\r\n",
    //        (unsigned long)PS_TOTAL_RECORDS, (unsigned long)PS_RECORD_SIZE,
    //        (unsigned long)PS_SECTOR_COUNT, (unsigned long)LOG_SECTOR_COUNT,
    //        (unsigned long)LOG_RECORDS_PER_SEC);
    // printf("========================\r\n");
    // {
    //     uint32_t ps_addr = 0u, ps_seq = 0u;
    //     uint8_t ps_zone = 0u;
    //     PS_GetActiveInfo(&ps_addr, &ps_seq, &ps_zone);
    //     if (ps_addr != 0u)
    //         printf("PS  : addr=0x%06lX seq=%lu zone=%s\r\n",
    //                (unsigned long)ps_addr, (unsigned long)ps_seq,
    //                ps_zone ? "backup" : "primary");
    //     else
    //         printf("PS  : no valid record, using defaults\r\n");
    // }
#endif
    /* 用 Flash 中保存的参数初始化 W5500：持久化的 IP/掩码/网关/MAC 直接生效 */
    w5500_apply_params(g_save_params.tcp_ip, g_save_params.subnet_mask,
                       g_save_params.gateway, g_save_params.mac_addr,
                       g_save_params.tcp_port);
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

    stack_overflow_flag();// 检查栈溢出标志位
#if DEBUG_UART_ENABLE
    printf("hello world 小路\r\n"); //  打印 hello world
#endif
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
    /* 初始化HAL失败 */
    while (1)
    {
        // 闪烁LED闪烁错误信息
    }
}

/* 声明为 weak，防止和其他库冲突 */
__weak void vAssertCalled(const char *pcFile, int line)
{
    // 1. 如果你有调试串口，可以把错误打印出来
    // printf("FreeRTOS Assert Failed! File: %s, Line: %d\r\n", pcFile, line);

    // 2. 关闭中断
    taskDISABLE_INTERRUPTS();

    // 3. 死循环，等待调试器接管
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
//         佛祖保佑       永无BUG     永不修改                    //
////////////////////////////////////////////////////////////////////
