#!/system/bin/sh
# GoggleCam read-only device probe.
#
# Run on a rooted DJI Goggles N3 (e3t_zv300) or Goggles 2 (e3t_zv900) over
# adb or a root shell:
#     adb push tools/probe.sh /data/local/tmp/gogglecam_probe.sh
#     adb shell sh /data/local/tmp/gogglecam_probe.sh
# If /data/local/tmp is denied (N3 fw 1000+/G2), use /data/local/gogglecam_probe.sh
# or /data/gogglecam_probe.sh instead; tools/probe_adb.sh picks it automatically.
#
# It only reads kernel/device state (no writes, no module loading, no USB role
# changes).  Save the output as gogglecam-probe.txt and attach it to an issue.
# The `lsusb` section is empty unless a USB host-mode device is already
# attached; see docs/hardware.md for the host-role test procedure.

sec() {
    echo
    echo "=== $1 ==="
}

run() {
    echo "--- $*"
    "$@" 2>&1 || echo "(exit $?)"
}

shrun() {
    echo "--- sh -c: $1"
    sh -c "$1" 2>&1 || echo "(exit $?)"
}

echo "GoggleCam probe $(date 2>/dev/null || echo '?')"
sec identity
run id
run uname -a
run getprop ro.product.name
run getprop ro.product.device
run getprop ro.build.display.id
run getprop ro.build.version.incremental
run getprop ro.build.version.release
run getprop ro.build.fingerprint
run getprop ro.debuggable
run getprop sys.usb.config
run getprop sys.usb.state
run getprop service.adb.tcp.port
run getenforce
run cat /sys/fs/selinux/enforce

sec kernel_uvc_v4l2_usb
shrun "ls -l /proc/config.gz 2>&1; (zcat /proc/config.gz 2>/dev/null || cat /proc/config.gz 2>/dev/null) | grep -E 'CONFIG_(USB_VIDEO_CLASS|USB_GSPCA|MEDIA_USB_SUPPORT|MEDIA_SUPPORT|VIDEO_V4L2|VIDEO_DEV|USB_GADGET|USB_DWC3|USB_XHCI|USB_EHCI|USB_OHCI|USB_UHCI|USB_STORAGE|USB_NET_RNDIS|USB_F_RNDIS)'"
shrun "ls /lib/modules /system/lib/modules /vendor/lib/modules 2>&1"
shrun "ls /system/lib/modules 2>/dev/null | grep -Ei 'uvc|gspca|video|v4l|snd-usb|dwc|xhci' || true"
shrun "cat /proc/modules 2>&1 | grep -Ei 'uvc|gspca|video|v4l|dwc|xhci' || true"
shrun "ls -ld /sys/module/uvcvideo /sys/module/usb_f_uvc /sys/module/videobuf2_v4l2 /sys/module/videobuf2_common 2>&1; cat /sys/module/uvcvideo/version 2>&1"
shrun "ls -la /sys/kernel/debug/usb/uvcvideo 2>&1 | head -20"
run ls -l /dev/video0 /dev/video1 /dev/video2 /dev/media0
shrun "for d in /sys/class/video4linux/video*; do [ -e \"\$d/name\" ] && echo \"\$(basename \$d): \$(cat \$d/name 2>/dev/null)\"; done | head -40"
run ls -l /dev/bus/usb
shrun "ls -l /dev/bus/usb/*/* 2>&1"
run ls -l /dev/usb-ffs
run ls -l /sys/bus/usb/devices
run ls -l /sys/class/udc
run ls -l /sys/class/typec
run ls -l /sys/class/typec_usb_0/typec_usb
run cat /sys/class/typec_usb_0/typec_usb/otg_state
run cat /sys/class/typec/port0/data_role
run cat /sys/class/typec/port0/power_role
run cat /sys/class/udc/f9100000.usb/state
run ls -l /data/usb_debug /sys/kernel/debug/usb
run cat /sys/kernel/debug/usb/devices
shrun "for f in /sys/kernel/debug/usb/*/mode; do [ -e \"\$f\" ] && echo \"\$f=\$(cat \$f 2>/dev/null)\"; done"
shrun "for d in /sys/bus/usb/devices/*; do [ -f \"\$d/idVendor\" ] || continue; echo \"[\$d]\"; for a in idVendor idProduct manufacturer product serial busnum devnum bDeviceClass; do printf '  %s=' \"\$a\"; cat \"\$d/\$a\" 2>/dev/null; done; for i in \"\$d\"/*:*; do [ -d \"\$i\" ] || continue; printf '  %s class=' \"\${i##*/}\"; cat \"\$i/bInterfaceClass\" 2>/dev/null; done; done"

sec usb_role_and_markers
shrun "ls -l /data/sysmode/ 2>&1 | head -40"
shrun "cat /proc/cmdline 2>&1"
shrun "ls -l /vendor/lib64/gps.default.so /vendor/odji /data/local/tmp/odji 2>&1 | head -40"

sec display
shrun "cat /system/etc/gui/zv90x_gui_disp.json 2>/dev/null || cat /system/etc/gui/zv30x_gui_disp.json 2>/dev/null || ls /system/etc/gui 2>&1"
shrun "cat /proc/display/plane 2>&1 | head -40"
shrun "P=\$(pidof dji_glasses 2>/dev/null); echo pid=\$P; [ -n \"\$P\" ] && grep -E 'dmabuf|ion|gralloc' /proc/\$P/maps 2>&1 | head -20"
shrun "cat /proc/display/testcmd 2>&1 | head -5"
run cat /sys/class/graphics/fb0/virtual_size

sec libs_and_tools
shrun "ls -l /system/lib64/libjpeg.so /system/lib64/libusb.so /system/lib64/libavcodec.so /system/lib64/libduml_hal.so /system/lib64/libduml_fb.so /system/lib64/libmdcclient.so 2>&1"
shrun "ls -l /system/bin/dji_glasses /system/bin/dji_media_server /system/bin/setup_usb.sh /system/bin/lsusb /system/xbin/su 2>&1"
shrun "which busybox toybox grep lsusb setprop getprop 2>&1"
shrun "busybox 2>&1 | head -3"
shrun "id; cat /proc/self/attr/current 2>&1"
shrun "ls -lZ /dev/video0 /dev/bus/usb 2>&1 | head -20"
shrun "df -h /data/local/tmp 2>&1; grep -E 'MemTotal|MemAvailable' /proc/meminfo 2>&1"

sec end
echo "probe done"
