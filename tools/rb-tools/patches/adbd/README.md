# adbd for RobustBoot (plain Linux, static, musl)

Sources: Ubuntu's android-tools 4.2.2+git20130218 (the adbd Ubuntu Touch used), with Ubuntu's own patch set
(debian/patches, applied first), then these patches from Buildroot's `package/android-tools` (GPL-2.0, Buildroot
developers): out-of-tree build, musl, header and capability fixes.

RobustBoot builds adbd without OpenSSL: `adb_auth_client.c` is replaced by `auth-stub.c` (this adbd runs with
auth off, and RobustBoot is a recovery reached with the phone in hand), which takes it from 3.9 MB to a few
hundred KB. It speaks FunctionFS at /dev/usb-ffs/adb (set up by RobustBoot's init), stays root, and runs
/system/bin/sh for `adb shell`.
