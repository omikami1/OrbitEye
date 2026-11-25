# OrbitEye

**A stepper-driven pan mount for real-time AI vision.**

OrbitEye rotates a phone on a motorised stand while a local YOLO11 detector turns
the phone's camera feed into live people/object detection. The mount is an
ESP32 + TMC2209 system with a browser portal; the vision pipeline runs on a PC
and never touches the cloud.

Two independent systems, on purpose:

- **Motion** — ESP32 SoftAP → WebSocket portal → TMC2209 → NEMA17 stepper.
- **Vision** — phone camera → DroidCam → PC → YOLO11n ONNX → MJPEG web viewer.

Built by [@omikami1](https://t.me/omikami1).

## Demos

People and object detection on the live camera feed:

![YOLO11 people and object detection](media/people-detection.gif)

Pan mount rotating the camera:

[![Pan mount rotating — click to play](media/pan-rotation.jpg)](https://github.com/user-attachments/assets/4232b825-5307-4f10-9505-2bccce3f380b)

[Local mirror of the clip](media/pan-rotation.mp4).

## How it works

```
                 MOTION (private ESP32 SoftAP)                    VISION (home LAN)

  phone / laptop                 ESP32 DevKit V1                phone on the mount
  ┌────────────┐   WebSocket   ┌──────────────────┐            ┌──────────────────┐
  │ browser    │──────────────▶│ httpd + WS       │            │ DroidCam app     │
  │ 192.168.4.x│               │ motion core 1    │            │ camera + Wi-Fi   │
  └────────────┘               │ RMT step pulses  │            └────────┬─────────┘
                               └────────┬─────────┘                     │
                                        │ STEP/DIR/EN + UART            │ MJPEG/JPEG
                                        ▼                               ▼
                               ┌──────────────────┐            ┌──────────────────┐
                               │ TMC2209 → NEMA17 │            │ PC               │
                               │ pan stand        │            │ droidcam-cli     │
                               └──────────────────┘            │  → /dev/video2   │
                                                               │ YOLO11n + ONNX   │
                                                               │ FastAPI :8000    │
                                                               └──────────────────┘
```

The two paths are deliberately separate: video bandwidth never goes through the
ESP32, and the motion link stays responsive even while inference is busy. The
camera phone stays on the LAN with the PC; use a **second** phone/laptop joined
to `OrbitEye-XXXXXX` to drive the mount.

## Features

**Motion**

- Hold-to-pan WebSocket control with live speed, stop, and driver enable.
- RMT-based step generation in 20 ms chunks; exact relative position.
- Motion task pinned to core 1 at high priority; HTTP/WS on core 0.
- 2 s deadman: if the browser disappears, the motor stops.
- TMC2209 over UART: current, microstepping, StealthChop, status/diagnostics.
- SoftAP portal with heartbeat/liveness handling that survives tab closes,
  phone sleep, and reconnects (no reboot required).
- Bench console over UART (`help`, `status`, `net`, `tmc`, `move`, `speed`, ...).

**Vision**

- YOLO11n ONNX on CPU (ONNX Runtime); no Cloud, API key, or subscription.
- Latest-frame capture: inference never lags behind the live feed.
- MJPEG viewer, `/stats` JSON, `/snapshot` JPEG.
- `monitor.sh` reconnects DroidCam when the phone app restarts or its IP changes.
- FP32 and INT8 models included.

## Repository layout

```
.
├── stepper/              ESP-IDF firmware (ESP32 + TMC2209)
│   ├── main/             motion, TMC2209 UART, SoftAP, portal, console
│   ├── main/www/         portal UI (HTML/CSS/JS)
│   └── WIRING.md         pin map, bring-up, WiFi troubleshooting
├── vision/               DroidCam + YOLO11 ONNX detection service
│   ├── server.py         FastAPI MJPEG/JSON server
│   ├── yolo_onnx.py      letterbox + inference + NMS
│   ├── run.sh            one-command launcher
│   └── models/           yolo11n.onnx, yolo11n-int8.onnx
├── circuit.sch/          schematic, pinout, README.md (wiring detail)
└── media/                demo GIF + video poster
```

## Hardware

| Part | Notes |
|---|---|
| ESP32 DevKit V1 | ESP32-D0WD-V3, 4 MB flash |
| TMC2209 module | BigTreeTech V1.3, UART mode, `RSENSE = 0.11 Ω` |
| NEMA17 stepper | 1.8°, 200 full steps/rev; 1/16 → 3200 µsteps/rev |
| 12 V PSU | ≥ 1 A per phase to start |
| Buck converter | 12 V → 5 V for the ESP32 |
| Phone holder / pan stand | mounted on the stepper shaft; phone runs DroidCam |

![Wiring schematic: ESP32, TMC2209 and stepper](circuit.sch/stepper-tmc2209.png)

Wiring detail and pinout: [`circuit.sch/README.md`](circuit.sch/README.md) ·
bring-up checklist: [`stepper/WIRING.md`](stepper/WIRING.md).

> **TMC2209 VIO must be 3.3 V.** Never power VIO from 5 V. Never unplug the motor
> while VS is powered.

## Quick start — firmware

Requires ESP-IDF **v6.0.2** (target `esp32`).

```sh
cd stepper
idf.py set-target esp32
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
```

Power up and join the AP:

| Setting | Value |
|---|---|
| SSID | `OrbitEye-XXXXXX` (last 3 bytes of the AP MAC) |
| Password | `orbiteye123` |
| Portal | <http://192.168.4.1/> |

Hold **LEFT** / **RIGHT** to pan, release to stop. The UI also exposes speed,
STOP, and driver enable. The page reconnects automatically after a tab close or
phone sleep.

Change the credentials and motor defaults in
[`stepper/main/app_config.h`](stepper/main/app_config.h):

```c
#define STEPPER_AP_SSID_PREFIX "OrbitEye-"
#define STEPPER_AP_PASSWORD    "orbiteye123"
#define TMC_CURRENT_MA         800
#define TMC_MICROSTEPS         16
#define STEPPER_DEFAULT_SPS    800
#define STEPPER_DEADMAN_MS     2000
```

## Quick start — vision

The phone runs [DroidCam](https://www.dev47apps.com/) on the same LAN as the PC.
On Linux:

```sh
sudo apt install v4l2loopback-dkms v4l2loopback-utils
sudo modprobe v4l2loopback exclusive_caps=1 video_nr=2 card_label=DroidCam

cd vision
uv venv .venv
uv pip install --python .venv/bin/python -r requirements.txt
PHONE_IP=192.168.1.4 ./run.sh
```

Open <http://localhost:8000/>. On a machine without `uv`, use
`python3 -m venv .venv && .venv/bin/pip install -r requirements.txt`.

Details, model options, endpoints, and troubleshooting: [`vision/README.md`](vision/README.md).

## Status / limitations

- Pan only (one rotation axis); no tilt.
- Relative position only — limit switches / homing are not implemented.
- Detection and motion are not yet coupled; automatic person-following is a
  possible next step.
- Tested with an ESP32-D0WD-V3 + BTT TMC2209 V1.3 and YOLO11n on CPU.

## Credits

Powered by [@omikami1](https://t.me/omikami1) — questions, ideas, and build photos welcome.

## License

[MIT](LICENSE) — see [`LICENSE`](LICENSE).
