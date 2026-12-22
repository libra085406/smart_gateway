#!/usr/bin/env bash
set -e
DIR="$(cd "$(dirname "$0")" && pwd)"
exec /usr/sbin/mosquitto -c "$DIR/mosquitto.conf" -v
