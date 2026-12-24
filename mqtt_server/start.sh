#!/usr/bin/env bash
set -e
DIR="$(cd "$(dirname "$0")" && pwd)"
LAN_IP="$(hostname -I | awk '{print $1}')"
MOSQ_PID=""

cleanup() {
    if [ -n "$MOSQ_PID" ] && kill -0 "$MOSQ_PID" 2>/dev/null; then
        echo -e "\n正在停止后台 mosquitto (PID=$MOSQ_PID)..."
        kill "$MOSQ_PID"
    fi
}
trap cleanup EXIT INT TERM

if ss -tln | grep -q ':1883 '; then
    echo "检测到 1883 端口已有 MQTT Broker 运行，直接复用。"
else
    echo "后台启动 mosquitto ($DIR/mosquitto.conf)..."
    /usr/sbin/mosquitto -c "$DIR/mosquitto.conf" &
    MOSQ_PID=$!
    sleep 0.5
fi

echo "=========================================="
echo " MQTT Broker : ${LAN_IP:-127.0.0.1}:1883"
echo " Web 控制台  : http://127.0.0.1:8000"
echo " 局域网访问  : http://${LAN_IP:-127.0.0.1}:8000"
echo "=========================================="

cd "$DIR"
python3 -m uvicorn web_console:app --host 0.0.0.0 --port 8000
