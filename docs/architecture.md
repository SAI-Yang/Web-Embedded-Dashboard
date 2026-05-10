# 系统架构详解

## 整体架构

```
┌─────────────────────────────────────────────────────────────────────┐
│                        浏览器 (ECharts 仪表盘)                       │
│  ┌─────────┐  ┌──────────┐  ┌────────┐  ┌──────────┐              │
│  │ 实时波形  │  │ 实时频谱  │  │ 仪表盘  │  │ 历史趋势  │              │
│  └────▲─────┘  └────▲─────┘  └───▲────┘  └────▲─────┘              │
│       └──────────┬──┘            │            │                      │
│                  └──────────┬────┘            │                      │
│                             │ WebSocket (ws://)                      │
│                             │ JSON: {channels, timestamp}            │
├─────────────────────────────┼───────────────────────────────────────┤
│                     Python 后端 (asyncio)                            │
│  ┌────────────────┐  ┌─────┴──────────┐  ┌──────────────────┐      │
│  │ serial_reader() │  │ ws_handler()   │  │ data_logger()    │      │
│  │ 串口数据读取    │──│ WebSocket 广播  │  │ SQLite 存储      │      │
│  └───────▲────────┘  └────────────────┘  └────────▲─────────┘      │
│          │ 原始数据: CH0:val,...                    │                  │
│          │ USB-CDC                                 │ 定时写入         │
├──────────┼─────────────────────────────────────────┼─────────────────┤
│  ┌───────┴────────┐                                │                  │
│  │ STM32F103C8T6  │                                │                  │
│  │ ADC + DMA      │                                │                  │
│  │ TIM2 触发      │                                │                  │
│  └────────────────┘                                │                  │
│                                                    ▼                  │
│                                            ┌──────────────┐          │
│                                            │   SQLite DB   │          │
│                                            │ sensor_data   │          │
│                                            └──────────────┘          │
└─────────────────────────────────────────────────────────────────────┘
```

## 分层说明

### 1. 数据采集层 (STM32F103)

| 模块 | 功能 | 技术细节 |
|------|------|----------|
| ADC1 | 模拟量采集 | 扫描模式, 4通道(PA0-PA3), 12-bit |
| TIM2 | 触发控制 | PSC=71, ARR=99 → 10kHz, TRGO=Update |
| DMA1 | 数据传输 | Circular模式, Half-Word, 半满/全满中断 |
| USB-CDC | 数据上传 | 虚拟串口, 包格式 `CH0:v,CH1:v,CH2:v,CH3:v\n` |

#### 时序

```
TIM2 Update ──→ ADC 触发转换 ──→ DMA 存储结果
                                      │
                         ┌────────────┴────────────┐
                    半满中断                    全满中断
                      │                          │
                      └────── 交替处理 ──────────┘
                              │
                          计算均值 → USB-CDC 发送
```

### 2. 数据服务层 (Python)

| 模块 | 功能 |
|------|------|
| `serial_reader()` | 从串口读取数据行，解析为 `SensorData` |
| `websocket_handler()` | 管理 WebSocket 连接，广播数据到所有客户端 |
| `data_logger()` | 每 1 秒将最新数据写入 SQLite |
| `run_http_server()` | 托管前端静态文件 |

#### 协程协作模型

```
serial_reader ──set──→ asyncio.Event ──wait──→ websocket_handler
                    │                        └── broadcast
                    └──set──→ asyncio.Event ──wait──→ data_logger
                                                    └── SQLite INSERT
```

三个协程通过 `asyncio.Event` 同步，避免轮询开销。

### 3. 数据可视化层 (浏览器)

| 图表 | 类型 | 功能 |
|------|------|------|
| 通道卡片 | 实时数值 + 迷你趋势 | 4通道独立展示，百分比指示 |
| 实时波形 | ECharts 折线图 | 4条曲线，时间-幅值，数据区域缩放 |
| 实时频谱 | ECharts 折线图 | 手工 FFT 计算，可选通道 |
| 仪表盘 | ECharts 仪表盘 (Gauge) | 4个温度计式仪表，2x2布局 |
| 历史趋势 | ECharts 折线图 | 最近 30/60/120 秒数据 |

## 通信协议

### 物理层

- 接口: USB 2.0 Full Speed (12Mbps)
- 协议: USB CDC ACM (虚拟串口)
- 数据格式: 文本行，UTF-8 编码

### 串口数据包

```
CH0:1.23,CH1:2.45,CH2:3.67,CH3:0.89\n
```

| 字段 | 类型 | 说明 |
|------|------|------|
| CH0-CH3 | float | 各通道电压值 (V)，保留 2 位小数 |
| \n | 分隔符 | 行尾换行符 |

### WebSocket 消息

#### 服务端 → 客户端

**数据推送：**
```json
{
  "type": "data",
  "channels": [1.23, 2.45, 3.67, 0.89],
  "timestamp": 1715301234.567
}
```

| 字段 | 类型 | 说明 |
|------|------|------|
| type | string | 固定为 `"data"` |
| channels | number[] | 4 通道电压值，顺序对应 PA0-PA3 |
| timestamp | number | Unix 时间戳 (秒) |

**状态推送：**
```json
{
  "type": "status",
  "message": "cleared"
}
```

**历史数据：**
```json
{
  "type": "history",
  "data": [
    {"channels": [1.23, 2.45, ...], "timestamp": 1715301234.567},
    ...
  ]
}
```

#### 客户端 → 服务端

```json
{"command": "clear"}
{"command": "get_history"}
```

| 命令 | 说明 |
|------|------|
| `clear` | 清空后端数据缓冲区 |
| `get_history` | 请求最近的历史数据 |

## 数据库 Schema

```sql
CREATE TABLE sensor_data (
    id          INTEGER PRIMARY KEY AUTOINCREMENT,
    timestamp   REAL NOT NULL,      -- Unix 时间戳
    ch0         REAL DEFAULT 0,     -- 通道0 电压 (V)
    ch1         REAL DEFAULT 0,     -- 通道1 电压 (V)
    ch2         REAL DEFAULT 0,     -- 通道2 电压 (V)
    ch3         REAL DEFAULT 0      -- 通道3 电压 (V)
);

CREATE INDEX idx_timestamp ON sensor_data(timestamp);
```

## 数据流 (端到端)

```
1. STM32 ADC 采集      PA0-PA3 模拟电压 → 12-bit 数字值
2. DMA 循环传输        ADC 结果 → adc_raw_buf (双缓冲)
3. 均值滤波            半区数据按通道累加 → 均值
4. 电压换算            raw × 3.3 / 4095.0
5. 格式化               → "CH0:1.23,CH1:2.45,CH2:3.67,CH3:0.89\n"
6. USB-CDC 发送        CDC_Transmit_FS() → PC 串口
7. Python 串口读取      serial.readline() → 解析 → SensorData
8. WebSocket 广播       json.dumps → ws.send() → 所有客户端
9. SQLite 写入          INSERT INTO sensor_data ...
10. 浏览器渲染          ECharts setOption() 更新图表
```

## 部署架构

### 开发环境

```
STM32 (Nucleo-F103RB) ──USB──→ PC (Windows/Linux/macOS)
                                 ├── Python 后端 (asyncio)
                                 └── 浏览器 (Chrome/Edge/Firefox)
```

### 生产环境（可选）

```
STM32 ──USB──→ 树莓派 / 服务器
                ├── Docker Compose
                │   ├── Python 后端 (8765)
                │   └── 静态文件 (同端口)
                └── 外部设备 ← LAN/WiFi
                    └── 浏览器访问 http://<ip>:8765
```
