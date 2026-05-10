/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : STM32F103 ADC 采集 + USB-CDC 发送
  * @description    : ADC1 扫描模式(PA0-PA3)，TIM2 触发转换，DMA 循环传输，
  *                   数据通过 USB-CDC 发送到 PC。数据包格式：
  *                   "CH0:val1,CH1:val2,CH2:val3,CH3:val4\n"
  * @author         : Web Embedded Dashboard
  ******************************************************************************
  * 本文件是 CubeMX 生成项目中的用户代码部分，放在 /* USER CODE BEGIN / END */ 之间。
  * 配合 CubeMX 生成的初始化代码使用。
  ******************************************************************************
  */

/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include <stdarg.h>      /* va_list, va_start, va_end */

/* 私有变量 ------------------------------------------------------------------*/

/** ADC 原始数据 DMA 缓冲区 (双缓冲效果: 半满/全满交替处理) */
uint16_t adc_raw_buf[ADC_BUF_SIZE];

/** DMA 全满标志（由回调置位，主循环清零） */
volatile uint8_t dma_flag_full = 0;

/** 各通道累积值（用于均值滤波） */
static uint32_t ch_sum[ADC_CHANNEL_COUNT] = {0};

/** 各通道当前采样计数 */
static uint16_t ch_sample_count[ADC_CHANNEL_COUNT] = {0};

/** USB 发送缓冲区 */
static char usb_tx_buf[USB_TX_BUF_SIZE];

/* 私有函数原型 --------------------------------------------------------------*/
static void ProcessADCBuffer(void);
static void SendDataViaUSB(void);

/* ========================== 用户代码区 ================================== */

/* 这里放置 CubeMX 生成的 main() 函数 */

/**
  * @brief  The Application Entry Point.
  * @retval int
  */
int main(void)
{
  /* HAL 库初始化 */
  HAL_Init();

  /* 系统时钟配置: HSE 8MHz → PLLx9 → 72MHz */
  SystemClock_Config();

  /* 外设初始化 */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_ADC1_Init();
  MX_TIM2_Init();
  MX_USB_PCD_Init();

  /* ---- 用户代码开始 ---- */

  /* 启动 TIM2 */
  HAL_TIM_Base_Start(&htim2);

  /* 启动 ADC1 DMA 循环采集:
   * adc_raw_buf 被划分为两个半区，半满/全满交替通知
   * 每次触发采集 ADC_CHANNEL_COUNT 个通道 */
  HAL_ADC_Start_DMA(&hadc1, (uint32_t *)adc_raw_buf, ADC_BUF_SIZE);

  /* 主循环 */
  while (1)
  {
    /* 等待 DMA 半满或全满中断 */
    if (dma_flag_full)
    {
      dma_flag_full = 0;

      /* 处理当前半区的 ADC 数据 */
      ProcessADCBuffer();

      /* 发送数据到 USB-CDC */
      SendDataViaUSB();
    }
  }
  /* ---- 用户代码结束 ---- */
}

/**
  * @brief  处理 DMA 传输完成的 ADC 数据
  *         计算各通道均值，转换为电压值
  */
static void ProcessADCBuffer(void)
{
  /* 确定当前处理的半区: 由 dma_flag_full 可知是全满半区
   * 半满/全满交替:
   *   半满 → buf[0 .. BUF_SIZE/2-1]
   *   全满 → buf[BUF_SIZE/2 .. BUF_SIZE-1]   */
  uint16_t start_index;
  uint16_t end_index;

  /* 用静态标志跟踪当前是哪个半区
   * 0 = 上半区 (半满), 1 = 下半区 (全满) */
  static uint8_t half_toggle = 0;

  if (half_toggle == 0)
  {
    start_index = ADC_BUF_SIZE / 2;
    end_index   = ADC_BUF_SIZE;
    half_toggle = 1;
  }
  else
  {
    start_index = 0;
    end_index   = ADC_BUF_SIZE / 2;
    half_toggle = 0;
  }

  /* 遍历当前半区，按通道分离累加 */
  for (uint16_t i = start_index; i < end_index; i++)
  {
    uint8_t ch = i % ADC_CHANNEL_COUNT;     /* 通道号: 0,1,2,3 循环 */
    ch_sum[ch]        += adc_raw_buf[i];
    ch_sample_count[ch]++;
  }
}

/**
  * @brief  通过 USB-CDC 发送格式化数据包
  *         格式: "CH0:val1,CH1:val2,CH2:val3,CH3:val4\n"
  */
static void SendDataViaUSB(void)
{
  /* 计算各通道电压值 (12-bit ADC: 0-4095 → 0-3.3V) */
  float voltages[ADC_CHANNEL_COUNT];

  for (int i = 0; i < ADC_CHANNEL_COUNT; i++)
  {
    if (ch_sample_count[i] > 0)
    {
      float avg_raw = (float)ch_sum[i] / ch_sample_count[i];
      voltages[i]   = (avg_raw * 3.3f) / 4095.0f;
    }
    else
    {
      voltages[i] = 0.0f;
    }

    /* 重置累积值 */
    ch_sum[i]          = 0;
    ch_sample_count[i] = 0;
  }

  /* 格式化字符串 */
  int len = snprintf(usb_tx_buf, USB_TX_BUF_SIZE,
                     "CH0:%.2f,CH1:%.2f,CH2:%.2f,CH3:%.2f\n",
                     (double)voltages[0], (double)voltages[1],
                     (double)voltages[2], (double)voltages[3]);

  /* 通过 USB-CDC 发送 (需实现 CDC_Transmit_FS 或 usb_printf) */
  if (len > 0)
  {
    usb_printf("%s", usb_tx_buf);
  }
}

