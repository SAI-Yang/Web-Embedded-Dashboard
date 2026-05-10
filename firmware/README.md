# STM32 固件 — 数据采集与 USB-CDC 传输

## 功能

- ADC1 扫描模式采集 PA0-PA3 四通道模拟信号
- TIM2 定时触发 ADC 转换（10kHz 采样率）
- DMA 循环传输，双缓冲（半满/全满中断交替处理）
- 数据通过 USB-CDC 虚拟串口发送到 PC
- 数据包格式：`CH0:1.23,CH1:2.45,CH2:3.10,CH3:0.89\n`

## 引脚连接

| 引脚 | 功能 | 连接 |
|------|------|------|
| PA0 | ADC1_IN0 | 模拟信号 CH0 |
| PA1 | ADC1_IN1 | 模拟信号 CH1 |
| PA2 | ADC1_IN2 | 模拟信号 CH2 |
| PA3 | ADC1_IN3 | 模拟信号 CH3 |
| PA11 | USB_DM | USB D- |
| PA12 | USB_DP | USB D+ |

## CubeMX 配置

### RCC

| 参数 | 值 |
|------|-----|
| HSE | 8MHz Crystal |
| PLL | x9 |
| SYSCLK | 72MHz |
| APB1 | 36MHz |
| APB2 | 72MHz |

### ADC1

| 参数 | 值 |
|------|-----|
| Mode | Scan mode |
| Continuous Conversion | Disable |
| Discontinuous Mode | Disable |
| External Trigger | Timer 2 Trigger Out |
| Data Alignment | Right |
| Number of Conversion | 4 |
| Sampling Time | 28.5 Cycles |
| DMA Continuous Requests | Enable |

通道配置：

| 通道 | Rank | Pin |
|------|------|-----|
| ADC_IN0 | 1 | PA0 |
| ADC_IN1 | 2 | PA1 |
| ADC_IN2 | 3 | PA2 |
| ADC_IN3 | 4 | PA3 |

### TIM2

| 参数 | 值 |
|------|-----|
| Prescaler (PSC) | 71 (72MHz/72 = 1MHz) |
| Counter Period (ARR) | 99 (1MHz/100 = 10kHz) |
| Master Output Trigger | Update Event |

### DMA

| 参数 | 值 |
|------|-----|
| DMA Request | ADC1 |
| Direction | Peripheral to Memory |
| Mode | Circular |
| Data Width (Peripheral) | Half Word (16-bit) |
| Data Width (Memory) | Half Word (16-bit) |

### USB

| 参数 | 值 |
|------|-----|
| USB Device Mode | Device Only |
| Class | Communication Device Class (CDC) |
| VBUS Sensing | Disable (if using self-powered) |

## 生成代码步骤

1. 在 CubeMX 中按上述配置新建项目
2. 选择 STM32F103C8Tx
3. 配置所有外设
4. 在 Project Manager 中：
   - Project Name: `web-embedded-dashboard-fw`
   - Toolchain: MDK-ARM (或 SW4STM32)
5. 生成代码
6. 将本目录的 `Core/Src/main.c` 和 `Core/Inc/main.h` 覆盖到生成的项目中
7. 编译下载

## 数据包格式

每行一个数据包，换行符分隔：

```
CH0:1.23,CH1:2.45,CH2:3.67,CH3:0.89\n
```

电压值单位为伏特（V），保留两位小数，12-bit ADC 参考电压 3.3V。

计算公式：

```
电压 = (ADC值 / 4095) × 3.3V
```
