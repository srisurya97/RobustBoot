#!/usr/bin/env python3
"""Android boot images, header version 0 (what BOOT_HEADER_VERSION=0 devices use).

  bootimg.py info   <boot.img>
  bootimg.py unpack <boot.img> <dir>      kernel, ramdisk, second, cmdline.txt, header.txt
                                          (+ Image and dtbs when the kernel is gzip with appended DTBs)
  bootimg.py swap-kernel <boot.img> <kernel> <out.img>
                                          same header, ramdisk and cmdline; a different kernel

Writes files only on the computer; nothing here talks to a phone.
"""
import hashlib, os, struct, sys, zlib

MAGIC = b"ANDROID!"
HDR = "<8s10I16s512s32s1024s"   # magic, kernel/ramdisk/second size+addr, tags, page, hdr_ver, os_ver, name, cmdline, id, extra


def parse(b):
    if b[:8] != MAGIC:
        sys.exit("not an Android boot image")
    f = struct.unpack_from(HDR, b)
    h = dict(ks=f[1], ka=f[2], rs=f[3], ra=f[4], ss=f[5], sa=f[6], ta=f[7], ps=f[8], ver=f[9], osv=f[10],
             name=f[11], cmd=f[12], id=f[13], extra=f[14])
    if h["ver"] != 0:
        sys.exit(f"header version {h['ver']}: only version 0 is handled")
    ps = h["ps"]
    pages = lambda n: (n + ps - 1) // ps
    ko = ps
    ro = ko + pages(h["ks"]) * ps
    so = ro + pages(h["rs"]) * ps
    h["kernel"] = b[ko:ko + h["ks"]]
    h["ramdisk"] = b[ro:ro + h["rs"]]
    h["second"] = b[so:so + h["ss"]]
    return h


def cmdline(h):
    return (h["cmd"].split(b"\0")[0] + h["extra"].split(b"\0")[0]).decode()


def build(h, kernel, ramdisk, second):
    ps = h["ps"]
    sha = hashlib.sha1()
    for part in (kernel, ramdisk, second):
        sha.update(part)
        sha.update(struct.pack("<I", len(part)))
    hdr = struct.pack(HDR, MAGIC, len(kernel), h["ka"], len(ramdisk), h["ra"], len(second), h["sa"], h["ta"], ps,
                      0, h["osv"], h["name"], h["cmd"], sha.digest().ljust(32, b"\0"), h["extra"])
    pad = lambda x: x + b"\0" * ((ps - len(x) % ps) % ps)
    return pad(hdr) + pad(kernel) + pad(ramdisk) + (pad(second) if second else b"")


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    cmd, src = sys.argv[1], sys.argv[2]
    h = parse(open(src, "rb").read())
    if cmd == "info":
        print(f"page {h['ps']}  kernel {h['ks']} @0x{h['ka']:x}  ramdisk {h['rs']} @0x{h['ra']:x}  "
              f"second {h['ss']}  tags @0x{h['ta']:x}")
        print("cmdline:", cmdline(h))
    elif cmd == "unpack":
        out = sys.argv[3]
        os.makedirs(out, exist_ok=True)
        for k in ("kernel", "ramdisk", "second"):
            if h[k]:
                open(os.path.join(out, k), "wb").write(h[k])
        open(os.path.join(out, "cmdline.txt"), "w").write(cmdline(h) + "\n")
        open(os.path.join(out, "header.txt"), "w").write(
            f"page={h['ps']}\nkernel_addr=0x{h['ka']:x}\nramdisk_addr=0x{h['ra']:x}\ntags_addr=0x{h['ta']:x}\n")
        if h["kernel"][:2] == b"\x1f\x8b":   # Image.gz-dtb: a gzip stream followed by the DTBs
            d = zlib.decompressobj(31)
            open(os.path.join(out, "Image"), "wb").write(d.decompress(h["kernel"]))
            if d.unused_data:
                open(os.path.join(out, "dtbs"), "wb").write(d.unused_data)
        print("unpacked to", out)
    elif cmd == "swap-kernel":
        kernel = open(sys.argv[3], "rb").read()
        open(sys.argv[4], "wb").write(build(h, kernel, h["ramdisk"], h["second"]))
        print("wrote", sys.argv[4])
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
