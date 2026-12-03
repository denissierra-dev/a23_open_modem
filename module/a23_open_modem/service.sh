#!/system/bin/sh
MODDIR=${0%/*}
MM=/data/local/tmp/mm
LOG="$MODDIR/logs/boot.log"
CMD_LOG=/data/local/tmp/a23_open_modem_cmd.log
mkdir -p "$MODDIR/logs" "$MODDIR/mm/run" "$MODDIR/mm/logs"
: > "$LOG"

# Binder shell commands pass their output FD to Android services. A descriptor
# opened under /data/adb cannot be transferred to com.android.phone here.
run_android_cmd() {
    /system/bin/cmd "$@" </dev/null > "$CMD_LOG" 2>&1
    RESULT=$?
    cat "$CMD_LOG" >> "$LOG"
    return "$RESULT"
}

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

# IMS/VoLTE: operator P-CSCF fallback for networks that do not deliver it in
# WDS_GET_CURRENT_SETTINGS. This is plain operator configuration, not a blob.
mkdir -p "$MM/run"
cp -f "$MODDIR/config/pcscf.txt" "$MM/run/pcscf_fallback.txt" 2>/dev/null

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

# FLOSS IMS (phhusson/ims): select the open IMS service for com.android.phone.
# The APK lives in system/priv-app/PhhIms; the overlay just points
# config_ims_mmtel_package at me.phh.ims. Restart phone only when it was not
# already selected, so cold boots stay quiet.
setprop persist.sys.phh.ims.floss true
# Allow the IMS app UID to use NET_CAPABILITY_IMS (restricted network) and to
# bind sockets to the IMS PDN. This is the AOSP debug setting used by MTS.
IMS_UID=$(cmd package list packages -U me.phh.ims 2>/dev/null | sed -n 's/.*uid:\([0-9]*\).*/\1/p')
[ -n "$IMS_UID" ] && settings put global uids_allowed_on_restricted_networks "$IMS_UID"
if ! cmd overlay list 2>/dev/null | grep -q "\[x\].*me.phh.treble.overlay.flossims_telephony"; then
    run_android_cmd overlay enable --user 0 me.phh.treble.overlay.flossims_telephony
    echo "FLOSS IMS overlay enabled at $(date)" >> "$LOG"
    sleep 1
    kill -9 $(pidof com.android.phone) 2>/dev/null
fi

# Conservative AOSP carrier defaults disable VoLTE for most MVNO/MNOs. Enable
# voice/video IMS for the inserted SIM on its actual slot (detected below).
# com.android.phone may still be restarting right after boot_completed, so
# retry until the phone service answers.
READY=1
for key in carrier_volte_available_bool carrier_volte_provisioned_bool carrier_vt_available_bool; do
    KEY_READY=0
    for try in $(seq 1 30); do
        # The active phone slot may change while subscriptions are initialized.
        SLOT=$(dumpsys isub 2>/dev/null | sed -n 's/.*Logical SIM slot \([0-9]\): subId=[1-9][0-9]*/\1/p' | head -n 1)
        if [ -n "$SLOT" ]; then
            VALUE=$(/system/bin/cmd phone cc get-value -s "$SLOT" "$key" </dev/null 2>/dev/null)
            if echo "$VALUE" | grep -qE "^[[:space:]]*$key[[:space:]]+BOOLEAN[[:space:]]+true"; then
                KEY_READY=1
                break
            fi
            if echo "$VALUE" | grep -qE "^[[:space:]]*$key[[:space:]]+BOOLEAN[[:space:]]+false"; then
                echo "Carrier IMS setting $key on slot $SLOT, attempt $try at $(date)" >> "$LOG"
                run_android_cmd phone cc set-value -s "$SLOT" -p "$key" true
            fi
        fi
        sleep 5
    done
    if [ "$KEY_READY" != 1 ]; then
        READY=0
        echo "Carrier IMS $key not verified at $(date)" >> "$LOG"
    fi
done
if [ "$READY" = 1 ]; then
    SLOT=$(dumpsys isub 2>/dev/null | sed -n 's/.*Logical SIM slot \([0-9]\): subId=[1-9][0-9]*/\1/p' | head -n 1)
    OSLOT=0
    [ "$SLOT" = 0 ] && OSLOT=1
    run_android_cmd phone ims disable -s "$OSLOT"
    run_android_cmd phone ims enable -s "$SLOT"
    echo "Carrier IMS config verified on slot $SLOT at $(date)" >> "$LOG"
fi

echo "Boot completed at $(date)" >> "$LOG"
