/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : 主程序头文件
  * @author         : Web Embedded Dashboard
  ******************************************************************************
  */

#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "stm32f1xx_hal.h"
#include <stdio.h>
#include <string.h>

/* 定义 ----------------------------------------------------------------------*/

/** ADC 通道数 */
#define ADC_CHANNEL_COUNT       4

/** ADC 缓冲区大小（每个通道采集次数，DMA 半满/全满触发） */
#define ADC_BUF_SIZE            128

/** USB 发送缓冲区大小 */
#define USB_TX_BUF_SIZE         128

/** 采样率相关：TIM2 触发频率 */
#define TIM2_PRESCALER          71      /* 72MHz / (71+1) = 1MHz */
#define TIM2_PERIOD             99      /* 1MHz / (99+1) = 10kHz */

/* 外部变量声明 --------------------------------------------------------------*/
extern ADC_HandleTypeDef    hadc1;
extern DMA_HandleTypeDef    hdma_adc1;
extern TIM_HandleTypeDef    htim2;
extern UART_HandleTypeDef   huart1;

extern uint16_t             adc_raw_buf[ADC_BUF_SIZE];
extern volatile uint8_t     dma_flag_full;

/* 函数原型 ------------------------------------------------------------------*/
void        SystemClock_Config(void);
void        MX_GPIO_Init(void);
void        MX_DMA_Init(void);
void        MX_ADC1_Init(void);
void        MX_TIM2_Init(void);
void        MX_USB_PCD_Init(void);
void        Error_Handler(void);

/* USB-CDC 相关 -------------------------------------------------------------*/
extern USBD_HandleTypeDef   hUsbDeviceFS;
int         usb_printf(const char *fmt, ...);

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
