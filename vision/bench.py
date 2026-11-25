#!/usr/bin/env python3
"""Benchmark the ONNX detector on the live DroidCam feed."""
import sys
import time

import cv2
from yolo_onnx import YoloOnnx

model = sys.argv[1] if len(sys.argv) > 1 else "models/yolo11n.onnx"
imgsz = int(sys.argv[2]) if len(sys.argv) > 2 else 512
threads = int(sys.argv[3]) if len(sys.argv) > 3 else 2

cap = cv2.VideoCapture("/dev/video2", cv2.CAP_V4L2)
cap.set(cv2.CAP_PROP_FOURCC, cv2.VideoWriter_fourcc(*"MJPG"))
cap.set(cv2.CAP_PROP_FRAME_WIDTH, 1280)
cap.set(cv2.CAP_PROP_FRAME_HEIGHT, 720)
cap.set(cv2.CAP_PROP_BUFFERSIZE, 1)
if not cap.isOpened():
    raise SystemExit("camera not open")

det = YoloOnnx(model, imgsz=imgsz, threads=threads)
ok, f = cap.read()
print("frame", f.shape if ok else None)
for _ in range(3):
    det.predict(f)

N = 30
t0 = time.time()
persons = 0
items = []
for _ in range(N):
    ok, f = cap.read()
    if not ok:
        continue
    r = det.predict(f)
    items = r
    persons = sum(1 for d in r if d["cls"] == 0)
dt = time.time() - t0
print(f"{model} imgsz={imgsz} threads={threads}: {N/dt:.2f} fps ({dt/N*1000:.0f} ms/frame) persons={persons}")
for d in items[:8]:
    print("  ", d["name"], d["conf"], d["box"])
cap.release()
