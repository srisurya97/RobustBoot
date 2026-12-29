/* rb-lp: Android dynamic partitions ("super", liblp metadata 10.0) and device-mapper, for RobustBoot's multi-boot.
 * Recovery images on these phones carry no lpmake/lpdump/dmctl, so RobustBoot brings its own, as small as possible.
 *
 *   rb-lp init <super device> <name> [metadata max bytes] [slots]
 *        Write an empty layout: one block device <name> (the GPT name of <super device>, the whole device), group
 *        "default", no partitions. An installer (update_dynamic_partitions) then adds its groups and partitions.
 *   rb-lp init-from <device> <super_empty image>
 *        Write an installer's empty layout (its super_empty image: geometry at 0, metadata at 4096) to <device> as a
 *        factory flash of that image would: reserved area, geometry twice, the metadata into every slot, primary and
 *        backup. Its first block device must be <device>'s size.
 *   rb-lp dump <super device>
 *        Check geometry and metadata checksums; print each partition: "part <name> <group> <bytes> <extents>" and
 *        each extent: "extent <name> <first sector in the device> <sectors>" (linear extents on block device 0).
 *   rb-lp flatten <super device> <name> <offset>
 *        Make a layout made for two block devices (the system partition plus cust, as an installer's super_empty image
 *        says) into one: the extents on block device 1 move to <offset> bytes into block device 0, which is renamed
 *        <name> and given the device's whole size. Used after installing into a new partition through two windows on
 *        it (loop devices: bytes 0.. as "system", <offset>.. as "cust"). Every metadata copy is rewritten; the
 *        result is read back and checked.
 *   rb-lp map <super device> [prefix] [rw]
 *        Device-mapper devices for every partition: "<prefix><name>" (read-only unless rw). Extents on another
 *        block device use /dev/block/by-name/<its name>. Prints "map <dm name> /dev/block/dm-<n>".
 *   rb-lp create <super device> <name> <bytes> | resize <super device> <name> <bytes> | delete <super device> <name>
 *        One partition of the layout, as fastboot's create/resize/delete-logical-partition. Room is taken from the free
 *        sectors (1 MiB steps); a partition that shrinks loses its end; the others never move. Every metadata copy is
 *        rewritten, read back and checked. The partitions must not be mapped meanwhile.
 *   rb-lp f2fs-shrink <mount point> <bytes>
 *        Shrink a mounted f2fs to <bytes> with the kernel's own resize (F2FS_IOC_RESIZE_FS): it moves the blocks
 *        itself, files kept. The partition is made smaller afterwards (by the caller).
 *   rb-lp window <device or file> <offset> <bytes>
 *        A loop device that shows only that part of it (busybox's losetup has no size limit); prints its name.
 *        Undone with losetup -d.
 *   rb-lp dm-list                 device-mapper devices: "<name> <major>:<minor>"
 *   rb-lp dm-remove <name>...     remove device-mapper devices (they must not be mounted)
 *
 * Format: system/core/fs_mgr/liblp/include/liblp/metadata_format.h. Layout of a super device: 4096 reserved bytes,
 * geometry at 4096 and its backup at 8192, then <slots> primary metadata copies of <max bytes> each, then as many
 * backups. Every copy is checksummed (SHA-256); dump refuses a copy whose checksums do not match. */
#include <errno.h>
#include <stddef.h>
#include <fcntl.h>
#include <linux/dm-ioctl.h>
#include <linux/fs.h>
#include <linux/loop.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

/* ---- SHA-256 (FIPS 180-4) ---- */
typedef struct { uint32_t h[8]; uint64_t len; uint8_t buf[64]; size_t n; } sha256;
static const uint32_t K[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98,
    0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8,
    0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819,
    0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
    0xc67178f2};
#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void sha_block(sha256 *s, const uint8_t *p) {
    uint32_t w[64], a[8];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | p[4 * i + 1] << 16 | p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    memcpy(a, s->h, sizeof a);
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = a[7] + (ROR(a[4], 6) ^ ROR(a[4], 11) ^ ROR(a[4], 25)) + ((a[4] & a[5]) ^ (~a[4] & a[6])) + K[i] + w[i];
        uint32_t t2 = (ROR(a[0], 2) ^ ROR(a[0], 13) ^ ROR(a[0], 22)) + ((a[0] & a[1]) ^ (a[0] & a[2]) ^ (a[1] & a[2]));
        memmove(a + 1, a, 7 * sizeof a[0]);
        a[4] += t1;
        a[0] = t1 + t2;
    }
    for (int i = 0; i < 8; i++) s->h[i] += a[i];
}
static void sha_init(sha256 *s) {
    static const uint32_t h0[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                   0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, h0, sizeof h0);
    s->len = 0;
    s->n = 0;
}
static void sha_add(sha256 *s, const void *d, size_t n) {
    const uint8_t *p = d;
    s->len += n;
    while (n--) {
        s->buf[s->n++] = *p++;
        if (s->n == 64) { sha_block(s, s->buf); s->n = 0; }
    }
}
static void sha_done(sha256 *s, uint8_t out[32]) {
    uint64_t bits = s->len * 8;
    uint8_t one = 0x80, zero = 0;
    sha_add(s, &one, 1);
    while (s->n != 56) sha_add(s, &zero, 1);
    for (int i = 7; i >= 0; i--) { uint8_t b = (uint8_t)(bits >> (8 * i)); sha_add(s, &b, 1); }
    for (int i = 0; i < 8; i++) for (int j = 0; j < 4; j++) out[4 * i + j] = (uint8_t)(s->h[i] >> (24 - 8 * j));
}
static void sha(const void *d, size_t n, uint8_t out[32]) { sha256 s; sha_init(&s); sha_add(&s, d, n); sha_done(&s, out); }

