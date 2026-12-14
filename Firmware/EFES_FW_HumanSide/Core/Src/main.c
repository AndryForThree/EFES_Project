/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "adc.h"
#include "dac.h"
#include "dma.h"
#include "fdcan.h"
#include "spi.h"
#include "tim.h"
#include "usart.h"
#include "gpio.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "EFES_ADC.h"
#include "interrupt_lock.h"
#include "st7789.h"
#include "SPI-Master.h"
#include "UI_module.h"
#include "App.h"
#include "button.h"
#include "music.h"
#include "FlashAssetManager.h"
#include "FlashRingManager.h"
#include "W25Q32_flash.h"
#include "LEDS.h"
#include "CAN.h"

/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

/* USER CODE BEGIN PV */

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                           
{

  /* USER CODE BEGpN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
   HAL_Init();

  /* USER CODE BEGIN Init */

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_SPI1_Init();
  MX_TIM7_Init();
  MX_TIM6_Init();
  MX_DAC1_Init();
  MX_FDCAN1_Init();
  MX_SPI2_Init();
  MX_SPI3_Init();
  MX_USART1_UART_Init();
  // MX_ADC2_Init();	// TODO: riattivare quando la libreria ADC e' allineata al pinout
  MX_TIM16_Init();
  MX_TIM17_Init();
	MX_TIM2_Init();
	MX_TIM3_Init();
  // MX_ADC1_Init();	// TODO: ADC1 non e' ancora presente nei sorgenti generati
  /* USER CODE BEGIN 2 */
	// TODO: riattivare quando la libreria ADC e' allineata alle firme attuali
	// ADC_init(&hadc1);
	// ADC_init(&hadc2);

	// Seed the reference used by the 12 V monitor
	// ADC_Sample reference;
	// if (!ADC_readOnce(&hadc1, ADC_CHANNEL_VREFINT, &reference)) {
	// 	Error_Handler();
	// }

	SPI_init(SPI1, false, false, false);
	LEDS_init();
  if (ST7789_Init() != ST7789_OK) {
    Error_Handler();
  }

  UI_Init();

	CAN_Init(&hfdcan1);
	App_Init();
	// Initialize the Flash 
	W25Q32_init();
	FlashAssetManager_init();
	music_init();

  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
	App_Process();
	FlashAssetManager_process();
	FlashRingManager_process();
	music_process();
	LEDS_process();

	// Let the display use SPI1 after the LED frame has been latched
	if (!LEDS_spi_busy()) {
		ST7789_Process();
		UI_Process();
	}

	// Do not sleep while software can advance the rendering or consume events
	// Keep interrupts masked between checking the flags and WFI: an interrupt
	// becoming pending wakes the CPU, then runs when PRIMASK is restored
	// Normal Sleep keeps timers, SysTick and SPI DMA running
	uint32_t mask = lock();
	bool display_pending = !LEDS_spi_busy() &&
		(ST7789_NeedsProcess() || UI_NeedsProcess());
	if (	(!button_hasEvents())		&& 
			(!CAN_NeedsProcess())		&& 
			(!LEDS_needs_process())	&&
			(!display_pending)) {
		__DSB();
		HAL_PWR_EnterSLEEPMode(
			PWR_MAINREGULATOR_ON, 
			PWR_SLEEPENTRY_WFI
		);
	}
	unlock(mask);
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  HAL_PWREx_ControlVoltageScaling(PWR_REGULATOR_VOLTAGE_SCALE1_BOOST);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = RCC_PLLM_DIV1;
  RCC_OscInitStruct.PLL.PLLN = 42;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = RCC_PLLQ_DIV2;
  RCC_OscInitStruct.PLL.PLLR = RCC_PLLR_DIV2;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV1;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV4;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_4) != HAL_OK)
  {
    Error_Handler();
  }
}

/* USER CODE BEGIN 4 */
/* Save PRIMASK and mask configurable interrupt handlers until unlock.
 * Interrupt requests can still become pending and wake WFI.
 * Always pass unlock the value returned by its matching lock: this preserves
 * an outer critical section and also permits calls from interrupt handlers.
 * DMB orders memory accesses around the protected section
 */
uint32_t lock(void) {
	uint32_t mask = __get_PRIMASK();	// Save the current state of PRIMASK (defines which interrupts are handled by the ARM Core)
	__disable_irq();					// Set PRIMASK to all 1's (basically all interrupts arriving to ARM Core are ignored)
	__DMB();							// Impose that all memory accesses up until this point are completed!
	return mask;						// Return the PRIMASK, so it can be restored at unlock phase
}

void unlock(uint32_t mask) {
	__DMB();							// Impose that all memory accesses up until this point are completed!
	__set_PRIMASK(mask);		// Restore the PRIMASK to re-abilitate the Interrupts!
}

void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
	if (htim->Instance == TIM6) {
		UI_RequestRefreshISR();
	} else if (htim->Instance == TIM7) {
		button_timerElapsedISR();
	}
}

/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
