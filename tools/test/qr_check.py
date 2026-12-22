#!/usr/bin/env python3
"""Can a phone camera read the join QR code off the panel?

Takes a simulator screenshot of the lobby (round LED dots with dark gaps, as
on the panel) and tries to decode it with OpenCV after making it look more
like a photo: smaller (further away), blurred (out of focus), bloomed (bright
LEDs bleeding into the dark modules) and seen at an angle.

This is evidence, not proof: a real panel adds glare, moire and exposure
problems that are not modelled here.

    python3 tools/test/qr_check.py tools/sim/build/shots/01_attract_join.png

Needs: pip install opencv-python-headless numpy
"""
import sys

import cv2
import numpy as np

EXPECT = "WIFI:T:nopass;S:"


def decode(img):
    det = cv2.QRCodeDetector()
    for scale in (1, 2, 3):  # the detector likes a few pixels per module
        big = cv2.resize(img, None, fx=scale, fy=scale, interpolation=cv2.INTER_CUBIC) if scale > 1 else img
        text, _, _ = det.detectAndDecode(big)
        if text:
            return text
    return ""


def variants(src):
    h, w = src.shape[:2]
    yield "as rendered (12 px per LED)", src
    for px in (6, 4, 3, 2):
        small = cv2.resize(src, (w * px // 12, h * px // 12), interpolation=cv2.INTER_AREA)
        yield f"{px} px per LED", small
        yield f"{px} px per LED, out of focus", cv2.GaussianBlur(small, (0, 0), px * 0.45)
    for sigma in (6, 10):
        bloom = cv2.addWeighted(src, 1.0, cv2.GaussianBlur(src, (0, 0), sigma), 0.9, 0)
        yield f"bloom (sigma {sigma} px), 4 px per LED", cv2.resize(bloom, (w // 3, h // 3), interpolation=cv2.INTER_AREA)
    for skew in (0.15, 0.3):
        a = np.float32([[0, 0], [w, 0], [w, h], [0, h]])
        b = np.float32([[0, h * skew], [w, 0], [w, h], [0, h * (1 - skew)]])
        m = cv2.getPerspectiveTransform(a, b)
        warped = cv2.warpPerspective(src, m, (w, h))
        yield f"seen from the side ({int(skew * 100)}% keystone), 4 px per LED", cv2.resize(
            warped, (w // 3, h // 3), interpolation=cv2.INTER_AREA)


def main():
    src = cv2.imread(sys.argv[1])
    if src is None:
        sys.exit("cannot read " + sys.argv[1])
    ok = 0
    total = 0
    for name, img in variants(src):
        text = decode(img)
        good = text.startswith(EXPECT)
        total += 1
        ok += good
        print(f"{'ok  ' if good else 'FAIL'}  {name:48s} {text!r}")
    print(f"{ok}/{total} variants decoded")


if __name__ == "__main__":
    main()
