import argparse
import threading
import time
import urllib.request

import cv2
import numpy as np


class MjpegReader:
    """Reads the multipart MJPEG stream in a background thread and keeps only
    the newest frame, so processing never falls behind (low latency)."""

    def __init__(self, url):
        self.url = url
        self.frame = None
        self.frame_id = 0
        self.running = True
        self.lock = threading.Lock()
        threading.Thread(target=self._run, daemon=True).start()

    def _run(self):
        while self.running:
            try:
                with urllib.request.urlopen(self.url, timeout=5) as stream:
                    print("Connected to", self.url)
                    self._read_parts(stream)
            except Exception as e:
                print("Stream error:", e, "- reconnecting in 2 s")
                time.sleep(2)

    def _read_parts(self, stream):
        while self.running:
            # Part headers: "--boundary", "Content-Type: ...", "Content-Length: N", ""
            length = None
            while True:
                line = stream.readline()
                if not line:
                    raise ConnectionError("stream closed")
                line = line.strip()
                if line.lower().startswith(b"content-length:"):
                    length = int(line.split(b":")[1])
                elif line == b"" and length is not None:
                    break
            jpg = stream.read(length)
            img = cv2.imdecode(np.frombuffer(jpg, np.uint8), cv2.IMREAD_COLOR)
            if img is not None:
                with self.lock:
                    self.frame = img
                    self.frame_id += 1

    def read(self):
        with self.lock:
            return self.frame_id, (None if self.frame is None else self.frame.copy())

    def stop(self):
        self.running = False


def nothing(_):
    pass


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--url", default="http://192.168.4.1:81/stream")
    args = ap.parse_args()

    cam = MjpegReader(args.url)

    win = "ESP32-CAM vision"
    cv2.namedWindow(win, cv2.WINDOW_NORMAL)
    cv2.createTrackbar("Canny low", win, 50, 255, nothing)
    cv2.createTrackbar("Canny high", win, 150, 255, nothing)
    cv2.createTrackbar("Blur", win, 2, 10, nothing)          # kernel = 2*value+1
    cv2.createTrackbar("Min area", win, 500, 20000, nothing)  # ignore tiny contours

    modes = ["contours", "edges", "side-by-side"]
    mode = 2
    last_id, t0, n = -1, time.time(), 0
    fps = 0.0

    while True:
        fid, frame = cam.read()
        if frame is None or fid == last_id:
            if cv2.waitKey(5) & 0xFF in (ord("q"), 27):
                break
            continue
        last_id = fid

        low = cv2.getTrackbarPos("Canny low", win)
        high = cv2.getTrackbarPos("Canny high", win)
        k = cv2.getTrackbarPos("Blur", win) * 2 + 1
        min_area = cv2.getTrackbarPos("Min area", win)

        # --- edge detection ---
        gray = cv2.cvtColor(frame, cv2.COLOR_BGR2GRAY)
        gray = cv2.GaussianBlur(gray, (k, k), 0)
        edges = cv2.Canny(gray, low, high)

        # --- contour detection (on the edge map, slightly thickened to close gaps) ---
        closed = cv2.dilate(edges, np.ones((3, 3), np.uint8), iterations=1)
        contours, _ = cv2.findContours(closed, cv2.RETR_EXTERNAL, cv2.CHAIN_APPROX_SIMPLE)
        contours = [c for c in contours if cv2.contourArea(c) >= min_area]

        overlay = frame.copy()
        cv2.drawContours(overlay, contours, -1, (0, 255, 0), 2)
        for c in contours:
            x, y, w, h = cv2.boundingRect(c)
            cv2.rectangle(overlay, (x, y), (x + w, y + h), (255, 0, 0), 1)

        # fps
        n += 1
        if time.time() - t0 >= 1:
            fps, n, t0 = n / (time.time() - t0), 0, time.time()
        cv2.putText(overlay, f"{fps:.1f} fps  {len(contours)} contours  [{modes[mode]}]",
                    (10, 25), cv2.FONT_HERSHEY_SIMPLEX, 0.6, (0, 255, 255), 2)

        edges_bgr = cv2.cvtColor(edges, cv2.COLOR_GRAY2BGR)
        if mode == 0:
            view = overlay
        elif mode == 1:
            view = edges_bgr
        else:
            view = np.hstack([overlay, edges_bgr])
        cv2.imshow(win, view)

        key = cv2.waitKey(1) & 0xFF
        if key in (ord("q"), 27):
            break
        if key == ord("m"):
            mode = (mode + 1) % len(modes)
        if key == ord("s"):
            stamp = time.strftime("%Y%m%d_%H%M%S")
            cv2.imwrite(f"frame_{stamp}.jpg", frame)
            cv2.imwrite(f"edges_{stamp}.png", edges)
            cv2.imwrite(f"contours_{stamp}.jpg", overlay)
            print("Saved", stamp)

    cam.stop()
    cv2.destroyAllWindows()


if __name__ == "__main__":
    main()
