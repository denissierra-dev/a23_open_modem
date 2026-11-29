#!/system/bin/sh
MODDIR=${0%/*}
LOG=/data/adb/ksu/log/open_modem_mount.log
: > "$LOG"
echo "Mounting VINTF manifest overlay for a23_open_modem at $(date)" >> "$LOG"
chcon -R u:object_r:vendor_configs_file:s0 "$MODDIR/vendor/etc/vintf/manifest" >> "$LOG" 2>&1
mount -t overlay overlay -o "lowerdir=$MODDIR/vendor/etc/vintf/manifest:/vendor/etc/vintf/manifest" /vendor/etc/vintf/manifest >> "$LOG" 2>&1
echo "mount vintf rc=$?" >> "$LOG"
ls -lZ /vendor/etc/vintf/manifest/android.hardware.mm-radio.xml >> "$LOG" 2>&1
