"""
Classify the main object in the ESP32-CAM view as CIRCULAR or RECTANGULAR.

Run (laptop on the ESP32-CAM Wi-Fi, browser stream tab closed):
    python shape_classifier.py
    python shape_classifier.py --rotate180          # if the image is upside down + mirrored
    python shape_classifier.py --image test.jpg     # try it on a saved photo

Keys:  q / Esc = quit,  d = show/hide the colour regions,  s = save frame

Sliders:
  Colours    how many colour groups the image is split into (also tries +/-2)
  Use edges  1 = also look for objects with edge detection (good on plain backgrounds)
  Canny low/high, Blur   edge-detection settings
  Min area   ignore objects smaller than this (pixels)

Display:
  * TARGET (thick outline, crosshair, tag) = the object being classified
  * thin grey outlines = the next-best candidates that were NOT picked
  * right-hand panel   = each feature, its weight, how much it adds to each class,
                         and the final (smoothed) scores

How it decides (works for tilted rectangles and circles seen at an angle):
  fill     object area / area of its tightest rotated box.  rectangle ~1.0, circle ~0.785
  corners  vertices of the simplified outline.               rectangle 4,    circle many
  ellipse  object area / area of a fitted ellipse.           circle ~1.0,    rectangle far from 1
Each feature gives a 0..1 match for both classes; the class score is the weighted sum.
"""

import argparse
import math
import time

import cv2
import numpy as np

from cam_vision import MjpegReader   # background stream reader from the edge-detection test

CIRCLE, RECT, UNKNOWN = "CIRCULAR", "RECTANGULAR", "UNKNOWN"

# ---- tuning -------------------------------------------------------------------
WEIGHTS = {"fill": 0.50, "corners": 0.15, "ellipse": 0.35}   # must add up to 1.0
MIN_SCORE  = 0.50    # winning class needs at least this score ...
MIN_MARGIN = 0.15    # ... and must beat the other class by this much, else UNKNOWN
SMOOTHING  = 0.3     # 0..1, higher = reacts faster, lower = steadier

# BGR colours
GREEN, ORANGE, GREY, WHITE, YELLOW = (0, 220, 0), (0, 165, 255), (150, 150, 150), (255, 255, 255), (0, 255, 255)
CLASS_COLOR = {RECT: GREEN, CIRCLE: ORANGE, UNKNOWN: GREY}
PANEL_W = 330


def clamp01(x):
    return max(0.0, min(1.0, x))


# ---- detection ----------------------------------------------------------------
# Objects are found two ways, and every shape found is a "candidate":
#   colour : the image is grouped into K colour regions (k-means); each connected
#            region is a candidate. Works in cluttered scenes when the object's
#            colour differs from what touches it (e.g. a blue disc held in a hand).
#   edges  : Canny outlines, closed into solid regions. Works on plain backgrounds.
# Candidates are ranked by how much they look like a clean circle or rectangle
# (solid, convex, good shape score), how big they are and how close to the centre.
# Shapes touching the frame edge are skipped (background, or object cut off).

WORK_W = 200            # colour segmentation runs on a frame this wide (speed)
MIN_SOLIDITY = 0.80     # area / convex-hull area; hands, clutter and background are lower


def _touches_edge(c, w, h, pad=2):
    x, y, cw, ch = cv2.boundingRect(c)
    return x <= pad or y <= pad or x + cw >= w - pad or y + ch >= h - pad


def _colour_candidates(frame, k):
    h, w = frame.shape[:2]
    sw, sh = WORK_W, max(1, round(WORK_W * h / w))
    scale = w / sw
    small = cv2.GaussianBlur(cv2.resize(frame, (sw, sh), interpolation=cv2.INTER_AREA), (5, 5), 0)
    lab = cv2.cvtColor(small, cv2.COLOR_BGR2LAB).reshape(-1, 3).astype(np.float32)
    cv2.setRNGSeed(1)                 # same clusters every frame -> no flicker
    _, labels, centers = cv2.kmeans(lab, k, None,
                                    (cv2.TERM_CRITERIA_EPS + cv2.TERM_CRITERIA_MAX_ITER, 10, 1.0),
                                    1, cv2.KMEANS_PP_CENTERS)
    labels = labels.reshape(sh, sw)
    kernel = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (3, 3))
    cands = []
    for i in range(k):
        m = (labels == i).astype(np.uint8) * 255
        m = cv2.morphologyEx(m, cv2.MORPH_OPEN, kernel)
        m = cv2.morphologyEx(m, cv2.MORPH_CLOSE, kernel)
        cs, _ = cv2.findContours(m, cv2.RETR_EXTERNAL, cv2.CHAIN_APPROX_NONE)
        for c in cs:
            if len(c) >= 5 and not _touches_edge(c, sw, sh, pad=1):
                cands.append(((c.astype(np.float32) * scale).astype(np.int32), "colour"))
    # debug picture: each colour region painted with its cluster colour
    seg = centers.astype(np.uint8)[labels.ravel()].reshape(sh, sw, 3)
    seg = cv2.cvtColor(seg, cv2.COLOR_LAB2BGR)
    return cands, cv2.resize(seg, (w, h), interpolation=cv2.INTER_NEAREST)


