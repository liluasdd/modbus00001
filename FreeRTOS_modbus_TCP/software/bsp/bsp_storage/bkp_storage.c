#include "bkp_storage.h"
#include "usertype.h"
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
#if 0 // 无CRC版本
uint16_t Modbus_Addr_Baudrate;
uint16_t Flags;
uint16_t B_voltage;
uint8_t B_level;
uint8_t modbus_baudrate;
uint8_t modbus_slave_addr;
uint16_t run_count;
uint16_t mermery_ram;
uint32_t MB_Master_Usart_Baudrate;
float F_gain;
uint16_t Count_num;
uint16_t BKP_CRC;

// 保存 BKP 参数
void BKP_Unlock_Save(void)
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
    // 保存状态标志位集合
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR1, (uint32_t)Flags);

    /* 保存输出计数 */
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR2, (uint32_t)(Count_num));
    /* 保存 ADC 增益 */
    uint16_t *p = (uint16_t *)&F_gain;
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR3, (uint32_t)p[0]); // 低16位
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR4, (uint32_t)p[1]); // 高16位

    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR5, (uint32_t)B_voltage); // 保存电池电压
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR6, (uint32_t)B_level);   // 保存电量
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR7, (uint32_t)run_count); // 保存运行次数
    /* 保存 Modbus 地址/频率 前八位地址，后八位频率选择*/
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR8, (uint32_t)Modbus_Addr_Baudrate); // 保存 Modbus 地址
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR9, (uint32_t)(BKP_MAGIC_NUM));      // 保存魔数
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR10, (uint32_t)(BKP_CRC));           // 保存魔数
    HAL_PWR_DisableBkUpAccess();                                             // 立即上锁：恢复写保护，防止后续误操作
}

// 读取 BKP 参数
void BKP_Unlock_Read(void)
{
    // 读取状态标志位集合
    Flags = (uint16_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR1);
    // 读取输出计数
    Count_num = (uint16_t)(HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR2));
    // 读取 ADC 增益
    uint16_t low = (uint16_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR3);
    uint16_t high = (uint16_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR4);
    F_gain = ((uint32_t)high << 16) | low;
    // 读取电池电压
    B_voltage = (uint16_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR5);
    // 读取电量
    B_level = (uint8_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR6);
    // 读取运行次数
    run_count = (uint16_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR7);
    // 读取 Modbus 地址
    Modbus_Addr_Baudrate = (uint16_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR8);
    // 读取魔数
    mermery_ram = (uint32_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR9);
    // 读取 CRC
    BKP_CRC = (uint32_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR10);
}

void BKP_Unlock_init(void)
{
    BKP_Unlock();      // 1. 解锁 BKP 写保护
    BKP_Unlock_Read(); // 2. 读取 BKP 参数
    if (mermery_ram == BKP_MAGIC_NUM)
    {
        if (Flags & 0x01)
            g_b_power_onoff = 1;
        if (Flags & 0x02)
            g_b_lock_machine = 1;
        if (Flags & 0x04)
            g_b_machine_tim_error = 1;
        if (Flags & 0x08)
            g_b_machine_outputtim_error = 1;

        modbus_baudrate = Modbus_Addr_Baudrate >> 8;     // 高八位为 Modbus 频率
        modbus_slave_addr = Modbus_Addr_Baudrate & 0xFF; // 低八位为 Modbus 从站地址
        if (modbus_baudrate == 1)
            MB_Master_Usart_Baudrate = 9600;
        else if (modbus_baudrate == 2)
            MB_Master_Usart_Baudrate = 115200;
        else
            MB_Master_Usart_Baudrate = 9600;

        run_count++;
        if (run_count >= 0xFFF0)
        {
            run_count = 0;
        }
        HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR8, (uint32_t)run_count); // 更新运行次数
    }
    else
    {
        // 【情况 B】魔数错误，说明是首次上电，或者 VBAT 电池没电导致数据丢失
        // 必须在这里赋予所有参数安全的“出厂默认值”！

        g_b_power_onoff = 0;
        g_b_lock_machine = 0;
        g_b_machine_tim_error = 0;
        g_b_machine_outputtim_error = 0;

        Count_num = 0;
        F_gain = 1.0f;         // 默认增益 1.0
        B_voltage = 400;       // 默认电池电压 4V 单位10mV
        B_level = 100;         // 默认满电
        run_count = 1;         // 首次运行，次数为 1
        modbus_slave_addr = 1; // 默认 Modbus 地址为 1

        // 将默认值写入 BKP 并打上魔数
        BKP_Unlock_Save();
    }

    //  初始化完成，立即上锁：恢复写保护，防止后续误操作
    HAL_PWR_DisableBkUpAccess();
