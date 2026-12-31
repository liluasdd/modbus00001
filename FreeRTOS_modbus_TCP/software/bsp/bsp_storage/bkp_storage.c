#include "bkp_storage.h"
#include "usertype.h"
#include <stdio.h> /* printf：BKP_Crash_Report 要打印复位原因，缺这个头会报 #223-D 隐式声明 */
// #include "stm32f1xx_hal.h"

RTC_HandleTypeDef hrtc; // 这是真正的定义，分配了内存

/**
 * @brief  解锁备份域写保护 (必须在 main 初始化阶段调用一次)
 */
void BKP_Unlock(void)
{
    // 1. 使能 PWR 和 BKP 外设时钟
    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_RCC_BKP_CLK_ENABLE();

    // 2. 允许访问备份域 (设置 PWR_CR 寄存器的 DBP 位)
    HAL_PWR_EnableBkUpAccess();
}

/**
 * @brief  将参数保存到 BKP 寄存器
 * @param  params: 要保存的参数结构体指针
 */
void BKP_SaveParams(BkpParams_t *params)
{
    uint16_t *pData = (uint16_t *)params;
    uint32_t bkpBaseAddr = BKP_BASE; // BKP 基地址

    // 确保魔数正确
    params->magic_number = BKP_MAGIC_NUM;

    // 将结构体数据按 16 位 (半字) 依次写入 BKP_DR1 ~ BKP_DR10
    // 结构体大小 14 字节，需要写入 7 个 16 位寄存器
    for (uint8_t i = 0; i < sizeof(BkpParams_t) / 2; i++)
    {
        // 计算目标寄存器地址并写入
        *(__IO uint16_t *)(bkpBaseAddr + (i * 2) + BKP_DR1_OFFSET) = pData[i];
    }
}

/**
 * @brief  从 BKP 寄存器读取参数
 * @param  params: 存放读取结果的参数结构体指针
 * @retval 无
 */
void BKP_LoadParams(BkpParams_t *params)
{
    uint16_t *pData = (uint16_t *)params;
    uint32_t bkpBaseAddr = BKP_BASE;

    // 从 BKP_DR1 ~ BKP_DR10 依次读取数据到结构体
    for (uint8_t i = 0; i < sizeof(BkpParams_t) / 2; i++)
    {
        pData[i] = *(__IO uint16_t *)(bkpBaseAddr + (i * 2) + BKP_DR1_OFFSET);
    }
}

/* 写入 16 位标志位集合 */
void BKP_Save_Flags(uint16_t flags)
{
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR1, (uint32_t)flags);
}

/* 写入 32 位输出计数 (需拆分) */
void BKP_Save_OutputCount(uint32_t count)
{
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR2, (uint32_t)(count & 0xFFFF));         // 低16位
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR3, (uint32_t)((count >> 16) & 0xFFFF)); // 高16位
}

/* 写入 16 位电池电压 */
void BKP_Save_BatVoltage(uint16_t voltage)
{
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR6, (uint32_t)voltage);
}

/* 写入 8 位电量 (占用 DR7 的低 8 位) */
void BKP_Save_BatLevel(uint8_t level)
{
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR7, (uint32_t)level);
}

/* 读取 16 位标志位集合 */
uint16_t BKP_Read_Flags(void)
{
    return (uint16_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR1);
}

/* 读取 32 位输出计数 (需合并) */
uint32_t BKP_Read_OutputCount(void)
{
    uint32_t low = HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR2);
    uint32_t high = HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR3);
    return (high << 16) | low;
}

/* 读取 32 位 ADC 增益 */
float BKP_Read_AdcGain(void)
{
    uint16_t low = (uint16_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR4);
    uint16_t high = (uint16_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR5);
    uint32_t combined = ((uint32_t)high << 16) | low;

    float gain;
    memcpy(&gain, &combined, 4);
    return gain;
}

/* 读取 16 位电池电压 */
uint16_t BKP_Read_BatVoltage(void)
{
    return (uint16_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR6);
}

/* 读取 8 位电量 */
uint8_t BKP_Read_BatLevel(void)
{
    return (uint8_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR7);
}

#if 1                  // 标准库版本
#include "stm32f1xx.h" // 根据你的实际芯片系列修改，如 stm32f4xx.h

// 定义参与 CRC 计算的 BKP 寄存器数量（DR1 到 DR8）
#define BKP_DATA_REGS_COUNT 8
uint16_t calculated_crc;
uint16_t magic;
uint16_t Modbus_Addr_Baudrate;
uint16_t Flags;
uint16_t B_voltage;
uint8_t B_level;
uint8_t modbus_baudrate;
uint8_t modbus_slave_addr;
uint16_t run_count;
uint32_t MB_Master_Usart_Baudrate;
float F_gain; // 增益系数
uint16_t Count_num;

/**
 * @brief  硬件 CRC 初始化 (纯寄存器操作)
 * @note   在 main 函数初始化阶段调用一次即可
 */
