#!/usr/bin/env python3
"""LOCKINA Plan A: collect expression photos from the XIAO camera.

Runs on the laptop, not on either board. It pulls photos from the XIAO's
existing /capture page (xiao/src/web.c), so the training images come from
the same camera the model will run on.

Two steps:

  1. capture  Guided bursts per expression. Raw JPEGs are saved per
              session (one session = one lighting / place / time of day).
  2. prepare  Finds the face in every raw photo, crops it square, converts
              it to 96x96 grayscale and writes manifest.csv for training.

Examples (PowerShell or macOS terminal):

  python tools/expression/capture_faces.py capture --xiao 192.168.1.50 --session desk_day
  python tools/expression/capture_faces.py capture --webcam 0 --session test   # dry run
  python tools/expression/capture_faces.py prepare

Data handling (Week 6 NFR12 / Section 6.6): photos are saved OUTSIDE the
repository by default (../lockina_expression_data), are never committed,
and are deleted after the Plan A evaluation.

Needs: pip install opencv-python numpy  (OpenCV 4.8 or newer)
"""
import argparse
import csv
import os
import sys
import time
import urllib.request

import cv2
import numpy as np

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
DEFAULT_DATA = os.path.abspath(os.path.join(REPO_ROOT, "..", "lockina_expression_data"))
DEFAULT_CLASSES = ["happy", "sad", "frown", "neutral"]
CROP_SIZE = 96
YUNET_NAME = "face_detection_yunet_2023mar.onnx"
YUNET_URL = ("https://github.com/opencv/opencv_zoo/raw/main/models/"
             "face_detection_yunet/" + YUNET_NAME)

PROMPTS = {
    "happy": "Smile (vary: small smile, big smile, teeth / no teeth)",
    "sad": "Sad face (corners of the mouth down, eyes soft)",
    "frown": "Frown (brows pulled together and down)",
    "neutral": "Neutral, relaxed, like you are reading or studying",
}


# ---------------------------------------------------------------- sources

class XiaoSource:
    """One fresh JPEG per call from http://<ip>/capture."""

    def __init__(self, host, timeout_s):
        self.url = "http://%s/capture" % host
        self.timeout_s = timeout_s

    def read(self):
        """Return (jpeg_bytes, bgr_image) or (None, None) on failure."""
        try:
            with urllib.request.urlopen(self.url, timeout=self.timeout_s) as r:
                data = r.read()
        except OSError as err:
            print("  capture failed: %s" % err)
            return None, None
        img = cv2.imdecode(np.frombuffer(data, np.uint8), cv2.IMREAD_COLOR)
        return (data, img) if img is not None else (None, None)

    def close(self):
        pass


class WebcamSource:
    """Laptop webcam, only for testing the script (different camera)."""

    def __init__(self, index):
        self.cap = cv2.VideoCapture(index)
        if not self.cap.isOpened():
            sys.exit("Could not open webcam %d" % index)

    def read(self):
        ok, img = self.cap.read()
        if not ok:
            return None, None
        ok, buf = cv2.imencode(".jpg", img, [cv2.IMWRITE_JPEG_QUALITY, 90])
        return (buf.tobytes(), img) if ok else (None, None)

    def close(self):
        self.cap.release()


# ---------------------------------------------------------------- helpers

class FaceDetector:
    """OpenCV YuNet face detector (works on OpenCV 4.8+ and 5.x).

    The 230 KB model is downloaded once into tools/expression/models/
    (gitignored). Only used on the laptop, never on the boards.
    """

    def __init__(self):
        path = os.path.join(os.path.dirname(__file__), "models", YUNET_NAME)
        if not os.path.isfile(path):
            print("Downloading face detector to %s" % path)
            os.makedirs(os.path.dirname(path), exist_ok=True)
            urllib.request.urlretrieve(YUNET_URL, path)
        self.net = cv2.FaceDetectorYN.create(path, "", (320, 320), 0.8)

    def largest(self, bgr):
        """Return the biggest face box (x, y, w, h) or None."""
        h, w = bgr.shape[:2]
        self.net.setInputSize((w, h))
        _, faces = self.net.detect(bgr)
        if faces is None or len(faces) == 0:
            return None
        best = max(faces, key=lambda f: f[2] * f[3])
        if best[2] < 60 or best[3] < 60:
            return None
        return tuple(int(v) for v in best[:4])


def load_face_detector():
    return FaceDetector()


def largest_face(detector, bgr):
    return detector.largest(bgr)


