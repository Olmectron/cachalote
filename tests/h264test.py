# h264test.py FILE.mp4 OUT [COUNT]: what tests/h264test.cpp made of a film, against OpenCV's. They go from its colours to ours by rounding, so what's told is how far apart they are
import sys

import cv2
import numpy as np
film = cv2.VideoCapture(sys.argv[1], cv2.CAP_FFMPEG)
ours = open(sys.argv[2], 'rb')
worst = 0
for k in range(int(sys.argv[3]) if len(sys.argv) > 3 else 1 << 30):
    ok, a = film.read()
    if not ok: break
    h, w = a.shape[:2]
    H = (h + 15) & ~15; W = (w + 15) & ~15
    d = np.frombuffer(ours.read(W * H * 3 // 2), np.uint8)
    if len(d) < W * H * 3 // 2: print('ours has', k); break
    y = d[:W * H].reshape(H, W)[:h, :w].astype(np.float32)
    # the lights alone: from their picture back, by what it was made with
    b, g, r = [a[..., n].astype(np.float32) for n in range(3)]
    grey = 16 + (65.481 * r + 128.553 * g + 24.966 * b) / 255
    inside = (a > 1).all(2) & (a < 254).all(2)
    off = np.abs(grey - y)[inside]
    m = float(off.max()) if len(off) else 0.; far = int((off > 3).sum())
    worst = max(worst, m)
    if far or k % 100 == 0: print('%4d: mean %.3f, most %.1f, %d points off' % (k, off.mean() if len(off) else 0, m, far))
    if far > 2000: break
print('worst', worst)
