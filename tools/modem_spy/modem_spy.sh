#!/system/bin/sh
# ==============================================================================
# A23 Modem & Silicon Spy (SM-A235M / Snapdragon 680 bengal)
# Registra de forma persistente:
#   1) Mapa estatico del silicio, servicios QRTR/QMI, DT nodes e interfaces.
#   2) Comunicacion RIL/QMI en vivo (logcat -b radio, rotado: 5 x 4MB).
#   3) Eventos kernel <-> silicio via tracefs (ipa, rmnet, rpm_smd, rotado).
#   4) Eventos dmesg del kernel relacionados con modem/qrtr/glink/ipa/pil.
#
# Uso:
#   modem_spy.sh start     - Genera mapa + inicia captura persistente en 2do plano
#   modem_spy.sh stop      - Detiene captura y apaga tracepoints del kernel
#   modem_spy.sh status    - Muestra estado de procesos y logs acumulados
#   modem_spy.sh snapshot  - Genera solo un nuevo mapa estatico del silicio
# ==============================================================================

BASE="/data/adb/modem_spy"
LOGDIR="$BASE/logs"
PIDDIR="$BASE/pids"
TRACEFS="/sys/kernel/tracing"

mkdir -p "$LOGDIR" "$PIDDIR"

ts() {
    date "+%Y%m%d_%H%M%S"
}

write_snapshot() {
    SNAP="$LOGDIR/00_silicon_map_$(ts).log"
    {
        echo "================================================================"
        echo "A23 MODEM & SILICON SNAPSHOT - $(date)"
        echo "Kernel: $(uname -a)"
        echo "================================================================"

        echo ""
        echo "[1] SUBSISTEMAS DEL SILICIO (/sys/bus/msm_subsys)"
        for d in /sys/bus/msm_subsys/devices/subsys*; do
            [ -d "$d" ] || continue
            echo "  $(basename "$d"): name=$(cat "$d/name" 2>/dev/null) state=$(cat "$d/state" 2>/dev/null) restart_level=$(cat "$d/restart_level" 2>/dev/null)"
        done

        echo ""
        echo "[2] SERVICIOS QRTR / QMI ACTIVOS (Node 0=Modem, 1=AP, 5=ADSP, 10=CDSP)"
        if [ -x /vendor/bin/qrtr-lookup ]; then
            /vendor/bin/qrtr-lookup 2>&1
        else
            echo "  qrtr-lookup no encontrado"
        fi

        echo ""
        echo "[3] DISPOSITIVOS /dev DEL MODEM Y BUS"
        ls -l /dev/diag /dev/smd* /dev/at_usb* /dev/ipa* /dev/wwan* /dev/subsys* /dev/qsee* /dev/rmnet* 2>/dev/null

        echo ""
        echo "[4] INTERFACES DE RED DEL MODEM (IPA / RMNET)"
        ip -d link show 2>/dev/null | grep -A 3 -E "rmnet|ipa"
        echo "--- Direcciones IP ---"
        ip addr show 2>/dev/null | grep -A 5 -E "rmnet|ipa"

        echo ""
        echo "[5] PROCESOS QUE HABLAN CON EL MODEM / SILICIO"
        ps -AZ 2>/dev/null | grep -E "qrtr|pd-mapper|rmt_storage|tftp_server|rild|imsd|mcpsd_bridge|time_daemon|sensors\.qti" | grep -v grep

        echo ""
        echo "[6] DEVICE TREE NODES CLAVE PARA KERNEL 6.6 (/proc/device-tree/soc)"
        ls -1 /proc/device-tree/soc/ 2>/dev/null | grep -iE "modem|mpss|mss|ipa|glink|smem|smp2p|qrtr|rmnet|pil|q6v5|tcsr|rpm|smd"

        echo ""
        echo "[7] SOCKETS Y FDs DE rild"
        RPID=$(pidof rild 2>/dev/null)
        if [ -n "$RPID" ]; then
            echo "  rild PID=$RPID, total FDs=$(ls /proc/$RPID/fd 2>/dev/null | wc -l)"
            ls -l /proc/$RPID/fd 2>/dev/null | grep -E "/dev/|socket:" | head -n 60
        else
            echo "  rild no esta corriendo"
        fi
    } > "$SNAP"
    ln -sf "$SNAP" "$LOGDIR/00_silicon_map_latest.log"
    echo "Snapshot guardado en: $SNAP"
}

TRACE_EVENTS="ipa rmnet"
[ "$2" = "--with-rpm" ] && TRACE_EVENTS="ipa rmnet rpm_smd"