void CRC_Reg_Init(void)
{
    // 1. 开启 CRC 外设时钟 (STM32F1挂在AHB上)
    RCC->AHBENR |= RCC_AHBENR_CRCEN;

    // 2. 复位 CRC 计算单元，将内部状态恢复为默认初始值 0xFFFFFFFF
    CRC->CR |= CRC_CR_RESET;
}

/**
 * @brief  计算 BKP DR1~DR8 的 CRC32 校验值 (纯寄存器操作)
 * @retval 计算得到的 32 位 CRC 结果
 */
uint32_t BKP_Calculate_CRC(void)
{
    uint32_t crc_input_array[BKP_DATA_REGS_COUNT];

    // 1. 把 DR1 到 DR8 的业务数据读出来，放进数组
    //    注意：HAL_RTCEx_BKUPRead 第二个参数是"字节偏移"，不是"寄存器序号"
    //    RTC_BKP_DR1 = 0x00，每个备份寄存器间隔 4 字节，所以偏移 = 0,4,8,12...
    for (int i = 0; i < BKP_DATA_REGS_COUNT; i++)
    {
        crc_input_array[i] = HAL_RTCEx_BKUPRead(&hrtc, (RTC_BKP_DR1 + (i * 4)));
    }

    // 2. 【关键】每次开始新一轮计算前，务必先复位！
    //    否则硬件会把这次的数据和上一次的结果接着算
    CRC->CR |= CRC_CR_RESET;

    // 3. 循环喂数据，硬件会自动在后台完成多项式除法运算
    for (int i = 0; i < BKP_DATA_REGS_COUNT; i++)
    {
        CRC->DR = crc_input_array[i];
    }

    // 4. 读取 DR 寄存器，里面存放的就是最终的计算结果
    return (CRC->DR);
}

// 保存 BKP 参数 (带 CRC 生成)
void BKP_Unlock_Save_CRC(void)
{
    Flags = 0;
    if (g_b_power_onoff)
        Flags |= 0x01;
    if (g_b_lock_machine)
        Flags |= 0x02;
    if (g_b_machine_tim_error)
        Flags |= 0x04;
    if (g_b_machine_outputtim_error)
        Flags |= 0x08;

    BKP_Unlock(); // 解锁 BKP 写保护

    // --- 1. 先写入所有业务数据 (DR1 ~ DR8) ---
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR1, (uint32_t)Flags);
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR2, (uint32_t)(Count_num));

    uint16_t *p = (uint16_t *)&F_gain;
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR3, (uint32_t)p[0]); // 低16位
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR4, (uint32_t)p[1]); // 高16位

    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR5, (uint32_t)B_voltage);
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR6, (uint32_t)B_level);
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR7, (uint32_t)run_count);
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR8, (uint32_t)Modbus_Addr_Baudrate);

    // --- 2. 调用纯寄存器函数计算 DR1~DR8 的 CRC 并写入 DR10 ---
     uint32_t current_crc = BKP_Calculate_CRC();
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR10, (current_crc & 0xFFFF)); // 只存低16位
//    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR10, current_crc);

    // --- 3. 最后写入魔数到 DR9 (作为数据有效的最终标志) ---
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR9, (uint32_t)(BKP_MAGIC_NUM));

    HAL_PWR_DisableBkUpAccess(); // 立即上锁
}

// 读取 BKP 参数 (带 CRC 校验)
// 返回值：1 = 数据有效且校验通过；0 = 首次上电或数据已损坏
uint8_t BKP_Unlock_Read_CRC(void)
{
    // --- 1. 先检查魔数，判断是不是第一次上电 ---
    uint32_t magic = (uint32_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR9);
    if (magic != BKP_MAGIC_NUM)
    {
        return 0; // 魔数不对，需加载默认参数
    }

    // --- 2. 魔数正确，进行 CRC 校验 ---
    uint32_t saved_crc = (uint32_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR10);
    // uint32_t calculated_crc = BKP_Calculate_CRC();
    uint32_t calculated_crc = BKP_Calculate_CRC() & 0xFFFF;   // 同样截断后再比

    if (saved_crc != calculated_crc)
    {
        return 0; // CRC 校验失败，数据被干扰篡改
    }

    // --- 3. 校验通过，安全地读取所有业务数据 ---
    Flags = (uint16_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR1);
    Count_num = (uint16_t)(HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR2));

    uint16_t low = (uint16_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR3);
    uint16_t high = (uint16_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR4);
    F_gain = ((uint32_t)high << 16) | low;

    B_voltage = (uint16_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR5);
    B_level = (uint8_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR6);
    run_count = (uint16_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR7);
    Modbus_Addr_Baudrate = (uint16_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR8);

    return 1; // 数据读取成功且完好
}

#endif

void BKP_Unlock_OK(void)
{
    if (Flags & 0x01)
    {
        g_b_power_onoff = 1;
    }
    if (Flags & 0x02)
    {
        g_b_lock_machine = 1;
    }
    if (Flags & 0x04)
    {
        g_b_machine_tim_error = 1;
    }
    if (Flags & 0x08)
    {
        g_b_machine_outputtim_error = 1;
    }

}
void BKP_Unlock_moren(void)
{
    g_b_power_onoff = 1;
    g_b_lock_machine = 0;
    g_b_machine_tim_error = 0;
    g_b_machine_outputtim_error = 0;
    Count_num = 0;
    F_gain = 1.0f;
    B_voltage = 400;
}

