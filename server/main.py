"""
嵌入式仪表盘 — Python 后端主程序

架构:
  asyncio 事件循环管理三个协程:
  1. serial_reader()    — 读取 STM32 串口/USB-CDC 数据并解析
  2. http_server()      — 统一 HTTP + WebSocket 服务（aiohttp）
  3. data_logger()      — 定时将最新数据写入 SQLite

数据流:
  STM32 → USB-CDC → serial_reader() → 共享最新数据
                                       → http_server() WebSocket → 浏览器
                                       → data_logger() → SQLite

用法:
  python main.py
"""

import asyncio
import json
import logging
import math
import sqlite3
import time
from collections import deque
from dataclasses import dataclass, field
from pathlib import Path
from typing import Optional

import aiohttp
import serial
from aiohttp import web

import config

# ============================================================
# 日志配置
# ============================================================

logging.basicConfig(
    level=getattr(logging, config.LOG_LEVEL),
    format="%(asctime)s [%(levelname)s] %(message)s",
    datefmt="%H:%M:%S",
)
log = logging.getLogger("dashboard")

# ============================================================
# 数据结构
# ============================================================

@dataclass
class SensorData:
    """单次采集的数据点"""
    channels: list[float] = field(default_factory=lambda: [0.0] * 4)
    timestamp: float = 0.0

    def to_dict(self) -> dict:
        return {
            "type": "data",
            "channels": self.channels,
            "timestamp": self.timestamp,
        }

    @classmethod
    def from_serial_line(cls, line: str) -> Optional["SensorData"]:
        """
        解析串口数据行。
        格式: "CH0:1.23,CH1:2.45,CH2:3.67,CH3:0.89"
        """
        try:
            line = line.strip()
            if not line:
                return None
            parts = line.split(",")
            values = []
            for part in parts:
                if ":" in part:
                    val = float(part.split(":")[1])
                else:
                    val = float(part)
                values.append(val)
            return cls(channels=values, timestamp=time.time())
        except (ValueError, IndexError) as e:
            log.warning("数据解析失败: %s — %s", line, e)
            return None


# ============================================================
# 模拟数据生成器（无硬件时使用）
# ============================================================

class SimulationSource:
    """模拟 STM32 发送正弦波数据"""

    def __init__(self):
        self.t = 0.0
        self.dt = 1.0 / config.SIM_SAMPLE_RATE
        self.channels = config.SIM_CHANNELS
        self.freqs = config.SIM_SIGNAL_FREQ

    def read(self) -> Optional[SensorData]:
        """生成一组模拟数据点"""
        self.t += self.dt
        values = []
        for ch in range(self.channels):
            # 主信号: 正弦波
            v = 1.65 + 1.5 * math.sin(2 * math.pi * self.freqs[ch] * self.t)
            # 叠加少量噪声
            v += 0.05 * math.sin(2 * math.pi * 50 * self.t * (ch + 1))
            values.append(round(v, 3))
        return SensorData(channels=values, timestamp=time.time())


# ============================================================
# WebSocket 连接管理（基于 aiohttp）
# ============================================================

class ConnectionManager:
    """管理所有 WebSocket 客户端连接"""

    def __init__(self):
        self.connections: set[web.WebSocketResponse] = set()

    async def add(self, ws: web.WebSocketResponse):
        self.connections.add(ws)
        log.info("客户端已连接 (%d 个)", len(self.connections))

    async def remove(self, ws: web.WebSocketResponse):
        self.connections.discard(ws)
        log.info("客户端已断开 (%d 个)", len(self.connections))

    async def broadcast(self, message: str):
        """向所有连接的客户端广播消息"""
        if not self.connections:
            return
        disconnected = set()
        for ws in self.connections:
            try:
                if not ws.closed:
                    await ws.send_str(message)
                else:
                    disconnected.add(ws)
            except (ConnectionResetError, ConnectionAbortedError):
                disconnected.add(ws)
        for ws in disconnected:
            self.connections.discard(ws)


# ============================================================
# SQLite 数据存储
# ============================================================

