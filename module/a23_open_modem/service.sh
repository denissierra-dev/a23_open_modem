#!/system/bin/sh
MODDIR=${0%/*}
MM=/data/local/tmp/mm
LOG="$MODDIR/logs/boot.log"
mkdir -p "$MODDIR/logs" "$MODDIR/mm/run" "$MODDIR/mm/logs"
: > "$LOG"

echo "Starting a23_open_modem at $(date)" >> "$LOG"

stop ril-daemon >> "$LOG" 2>&1
setprop ctl.stop ril-daemon 2>/dev/null

rm -rf "$MM"
ln -sfn "$MODDIR/mm" "$MM"
chmod 0755 "$MM/bin/qmicli" "$MM/bin/mmcli" "$MM/bin/dbus-daemon" "$MM/bin/android.hardware.mm-radio-service" "$MM/sbin/ModemManager" "$MM/libexec/qmi-proxy" "$MM/lib/ld-musl-aarch64.so.1" 2>/dev/null

export DBUS_SYSTEM_BUS_ADDRESS="unix:path=$MM/run/system_bus_socket"
rm -f "$MM/run/system_bus_socket"

# Wait for QRTR / modem and activate Primary GW USIM provisioning on Slot 1 (replaces Samsung rild)
sleep 5
stop ril-daemon 2>/dev/null

for try in 1 2 3 4 5; do
    USIM_AID=$("$MM/bin/qmicli" -d qrtr://0 --uim-get-card-status 2>/dev/null | grep -A 3 "usim (2)" | grep -oE "([0-9A-F]{2}:){6,}[0-9A-F]{2}" | head -n 1)
    if [ -n "$USIM_AID" ]; then
        echo "Activating Primary GW USIM on slot 1 (AID=$USIM_AID)" >> "$LOG"
        "$MM/bin/qmicli" -d qrtr://0 --uim-change-provisioning-session="session-type=primary-gw-provisioning,activate=yes,slot=1,aid=$USIM_AID" >> "$LOG" 2>&1
        sleep 2
        break
    fi
    sleep 2
done

# 1) Start D-Bus
setsid "$MM/lib/ld-musl-aarch64.so.1" --library-path "$MM/lib" "$MM/bin/dbus-daemon" --config-file="$MM/etc/dbus-1/system.conf" --nofork </dev/null >"$MODDIR/logs/dbus.log" 2>&1 &
sleep 1

# 2) Start ModemManager
setsid "$MM/sbin/ModemManager" --log-file="$MODDIR/logs/mm.log" </dev/null >/dev/null 2>&1 &
sleep 2
"$MM/bin/mmcli" --report-kernel-event="action=add,subsystem=net,name=rmnet_ipa0,uid=qcom-soc" >> "$LOG" 2>&1

# 3) Start mm-radio AIDL HAL (slot1 + slot2)
setsid "$MM/bin/android.hardware.mm-radio-service" </dev/null >"$MODDIR/logs/mm_radio.log" 2>&1 &
echo "Daemons launched at $(date)" >> "$LOG"

until [ "$(getprop sys.boot_completed)" = "1" ]; do
    sleep 2
done
stop ril-daemon 2>/dev/null
settings put global adb_wifi_enabled 1 2>/dev/null
echo "Boot completed at $(date)" >> "$LOG"
