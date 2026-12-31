#if 1
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "stm32f1xx_it.h"
#include "FreeRTOS.h"
#include "task.h"

extern void xPortSysTickHandler(void);

/** @addtogroup STM32F1xx_HAL_Examples
 * @{
 */

/** @addtogroup GPIO_IOToggle
 * @{
 */
// extern volatile USHORT usRcvBufferPos;
// extern volatile UCHAR ucRTUBuf[256];
// extern inline void vMBPortTimersEnable(); // ���ö�ʱ��1

extern TIM_HandleTypeDef htim4;
extern UART_HandleTypeDef huart2;
/* USER CODE BEGIN EV */

// volatile u8 s_tim0_10ms = 0;
u8 s_tim_20ms = 0;
// u16 s_tim_100ms = 1;
u8 s_tim_100ms = 1;
u8 s_tim_500ms = 1;
u8 s_tim_1s = 0;
volatile u8 g_485_send_tim = 0;

extern ADC_HandleTypeDef adc_handle; // ADC���?

/* Private typedef -----------------------------------------------------------*/
/* Private define ------------------------------------------------------------*/
/* Private macro -------------------------------------------------------------*/
/* Private variables ---------------------------------------------------------*/

/* Private function prototypes -----------------------------------------------*/
/* Private functions ---------------------------------------------------------*/

/******************************************************************************/
/*            Cortex-M3 Processor Exceptions Handlers                         */
/******************************************************************************/

/**
 * @brief  This function handles NMI exception.
 * @param  None
 * @retval None
 */
void NMI_Handler(void)
{
}

/**
 * @brief  This function handles Hard Fault exception.
 * @param  None
 * @retval None
 */
void HardFault_Handler(void)
{
  BKP_Crash_SetFault(4u, SCB->CFSR, SCB->HFSR, 0u);
  NVIC_SystemReset();
  /* Go to infinite loop when Hard Fault exception occurs */
  while (1)
  {
  }
}

/**
 * @brief  This function handles Memory Manage exception.
 * @param  None
 * @retval None
 */
void MemManage_Handler(void)
{
  BKP_Crash_SetFault(5u, SCB->CFSR, SCB->HFSR, 0u);
  NVIC_SystemReset();
  /* Go to infinite loop when Memory Manage exception occurs */
  while (1)
  {
  }
}

/**
 * @brief  This function handles Bus Fault exception.
 * @param  None
 * @retval None
 */
void BusFault_Handler(void)
{
  BKP_Crash_SetFault(6u, SCB->CFSR, SCB->HFSR, 0u);
  NVIC_SystemReset();
  /* Go to infinite loop when Bus Fault exception occurs */
  while (1)
  {
  }
}

/**
 * @brief  This function handles Usage Fault exception.
 * @param  None
 * @retval None
 */
void UsageFault_Handler(void)
{
  BKP_Crash_SetFault(7u, SCB->CFSR, SCB->HFSR, 0u);
  NVIC_SystemReset();
  /* Go to infinite loop when Usage Fault exception occurs */
  while (1)
  {
  }
}

// /**
//  * @brief  This function handles SVCall exception.
//  * @param  None
//  * @retval None
//  */
// void SVC_Handler(void)
// {
// }

/**
 * @brief  This function handles Debug Monitor exception.
 * @param  None
 * @retval None
 */
void DebugMon_Handler(void)
{
}

// /**
//  * @brief  This function handles PendSVC exception.
//  * @param  None
//  * @retval None
//  */
// void PendSV_Handler(void)
// {
// }
void EXTI15_10_IRQHandler(void)
{
  HAL_GPIO_EXTI_IRQHandler(GPIO_PIN_11);
}

/**
 * @brief  This function handles SysTick Handler.
 * @param  None
 * @retval None
 */
void SysTick_Handler(void)
{
  HAL_IncTick();
  if (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED) // ֻ�ڵ��������������?
  {
    xPortSysTickHandler(); // FreeRTOS �ں˵� xTickCount + ���� PendSV
  }
}

//
extern DMA_HandleTypeDef hdma_adc1;
void DMA1_Channel1_IRQHandler(void)
{
  HAL_DMA_IRQHandler(&hdma_adc1); // ??:??? HAL ??????
}

void TIM2_IRQHandler(void)
{
  if (TIM2->SR & TIM_SR_UIF) // 10ms
  {
    TIM2->SR = (uint16_t)~TIM_SR_UIF; //

    s_tim_20ms++; // 10ms
    s_tim_100ms++;
    if (s_tim_20ms >= 2)
    {
      s_tim_20ms = 0;
      R_Task = 0; // 20ms
      g_b_task_jtim = 1;
      if (g_b_485_send_tick) //
      {
        g_485_send_tim++;
        if (g_485_send_tim >= 25) /* 485 mit output 500ms*/
        {
          g_485_send_tim = 0;
          g_b_485_send_Error = 1;
        }
      }
      else //
      {
        g_485_send_tim = 0;
      }
    }
    if (s_tim_100ms >= 10)
    {
      s_tim_100ms = 0;
      s_tim_500ms++;
      s_tim_1s++;

      g_b_100ms_jtim = 1;
      if (s_tim_500ms >= 5)
      {
        s_tim_500ms = 0;
        g_b_500ms_jtim = 1;
      }
      if (s_tim_1s >= 10)
      {
        s_tim_1s = 0;
        g_b_1s_jtim = 1;
      }
    }
    app_time(); // ʱ�����
    KEY_Filter_processing();
  }
}
void TIM3_IRQHandler(void)
{
  if (TIM3->SR & TIM_SR_UIF) // �ú꣬���� (1<<0)
  {
    TIM3->SR = (uint16_t)~TIM_SR_UIF; // ����?
  }
}

