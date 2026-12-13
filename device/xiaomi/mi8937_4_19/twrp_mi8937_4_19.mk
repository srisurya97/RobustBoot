#
# RobustBoot: product definition for mi8937 on kernel 4.19.
#
MITHORIUM_KERNEL_VERSION := 4.19
TARGET_KERNEL_VERSION := 4.19

# PRODUCT_RELEASE_NAME is used by the common tree to find files in out/target/product/<name>/
PRODUCT_RELEASE_NAME := mi8937_4_19

# Everything else comes from Mi-Thorium's mi8937 device makefile (crypto, dynamic partitions, common tree)
$(call inherit-product, device/xiaomi/mi8937/device.mk)

PRODUCT_DEVICE := mi8937_4_19
PRODUCT_NAME := twrp_mi8937_4_19
BOARD_VENDOR := Xiaomi
PRODUCT_BRAND := Xiaomi
PRODUCT_MODEL := MSM8937
PRODUCT_MANUFACTURER := Xiaomi
TARGET_VENDOR := Xiaomi
