#!/usr/bin/env python3
"""Android boot images, header version 0 (what BOOT_HEADER_VERSION=0 devices use).

  bootimg.py info   <boot.img>
  bootimg.py unpack <boot.img> <dir>      kernel, ramdisk, second, cmdline.txt, header.txt
                                          (+ Image and dtbs when the kernel is gzip with appended DTBs)
  bootimg.py swap-kernel <boot.img> <kernel> <out.img>
                                          same header, ramdisk and cmdline; a different kernel
  bootimg.py ramdisk-add <boot.img> <out.img> <path-in-ramdisk>=<file>[:<octal mode>] ...
                                          same image with files added to (or replaced in) the ramdisk,
                                          owned by root; the ramdisk keeps its compression (gzip or lzma)
  bootimg.py create <out.img> <kernel> <ramdisk dir> <page> <kernel addr> <ramdisk addr> <tags addr>
                                          a new image: the kernel and a gzip newc ramdisk made from the folder
                                          (owners root, modes and symlinks kept); BOOTIMG_CMDLINE and BOOTIMG_NAME
  BOOTIMG_CMDLINE=<command line> (511 characters at most): replaces the header's command line
  BOOTIMG_NAME=<label> (swap-kernel, ramdisk-add): put <label> (16 bytes at most) in the header's name field

Writes files only on the computer; nothing here talks to a phone.
"""
import gzip, hashlib, lzma, os, struct, sys, zlib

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
    # BOOTIMG_NAME: the header's 16-byte name field (bootloaders ignore it); RobustBoot keeps its version label there
    # BOOTIMG_CMDLINE: a new command line. Bootloaders such as santoni's read only the cmdline field (511
    # characters) and ignore extra_cmdline, so a longer one is refused rather than split.
    cmd, extra = h["cmd"], h["extra"]
    if os.environ.get("BOOTIMG_CMDLINE"):
        c = os.environ["BOOTIMG_CMDLINE"].encode()
        if len(c) > 511:
            sys.exit(f"command line {len(c)} characters: the bootloader reads 511")
        cmd, extra = c.ljust(512, b"\0"), b"\0" * 1024
    name = os.environ["BOOTIMG_NAME"].encode()[:16].ljust(16, b"\0") if os.environ.get("BOOTIMG_NAME") else h["name"]
    hdr = struct.pack(HDR, MAGIC, len(kernel), h["ka"], len(ramdisk), h["ra"], len(second), h["sa"], h["ta"], ps,
                      0, h["osv"], name, cmd, sha.digest().ljust(32, b"\0"), extra)
    pad = lambda x: x + b"\0" * ((ps - len(x) % ps) % ps)
    return pad(hdr) + pad(kernel) + pad(ramdisk) + (pad(second) if second else b"")


def unpack_ramdisk(r):
    if r[:2] == b"\x1f\x8b":
        return "gzip", gzip.decompress(r)
    if r[:3] == b"\x5d\x00\x00":   # legacy .lzma ("alone") stream
        return "lzma", lzma.decompress(r, format=lzma.FORMAT_ALONE)
    sys.exit("ramdisk compression not handled (gzip and lzma are)")


def pack_ramdisk(kind, data):
    if kind == "gzip":
        return gzip.compress(data, 9, mtime=0)
    return lzma.compress(data, format=lzma.FORMAT_ALONE, preset=9)


def cpio_read(data):
    """newc cpio -> list of (name, mode, body, raw header fields)"""
    out, o = [], 0
    while True:
        if data[o:o + 6] != b"070701":
            sys.exit(f"bad cpio header at {o}")
        f = [int(data[o + 6 + 8 * i:o + 14 + 8 * i], 16) for i in range(13)]
        nlen, size, mode = f[11], f[6], f[1]
        name = data[o + 110:o + 110 + nlen - 1].decode()
        o = (o + 110 + nlen + 3) & ~3
        body = data[o:o + size]
        o = (o + size + 3) & ~3
        if name == "TRAILER!!!":
            return out
        out.append([name, mode, body, f])