/**
  * @brief  usb_printf — 通过 USB-CDC 发送格式化字符串
  * @param  fmt: 格式化字符串
  * @retval 发送的字符数
  */
int usb_printf(const char *fmt, ...)
{
  char buf[USB_TX_BUF_SIZE];
  va_list args;
  va_start(args, fmt);
  int len = vsnprintf(buf, USB_TX_BUF_SIZE, fmt, args);
  va_end(args);

  if (len > 0)
  {
    /* 调用 USB-CDC 发送函数
     * CDC_Transmit_FS 在 usbd_cdc_if.c 中实现 */
    CDC_Transmit_FS((uint8_t *)buf, len);
  }
  return len;
}

/* ======================== HAL 回调函数 =================================== */

/**
  * @brief  ADC DMA 半满中断回调
  */
void HAL_ADC_ConvHalfCpltCallback(ADC_HandleTypeDef *hadc)
{
  if (hadc->Instance == ADC1)
  {
    dma_flag_full = 1;
  }
}

/**
  * @brief  ADC DMA 全满中断回调
  */
void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)
{
  if (hadc->Instance == ADC1)
  {
    dma_flag_full = 1;
  }
}

/**
  * @brief  系统时钟配置
  *         HSE 8MHz → PLL (x9) → SYSCLK 72MHz
  *         APB1 = 36MHz, APB2 = 72MHz
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /* HSE 振荡器配置 */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState       = RCC_HSE_ON;
  RCC_OscInitStruct.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
  RCC_OscInitStruct.PLL.PLLState   = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource  = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLMUL     = RCC_PLL_MUL9;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /* 时钟树配置 */
  RCC_ClkInitStruct.ClockType      = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK
                                   | RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider  = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;    /* APB1 = 36MHz */
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;    /* APB2 = 72MHz */
  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
}

/* ==================== CubeMX 初始化函数占位 ============================== */
/* 以下函数由 CubeMX 自动生成，此处仅提供签名。
   实际使用时请放 CubeMX 生成的代码，或手动实现。 */

void MX_GPIO_Init(void)
{
  /* CubeMX 生成: GPIO 初始化（LED、按键等） */
}

void MX_DMA_Init(void)
{
  /* CubeMX 生成: DMA 初始化，ADC1 → DMA1 Channel1 */
  __HAL_RCC_DMA1_CLK_ENABLE();
  /* 实际配置由 CubeMX 自动填入 */
}

void MX_ADC1_Init(void)
{
  /* CubeMX 生成: ADC1 扫描模式配置 */
  ADC_ChannelConfTypeDef sConfig = {0};

  hadc1.Instance          = ADC1;
  hadc1.Init.ScanConvMode = ADC_SCAN_ENABLE;        /* 扫描模式 */
  hadc1.Init.ContinuousConvMode = DISABLE;           /* TIM 触发 */
  hadc1.Init.DiscontinuousConvMode = DISABLE;
  hadc1.Init.ExternalTrigConv = ADC_EXTERNALTRIGCONV_T2_TRGO; /* TIM2 触发 */
  hadc1.Init.DataAlign       = ADC_DATAALIGN_RIGHT;
  hadc1.Init.NbrOfConversion = ADC_CHANNEL_COUNT;    /* 4 通道 */
  if (HAL_ADC_Init(&hadc1) != HAL_OK)
    Error_Handler();

  /* 配置通道 0: PA0 — ADC_IN0 */
  sConfig.Channel      = ADC_CHANNEL_0;
  sConfig.Rank         = ADC_REGULAR_RANK_1;
  sConfig.SamplingTime = ADC_SAMPLETIME_28CYCLES;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
    Error_Handler();

  /* 配置通道 1: PA1 — ADC_IN1 */
  sConfig.Channel = ADC_CHANNEL_1;
  sConfig.Rank    = ADC_REGULAR_RANK_2;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
    Error_Handler();

  /* 配置通道 2: PA2 — ADC_IN2 */
  sConfig.Channel = ADC_CHANNEL_2;
  sConfig.Rank    = ADC_REGULAR_RANK_3;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
    Error_Handler();

  /* 配置通道 3: PA3 — ADC_IN3 */
  sConfig.Channel = ADC_CHANNEL_3;
  sConfig.Rank    = ADC_REGULAR_RANK_4;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
    Error_Handler();
}

void MX_TIM2_Init(void)
{
  /* CubeMX 生成: TIM2 配置，用于触发 ADC */
  TIM_MasterConfigTypeDef sMasterConfig = {0};

  htim2.Instance               = TIM2;
  htim2.Init.Prescaler         = TIM2_PRESCALER;
  htim2.Init.CounterMode       = TIM_COUNTERMODE_UP;
  htim2.Init.Period            = TIM2_PERIOD;
  htim2.Init.ClockDivision     = TIM_CLOCKDIVISION_DIV1;
  htim2.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_ENABLE;
  if (HAL_TIM_Base_Init(&htim2) != HAL_OK)
    Error_Handler();

  /* TIM2 TRGO 选择 Update Event */
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_UPDATE;
  sMasterConfig.MasterSlaveMode     = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim2, &sMasterConfig) != HAL_OK)
    Error_Handler();
}

void MX_USB_PCD_Init(void)
{
  /* CubeMX 生成: USB 外设初始化 (Device Mode)
   * 选择 USB_CDC 类，配置端点 */
}

void Error_Handler(void)
{
  __disable_irq();
  /* 错误处理：可闪烁 LED 或进入低功耗 */
  while (1)
  {
    /* 空循环，调试器可在此处断点 */
  }
}

#ifdef USE_FULL_ASSERT
void assert_failed(uint8_t *file, uint32_t line)
{
  /* 用户可根据需要添加自定义处理 */
}
#endif
