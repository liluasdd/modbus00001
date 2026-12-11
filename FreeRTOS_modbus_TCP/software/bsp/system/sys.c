#include "sys.h" // 确保包含了头文件

void SystemClock_Config(void)
{
    RCC_OscInitTypeDef RCC_OscInitStruct = {0};
    RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

    /* 打开 HSE 并配置 PLL：8MHz * 9 = 72MHz */
    RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE; // 使能HSE振荡器
    RCC_OscInitStruct.HSEState = RCC_HSE_ON;                   // 使能HSE
    RCC_OscInitStruct.HSEPredivValue = RCC_HSE_PREDIV_DIV1;    // 1分频，HSE输出8MHz
    RCC_OscInitStruct.HSIState = RCC_HSI_ON;                   // 使能HSI
    RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;               // 使能PLL
    RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;       // 选择HSE作为PLL时钟源
    RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL9;               // 9倍频，72MHz输出
    if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)       // 配置时钟源
    {
        Error_Handler();
    }

    /* 配置 AHB/APB1/APB2 分频 */
    RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;               // 选择PLL时钟源
    RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;                      // 1分频，AHB输出72MHz
    RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;                       // 2分频，APB1输出36MHz
    RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;                       // 1分频，APB2输出72MHz
    if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK) // 配置时钟分频
    {
        Error_Handler();
    }
}