/* ---- liblp metadata 10.0 ---- */
#define GEO_MAGIC 0x616c4467u
#define HDR_MAGIC 0x414C5030u
#define RESERVED 4096
#define GEO_SIZE 4096
#define SECTOR 512
#pragma pack(push, 1)
typedef struct { uint32_t magic, struct_size; uint8_t checksum[32]; uint32_t metadata_max_size, slots, logical_block; } geo_t;
typedef struct { uint32_t offset, num, entry_size; } tdesc_t;
typedef struct {
    uint32_t magic; uint16_t major, minor; uint32_t header_size; uint8_t header_checksum[32];
    uint32_t tables_size; uint8_t tables_checksum[32]; tdesc_t parts, extents, groups, bdevs;
} hdr_t;
typedef struct { char name[36]; uint32_t attributes, first_extent, num_extents, group; } part_t;
typedef struct { uint64_t sectors; uint32_t type; uint64_t data; uint32_t source; } extent_t;
typedef struct { char name[36]; uint32_t flags; uint64_t max_size; } group_t;
typedef struct { uint64_t first_sector; uint32_t alignment, alignment_offset; uint64_t size; char name[36]; uint32_t flags; } bdev_t;
#pragma pack(pop)
_Static_assert(sizeof(geo_t) == 52 && sizeof(hdr_t) == 128 && sizeof(part_t) == 52 && sizeof(extent_t) == 24 &&
               sizeof(group_t) == 48 && sizeof(bdev_t) == 64, "liblp struct sizes");

static int die(const char *m) { fprintf(stderr, "rb-lp: %s%s%s\n", m, errno ? ": " : "", errno ? strerror(errno) : ""); return 1; }
static int pwrite_all(int fd, const void *b, size_t n, off_t o) {
    const char *p = b;
    while (n) { ssize_t w = pwrite(fd, p, n, o); if (w <= 0) return -1; p += w; n -= w; o += w; }
    return 0;
}
static int pread_all(int fd, void *b, size_t n, off_t o) {
    char *p = b;
    while (n) { ssize_t r = pread(fd, p, n, o); if (r <= 0) return -1; p += r; n -= r; o += r; }
    return 0;
}

static int cmd_init(const char *dev, const char *name, uint32_t max, uint32_t slots) {
    if (strlen(name) >= 36) return errno = 0, die("name longer than 35 characters");
    int fd = open(dev, O_RDWR | O_SYNC);
    if (fd < 0) return die("open");
    uint64_t size = 0;
    if (ioctl(fd, BLKGETSIZE64, &size) < 0) return die("not a block device (BLKGETSIZE64)");
    uint64_t meta_end = RESERVED + 2ull * GEO_SIZE + 2ull * max * slots, align = 1 << 20;
    uint64_t first = (meta_end + align - 1) / align * align;
    if (size < first + align) return errno = 0, die("device too small");

    geo_t g = {GEO_MAGIC, sizeof(geo_t), {0}, max, slots, 4096};
    sha(&g, sizeof g, g.checksum);
    uint8_t geob[GEO_SIZE] = {0};
    memcpy(geob, &g, sizeof g);

    group_t grp = {{0}, 0, 0};
    strcpy(grp.name, "default");
    bdev_t bd = {first / SECTOR, (uint32_t)align, 0, size, {0}, 0};
    strcpy(bd.name, name);
    uint8_t tables[sizeof grp + sizeof bd];
    memcpy(tables, &grp, sizeof grp);
    memcpy(tables + sizeof grp, &bd, sizeof bd);
    hdr_t h = {HDR_MAGIC, 10, 0, sizeof(hdr_t), {0}, sizeof tables, {0},
               {0, 0, sizeof(part_t)}, {0, 0, sizeof(extent_t)}, {0, 1, sizeof(group_t)}, {sizeof grp, 1, sizeof(bdev_t)}};
    sha(tables, sizeof tables, h.tables_checksum);
    sha(&h, sizeof h, h.header_checksum);

    uint8_t *meta = calloc(1, max);
    if (!meta) return die("memory");
    memcpy(meta, &h, sizeof h);
    memcpy(meta + sizeof h, tables, sizeof tables);
    uint8_t *zero = calloc(1, first);
    if (!zero || pwrite_all(fd, zero, first, 0)) return die("write");   /* reserved area and old metadata: cleared */
    if (pwrite_all(fd, geob, GEO_SIZE, RESERVED) || pwrite_all(fd, geob, GEO_SIZE, RESERVED + GEO_SIZE)) return die("write geometry");
    for (uint32_t s = 0; s < 2 * slots; s++)   /* primary copies, then backups */
        if (pwrite_all(fd, meta, max, RESERVED + 2 * GEO_SIZE + (off_t)s * max)) return die("write metadata");
    fsync(fd);
    printf("init %s: block device %s, %llu bytes, partitions from sector %llu, %u slots of %u bytes\n", dev, name,
           (unsigned long long)size, (unsigned long long)(first / SECTOR), slots, max);
    return close(fd) ? die("close") : 0;
}

