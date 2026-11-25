"""Minimal YOLO11 ONNX inference (letterbox + NMS) on ONNX Runtime CPU."""
import cv2
import numpy as np
import onnxruntime as ort

COCO_NAMES = [
    "person", "bicycle", "car", "motorcycle", "airplane", "bus", "train", "truck", "boat",
    "traffic light", "fire hydrant", "stop sign", "parking meter", "bench", "bird", "cat",
    "dog", "horse", "sheep", "cow", "elephant", "bear", "zebra", "giraffe", "backpack",
    "umbrella", "handbag", "tie", "suitcase", "frisbee", "skis", "snowboard", "sports ball",
    "kite", "baseball bat", "baseball glove", "skateboard", "surfboard", "tennis racket",
    "bottle", "wine glass", "cup", "fork", "knife", "spoon", "bowl", "banana", "apple",
    "sandwich", "orange", "broccoli", "carrot", "hot dog", "pizza", "donut", "cake", "chair",
    "couch", "potted plant", "bed", "dining table", "toilet", "tv", "laptop", "mouse",
    "remote", "keyboard", "cell phone", "microwave", "oven", "toaster", "sink",
    "refrigerator", "book", "clock", "vase", "scissors", "teddy bear", "hair drier",
    "toothbrush",
]


class YoloOnnx:
    def __init__(self, path, imgsz=512, threads=2, conf=0.30, iou=0.45, max_det=100):
        so = ort.SessionOptions()
        so.intra_op_num_threads = threads
        so.inter_op_num_threads = 1
        so.graph_optimization_level = ort.GraphOptimizationLevel.ORT_ENABLE_ALL
        so.enable_mem_pattern = True
        so.execution_mode = ort.ExecutionMode.ORT_SEQUENTIAL
        self.sess = ort.InferenceSession(path, sess_options=so, providers=["CPUExecutionProvider"])
        self.in_name = self.sess.get_inputs()[0].name
        self.imgsz = imgsz
        self.conf = conf
        self.iou = iou
        self.max_det = max_det

    def _letterbox(self, img):
        """Resize keeping aspect, pad to square with gray. Returns img, ratio, (dw, dh)."""
        h, w = img.shape[:2]
        r = min(self.imgsz / h, self.imgsz / w)
        nw, nh = int(round(w * r)), int(round(h * r))
        resized = cv2.resize(img, (nw, nh), interpolation=cv2.INTER_LINEAR)
        dw, dh = (self.imgsz - nw) // 2, (self.imgsz - nh) // 2
        canvas = np.full((self.imgsz, self.imgsz, 3), 114, np.uint8)
        canvas[dh:dh + nh, dw:dw + nw] = resized
        return canvas, r, dw, dh

    def predict(self, frame):
        lb, r, dw, dh = self._letterbox(frame)
        blob = cv2.cvtColor(lb, cv2.COLOR_BGR2RGB).astype(np.float32) / 255.0
        blob = blob.transpose(2, 0, 1)[None]  # NCHW

        out = self.sess.run(None, {self.in_name: blob})[0]  # [1, 84, N]
        pred = out[0].T                              # [N, 84]
        scores = pred[:, 4:]                          # class scores
        cls = scores.argmax(1)
        conf = scores[np.arange(len(cls)), cls]

        keep = conf > self.conf
        if not keep.any():
            return []
        pred, cls, conf = pred[keep], cls[keep], conf[keep]

        cx, cy, bw, bh = pred[:, 0], pred[:, 1], pred[:, 2], pred[:, 3]
        x1 = (cx - bw / 2 - dw) / r
        y1 = (cy - bh / 2 - dh) / r
        x2 = (cx + bw / 2 - dw) / r
        y2 = (cy + bh / 2 - dh) / r
        boxes = np.stack([x1, y1, x2 - x1, y2 - y1], 1)  # xywh

        idx = cv2.dnn.NMSBoxes(boxes.tolist(), conf.tolist(), self.conf, self.iou)
        if len(idx) == 0:
            return []
        idx = np.array(idx).ravel()[: self.max_det]

        h, w = frame.shape[:2]
        res = []
        for i in idx:
            x, y, bw_, bh_ = boxes[i]
            res.append({
                "cls": int(cls[i]),
                "name": COCO_NAMES[int(cls[i])] if int(cls[i]) < len(COCO_NAMES) else str(int(cls[i])),
                "conf": round(float(conf[i]), 3),
                "box": [round(float(max(0, x)), 1), round(float(max(0, y)), 1),
                        round(float(min(w - 1, x + bw_)), 1), round(float(min(h - 1, y + bh_)), 1)],
            })
        res.sort(key=lambda d: d["conf"], reverse=True)
        return res
