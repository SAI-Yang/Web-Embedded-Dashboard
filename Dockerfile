FROM python:3.11-slim

WORKDIR /app

# 安装系统依赖（串口访问）
RUN apt-get update && apt-get install -y --no-install-recommends \
    libglib2.0-0 \
    && rm -rf /var/lib/apt/lists/*

# 复制项目文件
COPY server/ server/
COPY web/ web/

# 安装 Python 依赖
RUN pip install --no-cache-dir -r server/requirements.txt

# 暴露端口
EXPOSE 8765

# 启动服务
CMD ["python", "server/main.py"]