/* Read and check slot 0's primary metadata. On success *mp holds max bytes: header then tables. */
/* empty_ok: also an installer's super_empty image (geometry at 0, metadata at 4096; nothing reserved, one copy) */
static int geo_ok(int fd, geo_t *g, off_t at) {
    uint8_t want[32], got[32];
    if (pread_all(fd, g, sizeof *g, at)) return 0;
    memcpy(want, g->checksum, 32);
    memset(g->checksum, 0, 32);
    sha(g, sizeof *g, got);
    memcpy(g->checksum, want, 32);
    return g->magic == GEO_MAGIC && !memcmp(want, got, 32) && g->metadata_max_size >= 512 && g->metadata_max_size <= (1 << 20);
}
static int load_at(int fd, geo_t *gp, uint8_t **mp, hdr_t *hp, int empty_ok) {
    geo_t g;
    uint8_t want[32], got[32];
    off_t meta_at = RESERVED + 2 * GEO_SIZE;
    if (!geo_ok(fd, &g, RESERVED)) {
        if (!empty_ok || !geo_ok(fd, &g, 0)) return errno = 0, die("no valid geometry (not a super, or damaged)");
        meta_at = GEO_SIZE;
    }
    uint8_t *m = calloc(1, g.metadata_max_size);
    if (!m) return die("memory");
    if (meta_at == GEO_SIZE) {   /* an image file: as long as its tables, not a whole slot */
        if (pread(fd, m, g.metadata_max_size, meta_at) < (ssize_t)sizeof(hdr_t)) return die("read metadata");
    } else if (pread_all(fd, m, g.metadata_max_size, meta_at)) return die("read metadata");
    hdr_t h;
    memcpy(&h, m, sizeof h);
    if (h.magic != HDR_MAGIC || h.major != 10 || h.header_size < sizeof h || h.header_size > g.metadata_max_size)
        return errno = 0, die("no metadata header");
    memcpy(want, h.header_checksum, 32);
    hdr_t hz;
    memcpy(&hz, m, sizeof hz);
    memset(m + offsetof(hdr_t, header_checksum), 0, 32);
    sha(m, h.header_size, got);
    memcpy(m, &hz, sizeof hz);
    if (memcmp(want, got, 32)) return errno = 0, die("metadata header checksum differs");
    if ((uint64_t)h.header_size + h.tables_size > g.metadata_max_size) return errno = 0, die("tables too large");
    uint8_t *t = m + h.header_size;
    sha(t, h.tables_size, got);
    if (memcmp(h.tables_checksum, got, 32)) return errno = 0, die("metadata tables checksum differs");
    if ((uint64_t)h.parts.offset + (uint64_t)h.parts.num * h.parts.entry_size > h.tables_size ||
        (uint64_t)h.extents.offset + (uint64_t)h.extents.num * h.extents.entry_size > h.tables_size ||
        (uint64_t)h.groups.offset + (uint64_t)h.groups.num * h.groups.entry_size > h.tables_size ||
        (uint64_t)h.bdevs.offset + (uint64_t)h.bdevs.num * h.bdevs.entry_size > h.tables_size ||
        h.parts.entry_size != sizeof(part_t) || h.extents.entry_size != sizeof(extent_t) ||
        h.groups.entry_size != sizeof(group_t) || h.bdevs.entry_size != sizeof(bdev_t) || !h.bdevs.num)
        return errno = 0, die("metadata tables malformed");
    *gp = g; *mp = m; *hp = h;
    return 0;
}
static int load(int fd, geo_t *gp, uint8_t **mp, hdr_t *hp) { return load_at(fd, gp, mp, hp, 0); }

static int cmd_init_from(const char *dev, const char *img) {
    int ifd = open(img, O_RDONLY);
    if (ifd < 0) return die("open image");
    geo_t g; uint8_t *m; hdr_t h;
    if (load_at(ifd, &g, &m, &h, 1)) return 1;
    uint8_t *t = m + h.header_size;
    int fd = open(dev, O_RDWR | O_SYNC);
    if (fd < 0) return die("open");
    uint64_t size = 0;
    if (ioctl(fd, BLKGETSIZE64, &size) < 0) return die("not a block device (BLKGETSIZE64)");
    bdev_t *b0 = (bdev_t *)(t + h.bdevs.offset);
    if (b0->size != size) {
        fprintf(stderr, "rb-lp: the layout's first block device is %llu bytes, %s is %llu\n",
                (unsigned long long)b0->size, dev, (unsigned long long)size);
        return 1;
    }
    uint64_t meta_end = RESERVED + 2ull * GEO_SIZE + 2ull * g.metadata_max_size * g.slots;
    if (b0->first_sector * SECTOR < meta_end) return errno = 0, die("the layout's partitions would start inside its metadata");
    uint8_t geob[GEO_SIZE] = {0};
    memcpy(geob, &g, sizeof g);
    uint8_t *zero = calloc(1, b0->first_sector * SECTOR);
    if (!zero || pwrite_all(fd, zero, b0->first_sector * SECTOR, 0)) return die("write");
    if (pwrite_all(fd, geob, GEO_SIZE, RESERVED) || pwrite_all(fd, geob, GEO_SIZE, RESERVED + GEO_SIZE)) return die("write geometry");
    for (uint32_t s = 0; s < 2 * g.slots; s++)
        if (pwrite_all(fd, m, g.metadata_max_size, RESERVED + 2 * GEO_SIZE + (off_t)s * g.metadata_max_size)) return die("write metadata");
    fsync(fd);
    geo_t g2; uint8_t *m2; hdr_t h2;
    if (load(fd, &g2, &m2, &h2) || memcmp(m2, m, h.header_size + h.tables_size)) return errno = 0, die("the layout did not read back the same");
    printf("init-from %s: %u block devices, %u groups, %u copies of %u bytes\n", dev, h.bdevs.num, h.groups.num,
           2 * g.slots, g.metadata_max_size);
    return close(fd) ? die("close") : 0;
}

