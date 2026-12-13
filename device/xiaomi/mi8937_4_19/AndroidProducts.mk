#
# RobustBoot: wrapper product for the Mi-Thorium mi8937 TWRP tree on kernel 4.19.
# Recreates the (unpublished) "mi8937_4_19" product that the installed TWRP 3.7.1_12-0 was built as.
#
PRODUCT_MAKEFILES := \
    $(LOCAL_DIR)/twrp_mi8937_4_19.mk

COMMON_LUNCH_CHOICES := \
    twrp_mi8937_4_19-userdebug \
    twrp_mi8937_4_19-eng
