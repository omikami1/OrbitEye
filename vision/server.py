#!/usr/bin/env python3
"""
OrbitEye vision: real-time people/object detection on the DroidCam virtual
camera (/dev/video2).

  capture thread -> always reads /dev/video2, keeps only the newest frame
  infer thread   -> runs YOLO11 (ONNX Runtime, CPU) on the newest frame
  http server    -> MJPEG stream + /stats JSON + /snapshot

Run:
  .venv/bin/python server.py --imgsz 512 --port 8000
"""
import argparse
import threading
import time
from collections import deque

import cv2
import numpy as np
import uvicorn
from fastapi import FastAPI, Response
from fastapi.responses import HTMLResponse, JSONResponse, StreamingResponse

from yolo_onnx import YoloOnnx

PERSON = 0


class LatestFrame:
    """Single-slot frame buffer: newest frame wins, stale frames dropped."""

    def __init__(self):
        self._lock = threading.Lock()
        self._frame = None
        self._seq = 0
        self.fps = 0.0

    def set(self, frame):
        with self._lock:
            self._frame = frame
            self._seq += 1

    def get(self):
        with self._lock:
            if self._frame is None:
                return None
            return self._frame.copy(), self._seq


def open_cap(device, width, height):
    cap = cv2.VideoCapture(device, cv2.CAP_V4L2)
    if cap.isOpened():
        cap.set(cv2.CAP_PROP_FOURCC, cv2.VideoWriter_fourcc(*"MJPG"))
        cap.set(cv2.CAP_PROP_FRAME_WIDTH, width)
        cap.set(cv2.CAP_PROP_FRAME_HEIGHT, height)
        cap.set(cv2.CAP_PROP_BUFFERSIZE, 1)
    return cap


def capture_loop(cap, store, stop, device, width, height):
    times = deque(maxlen=30)
    misses = 0
    last_note = 0.0
    while not stop.is_set():
        ok, frame = cap.read()
        if not ok or frame is None:
            misses += 1
            if misses >= 2:
                # no producer (phone disconnected) -> close/reopen loop
                misses = 0
                cap.release()
                time.sleep(2)
                cap = open_cap(device, width, height)
                if time.time() - last_note > 10:
                    last_note = time.time()
                    if not cap.isOpened():
                        print(f"[camera] waiting for {device} ... phone app open and "
                              f"droidcam-cli connected? (see /tmp/opencode/droidcam-monitor.log)",
                              flush=True)
            else:
                time.sleep(0.2)
            continue
        misses = 0
        now = time.time()
        times.append(now)
        if len(times) > 1:
            store.fps = (len(times) - 1) / (times[-1] - times[0] + 1e-9)
        store.set(frame)


def infer_loop(det, store, state, stop, classes):
    infer_times = deque(maxlen=15)
    last_seq = -1
    while not stop.is_set():
        item = store.get()
        if item is None:
            time.sleep(0.01)
            continue
        frame, seq = item
        if seq == last_seq:
            time.sleep(0.005)
            continue
        last_seq = seq

        t0 = time.time()
        dets = det.predict(frame)
        dt = time.time() - t0
        if classes:
            dets = [d for d in dets if d["cls"] in classes]
        infer_times.append(dt)
        persons = sum(1 for d in dets if d["cls"] == PERSON)

        with state["lock"]:
            state["dets"] = dets
            state["persons"] = persons
            state["infer_ms"] = round(dt * 1000, 1)
            state["infer_fps"] = round(len(infer_times) / (sum(infer_times) + 1e-9), 1)
            state["peak_persons"] = max(state["peak_persons"], persons)
            state["frames"] += 1


