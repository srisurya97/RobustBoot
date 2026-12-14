/* rb-f2fs-shrink: shrink a mounted f2fs filesystem in place, keeping its files, with the kernel's own resize
 * (F2FS_IOC_RESIZE_FS, Linux 5.3+, backported to some 4.19 kernels). The kernel moves the data that sits past the new
 * end itself, so files stay intact; encrypted files are moved without their keys.
 *
 *   rb-f2fs-shrink <mountpoint> <new size in bytes>
 *
 * Afterwards: unmount, fsck.f2fs, and only then make the partition (or file) smaller. On error nothing is lost,
 * but the kernel may ask for fsck ("should run fsck to repair"): run fsck.f2fs before using the filesystem again.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define F2FS_IOCTL_MAGIC 0xf5
#define F2FS_IOC_RESIZE_FS _IOW(F2FS_IOCTL_MAGIC, 16, uint64_t)

int main(int argc, char **argv) {
    if (argc != 3) {
        fprintf(stderr, "usage: %s <mountpoint> <new size in bytes>\n", argv[0]);
        return 2;
    }
    char *end;
    unsigned long long bytes = strtoull(argv[2], &end, 10);
    if (*end || bytes < (64ull << 20) || bytes % 4096) {
        fprintf(stderr, "size must be a whole number of 4 KiB blocks, at least 64 MiB\n");
        return 2;
    }
    int fd = open(argv[1], O_RDONLY | O_DIRECTORY);
    if (fd < 0) { perror(argv[1]); return 1; }
    uint64_t blocks = bytes / 4096;   /* the ioctl takes the new size in filesystem blocks */
    sync();
    if (ioctl(fd, F2FS_IOC_RESIZE_FS, &blocks) < 0) {
        int e = errno;
        fprintf(stderr, "resize to %llu bytes failed: %s%s\n", bytes, strerror(e),
                e == ENOTTY || e == EOPNOTSUPP ? " (this kernel cannot shrink f2fs)" :
                e == ENOSPC ? " (not enough free space to move the data)" : "");
        return 1;
    }
    sync();
    printf("shrunk %s to %llu bytes (%llu blocks)\n", argv[1], bytes, (unsigned long long)blocks);
    return 0;
}
