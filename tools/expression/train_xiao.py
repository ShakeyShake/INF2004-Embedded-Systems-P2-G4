#!/usr/bin/env python3
"""retrain the expression model with crops from the xiao itself. laptop only.

the laptop-webcam model never fired on the robot: its camera films from below,
dimmer, softer. every xiao face scored neutral (xiao_expr3.log, 102 crops,
device == tflite to +/-1, so the model was the problem, not the port).

    python3 tools/expression/train_xiao.py LAPTOP_CROPS.npz logs/xiao_happy.log \
        logs/xiao_neutral.log logs/xiao_upset.log [more xiao_<label>.log ...]

laptop crops: 96x96 raw grey faces + labels (np.savez X=, y=), cut from
../lockina_expression_data the same way as section 3 of the notebook.
pass `none` instead to train on xiao crops only (capture_xiao.py records them).
xiao logs: CROP lines from EXPR_DUMP_CROPS 1, label from the file name.
test set = 20% of the xiao crops - the camera that matters.
writes export/expression_model.tflite + the margins in expression_model_data.h,
then run export_c_net.py for the C version the xiao uses.
"""
import re
import sys
from pathlib import Path

import numpy as np
import tensorflow as tf

sys.path.insert(0, str(Path(__file__).resolve().parent))
from expression_core import CROP_SIZE, decide, equalize, write_margins  # noqa: E402

HERE = Path(__file__).resolve().parent
CLASSES = ["happy", "neutral", "upset"]
NEUTRAL = 1
SEED = 42
XIAO_REPEAT = 4          # xiao crops are few but they're the deployment camera
RECALL_FLOOR = {"happy": 0.80, "upset": 0.70}
N_PIX = CROP_SIZE * CROP_SIZE
EPOCHS = 80


def xiao_crops(log):
    label = re.search(r"(happy|neutral|upset)", Path(log).name)
    if not label:
        sys.exit(f"{log}: name it xiao_<happy|neutral|upset>*.log")
    out, seen = [], []
    for line in Path(log).read_text(errors="replace").splitlines():
        p = line.split()
        if len(p) == 3 and p[0] == "CROP" and len(p[2]) == N_PIX * 2:
            out.append(np.frombuffer(bytes.fromhex(p[2]), np.uint8).reshape(CROP_SIZE, CROP_SIZE))
            seen.append(-1)
        elif line.startswith("EXPR: face=1") and seen and seen[-1] < 0 and "label=" in line:
            # what the model on the xiao called this crop when it was captured
            name = line.split("label=")[1].split()[0]
            seen[-1] = CLASSES.index(name) if name in CLASSES else -1
    return out, CLASSES.index(label.group(1)), seen