def draw(frame, dets):
    for d in dets:
        x1, y1, x2, y2 = [int(v) for v in d["box"]]
        color = (0, 220, 0) if d["cls"] == PERSON else (255, 170, 0)
        cv2.rectangle(frame, (x1, y1), (x2, y2), color, 2)
        label = f'{d["name"]} {d["conf"]:.2f}'
        (tw, th), _ = cv2.getTextSize(label, cv2.FONT_HERSHEY_SIMPLEX, 0.5, 1)
        cv2.rectangle(frame, (x1, y1 - th - 6), (x1 + tw + 4, y1), color, -1)
        cv2.putText(frame, label, (x1 + 2, y1 - 4),
                    cv2.FONT_HERSHEY_SIMPLEX, 0.5, (0, 0, 0), 1, cv2.LINE_AA)
    return frame


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--device", default="/dev/video2")
    ap.add_argument("--model", default="models/yolo11n.onnx")
    ap.add_argument("--imgsz", type=int, default=512)
    ap.add_argument("--conf", type=float, default=0.30)
    ap.add_argument("--iou", type=float, default=0.45)
    ap.add_argument("--threads", type=int, default=2)
    ap.add_argument("--classes", default="", help="comma list of COCO ids; empty = all")
    ap.add_argument("--width", type=int, default=1280)
    ap.add_argument("--height", type=int, default=720)
    ap.add_argument("--port", type=int, default=8000)
    ap.add_argument("--host", default="0.0.0.0")
    args = ap.parse_args()

    classes = {int(c) for c in args.classes.split(",") if c.strip()} or None

    print(f"loading {args.model} (imgsz={args.imgsz}, threads={args.threads})")
    det = YoloOnnx(args.model, imgsz=args.imgsz, threads=args.threads,
                   conf=args.conf, iou=args.iou)

    cap = open_cap(args.device, args.width, args.height)
    if not cap.isOpened():
        print(f"warning: {args.device} not ready yet, will keep retrying")

    store = LatestFrame()
    state = {"lock": threading.Lock(), "dets": [], "persons": 0, "peak_persons": 0,
             "infer_ms": 0.0, "infer_fps": 0.0, "frames": 0}
    stop = threading.Event()
    threading.Thread(target=capture_loop,
                     args=(cap, store, stop, args.device, args.width, args.height),
                     daemon=True).start()
    threading.Thread(target=infer_loop, args=(det, store, state, stop, classes), daemon=True).start()

    app = FastAPI()

    @app.get("/", response_class=HTMLResponse)
    def index():
        return f"""<!doctype html><html><head><meta charset=utf-8>
<title>OrbitEye Vision</title>
<style>
 body{{background:#111;color:#ddd;font-family:system-ui;margin:0;padding:16px}}
 h2{{margin:0 0 12px}} .wrap{{display:flex;gap:16px;flex-wrap:wrap;align-items:flex-start}}
 img{{width:min(960px,100%);border:1px solid #333;border-radius:6px;background:#000}}
 .panel{{background:#1b1b1b;border:1px solid #333;border-radius:6px;padding:12px;min-width:230px}}
 .big{{font-size:42px;font-weight:700;color:#4ade80;line-height:1.1}}
 .k{{color:#888;font-size:12px;margin-top:8px}}
 code{{color:#7dd3fc}}
</style></head><body>
<h2>OrbitEye Vision &mdash; DroidCam &rarr; YOLO11 live detection</h2>
<div class=wrap>
 <img src="/video">
 <div class=panel>
  <div class=k>PEOPLE IN VIEW</div><div class=big id=persons>-</div>
  <div class=k>peak</div><div id=peak>-</div>
  <div class=k>inference</div><div><span id=ims>-</span> ms &nbsp; <span id=ifps>-</span> fps</div>
  <div class=k>camera</div><div><span id=cfps>-</span> fps</div>
  <div class=k>model</div><div><code>{args.model}</code> @ {args.imgsz}</div>
  <div class=k>links</div><div><a href="/stats" style="color:#7dd3fc">/stats</a>
   &nbsp; <a href="/snapshot" style="color:#7dd3fc">/snapshot</a></div>
  <div class=k>powered by</div><div><a href="https://t.me/omikami1" target="_blank" rel="noopener" style="color:#7dd3fc">@omikami1</a></div>
 </div>
</div>
<script>
async function tick(){{
 try{{
  const s=await (await fetch('/stats')).json();
  document.getElementById('persons').textContent=s.persons;
  document.getElementById('peak').textContent=s.peak_persons;
  document.getElementById('ims').textContent=s.infer_ms;
  document.getElementById('ifps').textContent=s.infer_fps;
  document.getElementById('cfps').textContent=s.camera_fps.toFixed(1);
 }}catch(e){{}}
}}
setInterval(tick,500);tick();
</script></body></html>"""

    def mjpeg():
        while True:
            item = store.get()
            if item is None:
                time.sleep(0.03)
                continue
            frame, _ = item
            with state["lock"]:
                dets = list(state["dets"])
                persons = state["persons"]
                fps = state["infer_fps"]
            frame = draw(frame, dets)
            cv2.putText(frame, f"people {persons}  |  {fps} fps", (12, 30),
                        cv2.FONT_HERSHEY_SIMPLEX, 0.8, (0, 255, 0), 2, cv2.LINE_AA)
            ok, jpg = cv2.imencode(".jpg", frame, [cv2.IMWRITE_JPEG_QUALITY, 75])
            if ok:
                yield (b"--frame\r\nContent-Type: image/jpeg\r\nContent-Length: "
                       + str(len(jpg)).encode() + b"\r\n\r\n" + jpg.tobytes() + b"\r\n")
            time.sleep(0.033)

    @app.get("/video")
    def video():
        return StreamingResponse(mjpeg(), media_type="multipart/x-mixed-replace; boundary=frame")

    @app.get("/stats")
    def stats():
        with state["lock"]:
            return JSONResponse({
                "persons": state["persons"],
                "peak_persons": state["peak_persons"],
                "infer_ms": state["infer_ms"],
                "infer_fps": state["infer_fps"],
                "frames": state["frames"],
                "camera_fps": round(store.fps, 1),
                "dets": state["dets"],
            })

    @app.get("/snapshot")
    def snapshot():
        item = store.get()
        if item is None:
            return JSONResponse({"error": "no frame"}, status_code=503)
        with state["lock"]:
            frame = draw(item[0], list(state["dets"]))
        ok, jpg = cv2.imencode(".jpg", frame)
        return Response(content=jpg.tobytes(), media_type="image/jpeg")

    print(f"serving on http://{args.host}:{args.port}")
    try:
        uvicorn.run(app, host=args.host, port=args.port, log_level="warning")
    finally:
        stop.set()
        cap.release()


if __name__ == "__main__":
    main()