class DataStore:
    """历史数据存储"""

    def __init__(self, db_path: str):
        self.db_path = db_path
        self._init_db()

    def _init_db(self):
        """初始化数据库表结构"""
        db_dir = Path(self.db_path).parent
        if db_dir != Path("."):
            db_dir.mkdir(parents=True, exist_ok=True)
        conn = sqlite3.connect(self.db_path)
        try:
            conn.execute("""
                CREATE TABLE IF NOT EXISTS sensor_data (
                    id          INTEGER PRIMARY KEY AUTOINCREMENT,
                    timestamp   REAL NOT NULL,
                    ch0         REAL DEFAULT 0,
                    ch1         REAL DEFAULT 0,
                    ch2         REAL DEFAULT 0,
                    ch3         REAL DEFAULT 0
                )
            """)
            conn.execute("""
                CREATE INDEX IF NOT EXISTS idx_timestamp
                ON sensor_data(timestamp)
            """)
            conn.commit()
        finally:
            conn.close()
        log.info("数据库初始化完成: %s", self.db_path)

    def insert(self, data: SensorData):
        """写入一条数据"""
        try:
            conn = sqlite3.connect(self.db_path)
            conn.execute(
                "INSERT INTO sensor_data (timestamp, ch0, ch1, ch2, ch3) VALUES (?, ?, ?, ?, ?)",
                (data.timestamp,
                 data.channels[0] if len(data.channels) > 0 else 0,
                 data.channels[1] if len(data.channels) > 1 else 0,
                 data.channels[2] if len(data.channels) > 2 else 0,
                 data.channels[3] if len(data.channels) > 3 else 0)
            )
            conn.commit()
        except Exception as e:
            log.error("数据库写入失败: %s", e)
        finally:
            conn.close()

    def cleanup(self, max_records: int = 100000):
        """清理超限数据"""
        if max_records <= 0:
            return
        try:
            conn = sqlite3.connect(self.db_path)
            conn.execute(
                "DELETE FROM sensor_data WHERE id NOT IN "
                "(SELECT id FROM sensor_data ORDER BY id DESC LIMIT ?)",
                (max_records,)
            )
            conn.commit()
        except Exception as e:
            log.error("数据库清理失败: %s", e)
        finally:
            conn.close()

    def get_recent(self, seconds: int = 60) -> list[dict]:
        """获取最近 N 秒的数据"""
        cutoff = time.time() - seconds
        try:
            conn = sqlite3.connect(self.db_path)
            conn.row_factory = sqlite3.Row
            rows = conn.execute(
                "SELECT * FROM sensor_data WHERE timestamp >= ? ORDER BY timestamp ASC",
                (cutoff,)
            ).fetchall()
            return [dict(r) for r in rows]
        except Exception as e:
            log.error("数据库查询失败: %s", e)
            return []
        finally:
            conn.close()


# ============================================================
# 协程: 串口数据读取
# ============================================================

async def serial_reader(
    latest_data: asyncio.Event,
    current_data: SensorData,
    data_buffer: deque,
):
    """
    从 STM32 USB-CDC 读取数据。
    无硬件时自动切换到模拟模式。
    """
    ser = None
    sim_source = None

    # 尝试打开串口
    try:
        ser = serial.Serial(
            port=config.SERIAL_PORT,
            baudrate=config.SERIAL_BAUDRATE,
            timeout=config.SERIAL_TIMEOUT,
        )
        log.info("串口已打开: %s (%d bps)", config.SERIAL_PORT, config.SERIAL_BAUDRATE)
    except (serial.SerialException, FileNotFoundError) as e:
        log.warning("串口打开失败: %s", e)
        if config.ENABLE_SIMULATION:
            log.info("切换到模拟数据模式")
            sim_source = SimulationSource()
        else:
            log.error("无法打开串口且模拟模式未启用，退出")
            return

    try:
        while True:
            if ser and ser.is_open:
                # ---- 硬件模式 ----
                try:
                    line = ser.readline().decode("utf-8", errors="ignore").strip()
                    if not line:
                        await asyncio.sleep(0.001)
                        continue
                    data = SensorData.from_serial_line(line)
                except Exception as e:
                    log.error("串口读取异常: %s", e)
                    await asyncio.sleep(0.1)
                    continue
            elif sim_source:
                # ---- 模拟模式 ----
                data = sim_source.read()
                await asyncio.sleep(1.0 / config.SIM_SAMPLE_RATE)
            else:
                await asyncio.sleep(0.1)
                continue

            if data is None:
                continue

            # 更新最新数据
            current_data.channels = data.channels
            current_data.timestamp = data.timestamp

            # 添加到历史缓冲区（保留最近 2000 个点）
            data_buffer.append({
                "channels": list(data.channels),
                "timestamp": data.timestamp,
            })
            while len(data_buffer) > 2000:
                data_buffer.popleft()

            # 通知其他协程
            latest_data.set()

    except asyncio.CancelledError:
        log.info("串口读取协程已停止")
    finally:
        if ser and ser.is_open:
            ser.close()
            log.info("串口已关闭")


# ============================================================
# HTTP + WebSocket 统一服务（aiohttp）
# ============================================================