start_trace_loop() {
    # Activar tracepoints de interfaz kernel <-> silicio del modem
    echo 0 > "$TRACEFS/tracing_on" 2>/dev/null
    echo "" > "$TRACEFS/trace" 2>/dev/null
    for ev in ipa rmnet rpm_smd; do
        [ -f "$TRACEFS/events/$ev/enable" ] && echo 0 > "$TRACEFS/events/$ev/enable" 2>/dev/null
    done
    for ev in $TRACE_EVENTS; do
        [ -f "$TRACEFS/events/$ev/enable" ] && echo 1 > "$TRACEFS/events/$ev/enable" 2>/dev/null
    done
    echo 1 > "$TRACEFS/tracing_on" 2>/dev/null

    # Lector rotativo de trace_pipe (max ~4MB por archivo, 2 archivos)
    setsid sh -c '
        OUT="'"$LOGDIR"'/02_kernel_silicon_trace.log"
        OLD="'"$LOGDIR"'/02_kernel_silicon_trace.log.1"
        MAXBYTES=4194304
        echo "=== TRACE START $(date) (events: '"$TRACE_EVENTS"') ===" >> "$OUT"
        COUNT=0
        while IFS= read -r line; do
            echo "$line" >> "$OUT"
            COUNT=$((COUNT + 1))
            if [ $((COUNT % 200)) -eq 0 ]; then
                SZ=$(wc -c < "$OUT" 2>/dev/null || echo 0)
                if [ "$SZ" -ge "$MAXBYTES" ]; then
                    mv -f "$OUT" "$OLD"
                    echo "=== TRACE ROTATED $(date) ===" > "$OUT"
                fi
            fi
        done < "'"$TRACEFS"'/trace_pipe"
    ' </dev/null >/dev/null 2>&1 &
    echo $! > "$PIDDIR/trace.pid"
}

start_radio_log() {
    # logcat -b radio rotado automaticamente por el propio logcat (5 x 4MB = 20MB max)
    setsid logcat -b radio -v threadtime -f "$LOGDIR/01_qmi_ril_live.log" -r 4096 -n 5 </dev/null >/dev/null 2>&1 &
    echo $! > "$PIDDIR/radio.pid"
}

start_dmesg_log() {
    # Captura persistente de eventos kernel del modem/silicio
    setsid sh -c '
        OUT="'"$LOGDIR"'/03_dmesg_modem.log"
        echo "=== DMESG MODEM START $(date) ===" >> "$OUT"
        dmesg -w 2>/dev/null | grep -iE --line-buffered "modem|mpss|qmi|qrtr|glink|ipa|rmnet|pil|subsys|smem|smd|diag|rproc|q6v5|rmt_storage|tftp" >> "$OUT"
    ' </dev/null >/dev/null 2>&1 &
    echo $! > "$PIDDIR/dmesg.pid"
}

is_alive() {
    [ -f "$1" ] || return 1
    P=$(cat "$1" 2>/dev/null)
    [ -n "$P" ] && kill -0 "$P" 2>/dev/null
}

do_stop() {
    for f in radio.pid trace.pid dmesg.pid; do
        if [ -f "$PIDDIR/$f" ]; then
            P=$(cat "$PIDDIR/$f" 2>/dev/null)
            if [ -n "$P" ]; then
                # Matar hijos y proceso principal
                pkill -P "$P" 2>/dev/null
                kill "$P" 2>/dev/null
            fi
            rm -f "$PIDDIR/$f"
        fi
    done

    # Apagar tracepoints para dejar 0 overhead en el kernel
    echo 0 > "$TRACEFS/tracing_on" 2>/dev/null
    for ev in ipa rmnet rpm_smd; do
        [ -f "$TRACEFS/events/$ev/enable" ] && echo 0 > "$TRACEFS/events/$ev/enable" 2>/dev/null
    done
    echo "modem_spy detenido y tracepoints desactivados."
}

do_start() {
    do_stop >/dev/null 2>&1
    write_snapshot
    start_radio_log
    start_trace_loop
    start_dmesg_log
    echo "modem_spy iniciado. Logs persistentes en: $LOGDIR"
}

do_status() {
    echo "=== ESTADO DE modem_spy ==="
    for name in radio trace dmesg; do
        if is_alive "$PIDDIR/$name.pid"; then
            echo "  [$name] ACTIVO (PID $(cat "$PIDDIR/$name.pid"))"
        else
            echo "  [$name] DETENIDO"
        fi
    done
    echo "=== LOGS PERSISTENTES ($LOGDIR) ==="
    ls -lh "$LOGDIR" 2>/dev/null
}

case "$1" in
    start)    do_start ;;
    stop)     do_stop ;;
    status)   do_status ;;
    snapshot) write_snapshot ;;
    *)
        echo "Uso: $0 {start|stop|status|snapshot}"
        exit 1
        ;;
esac
