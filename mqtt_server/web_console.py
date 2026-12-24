import asyncio
import json
from collections import deque
from contextlib import asynccontextmanager
from datetime import datetime
from pathlib import Path
from typing import Set

import paho.mqtt.client as mqtt
from fastapi import FastAPI, WebSocket, WebSocketDisconnect
from fastapi.responses import FileResponse
from pydantic import BaseModel

BASE_DIR = Path(__file__).resolve().parent
MQTT_HOST = "127.0.0.1"
MQTT_PORT = 1883
TOPIC_G2R = "gateway_to_remote"
TOPIC_R2G = "remote_to_gateway"

clients: Set[WebSocket] = set()
history = deque(maxlen=100)
main_loop: asyncio.AbstractEventLoop | None = None
mqtt_connected = False


async def broadcast(event: dict):
    history.append(event)
    dead = []
    for ws in list(clients):
        try:
            await ws.send_json(event)
        except Exception:
            dead.append(ws)
    for ws in dead:
        clients.discard(ws)


def on_connect(client, userdata, flags, *args):
    global mqtt_connected
    mqtt_connected = True
    client.subscribe([(TOPIC_G2R, 1), (TOPIC_R2G, 1)])


def on_disconnect(client, userdata, *args):
    global mqtt_connected
    mqtt_connected = False


def on_message(client, userdata, msg):
    raw = msg.payload.decode("utf-8", errors="replace")
    try:
        parsed = json.loads(raw)
    except Exception:
        parsed = None

    event = {
        "ts": datetime.now().strftime("%H:%M:%S"),
        "topic": msg.topic,
        "raw": raw,
        "json": parsed,
    }
    if main_loop and not main_loop.is_closed():
        asyncio.run_coroutine_threadsafe(broadcast(event), main_loop)


if hasattr(mqtt, "CallbackAPIVersion"):
    mqtt_client = mqtt.Client(
        mqtt.CallbackAPIVersion.VERSION2, client_id="smart_gateway_web_console"
    )
else:
    mqtt_client = mqtt.Client(client_id="smart_gateway_web_console")

mqtt_client.on_connect = on_connect
mqtt_client.on_disconnect = on_disconnect
mqtt_client.on_message = on_message


@asynccontextmanager
async def lifespan(app: FastAPI):
    global main_loop
    main_loop = asyncio.get_running_loop()
    mqtt_client.connect_async(MQTT_HOST, MQTT_PORT, keepalive=60)
    mqtt_client.loop_start()
    try:
        yield
    finally:
        mqtt_client.loop_stop()
        mqtt_client.disconnect()


app = FastAPI(title="SmartGateway MQTT Console", lifespan=lifespan)


class CmdRequest(BaseModel):
    conn_type: int = 1
    id: str = "0088"
    msg: str


@app.get("/")
async def index():
    return FileResponse(BASE_DIR / "index.html")


@app.post("/api/cmd")
async def send_cmd(cmd: CmdRequest):
    payload = json.dumps(
        {"conn_type": cmd.conn_type, "id": cmd.id.strip(), "msg": cmd.msg.strip()},
        separators=(",", ":"),
    )
    info = mqtt_client.publish(TOPIC_R2G, payload, qos=1)
    return {"ok": info.rc == mqtt.MQTT_ERR_SUCCESS, "payload": payload}


@app.websocket("/ws")
async def ws_endpoint(ws: WebSocket):
    await ws.accept()
    clients.add(ws)
    await ws.send_json({"type": "init", "mqtt_connected": mqtt_connected, "history": list(history)})
    try:
        while True:
            await ws.receive_text()
    except WebSocketDisconnect:
        clients.discard(ws)
