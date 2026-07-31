/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file.
  *                   This file contains the common defines of the application.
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

/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "stm32f1xx_hal.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Exported types ------------------------------------------------------------*/
/* USER CODE BEGIN ET */

/* USER CODE END ET */

/* Exported constants --------------------------------------------------------*/
/* USER CODE BEGIN EC */

/* USER CODE END EC */

/* Exported macro ------------------------------------------------------------*/
/* USER CODE BEGIN EM */

/* USER CODE END EM */

void HAL_TIM_MspPostInit(TIM_HandleTypeDef *htim);

/* Exported functions prototypes ---------------------------------------------*/
void Error_Handler(void);

/* USER CODE BEGIN EFP */

/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define ANSW_A_IO_Pin GPIO_PIN_13
#define ANSW_A_IO_GPIO_Port GPIOC
#define ANSW_B_IO_Pin GPIO_PIN_14
#define ANSW_B_IO_GPIO_Port GPIOC
#define ANSW_C_IO_Pin GPIO_PIN_15
#define ANSW_C_IO_GPIO_Port GPIOC
#define HMI_PWR_Pin GPIO_PIN_0
#define HMI_PWR_GPIO_Port GPIOA
#define RS485_DIR_Pin GPIO_PIN_1
#define RS485_DIR_GPIO_Port GPIOA
#define NTCOB_ADC1_Pin GPIO_PIN_4
#define NTCOB_ADC1_GPIO_Port GPIOA
#define MCU_PA6_VDCDC_ADC1_Pin GPIO_PIN_6
#define MCU_PA6_VDCDC_ADC1_GPIO_Port GPIOA
#define MCU_PA7_IDCDC_ADC2_Pin GPIO_PIN_7
#define MCU_PA7_IDCDC_ADC2_GPIO_Port GPIOA
#define VCELL_ADC1_Pin GPIO_PIN_0
#define VCELL_ADC1_GPIO_Port GPIOB
#define VRC_ADC1_Pin GPIO_PIN_1
#define VRC_ADC1_GPIO_Port GPIOB
#define ANSW_IO_Pin GPIO_PIN_2
#define ANSW_IO_GPIO_Port GPIOB
#define DB_TX3_Pin GPIO_PIN_10
#define DB_TX3_GPIO_Port GPIOB
#define DB_RX3_Pin GPIO_PIN_11
#define DB_RX3_GPIO_Port GPIOB
#define FL_SPI2_CS_Pin GPIO_PIN_12
#define FL_SPI2_CS_GPIO_Port GPIOB
#define FL_SPI2_CLK_Pin GPIO_PIN_13
#define FL_SPI2_CLK_GPIO_Port GPIOB
#define FL_SPI2_MISO_Pin GPIO_PIN_14
#define FL_SPI2_MISO_GPIO_Port GPIOB
#define FL_SPI2_MOSI_Pin GPIO_PIN_15
#define FL_SPI2_MOSI_GPIO_Port GPIOB
#define PWMA_TIM1_Pin GPIO_PIN_8
#define PWMA_TIM1_GPIO_Port GPIOA
#define BLE_TX1_Pin GPIO_PIN_9
#define BLE_TX1_GPIO_Port GPIOA
#define BLE_RX1_Pin GPIO_PIN_10
#define BLE_RX1_GPIO_Port GPIOA
#define BLE_nWK_Pin GPIO_PIN_12
#define BLE_nWK_GPIO_Port GPIOA
#define HC595_SP1_NSS_Pin GPIO_PIN_15
#define HC595_SP1_NSS_GPIO_Port GPIOA
#define HC595_SPI1_SCK_Pin GPIO_PIN_3
#define HC595_SPI1_SCK_GPIO_Port GPIOB
#define HC595_nOE_Pin GPIO_PIN_4
#define HC595_nOE_GPIO_Port GPIOB
#define HC595_SPI1_MOSI_Pin GPIO_PIN_5
#define HC595_SPI1_MOSI_GPIO_Port GPIOB
#define HC595_nMR_Pin GPIO_PIN_6
#define HC595_nMR_GPIO_Port GPIOB
#define CHG_PUMP_PWM_Pin GPIO_PIN_7
#define CHG_PUMP_PWM_GPIO_Port GPIOB
#define RELAY_IO_Pin GPIO_PIN_8
#define RELAY_IO_GPIO_Port GPIOB
#define ANSW_nEN_Pin GPIO_PIN_9
#define ANSW_nEN_GPIO_Port GPIOB

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