static int cmd_dump(const char *dev) {
    int fd = open(dev, O_RDONLY);
    if (fd < 0) return die("open");
    geo_t g; uint8_t *m; hdr_t h;
    if (load_at(fd, &g, &m, &h, 1)) return 1;
    uint8_t *t = m + h.header_size;
    printf("geometry ok: metadata %u bytes x %u slots, logical block %u\n", g.metadata_max_size, g.slots, g.logical_block);
    printf("metadata ok: version %u.%u, %u partitions, %u extents, %u groups, %u block devices\n", h.major, h.minor,
           h.parts.num, h.extents.num, h.groups.num, h.bdevs.num);
    for (uint32_t i = 0; i < h.bdevs.num; i++) {
        bdev_t *b = (bdev_t *)(t + h.bdevs.offset + i * h.bdevs.entry_size);
        printf("bdev %.36s %llu first-sector %llu\n", b->name, (unsigned long long)b->size, (unsigned long long)b->first_sector);
    }
    for (uint32_t i = 0; i < h.groups.num; i++) {
        group_t *gr = (group_t *)(t + h.groups.offset + i * h.groups.entry_size);
        printf("group %.36s max %llu\n", gr->name, (unsigned long long)gr->max_size);
    }
    for (uint32_t i = 0; i < h.parts.num; i++) {
        part_t *p = (part_t *)(t + h.parts.offset + i * h.parts.entry_size);
        group_t *gr = (group_t *)(t + h.groups.offset + p->group * h.groups.entry_size);
        uint64_t sec = 0;
        for (uint32_t e = 0; e < p->num_extents; e++)
            sec += ((extent_t *)(t + h.extents.offset + (p->first_extent + e) * h.extents.entry_size))->sectors;
        printf("part %.36s %.36s %llu %u\n", p->name, gr->name, (unsigned long long)(sec * SECTOR), p->num_extents);
        for (uint32_t e = 0; e < p->num_extents; e++) {
            extent_t *x = (extent_t *)(t + h.extents.offset + (p->first_extent + e) * h.extents.entry_size);
            if (x->type == 0)
                printf("extent %.36s %llu %llu %s\n", p->name, (unsigned long long)x->data, (unsigned long long)x->sectors,
                       x->source == 0 ? "" : "(other block device)");
            else
                printf("extent %.36s zero %llu\n", p->name, (unsigned long long)x->sectors);
        }
    }
    return 0;
}

static int cmd_flatten(const char *dev, const char *name, uint64_t off) {
    if (strlen(name) >= 36) return errno = 0, die("name longer than 35 characters");
    if (off % 4096) return errno = 0, die("offset must be a multiple of 4096");
    int fd = open(dev, O_RDWR | O_SYNC);
    if (fd < 0) return die("open");
    uint64_t size = 0;
    if (ioctl(fd, BLKGETSIZE64, &size) < 0) return die("not a block device (BLKGETSIZE64)");
    geo_t g; uint8_t *m; hdr_t h;
    if (load(fd, &g, &m, &h)) return 1;
    uint8_t *t = m + h.header_size;
    if (h.bdevs.num > 2) return errno = 0, die("more than two block devices: not handled");
    bdev_t *b0 = (bdev_t *)(t + h.bdevs.offset), *b1 = h.bdevs.num == 2 ? b0 + 1 : NULL;
    uint64_t lim0 = b1 ? off / SECTOR : size / SECTOR, total = size / SECTOR;
    if (b1 && b0->first_sector * SECTOR >= off) return errno = 0, die("offset inside the metadata area");
    extent_t *x = (extent_t *)(t + h.extents.offset);
    int moved = 0;
    for (uint32_t i = 0; i < h.extents.num; i++) {
        if (x[i].type != 0) continue;   /* zero extents have no place */
        if (x[i].source == 0) {
            if (x[i].data + x[i].sectors > lim0) return errno = 0, die("an extent on block device 0 reaches past the offset");
        } else if (x[i].source == 1 && b1) {
            if (x[i].data < b1->first_sector || (x[i].data + x[i].sectors) * SECTOR > b1->size)
                return errno = 0, die("an extent lies outside block device 1");
            x[i].data += lim0; x[i].source = 0; moved++;
            if (x[i].data + x[i].sectors > total) return errno = 0, die("the device is too small for block device 1 at the offset");
        } else return errno = 0, die("an extent on an unknown block device");
    }
    /* block devices are the last table (liblp writes partitions, extents, groups, block devices): drop entry 1 */
    if (h.bdevs.offset + h.bdevs.num * sizeof(bdev_t) != h.tables_size) return errno = 0, die("block devices are not the last table");
    if (b1) h.bdevs.num = 1;
    h.tables_size = h.bdevs.offset + sizeof(bdev_t);
    memset(b0->name, 0, sizeof b0->name);
    strcpy(b0->name, name);
    b0->size = size;
    memset(t + h.tables_size, 0, g.metadata_max_size - h.header_size - h.tables_size);
    sha(t, h.tables_size, h.tables_checksum);
    memset(h.header_checksum, 0, 32);
    memcpy(m, &h, sizeof h);
    uint8_t c[32];
    sha(m, h.header_size, c);
    memcpy(m + offsetof(hdr_t, header_checksum), c, 32);
    for (uint32_t s = 0; s < 2 * g.slots; s++)
        if (pwrite_all(fd, m, g.metadata_max_size, RESERVED + 2 * GEO_SIZE + (off_t)s * g.metadata_max_size)) return die("write metadata");
    fsync(fd);
    /* read every copy back */
    uint8_t *r = malloc(g.metadata_max_size);
    if (!r) return die("memory");
    for (uint32_t s = 0; s < 2 * g.slots; s++)
        if (pread_all(fd, r, g.metadata_max_size, RESERVED + 2 * GEO_SIZE + (off_t)s * g.metadata_max_size) ||
            memcmp(r, m, g.metadata_max_size)) return errno = 0, die("a metadata copy did not read back the same");
    printf("flatten %s: one block device %s, %llu bytes; %d extents moved %llu sectors on; %u copies written and checked\n",
           dev, name, (unsigned long long)size, moved, (unsigned long long)lim0, 2 * g.slots);
    return close(fd) ? die("close") : 0;
}

