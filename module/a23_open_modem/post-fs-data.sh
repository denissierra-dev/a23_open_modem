#!/system/bin/sh
MODDIR=${0%/*}
LOG=/data/adb/ksu/log/open_modem_mount.log
: > "$LOG"
echo "Mounting VINTF manifest overlay for a23_open_modem at $(date)" >> "$LOG"
# System app shipped by this module (FLOSS IMS) must carry system_file labels.
if [ -d "$MODDIR/system" ]; then
    chcon -R u:object_r:system_file:s0 "$MODDIR/system" >> "$LOG" 2>&1
    echo "chcon system rc=$?" >> "$LOG"
fi
# KernelSU legacy does not create new directories under the read-only /system,
# so merge our priv-app additions with an explicit overlay.
if [ -d "$MODDIR/system/priv-app" ]; then
    mount -t overlay overlay -o "lowerdir=$MODDIR/system/priv-app:/system/priv-app" /system/priv-app >> "$LOG" 2>&1
    echo "mount priv-app rc=$?" >> "$LOG"
    ls -lZ /system/priv-app/PhhIms/PhhIms.apk >> "$LOG" 2>&1
fi
if [ -d "$MODDIR/system/etc/permissions" ]; then
    mount -t overlay overlay -o "lowerdir=$MODDIR/system/etc/permissions:/system/etc/permissions" /system/etc/permissions >> "$LOG" 2>&1
    echo "mount permissions rc=$?" >> "$LOG"
fi
chcon -R u:object_r:vendor_configs_file:s0 "$MODDIR/vendor/etc/vintf/manifest" >> "$LOG" 2>&1
mount -t overlay overlay -o "lowerdir=$MODDIR/vendor/etc/vintf/manifest:/vendor/etc/vintf/manifest" /vendor/etc/vintf/manifest >> "$LOG" 2>&1
echo "mount vintf rc=$?" >> "$LOG"
ls -lZ /vendor/etc/vintf/manifest/android.hardware.mm-radio.xml >> "$LOG" 2>&1
