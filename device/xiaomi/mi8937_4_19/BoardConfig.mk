#
# RobustBoot: board config for mi8937 on kernel 4.19.
# The Android build looks for device/*/$(TARGET_DEVICE)/BoardConfig.mk; TARGET_DEVICE is mi8937_4_19 here.
# Set the kernel version switches first, then reuse Mi-Thorium's mi8937 board config unchanged.
#
MITHORIUM_KERNEL_VERSION := 4.19
TARGET_KERNEL_VERSION := 4.19

include device/xiaomi/mi8937/BoardConfig.mk

# Kernel: Mi-Thorium's prebuilt 4.19 kernel (2024-05-20) by default.
# The RobustBoot CI can point this at our own kernel with RB_PREBUILT_KERNEL=<path>.
ifneq ($(RB_PREBUILT_KERNEL),)
TARGET_PREBUILT_KERNEL := $(RB_PREBUILT_KERNEL)
endif
