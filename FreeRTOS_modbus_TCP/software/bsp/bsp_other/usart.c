#include "usart.h"
#include "gpio.h"
#include "main.h"
#if esp8266_01s_ON
#include "APPESP01S.h" /* esp_ring_push_isr 原型，ESP-01S 接收入队 */
#endif

UART_HandleTypeDef huart1;
UART_HandleTypeDef huart2;
UART_HandleTypeDef huart3; /* UART3句柄 */
volatile uint32_t g_esp_uart2_err_count = 0;
volatile uint32_t g_esp_uart2_rx_bytes = 0;

/**
 * @brief  DEBUG_USART GPIO 配置,工作模式配置。115200 8-N-1
 * @param  无
 * @retval 无
 */
void MX_USART2_UART_Init(uint8_t ucPORT, uint32_t ulBaudRate, uint8_t eParity)
{
  if (ucPORT != 2) // 必须设置为串口2
    return;
  huart2.Instance = DEBUG_USART;
  huart2.Init.BaudRate = ulBaudRate;
  huart2.Init.WordLength = UART_WORDLENGTH_8B;
  huart2.Init.StopBits = UART_STOPBITS_1;
  huart2.Init.Parity = eParity;
  huart2.Init.Mode = UART_MODE_TX_RX;
  huart2.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart2.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart2) != HAL_OK)
    while (1)
      ;
}
/**
 * @brief UART MSP 初始化
 * @param huart: UART handle
 * @retval 无
 */
