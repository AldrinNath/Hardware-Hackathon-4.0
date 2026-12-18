"""
CIRCULAR vs RECTANGULAR using FastSAM segmentation + shape geometry.

FastSAM (a pre-trained "segment anything" model) cuts the image into object
masks. Each mask is scored with the same geometry as shape_classifier.py
(fill / corners / ellipse fit); the most object-like mask is the target.

Setup (once):  pip install ultralytics      (FastSAM-s.pt, ~23 MB, downloads on first run)

Run (laptop on the ESP32-CAM Wi-Fi, browser stream tab closed):
    python shape_sam.py
    python shape_sam.py --rotate180
    python shape_sam.py --image photo.jpg

Mouse:  LEFT-CLICK an object to lock onto it (it follows the mask under that point)
        RIGHT-CLICK to go back to automatic target choice
Keys:   d = show all FastSAM masks,  s = save frame,  q / Esc = quit
"""

import argparse
import math
import time

import cv2
import numpy as np
import torch
from ultralytics import FastSAM

from cam_vision import MjpegReader
from shape_classifier import (CLASS_COLOR, SMOOTHING, UNKNOWN, decide, draw_panel,
                              draw_view, features, rank, score)

MODEL_FILE = "FastSAM-s.pt"   # FastSAM-x.pt is bigger/more accurate (~140 MB) if needed
IMG_SIZE   = 640               # inference size; 480 is faster, 1024 finer
CONF       = 0.4               # mask confidence threshold
MIN_AREA_FRACTION = 0.01       # ignore masks smaller than 1% of the frame


def masks_to_contours(result, h, w):
    """FastSAM result -> list of (largest outer contour, mask area) per mask."""
    if result.masks is None:
        return []
    out = []
    data = result.masks.data
    if data.shape[1:] != (h, w):          # safety: resize masks to frame size if needed
        data = torch.nn.functional.interpolate(data[None].float(), size=(h, w), mode="nearest")[0]
    for m in (data > 0.5).cpu().numpy().astype(np.uint8):
        area = int(m.sum())
        if area < MIN_AREA_FRACTION * h * w:
            continue
        cs, _ = cv2.findContours(m, cv2.RETR_EXTERNAL, cv2.CHAIN_APPROX_NONE)
        if cs:
            c = max(cs, key=cv2.contourArea)
            if len(c) >= 5:
                out.append((c, area))
    return out


def touches_edge(c, w, h, pad=3):
    x, y, cw, ch = cv2.boundingRect(c)
    return x <= pad or y <= pad or x + cw >= w - pad or y + ch >= h - pad


def pick_target(contours, w, h, click=None):
    """Return (target, others, info). With a click, take the smallest mask under it."""
    if click is not None:
        hits = [(a, c) for c, a in contours if cv2.pointPolygonTest(c, click, False) >= 0]
        if hits:
            hits.sort(key=lambda t: t[0])
            target = hits[0][1]
            _, sol = rank(target, w, h)
            others = [c for c, _ in contours if c is not target][:5]
            return target, others, {"source": "click", "pick": 1.0, "solidity": sol,
                                    "candidates": len(contours)}
    ranked = []
    for c, _ in contours:
        if touches_edge(c, w, h):
            continue                       # background / walls / object cut off by the frame
        r, sol = rank(c, w, h)
        if r > 0:
            ranked.append((r, sol, c))
    ranked.sort(key=lambda t: -t[0])
    if not ranked:
        return None, [c for c, _ in contours][:5], {"candidates": len(contours)}
    r, sol, target = ranked[0]
    return target, [t[2] for t in ranked[1:6]], {"source": "FastSAM", "pick": r, "solidity": sol,
                                                 "candidates": len(contours)}


def all_masks_view(frame, contours):
    out = frame.copy()
    rng = np.random.default_rng(3)
    for c, _ in contours:
        col = tuple(int(v) for v in rng.integers(60, 255, 3))
        layer = out.copy()
        cv2.drawContours(layer, [c], -1, col, -1)
        out = cv2.addWeighted(layer, 0.35, out, 0.65, 0)
        cv2.drawContours(out, [c], -1, col, 2)
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--url", default="http://192.168.4.1:81/stream")
    ap.add_argument("--image", help="classify a saved image instead of the stream")
    ap.add_argument("--rotate180", action="store_true")
    ap.add_argument("--model", default=MODEL_FILE)
    args = ap.parse_args()

    device = 0 if torch.cuda.is_available() else "cpu"
    print("Loading", args.model, "on", "GPU" if device == 0 else "CPU")
    model = FastSAM(args.model)

    win = "Shape classifier (FastSAM)"
    cv2.namedWindow(win, cv2.WINDOW_NORMAL)
    state = {"click": None}

    def on_mouse(event, x, y, flags, _):
        if event == cv2.EVENT_LBUTTONDOWN:
            state["click"] = (float(x), float(y))   # OpenCV gives image pixels
        elif event == cv2.EVENT_RBUTTONDOWN:
            state["click"] = None
    cv2.setMouseCallback(win, on_mouse)

    cam = None if args.image else MjpegReader(args.url)
    still = cv2.imread(args.image) if args.image else None
    if args.image and still is None:
        raise SystemExit(f"Cannot read {args.image}")

    rect_s = circ_s = 0.0
    show_all, last_id = False, -1
    fps, n, t0 = 0.0, 0, time.time()

    while True:
        if cam:
            fid, frame = cam.read()
            if frame is None or fid == last_id:
                if (cv2.waitKey(5) & 0xFF) in (ord("q"), 27):
                    break
                continue
            last_id = fid
        else:
            frame = still.copy()
        if args.rotate180:
            frame = cv2.rotate(frame, cv2.ROTATE_180)
        h, w = frame.shape[:2]

        result = model(frame, device=device, retina_masks=True, imgsz=IMG_SIZE,
                       conf=CONF, iou=0.9, verbose=False)[0]
        contours = masks_to_contours(result, h, w)
        target, others, info = pick_target(contours, w, h, state["click"])

        f = features(target) if target is not None else None
        r, c, matches = score(f) if f else (0.0, 0.0, {})
        rect_s += SMOOTHING * (r - rect_s)
        circ_s += SMOOTHING * (c - circ_s)
        label = decide(rect_s, circ_s) if f else UNKNOWN

        n += 1
        if time.time() - t0 >= 1:
            fps, n, t0 = n / (time.time() - t0), 0, time.time()

        view = all_masks_view(frame, contours) if show_all else draw_view(frame, target, others, label)
        if state["click"] is not None:
            cv2.drawMarker(view, tuple(int(v) for v in state["click"]), (255, 0, 255),
                           cv2.MARKER_TILTED_CROSS, 18, 2)
        panel = draw_panel(view.shape[0], label, f, matches, rect_s, circ_s, fps, info)
        if panel.shape[0] > view.shape[0]:
            view = cv2.copyMakeBorder(view, 0, panel.shape[0] - view.shape[0], 0, 0, cv2.BORDER_CONSTANT)
        cv2.imshow(win, np.hstack([view, panel]))

        key = cv2.waitKey(1 if cam else 30) & 0xFF
        if key in (ord("q"), 27):
            break
        if key == ord("d"):
            show_all = not show_all
        if key == ord("s"):
            name = time.strftime("shape_%Y%m%d_%H%M%S.jpg")
            cv2.imwrite(name, frame)
            print("Saved", name)

    if cam:
        cam.stop()
    cv2.destroyAllWindows()


if __name__ == "__main__":
    main()