def _edge_candidates(frame, low, high, blur):
    h, w = frame.shape[:2]
    gray = cv2.GaussianBlur(cv2.cvtColor(frame, cv2.COLOR_BGR2GRAY), (blur, blur), 0)
    edges = cv2.Canny(gray, low, high)
    kernel = cv2.getStructuringElement(cv2.MORPH_ELLIPSE, (5, 5))
    mask = cv2.morphologyEx(edges, cv2.MORPH_CLOSE, kernel, iterations=2)
    mask = cv2.dilate(mask, kernel, iterations=1)
    cs, _ = cv2.findContours(mask, cv2.RETR_EXTERNAL, cv2.CHAIN_APPROX_NONE)
    return [(c, "edges") for c in cs if len(c) >= 5 and not _touches_edge(c, w, h)]


def rank(contour, w, h):
    """How likely this contour is THE object: 0..1, plus its solidity."""
    area = cv2.contourArea(contour)
    hull_area = cv2.contourArea(cv2.convexHull(contour))
    if hull_area <= 0:
        return 0.0, 0.0
    solidity = area / hull_area
    f = features(contour)
    if f is None or solidity < MIN_SOLIDITY:
        return 0.0, solidity
    r, c, _ = score(f)
    shape_q = 0.5 + 0.5 * max(r, c)                           # clean circle or rectangle?
    size = clamp01(math.sqrt(hull_area / (w * h) / 0.10))     # full credit from 10% of the frame
    x, y, cw, ch = cv2.boundingRect(contour)
    dx, dy = (x + cw / 2 - w / 2) / (w / 2), (y + ch / 2 - h / 2) / (h / 2)
    centre = 1 - 0.4 * clamp01(math.hypot(dx, dy) / 1.414)
    return shape_q * solidity ** 2 * size * centre, solidity


def find_objects(frame, low, high, blur, min_area, k_colours=6, use_edges=True):
    """Return (target contour or None, runner-up contours, debug image, info dict)."""
    h, w = frame.shape[:2]
    # several colour counts: one of them usually separates the object from what touches it
    cands = []
    for k in sorted({max(2, k_colours - 2), k_colours, k_colours + 2}):
        c, seg = _colour_candidates(frame, k)
        cands += c
        if k == k_colours:
            debug = seg
    if use_edges:
        cands += _edge_candidates(frame, low, high, blur)

    ranked = []
    for c, source in cands:
        if cv2.contourArea(cv2.convexHull(c)) < min_area:
            continue
        r, sol = rank(c, w, h)
        if r > 0:
            ranked.append((r, sol, source, c))
    ranked.sort(key=lambda t: -t[0])
    if not ranked:
        return None, [], debug, {}
    best_r, best_sol, best_src, target = ranked[0]
    others = [t[3] for t in ranked[1:6]]
    return target, others, debug, {"pick": best_r, "solidity": best_sol, "source": best_src,
                                   "candidates": len(ranked)}


# ---- classification -----------------------------------------------------------
def features(contour):
    """Measure the shape. Returns dict or None."""
    hull = cv2.convexHull(contour)          # smooths small dents from the edge detection
    area = cv2.contourArea(hull)
    peri = cv2.arcLength(hull, True)
    if area <= 0 or peri <= 0 or len(hull) < 5:
        return None
    (_, _), (rw, rh), _ = cv2.minAreaRect(hull)
    (_, _), (ea, eb), _ = cv2.fitEllipse(hull)
    ellipse_area = math.pi * ea * eb / 4
    return {
        "fill": area / (rw * rh) if rw * rh > 0 else 0,
        "corners": len(cv2.approxPolyDP(hull, 0.04 * peri, True)),
        "ellipse": area / ellipse_area if ellipse_area > 0 else 0,
    }