void HAL_UART_MspInit(UART_HandleTypeDef *uartHandle)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};

  if (uartHandle->Instance == USART1) /* 如果是串口1，进行串口1 MSP初始化 */
  {
    __HAL_RCC_GPIOA_CLK_ENABLE();  /* 使能串口TX脚时钟 */
    __HAL_RCC_USART1_CLK_ENABLE(); /* 使能串口时钟 */

    GPIO_InitStruct.Pin = USART1_TX_pin;          /* 串口发送引脚号 */
    GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;       /* 复用推挽输出 */
    GPIO_InitStruct.Pull = GPIO_PULLUP;           /* 上拉 */
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH; /* IO速度设置为高速 */
    HAL_GPIO_Init(USART1_TX_port, &GPIO_InitStruct);

    GPIO_InitStruct.Pin = USART1_RX_pin; /* 串口RX脚 模式设置 */
    GPIO_InitStruct.Mode = GPIO_MODE_AF_INPUT;
    HAL_GPIO_Init(USART1_RX_port, &GPIO_InitStruct); /* 串口RX脚 必须设置成输入模式 */

    HAL_NVIC_SetPriority(USART1_IRQn, 7, 0); /* 组2，最低优先级:抢占优先级6，子优先级3 */
    HAL_NVIC_EnableIRQ(USART1_IRQn);         /* 使能USART1中断通道 */

    __HAL_UART_ENABLE_IT(uartHandle, UART_IT_RXNE); /* 使能UART1接收中断 */
    __HAL_UART_ENABLE_IT(uartHandle, UART_IT_IDLE); /* 使能UART1总线空闲中断 */
  }

  if (uartHandle->Instance == USART2)
  {
    __HAL_RCC_GPIOA_CLK_ENABLE(); /* 使能串口TX脚时钟 */
    __HAL_RCC_USART2_CLK_ENABLE();
    /**USART2 GPIO Configuration
    PA2     ------> USART2_TX
    PA3     ------> USART2_RX
    */
    /* 配置Tx引脚为复用功能  */
    GPIO_InitStruct.Pin = DEBUG_USART_TX_PIN;
    GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(DEBUG_USART_TX_GPIO_PORT, &GPIO_InitStruct);

    GPIO_InitStruct.Pin = DEBUG_USART_RX_PIN;
    GPIO_InitStruct.Mode = GPIO_MODE_AF_INPUT;
#if esp8266_01s_ON
    GPIO_InitStruct.Pull = GPIO_PULLUP;
#else
    GPIO_InitStruct.Pull = GPIO_NOPULL;
#endif
    HAL_GPIO_Init(DEBUG_USART_RX_GPIO_PORT, &GPIO_InitStruct);

    /* USART2 interrupt Init */
    HAL_NVIC_SetPriority(DEBUG_USART_IRQ, 6, 0);     // 抢占优先级6，子优先级0
    HAL_NVIC_EnableIRQ(DEBUG_USART_IRQ);             // 使能USART2中断通道
#if MB_RTU_ENABLED                                   // 开启RTU模式
    __HAL_UART_DISABLE_IT(uartHandle, UART_IT_RXNE); /* 禁用UART2接收中断 */
    __HAL_UART_DISABLE_IT(uartHandle, UART_IT_IDLE); /* 禁用UART2总线空闲中断 */
#elif esp8266_01s_ON                                 // 未开启RTU模式
    __HAL_UART_ENABLE_IT(uartHandle, UART_IT_RXNE);  /* 使能UART2接收中断 */
    __HAL_UART_DISABLE_IT(uartHandle, UART_IT_IDLE); /* 禁用UART2总线空闲中断 */
#else
    __HAL_UART_ENABLE_IT(uartHandle, UART_IT_RXNE); /* 使能UART2接收中断 */
    __HAL_UART_ENABLE_IT(uartHandle, UART_IT_IDLE); /* 使能UART2总线空闲中断 */
#endif
  }

  if (uartHandle->Instance == USART3)
  {
    /* USER CODE BEGIN USART3_MspInit 0 */

    /* USER CODE END USART3_MspInit 0 */
    /* USART3 clock enable */
    __HAL_RCC_USART3_CLK_ENABLE();

    __HAL_RCC_GPIOD_CLK_ENABLE();

    /* 配置Tx引脚为复用功能  */
    GPIO_InitStruct.Pin = USART3_TX_pin;
    GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(USART3_TX_port, &GPIO_InitStruct);

    GPIO_InitStruct.Pin = USART3_RX_pin;
    GPIO_InitStruct.Mode = GPIO_MODE_AF_INPUT;
    HAL_GPIO_Init(USART3_RX_port, &GPIO_InitStruct);

    /* USART3 interrupt Init */
    HAL_NVIC_SetPriority(USART3_IRQn, 8, 0); // 抢占优先级6，子优先级2
    HAL_NVIC_EnableIRQ(USART3_IRQn);         // 使能USART3中断通道

    __HAL_UART_ENABLE_IT(uartHandle, UART_IT_RXNE); /* 使能UART3接收中断 */
    __HAL_UART_ENABLE_IT(uartHandle, UART_IT_IDLE); /* 使能UART3总线空闲中断 */
  }
}

/**
 * @brief UART MSP 反初始化
 * @param huart: UART handle
 * @retval 无
 */
void HAL_UART_MspDeInit(UART_HandleTypeDef *uartHandle)
{
  if (uartHandle->Instance == USART2)
  {
    /* Peripheral clock disable */
    __HAL_RCC_USARTx_CLK_DISABLE;

    HAL_GPIO_DeInit(DEBUG_USART_TX_GPIO_PORT, DEBUG_USART_TX_PIN | DEBUG_USART_RX_PIN);

    /* USART2 interrupt Deinit */
    HAL_NVIC_DisableIRQ(DEBUG_USART_IRQ);
  }
}

/**
 * @brief This function handles USART2 global interrupt.
 */