/* ---- one partition of a layout: made, resized, deleted ---- */
#define MAXP 128
#define MAXE 1024
static struct { part_t p[MAXP]; uint32_t np; struct { extent_t e[MAXE]; uint32_t n; } x[MAXP]; } L;
static int write_all(int fd, const geo_t *g, uint8_t *m, hdr_t *h) {   /* m: header and tables; checksums made here */
    uint8_t c[32];
    sha(m + h->header_size, h->tables_size, h->tables_checksum);
    memset(h->header_checksum, 0, 32);
    memcpy(m, h, sizeof *h);
    sha(m, h->header_size, c);
    memcpy(m + offsetof(hdr_t, header_checksum), c, 32);
    for (uint32_t s = 0; s < 2 * g->slots; s++)
        if (pwrite_all(fd, m, g->metadata_max_size, RESERVED + 2 * GEO_SIZE + (off_t)s * g->metadata_max_size)) return die("write metadata");
    fsync(fd);
    uint8_t *r = malloc(g->metadata_max_size);
    if (!r) return die("memory");
    for (uint32_t s = 0; s < 2 * g->slots; s++)
        if (pread_all(fd, r, g->metadata_max_size, RESERVED + 2 * GEO_SIZE + (off_t)s * g->metadata_max_size) ||
            memcmp(r, m, g->metadata_max_size)) return errno = 0, die("a metadata copy did not read back the same");
    free(r);
    return 0;
}
static int cmd_part(const char *what, const char *dev, const char *name, uint64_t bytes) {
    if (!*name || strlen(name) >= 36) return errno = 0, die("a name has 1 to 35 characters");
    int fd = open(dev, O_RDWR | O_SYNC);
    if (fd < 0) return die("open");
    geo_t g; uint8_t *m; hdr_t h;
    if (load(fd, &g, &m, &h)) return 1;
    uint8_t *t = m + h.header_size;
    if (h.parts.num > MAXP || h.groups.num > 64 || h.bdevs.num > 8) return errno = 0, die("a layout of this size is not handled");
    group_t gr[64]; bdev_t bd[8];
    memcpy(gr, t + h.groups.offset, h.groups.num * sizeof *gr);
    memcpy(bd, t + h.bdevs.offset, h.bdevs.num * sizeof *bd);
    int at = -1;
    L.np = h.parts.num;
    for (uint32_t i = 0; i < L.np; i++) {
        part_t *p = &L.p[i];
        memcpy(p, t + h.parts.offset + i * sizeof *p, sizeof *p);
        if (p->num_extents > MAXE || (uint64_t)p->first_extent + p->num_extents > h.extents.num || p->group >= h.groups.num)
            return errno = 0, die("metadata tables malformed");
        L.x[i].n = p->num_extents;
        memcpy(L.x[i].e, t + h.extents.offset + p->first_extent * sizeof(extent_t), p->num_extents * sizeof(extent_t));
        if (!strncmp(p->name, name, 36)) at = (int)i;
    }
    if (!strcmp(what, "delete")) {
        if (at < 0) return errno = 0, die("no such partition in the layout");
        memmove(&L.p[at], &L.p[at + 1], (L.np - (uint32_t)at - 1) * sizeof L.p[0]);
        memmove(&L.x[at], &L.x[at + 1], (L.np - (uint32_t)at - 1) * sizeof L.x[0]);
        L.np--;
    } else {
        if (!strcmp(what, "create")) {
            if (at >= 0) return errno = 0, die("there is a partition of this name");
            if (L.np == MAXP) return errno = 0, die("too many partitions");
            /* the group the others are in (an installer's), not "default" when there is a choice */
            at = (int)L.np++;
            memset(&L.p[at], 0, sizeof L.p[at]);
            memcpy(L.p[at].name, name, strlen(name));
            L.p[at].attributes = 1;   /* read-only, as every system partition */
            L.p[at].group = at ? L.p[0].group : h.groups.num > 1 ? 1 : 0;
            L.x[at].n = 0;
        } else if (at < 0) return errno = 0, die("no such partition in the layout");
        uint64_t want = (bytes + 4095) / 4096 * 8, have = 0, used = 0;
        for (uint32_t e = 0; e < L.x[at].n; e++) have += L.x[at].e[e].sectors;
        for (uint32_t i = 0; i < L.np; i++) if ((int)i != at && L.p[i].group == L.p[at].group)
            for (uint32_t e = 0; e < L.x[i].n; e++) used += L.x[i].e[e].sectors;
        uint64_t max = gr[L.p[at].group].max_size;
        if (max && (used + want) * SECTOR > max) return errno = 0, die("its group has no room for that size");
        while (have > want) {   /* smaller: from the end */
            extent_t *l = &L.x[at].e[L.x[at].n - 1];
            uint64_t cut = have - want < l->sectors ? have - want : l->sectors;
            l->sectors -= cut; have -= cut;
            if (!l->sectors) L.x[at].n--;
        }
        for (uint32_t b = 0; b < h.bdevs.num && have < want; b++) {   /* larger: the free sectors, from the front */
            uint64_t pos = bd[b].first_sector, end = bd[b].size / SECTOR;
            while (have < want && pos < end) {
                uint64_t next = end; int inside = 0;
                for (uint32_t i = 0; i < L.np; i++) for (uint32_t e = 0; e < L.x[i].n; e++) {
                    extent_t *x = &L.x[i].e[e];
                    if (x->type || x->source != b) continue;
                    if (x->data <= pos && pos < x->data + x->sectors) { pos = x->data + x->sectors; inside = 1; }
                    else if (x->data > pos && x->data < next) next = x->data;
                }
                if (inside) continue;
                extent_t *l = L.x[at].n ? &L.x[at].e[L.x[at].n - 1] : NULL;
                int joins = l && !l->type && l->source == b && l->data + l->sectors == pos;
                uint64_t from = joins ? pos : (pos + 2047) / 2048 * 2048;
                if (from >= next) { pos = next; continue; }
                uint64_t n = next - from < want - have ? next - from : want - have;
                if (joins) l->sectors += n;
                else {
                    if (L.x[at].n == MAXE) return errno = 0, die("too many pieces");
                    L.x[at].e[L.x[at].n++] = (extent_t){n, 0, from, b};
                }
                have += n;
                pos = from + n;
            }
        }
        if (have < want) return errno = 0, die("not enough free space in super");
    }
    /* the tables again: partitions, extents, groups, block devices */
    uint32_t ne = 0;
    for (uint32_t i = 0; i < L.np; i++) { L.p[i].first_extent = ne; L.p[i].num_extents = L.x[i].n; ne += L.x[i].n; }
    uint32_t ng = h.groups.num, nb = h.bdevs.num;
    uint32_t size = L.np * sizeof(part_t) + ne * sizeof(extent_t) + ng * sizeof(group_t) + nb * sizeof(bdev_t);
    if ((uint64_t)h.header_size + size > g.metadata_max_size) return errno = 0, die("the metadata area is full");
    memset(t, 0, g.metadata_max_size - h.header_size);
    h.parts = (tdesc_t){0, L.np, sizeof(part_t)};
    h.extents = (tdesc_t){L.np * sizeof(part_t), ne, sizeof(extent_t)};
    h.groups = (tdesc_t){h.extents.offset + ne * sizeof(extent_t), ng, sizeof(group_t)};
    h.bdevs = (tdesc_t){h.groups.offset + ng * sizeof(group_t), nb, sizeof(bdev_t)};
    h.tables_size = size;
    memcpy(t, L.p, L.np * sizeof(part_t));
    for (uint32_t i = 0; i < L.np; i++) memcpy(t + h.extents.offset + L.p[i].first_extent * sizeof(extent_t), L.x[i].e, L.x[i].n * sizeof(extent_t));
    memcpy(t + h.groups.offset, gr, ng * sizeof *gr);
    memcpy(t + h.bdevs.offset, bd, nb * sizeof *bd);
    if (write_all(fd, &g, m, &h)) return 1;
    printf("%s %s: %u partitions, %u copies written and checked\n", what, name, L.np, 2 * g.slots);
    return close(fd) ? die("close") : 0;
}