def square_crop(gray, box, margin=0.20):
    """Square crop around the face with a margin, clamped to the image."""
    x, y, w, h = box
    side = int(max(w, h) * (1.0 + 2.0 * margin))
    cx, cy = x + w // 2, y + h // 2
    x0 = max(0, cx - side // 2)
    y0 = max(0, cy - side // 2)
    x1 = min(gray.shape[1], x0 + side)
    y1 = min(gray.shape[0], y0 + side)
    crop = gray[y0:y1, x0:x1]
    return cv2.resize(crop, (CROP_SIZE, CROP_SIZE), interpolation=cv2.INTER_AREA)


def show(img, lines, box=None):
    view = img.copy()
    if box is not None:
        x, y, w, h = box
        cv2.rectangle(view, (x, y), (x + w, y + h), (0, 255, 0), 2)
    for i, text in enumerate(lines):
        cv2.putText(view, text, (10, 28 + 26 * i), cv2.FONT_HERSHEY_SIMPLEX,
                    0.65, (0, 0, 0), 4, cv2.LINE_AA)
        cv2.putText(view, text, (10, 28 + 26 * i), cv2.FONT_HERSHEY_SIMPLEX,
                    0.65, (255, 255, 255), 1, cv2.LINE_AA)
    cv2.imshow("LOCKINA expression capture", view)
    return cv2.waitKey(1) & 0xFF


def count_existing(folder):
    if not os.path.isdir(folder):
        return 0
    return len([f for f in os.listdir(folder) if f.endswith(".jpg")])


# ---------------------------------------------------------------- capture

def cmd_capture(args):
    src = XiaoSource(args.xiao, args.timeout) if args.xiao else WebcamSource(args.webcam)
    if not args.xiao:
        print("WARNING: webcam mode is for testing only. Train on XIAO photos.")
    detector = load_face_detector()
    classes = args.classes.split(",")

    try:
        for label in classes:
            folder = os.path.join(args.data, "raw", args.session, label)
            os.makedirs(folder, exist_ok=True)
            start_n = count_existing(folder)
            prompt = PROMPTS.get(label, label)

            # Wait for SPACE (start), S (skip this class) or Q (quit).
            while True:
                _, img = src.read()
                if img is None:
                    time.sleep(0.5)
                    continue
                box = largest_face(detector, img)
                key = show(img, ["Class: %s  (%d saved)" % (label, start_n), prompt,
                                 "SPACE start  S skip  Q quit",
                                 "face OK" if box is not None else "NO FACE"], box)
                if key == ord(" "):
                    break
                if key in (ord("s"), ord("S")):
                    label = None
                    break
                if key in (ord("q"), ord("Q")):
                    return
            if label is None:
                continue

            for c in range(3, 0, -1):          # 3 s countdown
                t_end = time.time() + 1.0
                while time.time() < t_end:
                    _, img = src.read()
                    if img is not None:
                        show(img, ["%s in %d..." % (label, c), prompt])

            saved, no_face = 0, 0
            while saved < args.count:
                t0 = time.time()
                jpeg, img = src.read()
                if img is None:
                    continue
                box = largest_face(detector, img)
                if box is None:
                    no_face += 1          # do not save frames without a face
                else:
                    name = "%s_%s_%04d.jpg" % (args.session, label, start_n + saved)
                    with open(os.path.join(folder, name), "wb") as f:
                        f.write(jpeg)
                    saved += 1
                key = show(img, ["%s: %d / %d" % (label, saved, args.count), prompt,
                                 "Move a little: tilt, turn, closer/further",
                                 "Q stop this class"], box)
                if key in (ord("q"), ord("Q")):
                    break
                wait = args.interval - (time.time() - t0)
                if wait > 0:
                    time.sleep(wait)
            print("%-8s saved %d (skipped %d frames with no face)" % (label, saved, no_face))
    finally:
        src.close()
        cv2.destroyAllWindows()
    print("Raw photos are in %s" % os.path.join(args.data, "raw", args.session))


# ---------------------------------------------------------------- prepare

def cmd_prepare(args):
    detector = load_face_detector()
    raw_root = os.path.join(args.data, "raw")
    out_root = os.path.join(args.data, "faces%d" % CROP_SIZE)
    rows, missed = [], 0
    for session in sorted(os.listdir(raw_root)):
        for label in sorted(os.listdir(os.path.join(raw_root, session))):
            folder = os.path.join(raw_root, session, label)
            if not os.path.isdir(folder):
                continue
            out_dir = os.path.join(out_root, session, label)
            os.makedirs(out_dir, exist_ok=True)
            for name in sorted(os.listdir(folder)):
                if not name.endswith(".jpg"):
                    continue
                bgr = cv2.imread(os.path.join(folder, name), cv2.IMREAD_COLOR)
                box = largest_face(detector, bgr) if bgr is not None else None
                if box is None:
                    missed += 1
                    continue
                out_name = name[:-4] + ".png"
                gray = cv2.cvtColor(bgr, cv2.COLOR_BGR2GRAY)
                cv2.imwrite(os.path.join(out_dir, out_name), square_crop(gray, box))
                rows.append([os.path.join(session, label, out_name), label, session])
    manifest = os.path.join(out_root, "manifest.csv")
    with open(manifest, "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["path", "label", "session"])
        w.writerows(rows)

    print("%d face crops written, %d photos without a face skipped" % (len(rows), missed))
    counts = {}
    for _, label, session in rows:
        counts.setdefault(label, {}).setdefault(session, 0)
        counts[label][session] += 1
    for label in sorted(counts):
        per = ", ".join("%s=%d" % kv for kv in sorted(counts[label].items()))
        print("  %-8s %4d  (%s)" % (label, sum(counts[label].values()), per))
    print("Manifest: %s" % manifest)


def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--data", default=DEFAULT_DATA,
                   help="dataset folder, outside the repo (default %(default)s)")
    sub = p.add_subparsers(dest="cmd", required=True)

    c = sub.add_parser("capture", help="guided photo bursts")
    g = c.add_mutually_exclusive_group(required=True)
    g.add_argument("--xiao", help="XIAO IP address (printed on its console)")
    g.add_argument("--webcam", type=int, help="laptop webcam index, test only")
    c.add_argument("--session", required=True,
                   help="name for this lighting/place, e.g. desk_day, desk_night")
    c.add_argument("--classes", default=",".join(DEFAULT_CLASSES))
    c.add_argument("--count", type=int, default=60, help="photos per class (default 60)")
    c.add_argument("--interval", type=float, default=0.4,
                   help="seconds between photos (default 0.4)")
    c.add_argument("--timeout", type=float, default=3.0)
    c.set_defaults(func=cmd_capture)

    r = sub.add_parser("prepare", help="crop faces to 96x96 grayscale + manifest")
    r.set_defaults(func=cmd_prepare)

    args = p.parse_args()
    if os.path.abspath(args.data).startswith(REPO_ROOT + os.sep):
        sys.exit("Keep face photos outside the repository (--data).")
    args.func(args)


if __name__ == "__main__":
    main()