def cpio_write(entries):
    b, ino = bytearray(), 300000
    for e in entries + [["TRAILER!!!", 0, b"", None]]:
        name, mode, body, f = e[:4]
        rmaj, rmin = e[4] if len(e) > 4 else (f[9], f[10]) if f else (0, 0)   # device nodes: their numbers
        ino += 1
        nm = name.encode() + b"\0"
        nlink = 2 if (mode & 0o170000) == 0o040000 else 1
        mtime = f[5] if f else 0
        fields = [ino, mode, 0, 0, nlink, mtime, len(body), 0, 0, rmaj, rmin, len(nm), 0]
        b += b"070701" + b"".join(b"%08x" % v for v in fields) + nm
        b += b"\0" * ((4 - len(b) % 4) % 4)
        b += body
        b += b"\0" * ((4 - len(b) % 4) % 4)
    return bytes(b)


def ramdisk_add(h, specs):
    kind, data = unpack_ramdisk(h["ramdisk"])
    ents = cpio_read(data)
    names = {e[0]: i for i, e in enumerate(ents)}
    for spec in specs:
        dest, src = spec.split("=", 1)
        mode = 0o644
        if ":" in src:
            src, m = src.rsplit(":", 1)
            mode = int(m, 8)
        dest = dest.lstrip("/")
        parent = os.path.dirname(dest)   # make missing directories
        parts = parent.split("/") if parent else []
        for k in range(1, len(parts) + 1):
            d = "/".join(parts[:k])
            if d not in names:
                names[d] = len(ents)
                ents.append([d, 0o040755, b"", None])
        e = [dest, 0o100000 | mode, open(src, "rb").read(), None]
        if dest in names:
            ents[names[dest]] = e
        else:
            names[dest] = len(ents)
            ents.append(e)
        print(f"  {'+' if dest else ''} /{dest} ({len(e[2])} bytes, {oct(mode)})")
    # RAMDISK_COMPRESSION=gzip|lzma: another compression than the base image's. The kernel unpacks it at every start:
    # lzma took 7.4 s for 19 MB on santoni, gzip a fraction of that.
    kind = os.environ.get("RAMDISK_COMPRESSION") or kind
    print(f"  ramdisk: {kind}")
    return pack_ramdisk(kind, cpio_write(ents))


def cpio_from_dir(root):
    """a folder -> newc entries: directories first (sorted), every file owned by root, symlinks kept as links"""
    ents = []
    for dp, dns, fns in os.walk(root):
        dns.sort()
        rel = os.path.relpath(dp, root)
        for n in sorted(dns) + sorted(fns):
            p = os.path.join(dp, n)
            name = n if rel == "." else f"{rel}/{n}"
            st = os.lstat(p)
            if os.path.islink(p):
                ents.append([name, 0o120777, os.readlink(p).encode(), None])
            elif os.path.isdir(p):
                ents.append([name, 0o040000 | (st.st_mode & 0o7777), b"", None])
            else:
                ents.append([name, 0o100000 | (st.st_mode & 0o7777), open(p, "rb").read(), None])
    return ents


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    cmd, src = sys.argv[1], sys.argv[2]
    if cmd == "create":
        out, kernel, rdir, ps, ka, ra, ta = sys.argv[2:9]
        h = dict(ka=int(ka, 0), ra=int(ra, 0), sa=0, ta=int(ta, 0), ps=int(ps), osv=0, name=b"\0" * 16,
                 cmd=b"\0" * 512, extra=b"\0" * 1024)
        ents = cpio_from_dir(rdir)
        # the kernel opens /dev/console before it runs /init: the node must be in the ramdisk itself (a folder on
        # the computer cannot hold it without root)
        ents += [["dev/console", 0o020600, b"", None, (5, 1)], ["dev/null", 0o020666, b"", None, (1, 3)]]
        rd = pack_ramdisk("gzip", cpio_write(ents))
        open(out, "wb").write(build(h, open(kernel, "rb").read(), rd, b""))
        print("wrote", out)
        return
    h = parse(open(src, "rb").read())
    if cmd == "info":
        print(f"page {h['ps']}  kernel {h['ks']} @0x{h['ka']:x}  ramdisk {h['rs']} @0x{h['ra']:x}  "
              f"second {h['ss']}  tags @0x{h['ta']:x}")
        print("cmdline:", cmdline(h))
        print("name:", h["name"].split(b"\0")[0].decode(errors="replace"), " id:", h["id"][:20].hex())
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
    elif cmd == "ramdisk-add":
        out = sys.argv[3]
        rd = ramdisk_add(h, sys.argv[4:])
        open(out, "wb").write(build(h, h["kernel"], rd, h["second"]))
        print("wrote", out)
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