static int cmd_window(const char *path, const char *soff, const char *slen) {
    char *e1, *e2, name[32];
    unsigned long long off = strtoull(soff, &e1, 10), len = strtoull(slen, &e2, 10);
    if (*e1 || *e2 || !len || off % 512 || len % 512) return errno = 0, die("window: offset and size are bytes, whole sectors");
    int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) return die(path);
    off_t end = lseek(fd, 0, SEEK_END);
    if (end < 0 || off + len > (unsigned long long)end) return errno = 0, die("window: it reaches past the end");
    int ctl = open("/dev/loop-control", O_RDWR | O_CLOEXEC);
    if (ctl < 0) return die("/dev/loop-control");
    for (int t = 0; t < 8; t++) {   /* another program may take the free one first: then the next */
        int n = ioctl(ctl, LOOP_CTL_GET_FREE);
        if (n < 0) return die("no free loop device");
        snprintf(name, sizeof name, "/dev/loop%d", n);
        int l = -1;
        for (int w = 0; w < 50 && (l = open(name, O_RDWR | O_CLOEXEC)) < 0; w++) usleep(20000);
        if (l < 0) return die(name);
        if (ioctl(l, LOOP_SET_FD, fd)) { if (errno == EBUSY) { close(l); continue; } return die("LOOP_SET_FD"); }
        struct loop_info64 i;
        memset(&i, 0, sizeof i);
        i.lo_offset = off;
        i.lo_sizelimit = len;
        snprintf((char *)i.lo_file_name, sizeof i.lo_file_name, "%s", path);
        unsigned long long got = 0;
        if (ioctl(l, LOOP_SET_STATUS64, &i) || ioctl(l, BLKGETSIZE64, &got) || got != len) {
            int e = errno;
            ioctl(l, LOOP_CLR_FD, 0);
            return errno = got && got != len ? 0 : e, die("the loop device did not take its window");
        }
        printf("%s\n", name);
        return 0;
    }
    return errno = EBUSY, die("no free loop device");
}