def feature_matches(f):
    """For each feature: (match to RECTANGULAR, match to CIRCULAR), each 0..1."""
    fill, corners, ell = f["fill"], f["corners"], f["ellipse"]
    return {
        "fill":    (clamp01(1 - abs(fill - 1.0) / 0.15),
                    clamp01(1 - abs(fill - math.pi / 4) / 0.15)),
        "corners": ({4: 1.0, 5: 0.6, 3: 0.3}.get(corners, 0.0),
                    clamp01((corners - 4) / 4)),
        "ellipse": (clamp01((abs(ell - 1.0) - 0.05) / 0.15),
                    clamp01(1 - abs(ell - 1.0) / 0.12)),
    }


def score(f):
    """Weighted class scores: (rect_score, circle_score, per-feature breakdown)."""
    m = feature_matches(f)
    rect = sum(WEIGHTS[k] * m[k][0] for k in WEIGHTS)
    circ = sum(WEIGHTS[k] * m[k][1] for k in WEIGHTS)
    return rect, circ, m


def decide(rect, circ):
    best, other, label = (rect, circ, RECT) if rect >= circ else (circ, rect, CIRCLE)
    if best >= MIN_SCORE and best - other >= MIN_MARGIN:
        return label
    return UNKNOWN


def classify(contour):
    """Convenience: (label, features, rect_score, circle_score) for one contour."""
    f = features(contour)
    if f is None:
        return UNKNOWN, {}, 0.0, 0.0
    rect, circ, _ = score(f)
    return decide(rect, circ), f, rect, circ


# ---- drawing ------------------------------------------------------------------
def draw_view(frame, target, ignored, label):
    out = frame.copy()
    cv2.drawContours(out, ignored, -1, GREY, 1)
    if target is None:
        cv2.putText(out, "no object", (10, 30), cv2.FONT_HERSHEY_SIMPLEX, 0.9, GREY, 2)
        return out

    color = CLASS_COLOR[label]
    # translucent fill so the chosen object stands out
    layer = out.copy()
    cv2.drawContours(layer, [target], -1, color, -1)
    out = cv2.addWeighted(layer, 0.25, out, 0.75, 0)
    cv2.drawContours(out, [target], -1, color, 3)

    if label == RECT:
        box = cv2.boxPoints(cv2.minAreaRect(target)).astype(int)
        cv2.drawContours(out, [box], -1, WHITE, 1)
    elif label == CIRCLE and len(target) >= 5:
        cv2.ellipse(out, cv2.fitEllipse(target), WHITE, 1)

    M = cv2.moments(target)
    if M["m00"]:
        cx, cy = int(M["m10"] / M["m00"]), int(M["m01"] / M["m00"])
        cv2.drawMarker(out, (cx, cy), color, cv2.MARKER_CROSS, 24, 2)

    x, y, w, h = cv2.boundingRect(target)
    tag = f"TARGET: {label}"
    (tw, th), _ = cv2.getTextSize(tag, cv2.FONT_HERSHEY_SIMPLEX, 0.6, 2)
    ty = y - 10 if y - 10 > th + 4 else y + h + th + 10
    cv2.rectangle(out, (x, ty - th - 6), (x + tw + 8, ty + 4), color, -1)
    cv2.putText(out, tag, (x + 4, ty), cv2.FONT_HERSHEY_SIMPLEX, 0.6, (0, 0, 0), 2)
    return out


def bar(panel, x, y, w, value, color):
    cv2.rectangle(panel, (x, y), (x + w, y + 12), (60, 60, 60), -1)
    cv2.rectangle(panel, (x, y), (x + int(w * clamp01(value)), y + 12), color, -1)


