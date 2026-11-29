#!/system/bin/sh
MODDIR=${0%/*}
MM=/data/local/tmp/mm
LOG="$MODDIR/logs/boot.log"
mkdir -p "$MODDIR/logs" "$MODDIR/mm/run" "$MODDIR/mm/logs"
: > "$LOG"

echo "Starting a23_open_modem at $(date)" >> "$LOG"

# Stop Samsung rild so ModemManager owns the modem cleanly (RAM-only, reversible)
stop ril-daemon >> "$LOG" 2>&1
setprop ctl.stop ril-daemon 2>/dev/null

# Expose module runtime at /data/local/tmp/mm (matches compiled prefix & dynamic linker)
rm -rf "$MM"
ln -sfn "$MODDIR/mm" "$MM"
chmod 0755 "$MM/bin/qmicli" "$MM/bin/mmcli" "$MM/bin/dbus-daemon" \
    "$MM/bin/a23_ipa_init" "$MM/bin/android.hardware.mm-radio-service" \
    "$MM/sbin/ModemManager" "$MM/libexec/qmi-proxy" \
    "$MM/lib/ld-musl-aarch64.so.1" 2>/dev/null

export DBUS_SYSTEM_BUS_ADDRESS="unix:path=$MM/run/system_bus_socket"
rm -f "$MM/run/system_bus_socket"

# Wait for QRTR / modem
sleep 5
stop ril-daemon 2>/dev/null

# Initialize 4.19 downstream IPA v4.2 hardware pipes (QMAPv4: MAP|MUX|CHECKSUM = 0x1a)
ip link set rmnet_ipa0 mtu 9216 up >> "$LOG" 2>&1
"$MM/bin/a23_ipa_init" --init --egr 0x1a --ing 0x1a >> "$LOG" 2>&1

# Activate Primary GW USIM provisioning on Slot 1 (replaces Samsung rild)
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

# Keep critical daemons alive under Android low-memory pressure.
protect_from_oom() {
    for p in /proc/[0-9]*; do
        if tr '\0' ' ' < "$p/cmdline" 2>/dev/null | grep -q "$1"; then
            echo -1000 > "$p/oom_score_adj" 2>/dev/null
        fi
    done
}

# 1) Start D-Bus
setsid "$MM/lib/ld-musl-aarch64.so.1" --library-path "$MM/lib" \
    "$MM/bin/dbus-daemon" --config-file="$MM/etc/dbus-1/system.conf" --nofork \
    </dev/null >"$MODDIR/logs/dbus.log" 2>&1 &
for try in 1 2 3 4 5; do
    [ -S "$MM/run/system_bus_socket" ] && break
    sleep 1
done
protect_from_oom "/mm/bin/dbus-daemon"

# 2) Start ModemManager (patched for SM6225 IPA v4.2 QMAPv4 + no-udev qmapmux)
setsid "$MM/lib/ld-musl-aarch64.so.1" --library-path "$MM/lib" \
    "$MM/sbin/ModemManager" --log-file="$MODDIR/logs/mm.log" \
    </dev/null >/dev/null 2>&1 &
sleep 2
protect_from_oom "/mm/sbin/ModemManager"
for try in 1 2 3 4 5 6 7 8 9 10; do
    "$MM/bin/mmcli" --report-kernel-event="action=add,subsystem=net,name=rmnet_ipa0,uid=qcom-soc" >> "$LOG" 2>&1 && break
    sleep 0.5
done

# 3) Start mm-radio AIDL HAL (slot1 + slot2)
setsid "$MM/bin/android.hardware.mm-radio-service" </dev/null >"$MODDIR/logs/mm_radio.log" 2>&1 &
protect_from_oom "android.hardware.mm-radio-service"
echo "Daemons launched at $(date)" >> "$LOG"

until [ "$(getprop sys.boot_completed)" = "1" ]; do
    sleep 2
done
stop ril-daemon 2>/dev/null
settings put global adb_wifi_enabled 1 2>/dev/null

# Ensure 4G LTE preferred mode once modem is registered (retry while MM probes)
for try in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15; do
    "$MM/bin/mmcli" -m any --set-allowed-modes="2g|3g|4g" --set-preferred-mode=4g >> "$LOG" 2>&1 && break
    sleep 2
done
echo "Boot completed at $(date)" >> "$LOG"
