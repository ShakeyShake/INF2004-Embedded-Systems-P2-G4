"""LOCKINA Plan A helpers for the capture notebook (laptop only).

Nothing in this file runs on the Pico or the XIAO. It fetches photos from
the XIAO's /capture page (xiao/src/web.c), finds the face with OpenCV's
YuNet detector, and crops faces to the 96x96 grayscale size the model
will use on the XIAO.

Used by capture_photos.ipynb. Needs: opencv-python>=4.8, numpy.
"""
import csv
import datetime
import os
import time
import urllib.request

import cv2
import numpy as np

CLASSES = ["happy", "upset", "neutral"]
PROMPTS = {
    "happy": "Smile: small smile, big smile, teeth and no teeth",
    "upset": "Upset: frown, sad mouth, brows pulled together",
    "neutral": "Neutral: relaxed, like you are reading or studying",
}
CROP_SIZE = 96

HERE = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.abspath(os.path.join(HERE, "..", ".."))
DEFAULT_DATA = os.path.abspath(os.path.join(REPO_ROOT, "..", "lockina_expression_data"))

YUNET_NAME = "face_detection_yunet_2023mar.onnx"
YUNET_URL = ("https://github.com/opencv/opencv_zoo/raw/main/models/"
             "face_detection_yunet/" + YUNET_NAME)


class XiaoCamera:
    """One fresh JPEG per read() from http://<ip>/capture."""

    def __init__(self, host, timeout_s=3.0):
        self.url = "http://%s/capture" % host
        self.timeout_s = timeout_s

    def read(self):
        """Return (jpeg_bytes, bgr_image), or (None, None) on failure."""
        try:
            with urllib.request.urlopen(self.url, timeout=self.timeout_s) as r:
                data = r.read()
        except OSError:
            return None, None
        img = cv2.imdecode(np.frombuffer(data, np.uint8), cv2.IMREAD_COLOR)
        return (data, img) if img is not None else (None, None)

    def close(self):
        pass


class Webcam:
    """Laptop webcam: only for trying the notebook (different camera)."""

    def __init__(self, index=0):
        self.cap = cv2.VideoCapture(index)
        if not self.cap.isOpened():
            raise RuntimeError("Could not open webcam %d" % index)

    def read(self):
        ok, img = self.cap.read()
        if not ok:
            return None, None
        ok, buf = cv2.imencode(".jpg", img, [cv2.IMWRITE_JPEG_QUALITY, 90])
        return (buf.tobytes(), img) if ok else (None, None)

    def close(self):
        self.cap.release()


class FaceDetector:
    """OpenCV YuNet. The 230 KB model is downloaded once into models/."""

    def __init__(self, min_size=60):
        path = os.path.join(HERE, "models", YUNET_NAME)
        if not os.path.isfile(path):
            os.makedirs(os.path.dirname(path), exist_ok=True)
            urllib.request.urlretrieve(YUNET_URL, path)
        self.net = cv2.FaceDetectorYN.create(path, "", (320, 320), 0.8)
        self.min_size = min_size

    def largest(self, bgr):
        """Biggest face as (x, y, w, h), or None."""
        h, w = bgr.shape[:2]
        self.net.setInputSize((w, h))
        _, faces = self.net.detect(bgr)
        if faces is None or len(faces) == 0:
            return None
        best = max(faces, key=lambda f: f[2] * f[3])
        if best[2] < self.min_size or best[3] < self.min_size:
            return None
        return tuple(int(v) for v in best[:4])


def new_session_folder(data_root, name):
    """Create a fresh folder <data_root>/<name>_<date-time>/ for this run."""
    if os.path.abspath(data_root).startswith(REPO_ROOT + os.sep):
        raise ValueError("Keep face photos outside the repository (NFR12).")
    stamp = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    folder = os.path.join(data_root, "raw", "%s_%s" % (name, stamp))
    for label in CLASSES:
        os.makedirs(os.path.join(folder, label), exist_ok=True)
    return folder


def draw_preview(bgr, box, lines, width=480):
    """Preview JPEG (bytes) with the face box and status text drawn on."""
    view = bgr.copy()
    if box is not None:
        x, y, w, h = box
        cv2.rectangle(view, (x, y), (x + w, y + h), (0, 220, 0), 3)
    for i, text in enumerate(lines):
        org = (12, 34 + 32 * i)
        cv2.putText(view, text, org, cv2.FONT_HERSHEY_SIMPLEX, 0.9,
                    (0, 0, 0), 5, cv2.LINE_AA)
        cv2.putText(view, text, org, cv2.FONT_HERSHEY_SIMPLEX, 0.9,
                    (255, 255, 255), 2, cv2.LINE_AA)
    scale = width / float(view.shape[1])
    view = cv2.resize(view, (width, int(view.shape[0] * scale)))
    return cv2.imencode(".jpg", view)[1].tobytes()