def create_app(
    latest_data: asyncio.Event,
    current_data: SensorData,
    data_buffer: deque,
    manager: ConnectionManager,
) -> web.Application:
    """
    创建 aiohttp web 应用，注册路由：
      GET  /       — 静态文件（前端 index.html）
      GET  /ws     — WebSocket 升级端点
    """
    app = web.Application()

    # ---- WebSocket 端点（在静态路由之前注册，避免被 catch-all 拦截）----
    async def websocket_handler(request: web.Request) -> web.WebSocketResponse:
        ws = web.WebSocketResponse()
        await ws.prepare(request)
        await manager.add(ws)

        try:
            async for msg in ws:
                if msg.type == aiohttp.WSMsgType.TEXT:
                    try:
                        cmd = json.loads(msg.data)
                        command = cmd.get("command", "")
                        if command == "clear":
                            data_buffer.clear()
                            log.info("数据已清空")
                            await ws.send_str(json.dumps({
                                "type": "status", "message": "cleared"
                            }))
                        elif command == "get_history":
                            history = list(data_buffer)
                            await ws.send_str(json.dumps({
                                "type": "history",
                                "data": history[-300:],
                            }))
                    except json.JSONDecodeError:
                        log.warning("收到无效 JSON: %s", msg.data)
                elif msg.type == aiohttp.WSMsgType.ERROR:
                    log.error("WebSocket 错误: %s", ws.exception())
        except (ConnectionResetError, ConnectionAbortedError):
            pass
        finally:
            await manager.remove(ws)
        return ws

    # WebSocket 路由（必须在静态 catch-all 之前注册）
    app.router.add_get("/ws", websocket_handler)

    # ---- 静态文件路由 ----
    web_dir = Path(__file__).resolve().parent.parent / "web"
    if web_dir.exists():
        # 根路径重定向到 index.html
        async def redirect_root(request: web.Request) -> web.Response:
            raise web.HTTPFound("/index.html")
        app.router.add_get("/", redirect_root)
        # 静态文件（不显示目录列表）
        app.router.add_static("/", path=str(web_dir), show_index=False)
        log.info("静态文件目录: %s", web_dir)
    else:
        log.warning("web 目录不存在: %s", web_dir)

    return app


# ============================================================
# 协程: HTTP 服务 + WebSocket 广播
# ============================================================

async def http_server(
    latest_data: asyncio.Event,
    current_data: SensorData,
    data_buffer: deque,
):
    """
    启动 aiohttp 服务，同时提供 HTTP 静态文件和 WebSocket 端点。
    内置广播协程，持续向所有 WebSocket 客户端推送最新数据。
    """
    manager = ConnectionManager()
    app = create_app(latest_data, current_data, data_buffer, manager)

    # 后台广播任务
    async def broadcast_loop():
        while True:
            await latest_data.wait()
            latest_data.clear()
            msg = json.dumps(current_data.to_dict())
            await manager.broadcast(msg)

    # 启动广播
    app_cleanup_ctx = app.cleanup_ctx
    broadcast_task = asyncio.create_task(broadcast_loop())

    runner = web.AppRunner(app)
    await runner.setup()
    site = web.TCPSite(runner, config.SERVER_HOST, config.SERVER_PORT)
    await site.start()

    log.info("服务已启动: http://%s:%d", config.SERVER_HOST, config.SERVER_PORT)

    try:
        # 保持运行，直到被取消
        while True:
            await asyncio.sleep(3600)
    except asyncio.CancelledError:
        broadcast_task.cancel()
        try:
            await broadcast_task
        except asyncio.CancelledError:
            pass
        await runner.cleanup()
        log.info("HTTP 服务已停止")


# ============================================================
# 协程: 数据日志记录
# ============================================================

async def data_logger(
    latest_data: asyncio.Event,
    current_data: SensorData,
):
    """
    定时将最新数据写入 SQLite。
    """
    store = DataStore(config.DB_PATH)
    last_log_time = 0.0

    while True:
        await latest_data.wait()
        latest_data.clear()     # 防止事件被设置后陷入空转
        now = time.time()

        if now - last_log_time >= config.LOG_INTERVAL:
            store.insert(current_data)
            last_log_time = now
            store.cleanup(config.DB_MAX_RECORDS)


# ============================================================
# 入口
# ============================================================

async def main():
    """主入口: 启动三个协程"""

    # 共享状态
    latest_data = asyncio.Event()
    current_data = SensorData()
    data_buffer: deque = deque(maxlen=2000)

    log.info("=" * 50)
    log.info("嵌入式仪表盘后端服务启动")
    log.info("地址: http://%s:%d", config.SERVER_HOST, config.SERVER_PORT)
    log.info("串口: %s @ %d bps", config.SERIAL_PORT, config.SERIAL_BAUDRATE)
    log.info("模拟模式: %s", "启用" if config.ENABLE_SIMULATION else "禁用")
    log.info("=" * 50)

    try:
        await asyncio.gather(
            serial_reader(latest_data, current_data, data_buffer),
            http_server(latest_data, current_data, data_buffer),
            data_logger(latest_data, current_data),
        )
    except KeyboardInterrupt:
        log.info("收到中断信号，正在关闭...")
    except Exception as e:
        log.error("主循环异常: %s", e)
        import traceback
        traceback.print_exc()
    finally:
        log.info("服务已停止")


if __name__ == "__main__":
    asyncio.run(main())
