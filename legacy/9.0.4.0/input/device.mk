
# EP1 only. Build separate kernel and SquashFS for the verified image0 span.
define Device/netgear_gs316ep
  $(Device/uimage-rt-loader)
  SOC := rtl8382
  DEVICE_VENDOR := NETGEAR
  DEVICE_MODEL := GS316EP
  IMAGE_SIZE := 14848k
  UIMAGE_MAGIC := 0x27051956
  UIMAGE_NAME := GS316EP
  IMAGES := ep1.bin
  IMAGE/ep1.bin := append-kernel | check-size 4096k | pad-to 4096k | append-rootfs | check-size 11264k
endef
TARGET_DEVICES += netgear_gs316ep
