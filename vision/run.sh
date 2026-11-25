#!/usr/bin/env bash
# Start the DroidCam detection stack.
#   ./run.sh                 -> stream at http://localhost:8000
#   PHONE_IP=... IMGSZ=640 ./run.sh
#
# Safe to re-run: it kills stale holders of the virtual camera first
# (v4l2loopback uses exclusive_caps=1, so ONE stale reader blocks the device).
set -u
cd "$(dirname "$0")"

PHONE_IP="${PHONE_IP:-192.168.1.4}"
IMGSZ="${IMGSZ:-512}"
PORT="${PORT:-8000}"
THREADS="${THREADS:-2}"
MODEL="${MODEL:-models/yolo11n.onnx}"
LOG=/tmp/opencode
mkdir -p "$LOG"

export OPENCV_LOG_LEVEL="${OPENCV_LOG_LEVEL:-ERROR}"
export OPENCV_VIDEOIO_DEBUG=0

# --- clean stale state -------------------------------------------------------
pkill -f "[m]onitor\.sh"  2>/dev/null
pkill -x droidcam-cli     2>/dev/null
# anything else still holding /dev/video2 (ffmpeg/vlc/guvcview leftovers)
if command -v fuser >/dev/null; then
    holders=$(fuser /dev/video2 2>/dev/null | tr -s ' ')
    if [ -n "${holders// /}" ]; then
        echo "freeing /dev/video2 (killing stale holders:$holders)"
        fuser -k /dev/video2 2>/dev/null
    fi
fi
sleep 1

# --- supervisor for the phone link -------------------------------------------
chmod +x monitor.sh
PHONE_IP="$PHONE_IP" setsid nohup ./monitor.sh >/dev/null 2>&1 &
echo "monitor: watching phone $PHONE_IP:4747 (log: $LOG/droidcam-monitor.log)"

echo "detector: $MODEL  imgsz=$IMGSZ  threads=$THREADS  port=$PORT"
exec .venv/bin/python server.py --model "$MODEL" --imgsz "$IMGSZ" --port "$PORT" --threads "$THREADS"
