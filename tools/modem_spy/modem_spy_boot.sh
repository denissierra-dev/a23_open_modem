#!/system/bin/sh
# Arranque automatico de modem_spy en late_start (/data/adb/service.d)
# Captura el arranque en frio del modem sin interferir con rild ni VoLTE.

BASE="/data/adb/modem_spy"
LOGDIR="$BASE/logs"
SPY="$BASE/modem_spy.sh"

[ -f "$BASE/disabled" ] && exit 0
[ -x "$SPY" ] || exit 0

mkdir -p "$LOGDIR"

# 1) Guardar inmediatamente los mensajes del kernel del arranque en frio del modem
(
    BOOT_DMESG="$LOGDIR/03_dmesg_coldboot_$(date +%Y%m%d_%H%M%S).log"
    dmesg 2>/dev/null | grep -iE "modem|mpss|qmi|qrtr|glink|ipa|rmnet|pil|subsys|smem|smd|diag|rproc|q6v5|rmt_storage|tftp|boot" > "$BOOT_DMESG"

    # 2) Esperar a que termine el boot para no competir con rild / com.android.phone
    until [ "$(getprop sys.boot_completed)" = "1" ]; do
        sleep 2
    done
    sleep 15

    # 3) Iniciar captura completa (snapshot con QRTR/QMI + radio + tracefs ipa/rmnet + dmesg -w)
    "$SPY" start >/dev/null 2>&1
) </dev/null >/dev/null 2>&1 &