static int dm_fd(void) { int fd = open("/dev/device-mapper", O_RDWR); if (fd < 0) fd = open("/dev/mapper/control", O_RDWR); return fd; }
static void dm_init(struct dm_ioctl *io, size_t size, const char *name) {
    memset(io, 0, size);
    io->version[0] = 4;
    io->data_size = size;
    io->data_start = sizeof *io;
    if (name) snprintf(io->name, sizeof io->name, "%s", name);
}
static int cmd_dm_list(void) {
    int fd = dm_fd();
    if (fd < 0) return die("device-mapper");
    size_t size = 16384;
    struct dm_ioctl *io = malloc(size);
    dm_init(io, size, NULL);
    if (ioctl(fd, DM_LIST_DEVICES, io) < 0) return die("DM_LIST_DEVICES");
    if (io->data_size <= io->data_start) return 0;
    struct dm_name_list *n = (struct dm_name_list *)((char *)io + io->data_start);
    if (!n->dev) return 0;
    for (;;) {
        printf("%s %u:%u\n", n->name, (unsigned)(n->dev >> 8) & 0xfff, (unsigned)((n->dev & 0xff) | ((n->dev >> 12) & 0xfff00)));
        if (!n->next) break;
        n = (struct dm_name_list *)((char *)n + n->next);
    }
    return 0;
}
/* The "removed" events are dealt with (core/init/rb-hotplug.sh, one after the other; it notes the last one's number):
 * later, it could take the link of a device that got the same number meanwhile. 5 s at most; no note, no waiting */
static long file_num(const char *p) {
    char b[32] = "";
    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t n = read(fd, b, sizeof b - 1);
    close(fd);
    return n > 0 ? atol(b) : -1;
}
static void events_done(void) {
    long want = file_num("/sys/kernel/uevent_seqnum");
    for (int i = 0; i < 100 && want > 0; i++) {
        long at = file_num("/tmp/rb-hotplug.seq");
        if (at >= want || (at < 0 && access("/tmp/rb-hotplug.seq", F_OK))) return;
        usleep(50000);
    }
}
static int cmd_dm_remove(int argc, char **argv) {
    int fd = dm_fd(), rc = 0;
    if (fd < 0) return die("device-mapper");
    for (int i = 0; i < argc; i++) {
        struct dm_ioctl io;
        dm_init(&io, sizeof io, argv[i]);
        if (ioctl(fd, DM_DEV_REMOVE, &io) < 0) { fprintf(stderr, "rb-lp: remove %s: %s\n", argv[i], strerror(errno)); rc = 1; }
        else {
            char link[192];
            snprintf(link, sizeof link, "/dev/block/mapper/%s", argv[i]);
            unlink(link);
            printf("removed %s\n", argv[i]);
        }
    }
    events_done();
    return rc;
}

