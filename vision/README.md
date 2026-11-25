# OrbitEye Vision

Real-time people/object detection on a phone camera exposed to Linux as a
virtual webcam by [DroidCam](https://www.dev47apps.com/). The detector runs
locally on CPU with YOLO11n + ONNX Runtime; nothing is sent to a cloud service.

This is the vision half of **OrbitEye**. It is intentionally independent of the
ESP32: the phone camera and this service talk over the normal LAN, while the
pan mount is controlled through its own `OrbitEye-XXXXXX` SoftAP.

## Pipeline

```
phone (DroidCam app) --Wi-Fi--> droidcam-cli --> /dev/video2
                                                    |
                                       capture thread (newest frame wins)
                                                    |
                                       YOLO11n ONNX (CPU) + NMS
                                                    |
                          FastAPI :8000  /  /video  /stats  /snapshot
```

- **Latest-frame capture** — a slow inference never builds a lag queue; stale
  frames are dropped.
- **One model load, two threads** — capture and inference are independent.
- **MJPEG output** — open `http://localhost:8000/` in any browser.
- **Auto reconnect** — `monitor.sh` restarts `droidcam-cli` when the phone app
  is closed, restarted, or changes IP.

## Host prerequisites

Tested on Linux with Python 3.12, a phone on the same Wi-Fi/LAN, and a webcam
device at `/dev/video2`.

```sh
# Debian/Ubuntu: virtual webcam + DroidCam CLI
sudo apt install v4l2loopback-dkms v4l2loopback-utils
# install the DroidCam Linux client + droidcam-cli from dev47apps.com
droidcam-cli --version

# load the virtual camera (exclusive_caps is required for DroidCam)
sudo modprobe v4l2loopback exclusive_caps=1 video_nr=2 card_label=DroidCam
```

If `/dev/video2` is already used by another camera, change `video_nr` and the
`--device` argument (or the scripts) accordingly.

## Install and run

```sh
cd vision

# Python environment (uv is fastest; plain venv works too)
uv venv .venv
uv pip install --python .venv/bin/python -r requirements.txt

# your phone's LAN IP, as shown in the DroidCam app
PHONE_IP=192.168.1.4 ./run.sh
```

Open <http://localhost:8000/>. The page shows the annotated stream, the number
of people in view, inference time/FPS, and a peak count.

`run.sh` also starts `monitor.sh`, which keeps `droidcam-cli` connected and
scans the LAN for the phone if its IP changes. Logs go to
`/tmp/opencode/droidcam-monitor.log` and `/tmp/opencode/droidcam-client.log`.

### Environment variables

| Variable | Default | Meaning |
|---|---|---|
| `PHONE_IP` | `192.168.1.4` | DroidCam phone address |
| `MODEL` | `models/yolo11n.onnx` | ONNX model path |
| `IMGSZ` | `512` | Inference resolution |
| `THREADS` | `2` | ONNX Runtime intra-op threads |
| `PORT` | `8000` | HTTP port |

### Models

| File | Size | Notes |
|---|---|---|
| `models/yolo11n.onnx` | ~11 MB | FP32, best accuracy, default |
| `models/yolo11n-int8.onnx` | ~3 MB | INT8 quantised, faster on weak CPUs |

```sh
MODEL=models/yolo11n-int8.onnx ./run.sh
```

### Useful endpoints

- `/` — browser viewer
- `/video` — MJPEG stream
- `/stats` — JSON: `persons`, `peak_persons`, `infer_ms`, `infer_fps`,
  `camera_fps`, raw detections
- `/snapshot` — single annotated JPEG

### Benchmark without the UI

```sh
.venv/bin/python bench.py models/yolo11n.onnx 512 2
```

## Notes

- Detection is visual only: it does **not** currently steer the mount. Panning is
  manual from the ESP32 portal. Closed-loop “follow the person” tracking is a
  natural next step (the `/stats` JSON already exposes person count and boxes).
- `server.py` defaults to all 80 COCO classes. Restrict it with
  `--classes 0` (person only) if you only care about people.
- If the stream is black, the phone app is not running or `droidcam-cli` lost
  its TCP session — check the monitor log and re-run `./run.sh`.
