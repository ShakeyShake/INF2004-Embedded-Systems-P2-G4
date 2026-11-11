"""plan a shared bits - the notebook and the live test both import this, so the
maths that has to match the xiao (shared/expr_preproc) lives in one place.
laptop only.
"""
import base64
import re
import time
import urllib.request
import warnings
from pathlib import Path

import cv2
import numpy as np

CROP_SIZE = 96
FACE_MARGIN = 0.20
YUNET_URL = ("https://github.com/opencv/opencv_zoo/raw/main/models/"
             "face_detection_yunet/face_detection_yunet_2023mar.onnx")
HERE = Path(__file__).resolve().parent


def equalize(gray):
    # integer-only histogram equalisation - expr_equalize() in shared/expr_preproc does
    # the same maths bit for bit. evens out dark rooms vs bright rooms before the model
    flat = gray.reshape(-1)
    hist = np.bincount(flat, minlength=256).astype(np.int64)
    cdf = np.cumsum(hist)
    cdf_min = cdf[np.flatnonzero(hist)[0]]
    den = flat.size - cdf_min
    if den == 0:
        return gray.copy()      # one flat colour - nothing to stretch
    lut = np.maximum((cdf - cdf_min) * 255 + den // 2, 0) // den
    return lut.astype(np.uint8)[gray]


def decide(raw, margins, neutral):
    # neutral is the default. another class only wins if it beats neutral by its margin
    # (int8 output steps) - same rule as expr_decide() on the xiao
    best = int(np.argmax(raw))
    if best != neutral and int(raw[best]) - int(raw[neutral]) < int(margins[best]):
        return neutral
    return best


def face_detector():
    path = HERE / "models" / Path(YUNET_URL).name
    if not path.exists():
        path.parent.mkdir(exist_ok=True)
        urllib.request.urlretrieve(YUNET_URL, path)
    return cv2.FaceDetectorYN.create(str(path), "", (320, 320), 0.8)


def crop_face(detector, bgr):
    """(96x96 grey crop, box) or (None, None). raw crop - equalize() comes after"""
    h, w = bgr.shape[:2]
    detector.setInputSize((w, h))
    _, faces = detector.detect(bgr)
    if faces is None or len(faces) == 0:
        return None, None
    # several faces -> biggest wins, assumes the user is closest to the camera
    x, y, fw, fh = (int(v) for v in max(faces, key=lambda f: f[2] * f[3])[:4])
    if min(fw, fh) < 60:
        return None, None
    side = int(max(fw, fh) * (1 + 2 * FACE_MARGIN))
    cx, cy = x + fw // 2, y + fh // 2
    x0, y0 = max(0, cx - side // 2), max(0, cy - side // 2)
    gray = cv2.cvtColor(bgr, cv2.COLOR_BGR2GRAY)
    crop = cv2.resize(gray[y0:y0 + side, x0:x0 + side], (CROP_SIZE, CROP_SIZE),
                      interpolation=cv2.INTER_AREA)
    return crop, (x, y, fw, fh)


MARGIN_RE = r"(#define EXPR_MARGIN_{}\s+)\((-?\d+)\)"


def read_margins(header, classes):
    text = Path(header).read_text()
    out = []
    for c in classes:
        m = re.search(MARGIN_RE.format(c.upper()), text)
        out.append(int(m.group(2)) if m else 0)
    return out


def write_margins(header, classes, margins):
    path = Path(header)
    text = path.read_text()
    for c, v in zip(classes, margins):
        text, n = re.subn(MARGIN_RE.format(c.upper()), lambda m: f"{m.group(1)}({int(v)})", text)
        if n != 1:
            raise ValueError(f"EXPR_MARGIN_{c.upper()} not in {path.name} - re-run section 6")
    path.write_text(text)


class LivePredictor:
    def __init__(self, export_dir, classes):
        warnings.filterwarnings("ignore", message=".*tf.lite.Interpreter is deprecated.*")
        try:
            from ai_edge_litert.interpreter import Interpreter
        except ImportError:     # tf.lite.Interpreter still works on tf 2.21
            import tensorflow as tf
            Interpreter = tf.lite.Interpreter
        self.classes = list(classes)
        self.neutral = self.classes.index("neutral")
        self.header = Path(export_dir) / "expression_model_data.h"
        self.interp = Interpreter(model_path=str(Path(export_dir) / "expression_model.tflite"))
        self.interp.allocate_tensors()
        self.inp = self.interp.get_input_details()[0]
        self.out = self.interp.get_output_details()[0]
        self.margins = read_margins(self.header, self.classes)
        self.detector = face_detector()

    def save_margins(self, margins):
        self.margins = [int(v) for v in margins]
        self.margins[self.neutral] = 0
        write_margins(self.header, self.classes, self.margins)

    def predict(self, jpeg, margins=None):
        margins = self.margins if margins is None else margins
        img = cv2.imdecode(np.frombuffer(jpeg, np.uint8), cv2.IMREAD_COLOR)
        if img is None:
            return {"face": False, "margins": self.margins}
        crop, box = crop_face(self.detector, img)
        if crop is None:
            return {"face": False, "margins": self.margins}
        crop = equalize(crop)
        q = (crop.astype(np.int16) - 128).astype(np.int8)[None, ..., None]
        t0 = time.perf_counter()
        self.interp.set_tensor(self.inp["index"], q)
        self.interp.invoke()
        raw = self.interp.get_tensor(self.out["index"])[0]
        ms = (time.perf_counter() - t0) * 1000
        # display only - the decision is the integer rule in decide()
        scale, zero = self.out["quantization"]
        logits = (raw.astype(np.float32) - zero) * scale
        probs = np.exp(logits - logits.max())
        probs /= probs.sum()
        h, w = img.shape[:2]
        return {"face": True, "label": self.classes[decide(raw, margins, self.neutral)],
                "crop": base64.b64encode(cv2.imencode(".png", crop)[1].tobytes()).decode(),
                "margins": [int(m) for m in margins],
                "scores": [round(float(p) * 100) for p in probs],
                "raw": [int(v) for v in raw], "box": list(box), "size": [w, h],
                "ms": round(ms, 1)}
