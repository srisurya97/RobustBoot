/*
 * rb-reboot [reason]: restart the phone, telling the bootloader why (as Android's "reboot recovery" does).
 *   rb-reboot                 a plain restart
 *   rb-reboot recovery        into the recovery partition (bootloader, edl, ... likewise: the reason is passed as is)
 *   rb-reboot poweroff        switch off
 *   rb-reboot kexec           into the kernel loaded with kexec -l (rb-kexec-boot.sh); a plain restart if that fails
 * Processes are asked to end, file systems are synced and remounted read-only first.
 */
#include <fcntl.h>
#include <linux/reboot.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/syscall.h>
#include <unistd.h>

static void ro_all(void) {   /* every mounted block file system read-only, deepest first */
    char lines[64][256];
    int n = 0;
    FILE *f = fopen("/proc/mounts", "r");
    if (!f) return;
    while (n < 64 && fgets(lines[n], sizeof lines[n], f)) {
        if (!strncmp(lines[n], "/dev/", 5)) n++;
    }
    fclose(f);
    for (int i = n - 1; i >= 0; i--) {
        char dev[128], mnt[128];
        if (sscanf(lines[i], "%127s %127s", dev, mnt) == 2)
            mount(dev, mnt, NULL, MS_REMOUNT | MS_RDONLY, NULL);
    }
}

int main(int argc, char **argv) {
    const char *r = argc > 1 ? argv[1] : "";
    /* Run from an adb shell, the SIGTERM below ends adbd, then the shell, and the hangup (or a write to the closed
     * output) would end us before the restart: a session of our own, those signals ignored (found 2026-12-19) */
    signal(SIGHUP, SIG_IGN);
    signal(SIGPIPE, SIG_IGN);
    signal(SIGTERM, SIG_IGN);
    setsid();
    /* kexec: the display must still run when the next kernel takes over (as the bootloader leaves it). It goes off when
     * the last program using it ends: held open here, past rb-ui's end */
    if (!strcmp(r, "kexec") && open("/dev/graphics/fb0", O_RDWR) < 0) open("/dev/fb0", O_RDWR);
    sync();
    kill(-1, SIGTERM);   /* everything but init and us */
    usleep(500000);
    sync();
    ro_all();
    sync();
    if (!strcmp(r, "poweroff") || !strcmp(r, "shutdown"))
        return (int)syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2, LINUX_REBOOT_CMD_POWER_OFF, NULL);
    if (!strcmp(r, "kexec")) {
        /* The USB controller off the bus: it writes to memory by itself, and neither kernel's driver stops it here */
        int u = open("/config/usb_gadget/g1/UDC", O_WRONLY);
        if (u >= 0) {
            if (write(u, "\n", 1) != 1) perror("usb");
            close(u);
        }
        syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2, LINUX_REBOOT_CMD_KEXEC, NULL);
        r = "";   /* nothing was loaded: everything is closed already, so a restart */
    }
    if (*r)
        syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2, LINUX_REBOOT_CMD_RESTART2, r);
    syscall(SYS_reboot, LINUX_REBOOT_MAGIC1, LINUX_REBOOT_MAGIC2, LINUX_REBOOT_CMD_RESTART, NULL);
    perror("reboot");
    return 1;
}
