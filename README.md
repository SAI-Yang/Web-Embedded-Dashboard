# Web Embedded Dashboard

全栈 Web 嵌入式仪表盘 —— STM32 数据采集 + Python WebSocket 后端 + 浏览器实时仪表盘

## 架构

```
┌─────────────┐    USB-CDC     ┌──────────────┐   WebSocket    ┌───────────────┐
│  STM32F103   │ ────────────→  │  Python 后端  │ ────────────→  │  浏览器前端   │
│  ADC 采集    │  CH0:val,...   │  asyncio     │    ws://      │  ECharts 仪表盘│
│  PA0-PA3     │                │  websockets  │               │  实时波形     │
│  TIM2+DMA    │                │  pyserial    │               │  频谱分析     │
│  USB-CDC     │                │  SQLite 存储  │               │  数值仪表     │
└─────────────┘                └──────────────┘               └───────────────┘
```

## 适用场景

- 嵌入式系统数据实时监控
- 多通道模拟信号采集与可视化
- 传感器数据远程观测
- 嵌入式全栈开发作品展示

## 截图

> TODO: 运行后截图替换

![仪表盘截图](docs/screenshot.png)

## 快速开始

### 1. STM32 固件

使用 CubeMX 打开 `firmware/` 目录下的 `.ioc` 文件，生成代码后编译下载到 STM32F103 开发板。

引脚连接：

| 引脚 | 信号 |
|------|------|
| PA0 | 模拟输入 CH0 |
| PA1 | 模拟输入 CH1 |
| PA2 | 模拟输入 CH2 |
| PA3 | 模拟输入 CH3 |
| PA11/USB_DM | USB D- (USB-CDC) |
| PA12/USB_DP | USB D+ (USB-CDC) |

### 2. Python 后端

```bash
cd server
pip install -r requirements.txt
python main.py
```

### 3. 打开前端

直接浏览器打开 `web/index.html`，或使用任意静态服务器：

```bash
cd web
python -m http.server 8080
# 访问 http://localhost:8080
```

或通过 Docker Compose 一键启动：

```bash
docker-compose up
```

## WebSocket 消息格式

### 服务端 → 客户端

```json
{
  "type": "data",
  "channels": [1.23, 2.45, 3.67, 0.89],
  "timestamp": 1715301234.567
}
```

```json
{
  "type": "status",
  "connected": true,
  "baudrate": 115200,
  "port": "COM3"
}
```

### 客户端 → 服务端

```json
{"command": "clear"}
{"command": "set_channel", "index": 0, "enabled": true}
```

## 项目结构

```
web-embedded-dashboard/
├── README.md              ← 本文档
├── docker-compose.yml     ← Docker 一键启动
├── firmware/              ← STM32 固件
│   ├── README.md          ← 固件说明 + CubeMX 配置
│   └── Core/
│       ├── Src/main.c     ← 主程序：ADC+DMA+USB-CDC
│       └── Inc/main.h     ← 头文件
├── server/                ← Python 后端
│   ├── main.py            ← 主程序：串口+WebSocket+存储
│   ├── config.py          ← 配置文件
│   └── requirements.txt   ← Python 依赖
├── web/                   ← 前端
│   └── index.html         ← 仪表盘页面 (TailwindCSS + ECharts)
└── docs/
    └── architecture.md    ← 系统架构详解
```

## 技术栈

| 层 | 技术 |
|----|------|
| MCU | STM32F103C8T6, HAL 库, USB-CDC |
| 后端 | Python 3.10+, asyncio, websockets, pyserial, aiohttp |
| 前端 | HTML5, TailwindCSS (CDN), ECharts 5, WebSocket API |
| 存储 | SQLite 3 |
| 部署 | Docker Compose (可选) |
