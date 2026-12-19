#!/usr/bin/env bash
cd "$(dirname "$0")"
exec python3 ota_server.py --port "${1:-8080}"