// void Modbus_Task(void *argument)
// {
//     if (modbus_cmd_received == 1)
//     {
//         myParams.adc_gain = new_gain_from_modbus;// 从上位机接收新的 ADC 增益
//         // 直接保存，瞬间完成，不会卡死 FreeRTOS
//         BKP_SaveParams(&myParams);
//     }
// }

/* Crash record uses DR1..DR10. Normal params use DR1..DR10 with magic 0xA55A,
 * so crash magic 0xDEAD is intentionally different. Reset is preserved by IWDG/POR. */
#define BKP_CRASH_MAGIC 0xDEADu

static void bkp_crash_unlock(void)
{
    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_RCC_BKP_CLK_ENABLE();
    HAL_PWR_EnableBkUpAccess();
}

void BKP_Crash_Set(uint16_t code, const char *name, uint32_t detail)
{
    __IO uint16_t *dr;
    uint16_t i;

    bkp_crash_unlock();
    dr = (__IO uint16_t *)&BKP->DR1;
    for (i = 0; i < 8; i++)
    {
        dr[i] = 0u;
    }

    if (code == 1u)
    {
        /* Stack overflow: store up to 16 task-name characters in DR1..DR8. */
        for (i = 0; i < 8; i++)
        {
            uint16_t w = 0u;
            uint8_t lo = 0u;
            uint8_t hi = 0u;
            if (name != NULL)
            {
                lo = (uint8_t)name[i * 2u];
                hi = (uint8_t)name[i * 2u + 1u];
            }
            w = (uint16_t)lo | ((uint16_t)hi << 8);
            dr[i] = w;
        }
    }
    else
    {
        /* Other hooks: first 12 chars in DR1..DR6, detail in DR7/DR8. */
        uint16_t n;
        for (n = 0; (n < 12u) && (name != NULL) && (name[n] != '\0'); n++)
        {
            uint16_t reg = n >> 1;
            uint16_t shift = (n & 1u) * 8u;
            dr[reg] |= (uint16_t)((uint16_t)(uint8_t)name[n] << shift);
        }
        dr[6] = (uint16_t)(detail & 0xFFFFu);
        dr[7] = (uint16_t)((detail >> 16) & 0xFFFFu);
    }

    BKP->DR10 = code;
    BKP->DR9 = BKP_CRASH_MAGIC;
}

void BKP_Crash_SetFault(uint16_t code, uint32_t cfsr, uint32_t hfsr, uint32_t pc)
{
    __IO uint16_t *dr;

    bkp_crash_unlock();
    dr = (__IO uint16_t *)&BKP->DR1;
    dr[0] = (uint16_t)(cfsr & 0xFFFFu);
    dr[1] = (uint16_t)((cfsr >> 16) & 0xFFFFu);
    dr[2] = (uint16_t)(hfsr & 0xFFFFu);
    dr[3] = (uint16_t)((hfsr >> 16) & 0xFFFFu);
    dr[4] = (uint16_t)(pc & 0xFFFFu);
    dr[5] = (uint16_t)((pc >> 16) & 0xFFFFu);
    dr[6] = 0u;
    dr[7] = 0u;
    BKP->DR10 = code;
    BKP->DR9 = BKP_CRASH_MAGIC;
}

void BKP_Crash_Report(void)
{
    __IO uint16_t *dr;
    uint16_t code;
    uint16_t i;
    char text[17];
    uint32_t detail;

    bkp_crash_unlock();
    if (BKP->DR9 != BKP_CRASH_MAGIC)
    {
        return;
    }

    dr = (__IO uint16_t *)&BKP->DR1;
    code = BKP->DR10;
    printf("[CRASH] reason=%u", (unsigned)code);

    if (code == 1u)
    {
        for (i = 0; i < 8u; i++)
        {
            text[i * 2u] = (char)(dr[i] & 0xFFu);
            text[i * 2u + 1u] = (char)((dr[i] >> 8) & 0xFFu);
        }
        text[16] = '\0';
        printf(" stack_task=%s", text);
    }
    else if (code >= 4u)
    {
        printf(" CFSR=%04X%04X HFSR=%04X%04X PC=%04X%04X",
               (unsigned)dr[1], (unsigned)dr[0],
               (unsigned)dr[3], (unsigned)dr[2],
               (unsigned)dr[5], (unsigned)dr[4]);
    }
    else
    {
        for (i = 0; i < 6u; i++)
        {
            text[i * 2u] = (char)(dr[i] & 0xFFu);
            text[i * 2u + 1u] = (char)((dr[i] >> 8) & 0xFFu);
        }
        text[12] = '\0';
        detail = (uint32_t)dr[6] | ((uint32_t)dr[7] << 16);
        printf(" name/file=%s detail=%lu", text, (unsigned long)detail);
    }
    printf("\r\n");

    for (i = 0; i < 8u; i++)
    {
        dr[i] = 0u;
    }
    BKP->DR10 = 0u;
    BKP->DR9 = 0u;
}
