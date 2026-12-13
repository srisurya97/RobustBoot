#!/usr/bin/env python3
"""fbshot.py: screenshot a phone's Linux framebuffer over adb (works in recovery, where screencap doesn't).
Usage: fbshot.py <adb-serial> <out.png> [fbdev]
Reads geometry from sysfs (virtual_size, bits_per_pixel, stride, pan) and the visible buffer only."""
import subprocess, sys, struct, zlib

serial, out = sys.argv[1], sys.argv[2]
fb = sys.argv[3] if len(sys.argv) > 3 else "fb0"
def sh(cmd):
    return subprocess.run(["adb", "-s", serial, "exec-out", cmd], capture_output=True, check=True).stdout
info = sh(f"cd /sys/class/graphics/{fb} && cat virtual_size bits_per_pixel stride pan").decode().split()
vw, vh = map(int, info[0].split(",")); bpp = int(info[1]); stride = int(info[2]); px, py = map(int, info[3].split(","))
w = vw; h = vh if vh < 2 * vw else vh // 2           # double-buffered: one screen is half the virtual height
assert bpp == 32, f"only 32 bpp handled, got {bpp}"
raw = sh(f"dd if=/dev/graphics/{fb} bs={stride} skip={py} count={h} 2>/dev/null")
assert len(raw) >= stride * h, f"short read {len(raw)}"
fmt = sys.argv[4] if len(sys.argv) > 4 else "RGBX"
rows = bytearray()
for y in range(h):
    line = raw[y * stride: y * stride + w * 4]
    rows.append(0)
    if fmt == "RGBX":
        r, g, b = line[0::4], line[1::4], line[2::4]
    else:  # BGRX
        b, g, r = line[0::4], line[1::4], line[2::4]
    px_ = bytearray(w * 3); px_[0::3] = r; px_[1::3] = g; px_[2::3] = b
    rows += px_
def chunk(t, d):
    return struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
png = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + \
      chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b"")
open(out, "wb").write(png)
print(f"{out}: {w}x{h}, stride {stride}, pan {px},{py}")