extern void vMBRTUReceiveBufferFlush(void);
// volatile ULONG eCurrentTimerState = 0;
// ULONG usTimerT15_50us_tmp = 0;
extern ULONG usTimerT15_50us;
extern ULONG usTimerT35_50us;
// uint8_t g_b_485_35num = 0;
/**
 * @brief This function handles TIM4 global interrupt.
 */
void TIM4_IRQHandler(void)
{
#if freertos_modbus_rtu
#if freertos_modbus == 0
  if (TIM4->SR & TIM_SR_UIF) // �ú꣬���� (1<<0)
  {
    TIM4->SR = (uint16_t)~TIM_SR_UIF; // ����?

    // // __HAL_TIM_CLEAR_FLAG(&htim4, TIM_FLAG_UPDATE); // ������±�־�?
    // prvvTIMERExpiredISR(); // �� �ؼ���T3.5 ���ڣ�֪ͨЭ��ջ
    if (eCurrentTimerState > 0)
    {

      if (usTimerT35_50us == 0)
      {
        usTimerT15_50us = 15;
        usTimerT35_50us = 35;
      }

      if (eCurrentTimerState == usTimerT15_50us)
      {
        /* ================= ��һ�׶Σ�T1.5 ��ʱ ================= */
        eCurrentTimerState = usTimerT35_50us; // ״̬���л��� T3.5

        // /* 1. ��ս��ջ���������? Modbus ״̬������ IDLE */
        vMBRTUReceiveBufferFlush();

        /* 2. ��죺����װ��ʣ��ʱ��? (T3.5 - T1.5) */
        // HAL_TIM_Base_Stop_IT(&htim4);
        __HAL_TIM_SET_COUNTER(&htim4, 0);
        __HAL_TIM_SET_AUTORELOAD(&htim4, (usTimerT35_50us - usTimerT15_50us) - 1);
        __HAL_TIM_CLEAR_FLAG(&htim4, TIM_FLAG_UPDATE);
        // 5. ��������
        __HAL_TIM_ENABLE(&htim4);
      }
      else // if (eCurrentTimerState == usTimerT35_50us)
      {
        /* ================= �ڶ��׶Σ�T3.5 ��ʱ ================= */
        /* ˵�������߳��װ����ˣ�һ֡�������? */
        eCurrentTimerState = usTimerT15_50us;        // ״̬���л��� T1.5
        __HAL_TIM_DISABLE(&htim4);                   // ֱ��д CR1 �Ĵ������رռ�����
        __HAL_TIM_DISABLE_IT(&htim4, TIM_IT_UPDATE); // ֱ��д DIER �Ĵ������ر��ж�

        /* ֪ͨ FreeModbus Э��ջ������ EV_FRAME_RECEIVED �¼� */
        prvvTIMERExpiredISR();
      }
    }
  }
#else
  /* �жϸ����жϱ�־ */
  if (TIM4->SR & TIM_SR_UIF)
  {
    TIM4->SR &= (uint16_t)~TIM_SR_UIF; // ������±��?
    // if (g_b_485_35num < 235)
    // {
    //   g_b_485_35num++;
    // }
    // else
    // {
    //   g_b_485_35num = 0;
    // }

    prvvTIMERExpiredISR(); // ֪ͨ FreeModbus ��ʱ
  }
  /* ������в�����? CC ��־����ֹ�󴥷���ѭ�� */
  TIM4->SR &= ~(TIM_SR_CC1IF | TIM_SR_CC2IF | TIM_SR_CC3IF | TIM_SR_CC4IF);
#endif
#endif
}

// void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
// {
//   if (htim->Instance == TIM4)
//   {
//     prvvTIMERExpiredISR();
//      HAL_TIM_IRQHandler(&htim4);
//   }
//   if (htim->Instance == TIM3)
//   {
//     /* code */
//   }
//   if (htim->Instance == TIM2)
//   {
//     /* code */
//   }
// }

/* USER CODE BEGIN 1 */

/******************************************************************************/
/*                 STM32F1xx Peripherals Interrupt Handlers                   */
/*  Add here the Interrupt Handler for the used peripheral(s) (PPP), for the  */
/*  available peripheral interrupt handler's name please refer to the startup */
/*  file (startup_stm32f1xx.s).                                               */
/******************************************************************************/

/**
 * @brief  This function handles PPP interrupt request.
 * @param  None
 * @retval None
 */
/*void PPP_IRQHandler(void)
{
}*/

/************************ (C) COPYRIGHT STMicroelectronics *****END OF FILE****/

#endif