static int dev_of_name(const char *n, char *out, size_t l) {
    struct stat st;
    char p[128];
    snprintf(p, sizeof p, "/dev/block/by-name/%s", n);
    if (stat(p, &st) || !S_ISBLK(st.st_mode)) return -1;
    snprintf(out, l, "%u:%u", major(st.st_rdev), minor(st.st_rdev));
    return 0;
}
static int cmd_map(const char *dev, const char *prefix, int rw) {
    int fd = open(dev, O_RDONLY);
    if (fd < 0) return die("open");
    struct stat st;
    if (fstat(fd, &st) || !S_ISBLK(st.st_mode)) return errno = 0, die("not a block device");
    geo_t g; uint8_t *m; hdr_t h;
    if (load(fd, &g, &m, &h)) return 1;
    uint8_t *t = m + h.header_size;
    char d0[32];
    snprintf(d0, sizeof d0, "%u:%u", major(st.st_rdev), minor(st.st_rdev));
    int cfd = dm_fd(), rc = 0;
    if (cfd < 0) return die("device-mapper");
    for (uint32_t i = 0; i < h.parts.num; i++) {
        part_t *p = (part_t *)(t + h.parts.offset + i * sizeof(part_t));
        if (!p->num_extents) continue;
        char name[128];
        snprintf(name, sizeof name, "%s%.36s", prefix, p->name);
        size_t size = 16384;
        struct dm_ioctl *io = calloc(1, size);
        if (!io) return die("memory");
        dm_init(io, sizeof *io, name);
        if (ioctl(cfd, DM_DEV_CREATE, io) < 0) { fprintf(stderr, "rb-lp: create %s: %s\n", name, strerror(errno)); rc = 1; continue; }
        dm_init(io, size, name);
        if (!rw) io->flags |= DM_READONLY_FLAG;
        size_t at = sizeof *io;
        uint64_t start = 0;
        int bad = 0;
        for (uint32_t e = 0; e < p->num_extents; e++) {
            extent_t *x = (extent_t *)(t + h.extents.offset + (p->first_extent + e) * sizeof(extent_t));
            struct dm_target_spec *sp = (struct dm_target_spec *)((char *)io + at);
            char *par = (char *)(sp + 1);
            sp->sector_start = start; sp->length = x->sectors;
            if (x->type == 0) {
                char src[32];
                if (x->source == 0) snprintf(src, sizeof src, "%s", d0);
                else if (x->source >= h.bdevs.num ||
                         dev_of_name(((bdev_t *)(t + h.bdevs.offset + x->source * sizeof(bdev_t)))->name, src, sizeof src)) { bad = 1; break; }
                strcpy(sp->target_type, "linear");
                snprintf(par, 64, "%s %llu", src, (unsigned long long)x->data);
            } else { strcpy(sp->target_type, "zero"); par[0] = 0; }
            size_t n = sizeof *sp + strlen(par) + 1;
            n = (n + 7) & ~(size_t)7;
            sp->next = (uint32_t)n;
            at += n;
            start += x->sectors;
            if (at + 128 > size) { bad = 1; break; }
        }
        io->target_count = p->num_extents;
        io->data_size = (uint32_t)at;
        if (bad || ioctl(cfd, DM_TABLE_LOAD, io) < 0) {
            fprintf(stderr, "rb-lp: table %s: %s\n", name, bad ? "a block device is missing" : strerror(errno));
            dm_init(io, sizeof *io, name); ioctl(cfd, DM_DEV_REMOVE, io); rc = 1; free(io); continue;
        }
        dm_init(io, sizeof *io, name);
        if (ioctl(cfd, DM_DEV_SUSPEND, io) < 0) {   /* no suspend flag: resume, the table goes live */
            fprintf(stderr, "rb-lp: resume %s: %s\n", name, strerror(errno));
            dm_init(io, sizeof *io, name); ioctl(cfd, DM_DEV_REMOVE, io); rc = 1; free(io); continue;
        }
        char node[64], link[192];
        snprintf(node, sizeof node, "/dev/block/dm-%u", minor(io->dev));
        char dnode[64];   /* devtmpfs makes /dev/dm-N at once; /dev/block/dm-N is ueventd's (Android) or a link */
        snprintf(dnode, sizeof dnode, "/dev/dm-%u", minor(io->dev));
        for (int w = 0; w < 50 && access(node, F_OK) && access(dnode, F_OK); w++) usleep(100000);
        if (access(node, F_OK) && !access(dnode, F_OK) && symlink(dnode, node) && errno != EEXIST)
            fprintf(stderr, "rb-lp: link %s: %s\n", node, strerror(errno));
        snprintf(link, sizeof link, "/dev/block/mapper/%s", name);
        if (!access("/dev/block/mapper", F_OK)) { unlink(link); if (symlink(node, link)) fprintf(stderr, "rb-lp: link %s: %s\n", link, strerror(errno)); }
        printf("map %s %s\n", name, node);
        free(io);
    }
    return rc;
}

#define F2FS_IOC_RESIZE_FS _IOW(0xf5, 16, uint64_t)
static int cmd_f2fs_shrink(const char *mnt, uint64_t bytes) {
    int fd = open(mnt, O_RDONLY | O_DIRECTORY);
    if (fd < 0) return die("open mount point");
    uint64_t blocks = bytes / 4096;
    if (ioctl(fd, F2FS_IOC_RESIZE_FS, &blocks) < 0) return die("F2FS_IOC_RESIZE_FS");
    printf("f2fs-shrink %s: %llu blocks of 4096\n", mnt, (unsigned long long)blocks);
    return close(fd) ? die("close") : 0;
}

int main(int argc, char **argv) {
    errno = 0;
    if (argc >= 4 && !strcmp(argv[1], "init"))
        return cmd_init(argv[2], argv[3], argc > 4 ? (uint32_t)strtoul(argv[4], 0, 0) : 65536, argc > 5 ? (uint32_t)strtoul(argv[5], 0, 0) : 2);
    if (argc == 4 && !strcmp(argv[1], "init-from")) return cmd_init_from(argv[2], argv[3]);
    if (argc == 3 && !strcmp(argv[1], "dump")) return cmd_dump(argv[2]);
    if (argc == 5 && !strcmp(argv[1], "flatten")) return cmd_flatten(argv[2], argv[3], strtoull(argv[4], 0, 0));
    if ((argc == 5 && (!strcmp(argv[1], "create") || !strcmp(argv[1], "resize"))) || (argc == 4 && !strcmp(argv[1], "delete")))
        return cmd_part(argv[1], argv[2], argv[3], argc > 4 ? strtoull(argv[4], 0, 0) : 0);
    if (argc == 5 && !strcmp(argv[1], "window")) return cmd_window(argv[2], argv[3], argv[4]);
    if (argc >= 3 && argc <= 5 && !strcmp(argv[1], "map"))
        return cmd_map(argv[2], argc > 3 ? argv[3] : "", argc > 4 && !strcmp(argv[4], "rw"));
    if (argc == 4 && !strcmp(argv[1], "f2fs-shrink")) return cmd_f2fs_shrink(argv[2], strtoull(argv[3], 0, 0));
    if (argc == 2 && !strcmp(argv[1], "dm-list")) return cmd_dm_list();
    if (argc >= 3 && !strcmp(argv[1], "dm-remove")) return cmd_dm_remove(argc - 2, argv + 2);
    fprintf(stderr, "usage: rb-lp init <dev> <name> [max] [slots] | init-from <dev> <img> | dump <dev> | flatten <dev> <name> <offset> | map <dev> [prefix] [rw] | create|resize <dev> <name> <bytes> | delete <dev> <name> | f2fs-shrink <mnt> <bytes> | window <dev> <offset> <bytes> | dm-list | dm-remove <name>...\n");
    return 2;
}
