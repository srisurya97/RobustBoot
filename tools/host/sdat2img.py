#!/usr/bin/env python3
"""Unpack one partition of a full Android OTA zip (block-based: <name>.new.dat.br + <name>.transfer.list) into a raw
image, the way the zip's block_image_update would write it to the phone. Full OTAs only use new / zero / erase
(an incremental OTA's patch commands are refused).

  sdat2img.py <ota.zip> <partition> <out.img> [<size in bytes>]

The size (from dynamic_partitions_op_list) makes the image exactly the partition's size; without it the image ends
at the last block written. Only reads the zip; writes only <out.img>.
"""
import subprocess, sys, zipfile

BS = 4096


def ranges(s):
    v = [int(x) for x in s.split(",")]
    assert v[0] == len(v) - 1, "bad range set"
    return [(v[i], v[i + 1]) for i in range(1, len(v), 2)]


def main():
    if len(sys.argv) not in (4, 5):
        sys.exit(__doc__)
    zpath, part, out = sys.argv[1:4]
    size = int(sys.argv[4]) if len(sys.argv) == 5 else None
    z = zipfile.ZipFile(zpath)
    tl = z.read(f"{part}.transfer.list").decode().split("\n")
    version, total = int(tl[0]), int(tl[1])
    cmds = [l.split(" ", 1) for l in tl[2 if version < 2 else 4:] if l.strip()]
    with open(out, "wb") as o:
        if size:
            o.truncate(size)
        # the new data: one brotli stream (<part>.new.dat.br), or plain (<part>.new.dat, older OTAs)
        names = z.namelist()
        if f"{part}.new.dat.br" in names:
            br = subprocess.Popen(["brotli", "-d", "-c"], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
            import threading
            def feed():
                with z.open(f"{part}.new.dat.br") as src:
                    while True:
                        b = src.read(1 << 20)
                        if not b:
                            break
                        br.stdin.write(b)
                br.stdin.close()
            threading.Thread(target=feed, daemon=True).start()
            data = br.stdout
        elif f"{part}.new.dat" in names:
            br = None
            data = z.open(f"{part}.new.dat")
        else:
            sys.exit(f"{part}: no {part}.new.dat.br or {part}.new.dat in the zip")
        written = 0
        for cmd, arg in cmds:
            if cmd == "new":
                for a, b in ranges(arg):
                    o.seek(a * BS)
                    n = (b - a) * BS
                    while n:
                        chunk = data.read(min(n, 1 << 20))
                        if not chunk:
                            sys.exit(f"{part}: new data ended early")
                        o.write(chunk)
                        n -= len(chunk)
                    written += b - a
            elif cmd in ("zero", "erase"):
                for a, b in ranges(arg):
                    o.seek(a * BS)
                    o.write(b"\0" * ((b - a) * BS))
            else:
                sys.exit(f"{part}: '{cmd}' is not a full-OTA command (incremental OTA?)")
        if data.read(1):
            sys.exit(f"{part}: new data left over")
        if br:
            br.wait()
    print(f"{part}: {written} of {total} blocks written ({written * BS} bytes), image {size or 'unsized'}")


if __name__ == "__main__":
    main()