def square_crop(gray, box, margin=0.20):
    """Square face crop with a margin, resized to CROP_SIZE x CROP_SIZE."""
    x, y, w, h = box
    side = int(max(w, h) * (1.0 + 2.0 * margin))
    cx, cy = x + w // 2, y + h // 2
    x0, y0 = max(0, cx - side // 2), max(0, cy - side // 2)
    x1, y1 = min(gray.shape[1], x0 + side), min(gray.shape[0], y0 + side)
    return cv2.resize(gray[y0:y1, x0:x1], (CROP_SIZE, CROP_SIZE),
                      interpolation=cv2.INTER_AREA)


def prepare_faces(data_root, detector):
    """Crop every raw photo to 96x96 grayscale and write manifest.csv.

    Returns (manifest_path, {label: {session: count}}, photos_without_face).
    """
    raw_root = os.path.join(data_root, "raw")
    out_root = os.path.join(data_root, "faces%d" % CROP_SIZE)
    rows, missed, counts = [], 0, {}
    for session in sorted(os.listdir(raw_root)):
        for label in CLASSES:
            folder = os.path.join(raw_root, session, label)
            if not os.path.isdir(folder):
                continue
            out_dir = os.path.join(out_root, session, label)
            os.makedirs(out_dir, exist_ok=True)
            for name in sorted(os.listdir(folder)):
                if not name.lower().endswith(".jpg"):
                    continue
                bgr = cv2.imread(os.path.join(folder, name), cv2.IMREAD_COLOR)
                box = detector.largest(bgr) if bgr is not None else None
                if box is None:
                    missed += 1
                    continue
                gray = cv2.cvtColor(bgr, cv2.COLOR_BGR2GRAY)
                out_name = os.path.splitext(name)[0] + ".png"
                cv2.imwrite(os.path.join(out_dir, out_name), square_crop(gray, box))
                rows.append([os.path.join(session, label, out_name), label, session])
                counts.setdefault(label, {}).setdefault(session, 0)
                counts[label][session] += 1
    manifest = os.path.join(out_root, "manifest.csv")
    with open(manifest, "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["path", "label", "session"])
        w.writerows(rows)
    return manifest, counts, missed


class CaptureApp:
    """Notebook app: live preview, one button per expression, 10/60 counter.

    A background thread keeps the preview live and runs each burst, so the
    buttons stay responsive. Photos without a face are not saved.
    """

    def __init__(self, camera, detector, folder, photos_per_class=60,
                 seconds_between=0.4, countdown_s=3):
        import ipywidgets as W   # only needed inside the notebook

        self.camera, self.detector, self.folder = camera, detector, folder
        self.n, self.gap, self.countdown_s = photos_per_class, seconds_between, countdown_s
        self.saved = {c: len(os.listdir(os.path.join(folder, c))) for c in CLASSES}
        self.request, self.stop_burst, self.running = None, False, True

        self.preview = W.Image(format="jpeg", width=480)
        self.status = W.HTML()
        self.prompt = W.HTML()
        self.bar = W.IntProgress(min=0, max=self.n, layout=W.Layout(width="480px"))
        self.totals = W.HTML()
        self.buttons = []
        for c in CLASSES:
            b = W.Button(description="Capture %s" % c, button_style="success",
                         layout=W.Layout(width="150px"))
            b.on_click(lambda _b, c=c: self._start(c))
            self.buttons.append(b)
        stop = W.Button(description="Stop burst", button_style="warning")
        stop.on_click(lambda _b: setattr(self, "stop_burst", True))
        done = W.Button(description="Finish", button_style="danger")
        done.on_click(lambda _b: self.close())
        self.ui = W.VBox([self.preview, self.status, self.prompt, self.bar,
                          W.HBox(self.buttons), W.HBox([stop, done]), self.totals])
        self._set_status("Ready. Pick an expression.")
        self._update_totals()

    # -- UI helpers
    def _set_status(self, text):
        self.status.value = "<div style='font-size:28px;font-weight:600'>%s</div>" % text

    def _update_totals(self):
        parts = ["%s: %d" % (c, self.saved[c]) for c in CLASSES]
        self.totals.value = ("<div style='font-size:15px'>Saved in this session: %s"
                             "<br>Folder: <code>%s</code></div>" % (", ".join(parts), self.folder))

    def _start(self, label):
        if self.request is None:
            self.stop_burst = False
            self.request = label

    def show(self):
        import threading
        from IPython.display import display
        display(self.ui)
        threading.Thread(target=self._loop, daemon=True).start()

    def close(self):
        self.running = False
        self.stop_burst = True
        self._set_status("Finished. Camera closed.")

    # -- worker thread
    def _frame(self, lines):
        jpeg, img = self.camera.read()
        if img is None:
            self._set_status("No picture from the camera. Check the IP / Wi-Fi.")
            time.sleep(0.5)
            return None, None, None
        box = self.detector.largest(img)
        self.preview.value = draw_preview(img, box, lines)
        return jpeg, img, box

    def _loop(self):
        while self.running:
            if self.request is None:
                _, img, box = self._frame([])
                if img is not None and self.request is None:
                    self._set_status("Face found. Pick an expression."
                                     if box is not None else "No face in view.")
                continue
            self.burst(self.request)
            self.request = None
        self.camera.close()

    def burst(self, label):
        for b in self.buttons:
            b.disabled = True
        self.prompt.value = "<div style='font-size:18px'>%s</div>" % PROMPTS[label]
        self.bar.value = 0
        t_end = time.time() + self.countdown_s
        while time.time() < t_end and not self.stop_burst:
            left = int(t_end - time.time()) + 1
            self._set_status("%s in %d..." % (label, left))
            self._frame(["%s in %d" % (label, left)])

        count = 0
        while count < self.n and not self.stop_burst and self.running:
            t0 = time.time()
            jpeg, img, box = self._frame(["%d/%d %s" % (count, self.n, label)])
            if img is not None and box is not None:
                name = "%s_%04d.jpg" % (label, self.saved[label])
                with open(os.path.join(self.folder, label, name), "wb") as f:
                    f.write(jpeg)
                self.saved[label] += 1
                count += 1
                self.bar.value = count
            self._set_status("%d/%d %s" % (count, self.n, label))
            wait = self.gap - (time.time() - t0)
            if wait > 0:
                time.sleep(wait)

        self._set_status("Done: %d/%d %s" % (count, self.n, label))
        self.prompt.value = ""
        self._update_totals()
        for b in self.buttons:
            b.disabled = False