#if 0
    BKP_Unlock();
    // 2. 尝试从 BKP 加载参数
    BKP_LoadParams(&myParams);
    // 3. 校验魔数，判断是第一次上电，还是看门狗复位
    if (myParams.magic_number != BKP_MAGIC_NUM)
    {
        // 第一次上电或 VBAT 没电，加载默认参数
        myParams.modbus_addr = 1;
        myParams.adc_offset = 0.0f;
        myParams.adc_gain = 1.0f;
        myParams.run_count = 0;

        // 将默认参数存入 BKP
        BKP_SaveParams(&myParams);
    }
    else
    {
        myParams.run_count++;      // 运行次数+1
        BKP_SaveParams(&myParams); // 更新运行次数
    }
    // 4. 立即上锁：恢复写保护，防止后续误操作
    HAL_PWR_DisableBkUpAccess();
#endif
}
#endif

#if 0 // HAL库
extern RTC_HandleTypeDef hrtc;
extern CRC_HandleTypeDef hcrc; // 确保你在 CubeMX 里开启了 CRC 外设

// 定义一个宏，表示参与 CRC 计算的 BKP 寄存器数量（DR1 到 DR8）
#define BKP_DATA_REGS_COUNT 8

/**
 * @brief  计算 BKP DR1~DR8 的 CRC32 校验值
 * @retval 计算出的 32 位 CRC 值
 */
uint32_t BKP_Calculate_CRC(void)
{
    uint32_t crc_input_array[BKP_DATA_REGS_COUNT];

    // 1. 把 DR1 到 DR8 的数据读出来，放进数组
    for (int i = 0; i < BKP_DATA_REGS_COUNT; i++)
    {
        // RTC_BKP_DR1 的宏定义通常是 0，DR2 是 1，以此类推
        crc_input_array[i] = HAL_RTCEx_BKUPRead(&hrtc, i);
    }

    // 2. 复位硬件 CRC 计算单元
    __HAL_CRC_DR_RESET(&hcrc);

    // 3. 计算数组的 CRC32 值
    return HAL_CRC_Accumulate(&hcrc, crc_input_array, BKP_DATA_REGS_COUNT);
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

    // --- 2. 计算 DR1~DR8 的 CRC 并写入 DR10 ---
    uint32_t current_crc = BKP_Calculate_CRC();
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR10, current_crc);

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
        return 0; // 魔数不对，说明是全新芯片或 BKP 已丢失，需加载默认参数
    }

    // --- 2. 魔数正确，进行 CRC 校验 ---
    uint32_t saved_crc = (uint32_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR10);
    uint32_t calculated_crc = BKP_Calculate_CRC();

    if (saved_crc != calculated_crc)
    {
        return 0; // CRC 校验失败，说明 DR1~DR8 的数据在运行中被干扰篡改了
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

// 保存 BKP 参数 (带 CRC 生成)
void BKP_Unlock_Save(void)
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
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR10, current_crc);

    // --- 3. 最后写入魔数到 DR9 (作为数据有效的最终标志) ---
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR9, (uint32_t)(BKP_MAGIC_NUM));

    HAL_PWR_DisableBkUpAccess(); // 立即上锁
}
#endif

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