void USART2_IRQHandler(void)
{
#if freertos_modbus_rtu
  /* USER CODE BEGIN USART2_IRQn 1 */
  // 1. 处理溢出错误（不处理的话串口会卡死）
  if (__HAL_UART_GET_FLAG(&huart2, UART_FLAG_ORE) != RESET)
  {
    g_esp_uart2_err_count++;
    __HAL_UART_CLEAR_OREFLAG(&huart2); // 清除 ORE 标志（先读 SR 再读 DR）
// 发生溢出说明丢数据了，直接丢弃当前帧，等待下一帧
#if freertos_modbus_rtu_DE
    if (!g_b_485_send_tick)     /*发送计时标志位，0表示标志，不在发送*/
      Modbus_ResetRx_Request(); /* ← 改：原为 Modbus_ResetRx()；中断里不能调 taskENTER_CRITICAL，改为只置标志，由任务上下文执行复位 */
#endif
  }

  // 2. 接收中断
  if (__HAL_UART_GET_IT_SOURCE(&huart2, UART_IT_RXNE) != RESET &&
      __HAL_UART_GET_FLAG(&huart2, UART_FLAG_RXNE) != RESET)
  {
    if (g_b_485_send_tick)
    {
      (void)huart2.Instance->DR; // 发送中：读 DR 清 RXNE，数据丢弃
    }
    else
    {
      prvvUARTRxISR();
    }
  }

  // 3. 发送空（TXE）中断
  if (__HAL_UART_GET_IT_SOURCE(&huart2, UART_IT_TXE) != RESET &&
      __HAL_UART_GET_FLAG(&huart2, UART_FLAG_TXE) != RESET)
  {
    // prvvUARTTxReadyISR();
    if (g_b_485_send_tick) // ← 只有在发送状态下才处理
    {
      prvvUARTTxReadyISR(); // 交给 FreeModbus 填充下一个字节
      // 发送完成后，使能 TC 中断，准备接收主站下一帧
      if (!g_b_485_send_tick && !(__HAL_UART_GET_IT_SOURCE(&huart2, UART_IT_TC)))
      {
        // 发送完成后，使能 TC 中断，准备接收主站下一帧
        __HAL_UART_ENABLE_IT(&huart2, UART_IT_TC);
      }
    }
    else
    {
      // 不在发送状态却触发了 TXE，说明状态机不同步，强制关闭 TXE
      __HAL_UART_DISABLE_IT(&huart2, UART_IT_TXE);
    }
  }

  // 4. 发送完成（TC）中断
  if (__HAL_UART_GET_IT_SOURCE(&huart2, UART_IT_TC) != RESET &&
      __HAL_UART_GET_FLAG(&huart2, UART_FLAG_TC) != RESET)
  {

    __HAL_UART_CLEAR_FLAG(&huart2, UART_FLAG_TC);
    __HAL_UART_DISABLE_IT(&huart2, UART_IT_TC);
    __HAL_UART_DISABLE_IT(&huart2, UART_IT_TXE); // 必须关 TXE！防止死循环触发
#if freertos_modbus_rtu_DE
    RS485_DE_LOW_OFF; // 切回接收
#endif
    g_b_485_send_Error = 0;
    g_b_485_send_tick = 0;

    // prvvUARTTxReadyISR(); // 发送中断服务函数，用于Modbus发送数据
    /* 确保接收中断是打开的，准备接收主站下一帧 */
    __HAL_UART_ENABLE_IT(&huart2, UART_IT_RXNE);
  }

///* 不能在这里调用 HAL_UART_IRQHandler(&huart2);  我已经在上面完全接管了硬件！*/
/* USER CODE END USART2_IRQn 1 */
#elif esp8266_01s_ON
  /* USER CODE BEGIN USART2_IRQn 1 */
  /* 1. 清 ORE：F1 上必须“先读 SR 再读 DR”，否则 ORE 一直挂着，经 RXNEIE 通道反复进中断 */
  if (__HAL_UART_GET_FLAG(&huart2, UART_FLAG_ORE) != RESET)
  {
    g_esp_uart2_err_count++;
    __HAL_UART_CLEAR_OREFLAG(&huart2); /* 宏内部就是读 SR + 读 DR，顺带清 RXNE */
  }

  /* 2. 接收：中断使能 + 标志位双条件，避免因其它中断源误进时读空 DR */
  if (__HAL_UART_GET_IT_SOURCE(&huart2, UART_IT_RXNE) != RESET &&
      __HAL_UART_GET_FLAG(&huart2, UART_FLAG_RXNE) != RESET)
  {
    /* ESP 会主动上报数据，只做单字节入队，帧解析（OK/+IPD/CLOSED）全部交给 esp_at_task */
    uint32_t esp_sr = huart2.Instance->SR;
    if ((esp_sr & (USART_SR_FE | USART_SR_NE | USART_SR_PE)) != 0u)
    {
      (void)huart2.Instance->DR;
      g_esp_uart2_err_count++;
    }
    else
    {
      g_esp_uart2_rx_bytes++;
      esp_ring_push_isr((uint8_t)(huart2.Instance->DR & 0xFF));
    }
  }

  /* 3. 这里故意不调用 HAL_UART_IRQHandler(&huart2)：
   *    它一旦遇到 ORE 就会执行 UART_EndRxTransfer()，把 RXNEIE 清 0，
   *    而 RXNEIE 只在 HAL_UART_MspInit 里开一次，之后再没人开 → ESP 永久收不到数据 */

  /* 4. 不开 TXE/TC 中断：ESP 的发送走 HAL_UART_Transmit 轮询，不需要发送中断 */
  /* USER CODE END USART2_IRQn 1 */
#else
  /* USER CODE BEGIN USART2_IRQn 1 */
  if (__HAL_UART_GET_IT_SOURCE(&huart2, UART_IT_RXNE) != RESET)
  {
    // uint8_t ch = (uint8_t)(huart2.Instance->DR);
    if (g_b_485_send_tick) // 发送数据标准，发送数据时，不接收数据。
    {
      // uint8_t ch = (uint8_t)(huart2.Instance->DR);
      (void)huart2.Instance->DR; // 发送中：读 DR 清 RXNE，数据丢弃
    }
    else
    {
      // vMBPortTimersEnable();
      prvvUARTRxISR(); // 接收中断服务函数，用于Modbus接收数据
    }
  }
  ///* 发送阶段 */
  if (__HAL_UART_GET_IT_SOURCE(&huart2, UART_IT_TXE) != RESET)
  {
    prvvUARTTxReadyISR(); // 发送中断服务函数，用于Modbus发送数据
  }

  ///* 发送最后一个字节 *//* 当硬件真正发完最后一个字节，触发 TC 中断 */
  if (__HAL_UART_GET_IT_SOURCE(&huart2, UART_IT_TC) != RESET &&
      __HAL_UART_GET_FLAG(&huart2, UART_FLAG_TC) != RESET)
  {
    __HAL_UART_CLEAR_FLAG(&huart2, UART_FLAG_TC); // 清 TC 标志
    __HAL_UART_DISABLE_IT(&huart2, UART_IT_TC);   // 关 TC 中断

#if freertos_modbus_rtu_DE
    RS485_DE_LOW_OFF; // 切回接收
#endif
    g_b_485_send_Error = 0;
    g_b_485_send_tick = 0; // 清除发送标志

    /* 确保接收中断是打开的，准备接收主站下一帧 */
    __HAL_UART_ENABLE_IT(&huart2, UART_IT_RXNE);
  }

  /*清 NVIC pending 位，防止中断退出后立刻又进来。但正常情况硬件会自动处理，这行是保险。*/
  // HAL_NVIC_ClearPendingIRQ(USART2_IRQn);//不屏蔽，可能丢字节：清除了合法的新 pending 请求
  HAL_UART_IRQHandler(&huart2);
  /* USER CODE END USART2_IRQn 1 */
#endif
}

/************************ (C) COPYRIGHT STMicroelectronics *****END OF FILE****/