def tf_equalize(img):
    v = tf.reshape(tf.cast(tf.clip_by_value(tf.round(img), 0.0, 255.0), tf.int32), [-1])
    hist = tf.math.bincount(v, minlength=256, maxlength=256)
    cdf = tf.cumsum(hist)
    cdf_min = tf.gather(cdf, tf.reduce_min(tf.where(hist > 0)))
    den = N_PIX - cdf_min
    lut = tf.maximum((cdf - cdf_min) * 255 + den // 2, 0) // tf.maximum(den, 1)
    out = tf.where(den > 0, tf.gather(lut, v), v)
    return tf.cast(tf.reshape(out, [CROP_SIZE, CROP_SIZE, 1]), tf.float32)


def augment(img, label):
    img = tf.image.random_flip_left_right(img)
    img = tf.cast(img, tf.float32)
    # half the time a dim room - session 2 (evening) came out far darker than
    # session 1 and the session-1 model called most smiles upset
    img = tf.cond(tf.random.uniform([]) < 0.5,
                  lambda: img * tf.random.uniform([], 0.15, 0.6),
                  lambda: tf.image.random_contrast(tf.image.random_brightness(img, 40.0), 0.6, 1.4))
    img = img + tf.random.normal(tf.shape(img), stddev=tf.random.uniform([], 0.0, 5.0))
    img = tf.cast(tf.clip_by_value(img, 0.0, 255.0), tf.uint8)
    img = tf.image.random_jpeg_quality(img, 40, 95)
    img = tf.cast(img, tf.float32)
    # esp-dl face boxes jitter frame to frame - zoom + shift
    size = tf.random.uniform([], 86, 110, tf.int32)
    img = tf.image.resize(img, [size, size])
    img = tf.image.resize_with_crop_or_pad(img, 106, 106)
    img = tf.image.random_crop(img, [CROP_SIZE, CROP_SIZE, 1])
    img = tf.cond(tf.random.uniform([]) < 0.4,
                  lambda: tf.image.resize(tf.image.resize(img, [48, 48]), [CROP_SIZE, CROP_SIZE]),
                  lambda: img)
    return tf_equalize(img), label


def build_model():
    inp = tf.keras.Input((CROP_SIZE, CROP_SIZE, 1))
    x = tf.keras.layers.Rescaling(1.0 / 255)(inp)
    for filters in (8, 16, 32, 64):
        x = tf.keras.layers.Conv2D(filters, 3, padding="same", use_bias=False)(x)
        x = tf.keras.layers.BatchNormalization()(x)
        x = tf.keras.layers.ReLU()(x)
        x = tf.keras.layers.MaxPooling2D()(x)
    x = tf.keras.layers.GlobalAveragePooling2D()(x)
    x = tf.keras.layers.Dropout(0.3)(x)
    out = tf.keras.layers.Dense(len(CLASSES))(x)
    return tf.keras.Model(inp, out)


def main():
    tf.keras.utils.set_random_seed(SEED)
    rng = np.random.default_rng(SEED)
    if sys.argv[1] == "none":
        # xiao crops only - e.g. retraining at the demo location
        lx = np.zeros((0, CROP_SIZE, CROP_SIZE), np.uint8)
        ly = np.zeros(0, np.int64)
    else:
        lap = np.load(sys.argv[1])
        lx, ly = lap["X"], lap["y"]
    xx, xy, xs, src = [], [], [], []
    for k, log in enumerate(sys.argv[2:]):
        crops, label, seen = xiao_crops(log)
        print(f"{log}: {len(crops)} {CLASSES[label]} crops")
        xx += crops
        xy += [label] * len(crops)
        xs += seen
        src += [k] * len(crops)
    xx, xy, xs, src = np.array(xx), np.array(xy), np.array(xs), np.array(src)

    test = np.zeros(len(xy), bool)
    for k in range(len(sys.argv) - 2):
        idx = np.flatnonzero(src == k)
        # last 20% of each log, not random - burst frames next to each other are
        # near twins. per log, so every scenario (e.g. camera / laptop) is tested
        test[idx[int(len(idx) * 0.8):]] = True
    tr_x = np.concatenate([lx] + [xx[~test]] * XIAO_REPEAT)[..., None]
    tr_y = np.concatenate([ly] + [xy[~test]] * XIAO_REPEAT)
    te_x = np.stack([equalize(x) for x in xx[test]])[..., None]
    te_y = xy[test]
    print(f"train {len(tr_y)} (laptop {len(ly)}, xiao {np.sum(~test)} x{XIAO_REPEAT})  test {len(te_y)} xiao")

    ds = (tf.data.Dataset.from_tensor_slices((tr_x, tr_y)).shuffle(len(tr_y), seed=SEED)
          .map(augment, num_parallel_calls=tf.data.AUTOTUNE).batch(32).prefetch(tf.data.AUTOTUNE))
    val = tf.data.Dataset.from_tensor_slices((te_x.astype(np.float32), te_y)).batch(64)
    model = build_model()
    model.compile(optimizer=tf.keras.optimizers.Adam(1e-3),
                  loss=tf.keras.losses.SparseCategoricalCrossentropy(from_logits=True),
                  metrics=["accuracy"])
    counts = np.bincount(tr_y, minlength=len(CLASSES))
    cw = {i: len(tr_y) / (len(CLASSES) * max(1, n)) for i, n in enumerate(counts)}
    model.fit(ds, validation_data=val, epochs=EPOCHS, class_weight=cw, verbose=2,
              callbacks=[tf.keras.callbacks.ReduceLROnPlateau("val_loss", factor=0.5, patience=10,
                                                               min_lr=1e-5),
                         tf.keras.callbacks.EarlyStopping("val_accuracy", patience=25,
                                                          restore_best_weights=True)])

    eq_train = np.stack([equalize(x[..., 0]) for x in tr_x[rng.permutation(len(tr_x))[:300]]])

    def representative():
        # one face stretched to 0..255 pins the input scale at exactly 1.0
        first = eq_train[0].astype(np.float32)
        first = (first - first.min()) * 255.0 / max(1.0, float(first.max() - first.min()))
        yield [first[None, ..., None]]
        for img in eq_train:
            yield [img[None, ..., None].astype(np.float32)]

    conv = tf.lite.TFLiteConverter.from_keras_model(model)
    conv.optimizations = [tf.lite.Optimize.DEFAULT]
    conv.representative_dataset = representative
    conv.target_spec.supported_ops = [tf.lite.OpsSet.TFLITE_BUILTINS_INT8]
    conv.inference_input_type = tf.int8
    conv.inference_output_type = tf.int8
    tfl = conv.convert()
    it = tf.lite.Interpreter(model_content=tfl)
    it.allocate_tensors()
    ind, outd = it.get_input_details()[0], it.get_output_details()[0]
    assert abs(ind["quantization"][0] - 1.0) < 1e-3 and ind["quantization"][1] == -128, \
        "input quantisation drifted - the xiao assumes gray - 128"
    raw = []
    for img in te_x[..., 0]:
        it.set_tensor(ind["index"], (img.astype(np.int16) - 128).astype(np.int8)[None, ..., None])
        it.invoke()
        raw.append(it.get_tensor(outd["index"])[0].copy())
    raw = np.array(raw)

    margins = [0, 0, 0]
    print("\n margin   happy  neutral  upset")
    for m in range(0, 97, 4):
        pred = np.array([decide(r, [m, 0, m], NEUTRAL) for r in raw])
        rec = [(pred[te_y == i] == i).mean() for i in range(len(CLASSES))]
        print(f"  {m:4d}  " + "  ".join(f"{r:6.0%}" for r in rec))
        for i, c in enumerate(CLASSES):
            if i != NEUTRAL and rec[i] >= RECALL_FLOOR[c]:
                margins[i] = m
    pred = np.array([decide(r, margins, NEUTRAL) for r in raw])
    print("\nchosen margins", dict(zip(CLASSES, margins)))
    print("xiao test, rows = made, cols = seen")
    for i, c in enumerate(CLASSES):
        row = [int(np.sum((te_y == i) & (pred == j))) for j in range(len(CLASSES))]
        print(f"  {c:8s} {row}")
    print(f"accuracy {np.mean(pred == te_y):.0%} on {len(te_y)} xiao crops")

    # the model already on the xiao, on the same test crops (its labels from the log)
    old = xs[test]
    known = old >= 0
    if known.any():
        print(f"\ncurrent xiao model on the same test crops ({int(known.sum())} with a logged label)")
        for i, c in enumerate(CLASSES):
            row = [int(np.sum(known & (te_y == i) & (old == j))) for j in range(len(CLASSES))]
            print(f"  {c:8s} {row}")
        print(f"accuracy {np.mean(old[known] == te_y[known]):.0%}  - keep the new model only if it beats this")

    (HERE / "export" / "expression_model.tflite").write_bytes(tfl)
    write_margins(HERE / "export" / "expression_model_data.h", CLASSES, margins)
    print("wrote export/expression_model.tflite and the margins - now run export_c_net.py")


if __name__ == "__main__":
    main()