def draw_panel(height, label, f, matches, rect_s, circ_s, fps, info):
    p = np.full((max(height, 420), PANEL_W, 3), 30, np.uint8)
    put = lambda t, y, c=WHITE, s=0.5, th=1, x=12: cv2.putText(p, t, (x, y), cv2.FONT_HERSHEY_SIMPLEX, s, c, th)

    put(label if f else "NO OBJECT", 34, CLASS_COLOR[label] if f else GREY, 0.9, 2)
    put(f"{fps:.1f} fps   candidates: {info.get('candidates', 0)}", 58, GREY, 0.45)
    if "source" in info:          # only present when a target was picked
        put(f"found by {info['source']}   pick {info['pick']:.2f}   solidity {info['solidity']:.2f}", 76, GREY, 0.42)

    y = 104
    put("FINAL SCORE (smoothed)", y, YELLOW, 0.5); y += 22
    for name, val, col in (("rect", rect_s, GREEN), ("circle", circ_s, ORANGE)):
        put(name, y + 11, col, 0.5)
        bar(p, 80, y, 180, val, col)
        put(f"{val:.2f}", y + 11, WHITE, 0.45, x=268)
        y += 22
    put(f"need >= {MIN_SCORE:.2f} and lead >= {MIN_MARGIN:.2f}", y + 6, GREY, 0.4); y += 34

    put("FEATURES          rect   circle", y, YELLOW, 0.5); y += 8
    if f:
        rows = (("fill", f"{f['fill']:.2f}"), ("corners", str(f["corners"])), ("ellipse", f"{f['ellipse']:.2f}"))
        for key, shown in rows:
            y += 24
            w = WEIGHTS[key]
            r, c = matches[key]
            put(f"{key} = {shown}", y, WHITE, 0.48)
            put(f"weight {w:.2f}", y + 16, GREY, 0.4)
            bar(p, 150, y - 10, 70, r, GREEN)
            bar(p, 240, y - 10, 70, c, ORANGE)
            put(f"+{w * r:.2f}", y + 16, GREEN, 0.4, x=150)
            put(f"+{w * c:.2f}", y + 16, ORANGE, 0.4, x=240)
            y += 18
        y += 30
        put("ideal rect:   fill 1.00  corners 4  ellipse far from 1", y, GREY, 0.38); y += 16
        put("ideal circle: fill 0.79  corners 8+ ellipse 1.00", y, GREY, 0.38)
    else:
        put("no object found", y + 24, GREY, 0.45)
    return p


def nothing(_):
    pass


# ---- main loop ----------------------------------------------------------------
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--url", default="http://192.168.4.1:81/stream")
    ap.add_argument("--image", help="classify a saved image instead of the stream")
    ap.add_argument("--rotate180", action="store_true", help="turn the image the right way up")
    args = ap.parse_args()

    win = "Shape classifier"
    cv2.namedWindow(win, cv2.WINDOW_NORMAL)
    cv2.createTrackbar("Canny low", win, 40, 255, nothing)
    cv2.createTrackbar("Canny high", win, 120, 255, nothing)
    cv2.createTrackbar("Blur", win, 2, 10, nothing)
    cv2.createTrackbar("Min area", win, 2000, 50000, nothing)
    cv2.createTrackbar("Colours", win, 6, 10, nothing)
    cv2.createTrackbar("Use edges", win, 1, 1, nothing)

    cam = None if args.image else MjpegReader(args.url)
    still = cv2.imread(args.image) if args.image else None
    if args.image and still is None:
        raise SystemExit(f"Cannot read {args.image}")

    rect_s = circ_s = 0.0
    show_mask, last_id = False, -1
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

        low = cv2.getTrackbarPos("Canny low", win)
        high = cv2.getTrackbarPos("Canny high", win)
        blur = cv2.getTrackbarPos("Blur", win) * 2 + 1
        min_area = max(1, cv2.getTrackbarPos("Min area", win))

        k = max(2, cv2.getTrackbarPos("Colours", win))
        use_edges = cv2.getTrackbarPos("Use edges", win) == 1

        target, others, debug, info = find_objects(frame, low, high, blur, min_area, k, use_edges)
        f = features(target) if target is not None else None
        if f:
            r, c, matches = score(f)
        else:
            r, c, matches = 0.0, 0.0, {}
        # smooth the scores over time so the label does not flicker
        rect_s += SMOOTHING * (r - rect_s)
        circ_s += SMOOTHING * (c - circ_s)
        label = decide(rect_s, circ_s) if f else UNKNOWN

        n += 1
        if time.time() - t0 >= 1:
            fps, n, t0 = n / (time.time() - t0), 0, time.time()

        view = draw_view(frame, target, others, label)
        if show_mask:
            view = np.hstack([view, debug])
        panel = draw_panel(view.shape[0], label, f, matches, rect_s, circ_s, fps, info)
        if panel.shape[0] > view.shape[0]:
            view = cv2.copyMakeBorder(view, 0, panel.shape[0] - view.shape[0], 0, 0, cv2.BORDER_CONSTANT)
        cv2.imshow(win, np.hstack([view, panel]))

        key = cv2.waitKey(1 if cam else 30) & 0xFF
        if key in (ord("q"), 27):
            break
        if key == ord("d"):
            show_mask = not show_mask
        if key == ord("s"):
            name = time.strftime("shape_%Y%m%d_%H%M%S.jpg")
            cv2.imwrite(name, frame)
            print("Saved", name)

    if cam:
        cam.stop()
    cv2.destroyAllWindows()


if __name__ == "__main__":
    main()
