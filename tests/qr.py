# What tests/qr.cpp made, read by OpenCV: python tests/qr.py FOLDER
import os, sys, cv2
d, good, bad = sys.argv[1], 0, []
for n in sorted(os.listdir(d)):
    if not n.endswith('.pgm'): continue
    im, want = cv2.imread(os.path.join(d, n), 0), open(os.path.join(d, n[:-4] + '.txt'), 'rb').read().decode()
    for scale in (1, 1.5, 2, .75):  # (its finder misses some sizes)
        got = cv2.QRCodeDetector().detectAndDecode(cv2.resize(im, None, fx=scale, fy=scale, interpolation=cv2.INTER_AREA if scale < 1 else cv2.INTER_NEAREST))[0]
        if got == want: break
    if got == want: good += 1
    else: bad.append(n + (': nothing' if not got else ': another text'))
print('qr: %d of %d' % (good, good + len(bad)), bad)
