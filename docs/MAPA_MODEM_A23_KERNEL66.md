# Mapa Técnico Forense del Módem — Samsung Galaxy A23 4G (`SM-A235M`)
**Objetivo:** Controlador propio de módem sobre `AF_QIPCRTR` / QMI (independiente de Samsung) + Preparación de migración a **Kernel Linux 6.6 (mainline/GKI)**.

**Plataforma analizada:**
- **Dispositivo / SoC:** Samsung Galaxy A23 4G (`SM-A235M` / `a23ub`), Qualcomm Snapdragon 680 (`bengal` / `SM6225`, `androidboot.revision=9`, `androidboot.baseband=msm`).
- **Base actual:** Android 16 Treble GSI (`BP4A.251205.006`) sobre vendor stock Samsung Android 11 (`RP1A.200720.012`), kernel `4.19.157-perf`, KernelSU-Next `v3.2.0-legacy`.
- **Operador capturado:** Claro Honduras (`MCC=708`, `MNC=001` / `708001`).
- **Evidencia analizada (38 MB reales, 0 suposiciones):**
  - **Captura 1 (`run1_overnight_20261128_1012`, 21 MB):** Arranque en frío (`03_dmesg_coldboot_20261127_222841.log`, 592 líneas) + ~12 h en reposo/baja señal (`50,087` líneas radio logcat, `61,070` líneas tracefs, `2,227` líneas dmesg, 3 snapshots de silicio).
  - **Captura 2 (`run2_street_10km_20261128_1151`, 17 MB):** Recorrido real de ~10 km + recarga/SMS/USSD + regreso a baja señal (`28,396` líneas radio logcat, `62,913` líneas tracefs, `2,030` líneas dmesg, 1 snapshot de silicio).
  - **Filtrado de ruido aplicado:** Se descartaron `86,211` líneas de `tracing_mark_write` (`59,564` en `run1` + `26,647` en `run2`), ciclos rutinarios repetitivos de `idle_sleep_enter3/exit3` (`19,908` líneas resumidas estadísticamente) y logs repetitivos de framework/UI.

---

## 1. Secuencia exacta de arranque en frío del silicio del módem (`run1` coldboot)

### 1.1 Mapa de memoria reservada del silicio (`0.000000s`, `03_dmesg_coldboot`)
El bootloader y el Device Tree reservan exactamente estas regiones físicas antes de iniciar los drivers:

| Nodo `reserved-memory` | Dirección física | Tamaño / Rol observado | Subsistemas consumidor |
| :--- | :--- | :--- | :--- |
| `smem_region@46000000` | `0x46000000` | SMEM compartida (`apss=0x460088b8`, `rpm=0x46009e98`, `modem=0x4600ae58`, `dsps=0x4600c238`) | `soc:qcom,smem` |
| `modem_region@4ab00000` | `0x4ab00000` *(PIL carga desde `0x49f00000` hasta `0x51400000`, 117 MiB)* | Firmware MPSS (`modem.mdt` + `modem.b02..b29`) | `6080000.qcom,mss` |
| `pil_video_region@51400000` | `0x51400000` | Firmware Venus (`venus.mdt`) | `5ab0000.qcom,venus` |
| `pil_adsp_region@53800000` | `0x53800000` *(ADSP carga `0x53800000..0x57300000`, CDSP `0x51a00000..0x53800000`)* | Firmware ADSP / LPASS | `ab00000.qcom,lpass` |
| `ipa_fw_region@55600000` | `0x55600000` *(PIL carga `0x57300000..0x57305000`)* | Firmware uC de IPA (`ipa_fws`) | `soc:qcom,ipa_fws` |
| `ipa_gsi_region@55610000` | `0x55610000` | Firmware GSI de IPA | `qcom,ipa@0x5800000` |
| `modem_shared_mem_region@d0000000` | `0xd0000000` | **96 MiB** (`modem-removed-dma-pool`) para DHMS/memshare | `soc:qcom,memshare:qcom,client_4` |

### 1.2 Cronología real de arranque en frío (del kernel a `rild` estable)

1. **`0.246s – 0.259s` — Enlace de memoria reservada:** `platform` enlaza `lpass`, `qcom,smem`, `venus`, `6080000.qcom,mss` y `qcom,ipa_fws` a sus nodos `reserved-memory`.
2. **`0.363s – 0.511s` — RPM / SMEM / Relojes:**
   - `0.363s`: `qcom_glink_rpm soc:rpm-glink: failed to register early notif -22` (warning inofensivo).
   - `0.364s`: `qcom_smd_rpm_probe: RPM-SMD running version 0`.
   - `0.501s`: `sec_debug_summary` lee `SMEM_ID_VENDOR2=0x88` (`size=0x4980`) y localiza los descriptores en SMEM.
   - `0.511s`: `qcom-clk-smd-rpm` registra relojes RPM.
3. **`0.470s – 0.637s` — Probe diferido de IPA y SMMU:**
   - `0.470s`, `0.569s`, `0.571s`: `ipa3_pre_init` falla temporalmente (`fail to register with bus mgr!`) y difiere probe.
   - `0.612s`, `0.637s`: `ipa3_smp2p_probe` devuelve `-517` (`-EPROBE_DEFER`) esperando el bit `smp2p clk resp`.
   - `0.612s – 0.622s`: Se enlazan los 3 contextos SMMU de IPA a `c600000.apps-smmu`: `soc:ipa_smmu_ap` (group 0), `soc:ipa_smmu_wlan` (group 1), `soc:ipa_smmu_uc` (group 2).
4. **`0.715s – 1.002s` — Registro de drivers PIL, Memshare y CoreSight:**
   - `0.717s`: `subsys-pil-tz 6080000.qcom,mss` enlazado a `regulator.26`; `soc:qcom,ipa_fws` y `soc:qcom,memshare` inicializados.
   - `0.728s`: `sec_smem:sec_smem_probe() loading success!!`.
   - `1.001s – 1.002s`: `modem_rfxe` y `modem_etm0` inicializados.
5. **`1.985s – 1.994s` — Notificador SSR y plano de datos:**
   - `1.985s`: `adsprpc` registra notificador SSR para `modem`.
   - `1.994s`: `rmnet_ipa3 started initialization`, `RNDIS_IPA module is loaded`.
6. **`9.343s – 9.373s` — Montaje de particiones críticas de firmware y EFS (`init`):**
   - `/dev/block/bootdevice/by-name/dsp` $\rightarrow$ `/vendor/dsp` (`ext4`)
   - `/dev/block/bootdevice/by-name/apnhlos` $\rightarrow$ `/vendor/firmware_mnt` (`vfat`, path de `firmware_class.path=/vendor/firmware_mnt/image`)
   - `/dev/block/bootdevice/by-name/modem` $\rightarrow$ `/vendor/firmware-modem` (`vfat`, aquí reside `modem.mdt` + `modem.b*`)
   - `/dev/block/bootdevice/by-name/efs` $\rightarrow$ `/mnt/vendor/efs` (`ext4`) *(Nota: `sec_efs` en `/efs` falla por directorio ausente en GSI, sin impedir el arranque del módem)*.
7. **`13.725s` — `vendor.ipacm`:** Arranca (PID `1519`) y bloquea en `ipa3_ioctl:1724 IPA not ready, waiting for init completion`.
8. **`14.293s – 14.622s` — Arranque PIL de CDSP (`Node 10`) y ADSP (`Node 5`):**
   - `cdsp` (`b300000.qcom,turing`) y `adsp` (`ab00000.qcom,lpass`) salen de reset, confirman `irq/35-smp2p` y `irq/34-smp2p` (`Power/Clock ready`), y disparan dos instancias de `qcom_smd_qrtr_probe` (`[qrtr_rx]` PIDs `1562`, `1594`).
9. **`14.831s – 14.940s` — Arranque PIL de `ipa_fws` e inicialización completa de IPA:**
   - `14.831s`: `ipa_fws` carga `0x57300000..0x57305000`, sale de reset a `14.881s` (`IPA FW loaded successfully`).
   - `14.926s – 14.929s`: `IPA SSR=True, SG=True, Napi=True` $\rightarrow$ `IPA driver initialization was successful` $\rightarrow$ `ipa3_wwan_probe: rmnet_ipa completed initialization` (crea `rmnet_ipa0`).
10. **`15.334s – 15.477s` — Demonios base de espacio de usuario (ANTES de encender el módem):**
    - `15.334s`: `vendor.qrtr-ns` (PID `1817`) — Name Service de QRTR. Inmediatamente los clientes QMI del kernel se conectan a `SSCTL` de ADSP y CDSP (`15.384s – 15.386s`).
    - `15.443s`: `vendor.rmt_storage` (PID `1858`) — Detecta subsistema módem y queda en `Done with init now waiting for messages!` (`15.477s`).
    - `15.455s`: `vendor.tftp_server` (PID `1861`) — Servidor RFS/TFTP sobre QRTR (`service 4096`).
    - *(En paralelo arranca `pd-mapper`, PID `1823`, sirviendo QMI `SERVREG_LOC` service `64`)*.
11. **`16.383s – 17.552s` — Carga PIL y arranque del Módem MPSS (`6080000.qcom,mss`, `Node 0`):**
    - `16.383s`: `subsys-restart` inicia `modem` $\rightarrow$ `memshare` e `ipa-wan` procesan `SUBSYS_BEFORE_POWERUP`.
    - `16.389s – 17.224s`: `ueventd` (vía sysfs fallback porque el módem está en `/vendor/firmware-modem/image/` y no en `/vendor/firmware_mnt/image/`) carga en **835 ms** todos los segmentos ELF: `modem.mdt`, `modem.b02`..`b12`, `b14`..`b19`, `b22`..`b29` en `0x49f00000..0x51400000`.
    - `17.516s`: `modem: Brought out of reset`.
    - `17.543s – 17.546s`: `irq/33-smp2p` entrega `Subsystem error monitoring/handling services are up` y `Power/Clock ready interrupt received`.
    - `17.549s – 17.551s`: `qcom_smd_qrtr_probe` crea el transporte QRTR hacia `Node 0` (`[qrtr_rx]` PID `2159`).
    - `17.552s`: `memshare`, `adsprpc` e `ipa-wan` procesan `SUBSYS_AFTER_POWERUP`.
12. **`17.554s – 17.697s` — Handshake QMI inicial, lectura EFS y arranque IPA-Modem:**
    - `17.554s – 17.557s`: Kernel se enlaza a `SSCTL` (service `43`) y `SERVREG_NOTIF` (service `66`, instancia `180`) del módem.
    - `17.558s – 17.697s`: **El módem solicita inmediatamente sus particiones EFS a `rmt_storage` (QMI `RMTFS` service `14`)**:
      - Abre `/boot/modem_fs1` (`req_h 0x1`), `/boot/modem_fs2` (`req_h 0x2`), pide buffer DMA compartido (`req_size=1,572,864` bytes / 1.5 MiB de `2,097,152` disponibles), y abre `/boot/modem_fsg` (`req_h 0x4`).
      - Lee cabeceras de 512 bytes en `offset=512` de `fsg`, `fs1` y `fs2` (`17.563s – 17.571s`).
      - Lee la imagen activa completa de `/boot/modem_fs1` (`offset=1024`, `size=1,571,840` bytes en 6 ms, `17.577s – 17.583s`).
      - Sincroniza escribiendo `1,572,864` bytes en `/boot/modem_fs2` (`offset=0`, `17.668s – 17.697s`).
    - `17.688s – 17.695s`: El driver IPA del kernel envía `QMI_IPA_INIT_MODEM_DRIVER_REQ_V01` (service `49`) y recibe respuesta en **7 ms**.
13. **`~22:28:42` (~20s–50s uptime) — Arranque de `rild`:**
    - Al iniciar `rild` (`libsec-ril.so`), los primeros `qmi_client_init_instance` devuelven `-3` (`22:28:42.022`) mientras terminan de publicarse los servicios QRTR de `Node 0`, y 1 segundo después (`22:28:43.023`) inicializa sus 14 clientes QMI internos y arranca `RxWmsBindSubscription`.
    - En Android 16 GSI, `ActivityManager` reinicia `com.android.phone` / `rild` 2–3 veces por el timeout de 5 s de arranque (`SOLUCION_VOLTE_A23_RUTA_A.txt`), quedando estable hacia el segundo `~50s` (`22:29:48`).

### 1.3 Equivalencia Kernel 4.19 (downstream) $\rightarrow$ Kernel Linux 6.6 (mainline/GKI)

| Componente 4.19 observado en A23 | Driver Linux 6.6 Mainline (`CONFIG_*`) | Nodos DT detectados en `/proc/device-tree/soc/` | Notas críticas para 6.6 |
| :--- | :--- | :--- | :--- |
| `qcom,smem` | `drivers/soc/qcom/smem.c` (`CONFIG_QCOM_SMEM`) | `qcom,smem` | Usa `smem_region@46000000`. |
| `qcom,smp2p-*` | `drivers/soc/qcom/smp2p.c` (`CONFIG_QCOM_SMP2P`) | `qcom,smp2p-modem`, `qcom,smp2p-adsp`, `qcom,smp2p-cdsp`, `qcom,smp2p_sleepstate`, `qcom,smp2p_interrupt_rdbg_{2,5}_{in,out}` | Indispensable para señal `Power/Clock ready` (`irq/33-smp2p`) y SSR. |
| `qcom,glink` / `rpm-glink` / `qcom,rpm-smd` | `drivers/rpmsg/qcom_glink_smem.c` (`CONFIG_RPMSG_QCOM_GLINK_SMEM`) + `qcom_smd_rpm` (`CONFIG_QCOM_SMD_RPM`) | `qcom,glink`, `qcom,glinkpkt`, `rpm-glink`, `qcom,rpm-smd`, `qcom,rpm-stats@4600000`, `qcom,rpm-master-stats@45f0150` | En SM6225/Bengal el transporte a `modem`/`adsp`/`cdsp` es GLINK-SMEM; RPM usa SMD/GLINK (`IRQ 25`, `IRQ 302`, `IRQ 317`). |
| `qcom_smd_qrtr` | `net/qrtr/smd.c` + `net/qrtr/qrtr.c` (`CONFIG_QRTR_SMD`) | Transporte sobre canal RPMSG/GLINK `IPCRTR` | **100% estándar en Linux 6.6.** Provee `AF_QIPCRTR` idéntico al actual. |
| `subsys-pil-tz` (`6080000.qcom,mss`) | `drivers/remoteproc/qcom_q6v5_pas.c` (`CONFIG_QCOM_Q6V5_PAS`) + `qcom_sysmon` | `qcom,mss@6080000` | En SM6225 (PAS/TZ), el módem se autentica vía TrustZone (`PAS_ID=4`), igual que ADSP (`PAS_ID=1`) y CDSP (`PAS_ID=18`). Usar `firmware-name = "modem.mdt"` (o `.mbn`). |
| `qcom,ipa@0x5800000` + `qcom,ipa_fws` | `drivers/net/ipa/` (`CONFIG_QCOM_IPA`) | `qcom,ipa@0x5800000`, `qcom,ipa_fws`, `qcom,rmnet-ipa`, `ipa_smmu_ap`, `ipa_smmu_uc`, `ipa_smmu_wlan` | `drivers/net/ipa` en 6.6 ya gestiona `ipa_fws` y QMI `IPA` (`service 49`) internamente sin necesitar `ipacm` ni `rmnet_ipa3` downstream. Verificar versión IPA (v4.x en SM6225, reportada como `IPA ver 16` en downstream). |
| `rmnet_ipa3` / `rmnet_data*` | `drivers/net/ethernet/qualcomm/rmnet/` (`CONFIG_RMNET`) | Multiplexación QMAP vía Netlink (`ip link add ... type rmnet mux_id N`) | Reemplaza por completo `rmnet_vnd_ioctl` (`0x89fa`/`0x89fb`) y `/dev/wwan_ioctl`. |
| `soc:qcom,memshare` | No requerido en kernel mainline si `rmtfs` usa `qcom_rmtfs_mem` (`CONFIG_QCOM_RMTFS_MEM`) | `modem_shared_mem_region@d0000000` (96 MiB) | `qcom_rmtfs_mem` expone la memoria reservada a `rmtfs` para servicio `14` (`RMTFS`). Si el módem pide DHMS (`service 52`), requiere cliente/driver memshare o reservar la región en DT. |
| `sec_smem@0` | **Propietario Samsung (NO existe en 6.6)** | `sec_smem@0`, `modem_etm0`, `modem_rfxe` | Solo rellena métricas de depuración Samsung (`vendor1->apps_stat.clk` y `sec_debug_summary`). **No es necesario** para arrancar el módem ni para QMI/IPA. |

---

## 2. Mapa completo de servicios QRTR / QMI (`Node 0` vs `Node 1 / 5 / 10`)

Comparando los 3 snapshots capturados (`221638`, `222913` tras coldboot, y `101200` 12 horas después), el conjunto de servicios es **100% determinista e idéntico: exactamente 105 entradas** en todos los arranques:
- **`Node 0` (Modem MPSS):** 45 servicios.
- **`Node 1` (AP Linux):** 42 servicios (mayormente `DIAG` + `tftp_server` + `rmt_storage` + `pd-mapper` + `IPA`).
- **`Node 5` (ADSP/LPASS):** 12 servicios.
- **`Node 10` (CDSP):** 6 servicios.

### 2.1 Servicios QMI Estándar Qualcomm en `Node 0` (Modem MPSS)

| Service ID | Ver | Inst | Port | Nombre Estándar QMI | Rol / Evidencia en logs | Criticidad (Controlador propio) |
| :---: | :---: | :---: | :---: | :--- | :--- | :--- |
| **1** | 1 | 0 | 56 | **WDS** (Wireless Data Service) | Activación/cierre PDN (`RxStartNetworkInterface`, `QmiWdsStopNetworkInterface`, `QmiWdsQosIndCallback` 815 eventos, `QmiWdsGlobalIndCallback` 258 eventos). | **CRÍTICO** (Datos + IMS PDN) |
| **2** | 1 | 0 | 71 | **DMS** (Device Management Service) | Estado operativo del módem (`ONLINE`/`LPM`), IMEI, versión baseband, capacidades RF. | **CRÍTICO** (Encendido/info) |
| **3** | 1 | 0 | 54 | **NAS** (Network Access Service) | Registro PLMN (`708001`), RAT (`LTE/UMTS/GSM`), señal (`RSRP/RSRQ/RSSI`), `SyncNasSysInfo`, `RxGetRfBandInfo`, NITZ (`29` eventos). | **CRÍTICO** (Señal y red) |
| **4** | 1 | 0 | 57 | **QOS** (Quality of Service) | Flujos QoS (`InitQmiQosService`, `QOS_FLOW_ENABLED/DISABLED` `809` eventos). | **Importante** (VoLTE QCI=1) |
| **5** | 1 | 0 | 72 | **WMS** (Wireless Messaging Service) | SMS entrantes/salientes (`RxWmsBindSubscription`, `QMI_WMS_SEND_ACK_RESP: SUCCESS` x3 en `run2`, `QMI_WMS_GET_SMSC_ADDRESS_RESP`). | **Importante** (SMS) |
| **7** | 1 | 0 | 59 | **AUTH** (Authentication Service) | Autenticación EAP/AKA legacy (complementario a UIM). | Opcional |
| **8** | 1 | 0 | 60 | **AT** (AT Command Forwarding) | Reenvío de comandos AT al módem. | Opcional |
| **9** | 2 | 0 | 53 | **VOICE** (Voice Service v2) | Llamadas CS (2G/3G), USSD (`UNSOL_ON_USSD` en `run2`), estado de llamadas y supplementary services. | **CRÍTICO** (Voz CS + USSD) |
| **10** | 2 | 0 | 55 | **CAT** (Card Application Toolkit v2) | SIM Toolkit (STK): `37` comandos `SEND_SMS` en `run2`, `SET_UP_MENU`, `PROVIDE_LOCAL_INFORMATION` en `run1`. | Opcional (útil para STK) |
| **11** | 1 | 0 | 65 | **UIM** (User Identity Module) | Estado SIM, lectura EF, `SIM_AUTHENTICATION` (`26` peticiones AKA/AUTS en `run1`+`run2` para VoLTE). | **CRÍTICO** (SIM + AKA) |
| **12** | 1 | 0 | 52 | **PBM** (Phonebook Management) | Agenda SIM y números de emergencia (`UNSOL_EMERGENCY_NUMBER_LIST`). | Opcional |
| **15** | 1 | 0 | 20 | **TEST** (QMI Test Service) | Pruebas de loopback QMI. | No necesario |
| **16** | 2 | 0 | 81 | **LOC** (Location Service v2) | GNSS / GPS del módem. | Opcional (GPS) |
| **17** | 1 | 0 | 41 | **SAR** (Specific Absorption Rate) | Control de potencia RF por proximidad/cabeza. | Opcional |
| **22** | 1 | 0 | 25 | **TIME** (Time Service) | Sincronización de reloj módem $\leftrightarrow$ `time_daemon`. | Opcional |
| **23** | 1 | 0 | 24 | **TS** (Thermal Sensors) | Lectura de sensores térmicos del módem. | Opcional |
| **24** | 1 | 0 | 23 | **TMD** (Thermal Mitigation Device) | Throttling térmico del módem. | Opcional |
| **26** | 1 | 0 | 58 | **WDA** (Wireless Data Administrative) | Negociación formato QMAP/agg entre módem e IPA (`ProcessWdaReleaseQmiClient` x24). | **CRÍTICO** (Config QMAP/IPA) |
| **29** | 1 | 0 | 62 | **CSVT** (Circuit Switched Videotelephony) | Videollamada 3G CS legacy. | No necesario |
| **34** | 1 | 0 | 44 | **COEX** (Coexistence Service) | Coexistencia RF LTE/Wi-Fi/BT. | Opcional |
| **36** | 1 | 0 | 26 | **PDC** (Persistent Device Config) | Perfiles MBN de operador en el módem. | Opcional (solo cambio MBN) |
| **41** | 1 | 1 | 45 | **RFRPE** (RF Radiated Perf Enhancement) | Sintonía de antena. | Opcional |
| **42** | 1 | 0 | 70 | **DSD** (Data System Determination) | Selección de RAT preferida para datos (`SyncNasSysInfo - prefDataTech changed`). | **Importante** (Handover datos) |
| **43** | 2 | 18 | 1 | **SSCTL** (Subsystem Control v2) | Control de apagado/reinicio ordenado del módem (`sysmon-qmi` kernel, `17.554s`). | **CRÍTICO** (Kernel `qcom_sysmon`) |
| **49** | 1 | 2 | 28 | **IPA** (IPA Control Service) | Handshake kernel IPA $\leftrightarrow$ módem (`QMI_IPA_INIT_MODEM_DRIVER_REQ_V01`, `17.688s`). | **CRÍTICO** (Kernel `drivers/net/ipa`) |
| **51** | 1 | 2, 3 | 21, 84 | **CoreSight** (Remote Tracing) | Trazas hardware ETM (`modem_etm0`, `17.639s`). | No necesario |
| **66** | 1 | 180 | 3 | **SERVREG_NOTIF** (Service Registry Notif) | Notificaciones de estado de dominios PD del módem (`17.557s`). | **Importante** (Kernel/SSR) |
| **69** | 1 | 0 | 85 | **WLFW** (WLAN Firmware Service) | Servicio firmware Wi-Fi (QCA). | No aplica a módem celular |
| **4097** | N/A | 1, 3 | 34, 37 | **DIAG** (`MODEM:CMD`, `MODEM:DCI_CMD`) | Diagnóstico QXDM. | No necesario (solo debug) |

### 2.2 Servicios Desconocidos / Propietarios / IMS / Infraestructura (todos los nodos)

| Service ID | Nodo(s) | Ver / Inst / Port | Identificación (Registro QMI / Evidencia en logs) | Criticidad |
| :---: | :---: | :--- | :--- | :--- |
| **14** | `Node 1` (AP) | `1 / 0 / 16479` | **RMTFS** (Remote File System) — Servido por `rmt_storage`. **Visto en coldboot (`17.558s`) y en vivo (`run1`+`run2`)** leyendo/escribiendo `1.5 MiB` en `modem_fs1/fs2/fsg`. | **CRÍTICO** (Sin esto el módem no arranca RF/NV) |
| **52** | `Node 1` (AP) | `1 / 1 / 16469` | **DHMS** (Dynamic Heap Memory Sharing) — `soc:qcom,memshare` (`96 MiB` en `0xd0000000`). Visto en `SUBSYS_BEFORE/AFTER_POWERUP`. | **CRÍTICO** (Memoria dinámica del módem) |
| **64** | `Node 1` (AP) | `1 / 1 / 16470` | **SERVREG_LOC** (Service Registry Locator) — Servido por `pd-mapper` (PID `1823`). Resuelve qué PD aloja cada servicio. | **CRÍTICO** (`pd-mapper` open-source) |
| **4096** | `Node 1` (AP) | `1..12 / 0 / 16480..16491` | **RFS / TFTP over QRTR** — Servido por `tftp_server` (PID `1861`). 12 versiones/instancias para acceso a archivos del módem (`/mnt/vendor/efs`, firmware). | **CRÍTICO** (`tqftpserv` open-source) |
| **47** | `Node 0` (Modem) | `1 / 0 / 64` | **DPM** (Data Port Mapper — estándar QMI ID `0x2F`). Mapea puertos físicos IPA/hardware hacia `WDS` (`dpm_inited` visto 48 veces en `RILD`: `InitWdsContextTable: dpm_inited = N`). | **CRÍTICO** (Plano de datos IPA/QMAP) |
| **48** | `Node 0` (Modem) | `1 / 0 / 74` | **DFS** (Data Filter Service, QMI `0x30`) o IMS/Data filter. No aparece explícitamente por nombre en logcat. | Opcional |
| **50** | `Node 0` (Modem) | `1 / 0 / 50` | **IMSA / IMS Application** (o QMI `0x32` IMS Settings/App). Relacionado con registro IMS/VoLTE. | Opcional (solo VoLTE) |
| **53** | `Node 1` (AP) | `1 / 16 / 16478` | Servicio QMI `0x35` en AP (habitualmente `QMI_SSREQ` / `SUBSYS_REQ` o `WDS/RFS` AP-side). | Opcional |
| **55** | `Node 0` (Modem) | `1 / 2 / 48` | Servicio QMI `0x37` (`<unknown>` en `qrtr-lookup`, habitualmente `QMI_IMS_DCM` / `QMI_IMSDCM` o `QMI_UIM_HTTP`). No logueado en `run1`/`run2`. | Opcional |
| **57** | `Node 0` (Modem) | `1 / 0 / 93` | Servicio QMI `0x39` (`<unknown>` en `qrtr-lookup`, habitualmente `QMI_IMSP` / `QMI_IMSRTP` o `QMI_OTT`). No logueado en `run1`/`run2`. | Opcional |
| **68** | `Node 0` (Modem) | `1 / 0 / 75` | Servicio QMI `0x44` (`<unknown>`, habitualmente `QMI_QOS` ext / `QMI_IMS_PRESENCE` o `QMI_WDS_EXT`). No logueado. | Opcional |
| **70** | `Node 0` (Modem) | `1 / 1 / 40` | Servicio QMI `0x46` (`<unknown>`, habitualmente `QMI_UIM_RMT` / `QMI_LPA`). No logueado. | Opcional |
| **71** | `Node 0` (Modem) | `1 / 0 / 67` | Servicio QMI `0x47` (`<unknown>`, habitualmente `QMI_WDS_DFC` — Data Flow Control, `InitDfcFlowState` visto 48 veces en `RILD`). | Opcional (Control flujo TX) |
| **76** | `Node 0` (Modem) | `1 / 0 / 46` | Servicio QMI `0x4C` (`<unknown>`, habitualmente `QMI_DSD_EXT` / `QMI_SLQ` / `QMI_IMS_VT`). No logueado. | Opcional |
| **77** | `Node 0` (Modem) | `1 / 0 / 66` | Servicio QMI `0x4D` (`<unknown>`, habitualmente `QMI_UIM_GBA` / `QMI_LOWI`). No logueado. | Opcional |
| **227** | `Node 0` (Modem) | `1 / 1 / 27` | Servicio QMI `0xE3` (rango OEM/vendor Qualcomm, frecuentemente `QMI_OEM_HOOK` / `QMI_QCRIL` o `IMS_AUDIO` / `CP_AUDIO`). | Opcional (Solo VoLTE/OEM) |
| **232** | `Node 0` (Modem) | `1 / 1 / 19` | Servicio QMI `0xE8` (rango OEM/vendor Samsung/Qualcomm en MPSS). | Opcional |
| **400** | `Node 5` (ADSP) | `1 / 0 / 12` | Servicio QMI de sensores/audio en ADSP (`sensors.qti`). | No aplica a módem |
| **769** | `Node 5` (ADSP) | `1 / 0 / 16` | **SLIMbus control service** (ADSP). | No aplica a módem |
| **1053, 1059** | `Node 1` (AP) | `1 / 0 / 16455, 16424` | Servicios AP-side (`vendor` daemons, p.ej. `time_daemon` / `ipacm` / `netmgrd`). | No necesarios |
| **4098, 4099** | `Node 0` (Modem) | `0 / 0 / 42, 91` | Servicios IPC en rango `0x1002`–`0x1003` (puentes internos Qualcomm como `QMI_IPC_ROUTER` / `DIAG_EXT` / `AUDIO_MODEM`). | No necesarios para Fase 1 |
| **4100** | `Node 5` (ADSP) | `10 / 0 / 14` | Servicio IPC en ADSP (`sensors` / `audio`). | No aplica a módem |
| **5004** | `Node 1` (AP) | `1, 2 / 0 / 17136, 17137` | **Propietario Samsung en AP** (dos instancias `v1` y `v2`, probablemente canal interno de `rild` slot1/slot2 o `imsd`). | **Descartable** (Samsung) |

> **Nota sobre la inicialización de `libsec-ril.so`:** En `run1` (`22:28:43.023`), `RILD` y `RILD2` loguean `Init() : QMI serive(N) is initialized.` para sus índices internos `0, 1, 2, 3, 6, 7, 8, 9, 10 (solo slot1), 11, 12, 17, 18, 19` (14 clientes QMI por instancia, reflejando la tabla de servicios estándar `DMS/NAS/WDS/WDA/QOS/WMS/VOICE/UIM/CAT/PBM/DSD/DPM/SAR/DFC` más `socket:[...]` — `rild` mantiene ~434 FDs abiertos).

---

## 3. Cómo habla `rild` / Android con el módem (protocolo real limpio de ruido)

En total se analizaron `1,696` peticiones `RILJ` + `1,128` indicaciones no solicitadas en `run1`, y `1,522` peticiones + `1,009` indicaciones en `run2`.

### 3.1 Registro de red y transiciones de tecnología (RAT)
- **Operador y frecuencias reales observadas (red de prueba `MCC/MNC 708001`):**
  - **4G LTE (EUTRAN):** Bandas/EARFCN `700` (B2/1900 MHz), `875` (B2/1900 MHz) y `2250` (B4/AWS 1700/2100 MHz). En `run1` (fijo) se mantuvieron 16 celdas LTE (`<TAC_HOME>`); en `run2` (recorrido de 10 km) se recorrieron **52 celdas únicas** (`<CELL_ID_1>`..`<CELL_ID_52>`) atravesando 2 áreas LTE (`<TAC_HOME>`, `<TAC_B>`) y 3 áreas 2G/3G (`<LAC_A>`, `<LAC_B>`, `<LAC_C>`).
  - **3G UMTS / HSPA / HSPAP (UTRAN):** UARFCN `587` (B2/1900 MHz).
  - **2G GSM / EDGE (GERAN):** ARFCN `513`, `515`, `611` (PCS 1900 MHz).
- **Ciclo de consulta tras cada cambio de red:** Cada vez que el módem emite `QMI_NAS_SYS_INFO_IND` / `QMI_NAS_SERVING_SYSTEM_IND`, `rild` dispara `UNSOL_RESPONSE_NETWORK_STATE_CHANGED` (`131` veces en `run1`, `219` en `run2`) y Android consulta en ráfaga el cuarteto estándar:
  1. `OPERATOR` (`242` en `run1`, `251` en `run2`) $\leftrightarrow$ `QMI_NAS_GET_HOME_NETWORK` / `GET_PLMN_NAME`
  2. `QUERY_NETWORK_SELECTION_MODE` (`242` / `251`) $\leftrightarrow$ `QMI_NAS_GET_SYSTEM_SELECTION_PREFERENCE`
  3. `DATA_REGISTRATION_STATE` (`238` / `251`) $\leftrightarrow$ `QMI_NAS_GET_SYS_INFO`
  4. `VOICE_REGISTRATION_STATE` (`238` / `251`) $\leftrightarrow$ `QMI_NAS_GET_SYS_INFO`

### 3.2 Comportamiento ante baja señal (`-110.0` a `-122.1 dBm`) y recuperación
`RILD` reporta la señal en décimas de dBm (`Serving cell rsrp: -1221` = `-122.1 dBm`). En `run2` se registró un rango dinámico completo de **`-52.3 dBm`** (junto a radiobase a las `10:55:29`) hasta **`-122.1 dBm`** (zona crítica al regresar, `11:45:48`), con `srxlev=0` en todos los eventos $\le -113\text{ dBm}$.

**Secuencia forense real del regreso a zona de baja señal (`run2`, `11:44:20` – `11:50:43`):**
1. **`11:44:20.304`:** LTE con `RSRP=-108.8 dBm`, `RSRQ=-13.6`, `srxlev=11` $\rightarrow$ **250 ms después (`11:44:20.556`)** el módem dispara reselección/handover autónomo a **3G (`DATA=HSPA`, `VOICE=UMTS`)**.
2. **`11:44:38.057`:** Al perder soporte IMS en 3G, Android envía `DEACTIVATE_DATA_CALL cid=3` (PDN IMS) $\rightarrow$ `Data call end reason(6/36)` (`3GPP Regular Deactivation`).
3. **`11:45:32.168`:** El módem reintenta LTE con señal muy débil (`RSRP=-116.9 dBm`, `RSRQ=-19.7`, `srxlev=0`). Android levanta inmediatamente `Claro IMS` (`SETUP_DATA_CALL` en `323 ms`, `cid=2`, `rmnet_data1`).
4. **`11:45:48.764`:** La señal LTE cae al mínimo registrado: **`RSRP=-122.1 dBm`, `RSRQ=-17.6`, `RSSI=-81.7`, `srxlev=0`**. El módem sostiene el enlace ~47 s hasta que a las **`11:46:35.831`** cae de nuevo a **3G (`HSPA`/`UMTS`)**, cerrando IMS (`6/36`).
5. **`11:47:01.422` $\rightarrow$ `11:47:15.978`:** Breve paso por `HSPAP`, seguido de **pérdida total de servicio (`DATA: NOT_REG_MT_NOT_SEARCHING_OP / UNKNOWN`, `VOICE: NOT_REG_MT_SEARCHING_OP_EM / UNKNOWN`)**.
6. **`11:47:16.996` (+1.02 s):** El módem se engancha a **2G (`VOICE=GSM`, `DATA=EDGE`)**. A las `11:47:30.262` el contexto PS falla con `Data call end reason(3/1003)` (`PS detached`), quedando **65 segundos solo con voz GSM (`DATA=UNKNOWN`)**.
7. **`11:48:36.035`:** Recupera `DATA=EDGE` y Android ejecuta `SETUP_DATA_CALL (GERAN, internet.ideasclaro)` $\rightarrow$ `cid=1`, `rmnet_data0`, IP `<IPV4_UE>/30` + `<IPV6_UE>/64` en `807 ms`.
8. **`11:49:39.658`:** Re-engancha **LTE a `RSRP=-120.1 dBm`** y en **314 ms** (`11:49:40.155`) vuelve a levantar `Claro IMS` (`rmnet_data1`).
9. **`11:50:29.295`:** Cae de LTE (`-119.5 dBm`) $\rightarrow$ `UNKNOWN` (solo **180 ms**) $\rightarrow$ `UMTS/HSPA` (`11:50:29.474`), cerrando IMS (`Data call end reason(3/2000)` = `WDS_CE_REASON_CLIENT_END`).

> **Conclusión clave para el controlador propio:** Toda la lógica de medición RF, umbrales `srxlev`, reselección inter-RAT (`LTE <-> UMTS/HSPA <-> GSM/EDGE`) y recuperación tras `OUT_OF_SERVICE` la ejecuta el **firmware MPSS de forma autónoma**. Nuestro controlador en Linux solo necesita suscribirse a indicaciones `QMI_NAS_SYS_INFO_IND` y `QMI_NAS_SIGNAL_INFO_IND`, y reaccionar a `QMI_WDS_PKT_SRVC_STATUS_IND` cuando el módem notifique cierre o cambio de estado del PDN.

### 3.3 Activación de datos móviles, IMS y SMS/USSD/CAT
- **Dos PDNs simultáneos sobre `rmnet_ipa0`:**
  - **PDN Datos (`cid=1`, `rmnet_data0`):** APN `internet.ideasclaro`, protocolo `IPV4V6`, MTU efectivo `1300` (`ip addr`), direcciones asignadas `<IPV4_UE>` / `<IPV6_UE>/64` y DNS `<DNS_V4_1>`, `<DNS_V4_2>` + `<DNS_V6_1>`. En arranque en frío o tras caída de señal, el primer `SETUP_DATA_CALL` suele fallar con `cause=NAS_SIGNALLING(0xe) retry=5000` (el módem aún está completando attach EPS) y tiene éxito al reintento 5 s después (`124 ms` de latencia).
  - **PDN IMS (`cid=2` en `rmnet_data1`, alternando con `cid=3` en `rmnet_data2` durante handovers rápidos en `run2`):** APN `ims`, protocolo `IPV6` (`protocolType=1`), MTU `1280`, dirección `<IPV6_IMS_UE>/64`, gateway link-local `fe80::3` / `fe80::4`, DNS `<DNS_IMS_V6_1>`, `<DNS_IMS_V6_2>` y P-CSCF IPv6 `<PCSCF_IPV6>` entregado por QMI `WDS`.
- **Ciclos `ACTIVE <-> DORMANT`:** En reposo (`run1`), `UNSOL_DATA_CALL_LIST_CHANGED` (`719` veces) refleja la transición de RRC Connected (`ACTIVE`) a RRC Idle (`DORMANT`) cada ~10 s sin tráfico, controlada por `QMI_WDS_PKT_SRVC_STATUS_IND` y `QmiWdsQosIndCallback` (`QOS_FLOW_ENABLED` / `QOS_FLOW_DISABLED`).
- **Recarga / SMS / USSD / STK observados en `run2` (`10:26:46` – `10:27:08`):**
  - 3 SMS entrantes (`Received New GW SMS Message`) confirmados vía **`QMI_WMS_SEND_ACK_RESP received: SUCCESS`** (`tid 3, 4, 5`).
  - 1 mensaje USSD iniciado por la red (`10:26:54.785`): `UTF16 info is valid. UTF16 length=68` $\rightarrow$ `UNSOL_ON_USSD 0` (servido por QMI `VOICE`).
  - **37 comandos proactivos SIM Toolkit (`CAT` / `UNSOL_STK_PROACTIVE_COMMAND` $\rightarrow$ `SEND_SMS`)** cada ~2–3 minutos durante todo `run2`, originados por el applet SIM de Claro (telemetría/menú STK vía QMI `CAT` service `10`).

### 3.4 Comandos propietarios Samsung vs QMI Estándar

| Hallazgo propietario Samsung en logs | Frecuencia (`run1` / `run2`) | ¿Se requiere para un controlador propio? | Equivalente 100% Estándar |
| :--- | :---: | :---: | :--- |
| `vendor.samsung.hardware.radio@2.2::ISehRadio` | 16 / 11 | **NO** | `android.hardware.radio::IRadio` + QMI `NAS`/`DMS` |
| `vendor.samsung.hardware.radio.bridge::ISehBridge` | 16 / 0 | **NO** *(solo para `com.sec.imsservice`)* | QMI `VOICE` (CS) o stack IMS open-source |
| `DoOemSetLteProcType(): mPayload[0] = 0 \| 4` | 77 / 76 | **NO** | Indicador interno Samsung de procedimiento IMS/LTE |
| `OemClient::ProcessBuffer() from[8\|9], datalen[24\|68]` | 32 / 0 | **NO** | Canal `@Multiclient` de `imsd`/`McpsdBridge` |
| `HalIoChannel::Write ... == null [imsd\|epdgd]` | 1 / 9 | **NO** | Solo para VoWiFi/IMS propietario Samsung |
| `RIL_GetFd no FDs for simprof.preference / apninfo.xml / fastdormancy.xml` | 38 / 24 | **NO** | Tablas XML propietarias de One UI ausentes en GSI |
| `[sqos] cmd fail : tc qdisc add dev rmnet_data0 ... prio flow enable, 4` | >10 / >10 | **NO** | Script Samsung QoS incompatible con `tc` de Android 16 |

**Veredicto:** El 100% de las funciones esenciales del módem (encendido, SIM, registro 2G/3G/4G, señal, datos IPv4/IPv6, SMS, USSD y voz CS) se ejecutan exclusivamente sobre **QMI estándar** (`DMS`, `UIM`, `NAS`, `WDA`, `WDS`, `DSD`, `DPM`, `WMS`, `VOICE`).

---

## 4. Mapa del plano de datos Kernel $\leftrightarrow$ Silicio (`IPA` + `RMNET` + `GLINK`)

### 4.1 Estadísticas limpias de `tracefs` (`02_kernel_silicon_trace.log*`)
Tras eliminar `86,211` líneas de `tracing_mark_write`, los eventos reales del plano de datos son:

| Evento Tracepoint | `run1` (reposo) | `run2` (10 km + datos) | Significado técnico |
| :--- | ---: | ---: | :--- |
| `idle_sleep_enter3` / `idle_sleep_exit3` (`client=33`) | `504` / `504` | `9,450` / `9,450` | Clock-gating / idle sleep del consumidor AP en IPA (`IPA_CLIENT_APPS_*_CONS`). Latencia mediana enter$\rightarrow$exit: **`1.104 ms`** (`run1`) / **`1.103 ms`** (`run2`, p95 `1.44 ms`, max `12.5 ms`). |
| `rmnet_low` (`fun:0`, `ev:0/1/2`) | `155` | `7,465` | Trazas de bajo nivel en `rmnet_ipa`: `ev:2` = TX (`68` / `3,142`, coincide 1:1 con `rmnet_xmit_skb`), `ev:1` = RX (`40` / `1,870`, coincide 1:1 con `rmnet_ipa_netif_rcv_skb3`), `ev:0` = completions (`47` / `2,453`). |
| `rmnet_xmit_skb` (TX hacia módem) | `68` pkts (`19.9 KB`) | `3,142` pkts (`2.39 MB`) | `run2` desglosado: `rmnet_data0` (`3,045` pkts, `2,339,685 B`, avg `768 B`), `rmnet_data1` (`65` pkts, `33,258 B`, SIP/IMS), `rmnet_data2` (`32` pkts, `16,642 B`, SIP/IMS). |
| `ipa3_rx_poll_num` / `rmnet_ipa_netif_rcv_skb3` / `ipa3_rx_poll_cnt` | `40` cada uno | `1,870` cada uno | Camino RX NAPI de IPA hacia la pila de red. Distribución de agregación QMAP en `run2`: 1 pkt (`1,861`), 2 pkts (`7`), 3 pkts (`1`), 4 pkts (`1`). |
| `poll_to_intr3` (`client=33`) | `12` | `225` | Transición de NAPI polling de vuelta a modo interrupción hardware (`IRQ 51, ipa`). |

### 4.2 Flujo de interfaces, `rmnet_vnd_ioctl` y Wakeups del kernel (`03_dmesg_modem.log`)
- **Topología de red:** `rmnet_ipa0` (interfaz física/maestra, `MTU 9216`, `link/[519]`) multiplexa 11 interfaces virtuales `rmnet_data0..10@rmnet_ipa0` (`numtxqueues 31`, `numrxqueues 1`). Solo `rmnet_data0` (datos) y `rmnet_data1`/`rmnet_data2` (IMS) se activan.
- **Ioctls exactos de control de flujo (`rmnet_vnd_ioctl`):** Correlación 100% exacta entre número de ioctl y mensajes `enabled/disabled flow`:
  - **`0x000089fa`** (`SIOCDEVPRIVATE + 10` = **Enable Flow**): `232` veces en `run1` (`rmnet_data0`: 216, `rmnet_data1`: 16) y `158` en `run2` (`data0`: 135, `data1`: 12, `data2`: 11) $\equiv$ exactamente `232` / `158` `enabled flow`.
  - **`0x000089fb`** (`SIOCDEVPRIVATE + 11` = **Disable Flow**): `224` veces en `run1` (`data0`: 210, `data1`: 14) y `161` en `run2` (`data0`: 135, `data1`: 15, `data2`: 11) $\equiv$ exactamente `224` / `161` `disabled flow`.
  - Disparados en cada transición `ACTIVE <-> DORMANT` del enlace RRC.
- **IRQs de despertar (Resume) y Wakeup Sources del silicio:**
  - `IRQ 25 (glink-native-rpm-glink)`: `107` wakeups en `run1`, `522` en `run2`.
  - `IRQ 317 (glink-native-modem)`: `30` wakeups en `run1`, `120` en `run2` (mensajes QRTR/QMI del módem).
  - `IRQ 51 (ipa)`: `17` wakeups en `run1`, `46` en `run2` (paquetes IP entrantes desde el módem; wakeup sources `IPA_CLIENT_APPS_LAN_CONS`, `IPA_CLIENT_APPS_WAN_CONS`, `IPA_WS`, `rmnet_ipa0`).
  - `IRQ 302 (glink-native-adsp)`: `7` wakeups en `run1`, `21` en `run2`.

### 4.3 Errores y warnings reales del Kernel 4.19 a evitar en Kernel 6.6

| Error / Warning observado en 4.19 | Evidencia exacta | Causa y cómo evitarlo en Kernel 6.6 |
| :--- | :--- | :--- |
| `ipa-wan handle3_egress_format:1689 failed to config egress endpoint` + `handle3_ingress_format:1585 failed to configure ingress` | `run1` (`36.8s`, `42.0s`, `55.6s`) durante reinicios de `rild` | Desincronización entre `rild` stock y el driver `rmnet_ipa3` downstream al reconfigurar QMAP. En 6.6, `drivers/net/ipa` + `rmnet` Netlink gestionan el formato QMAP limpiamente sin ioctls propietarios. |
| `ipa ipa3_pre_init:6862 fail to register with bus mgr!` y `ipa3_smp2p_probe:8289 fail to get smp2p clk resp bit -517` | `coldboot` (`0.470s – 0.637s`) | Dependencias de probe (interconnect / SMP2P). En 6.6 declarar `interconnects` y `qcom,smem-states` correctamente en el nodo `ipa@5800000` del DT. |
| `ipa ipa_pc_qmp_enable:8715 mailbox channel request failed, ret=-19` y `FNR stats not supported on IPA ver 16` | `coldboot` (`14.940s`, `17.692s`) | Falta canal QMP o features no soportadas en este silicio IPA. En 6.6 usar el `ipa_data` específico de SM6225/SM6115 (Bengal). |
| `modprobe rmnet_ctl` / `rmnet_core` exit status 1 | `coldboot` (`16.265s – 16.319s`) | `netmgrd.rc` busca módulos `.ko` GKI 5.4 inexistentes porque `rmnet` está built-in. En 6.6 compilar `CONFIG_RMNET=y` (o `m` coherente con init). |
| `avc: denied { kill } for comm="qrtr_rx" capability=5` | `run2` (`6957.412s`) | Política SELinux estricta del GSI sobre kthread `qrtr_rx`. En 6.6 revisar política o permitir `CAP_KILL` si aplica en `net/qrtr`. |
| `subsys-pil-tz 6080000.qcom,mss: Falling back to syfs fallback for: modem.*` | `coldboot` (`16.389s – 17.224s`, 26 veces) | El firmware del módem está en `/vendor/firmware-modem/image/`, fuera de `firmware_class.path=/vendor/firmware_mnt/image`. En 6.6 unificar o enlazar simbólicamente en `/lib/firmware/qcom/sm6225/` para carga directa en kernel sin latencia de `ueventd`. |

---

## 5. Dependencias reales de espacio de usuario necesarias sin Samsung

Para que el módem del SM-A235M arranque, cargue su EFS/NV, publique sus 45 servicios QMI en `Node 0` y tenga plano de datos IPA operativo **sin una sola línea de software Samsung**, el conjunto mínimo viable (MVP) de espacio de usuario consta de **4 demonios** (todos con reemplazo open-source en [`linux-msm`](https://github.com/linux-msm)):

| Demonio actual (Vendor Android 11) | Reemplazo Open-Source (`linux-msm`) | Servicio QRTR que provee | Qué hace exactamente (evidencia en logs) |
| :--- | :--- | :--- | :--- |
| `/vendor/bin/qrtr-ns` (PID `1817`) | **`qrtr-ns`** (`linux-msm/qrtr`) | Control port `QRTR_PORT_CTRL` (`Node 1`) | Registro y descubrimiento de todos los servicios QMI entre AP (`Node 1`), Modem (`Node 0`), ADSP (`Node 5`) y CDSP (`Node 10`). **Obligatorio** (arranca primero). |
| `/vendor/bin/pd-mapper` (PID `1823`) | **`pd-mapper`** (`linux-msm/pd-mapper`) | `SERVREG_LOC` (`service 64`, `Node 1`) | Lee los JSON de Protection Domains (`/vendor/firmware-modem/image/modemr.jsn`, etc.) y responde a `SERVREG_LOC` para que el módem y el kernel ubiquen los PDs. **Obligatorio**. |
| `/vendor/bin/rmt_storage` (PID `1858`) | **`rmtfs`** (`linux-msm/rmtfs`) | `RMTFS` (`service 14`, `Node 1`) | Sirve las particiones bloque EFS (`modemst1`/`modemst2`/`fsg`) como `/boot/modem_fs1`, `/boot/modem_fs2` y `/boot/modem_fsg` usando buffer DMA de `1.5 MiB` (de `2 MiB`). Visto escribir `1,572,864 B` periódicamente en `run1` y `run2` para persistir estado NV/red. **Obligatorio**. |
| `/vendor/bin/tftp_server` (PID `1861`) | **`tqftpserv`** (`linux-msm/tqftpserv`) | `RFS/TFTP` (`service 4096`, v1..12, `Node 1`) | Acceso a archivos del sistema de archivos remoto del módem (configuraciones MBN/EFS auxiliares). **Recomendado / Obligatorio** para estabilidad del módem. |

**Demonios que NO son necesarios para nuestro controlador propio:**
- `rild` / `libsec-ril.so` / `libril_sem.so` (reemplazados por nuestro controlador).
- `imsd`, `mcpsd_bridge`, `com.sec.imsservice` (solo necesarios si se usa el stack VoLTE propietario Samsung).
- `ipacm` / `ipacm-diag` (solo usados por IPA downstream para NAT/tethering offload; `drivers/net/ipa` en Linux 6.6 no los requiere).
- `time_daemon` (opcional; solo sincroniza reloj vía QMI `TIME` service `22`).
- `sensors.qti` (solo ADSP `Node 5`, independiente del módem).

---

## 6. Mapa VoLTE / IMS y ruta de reemplazo Open Source

A partir de la verificación en llamada VoLTE real sobre Android 16 GSI (`4G LTE`, Dedicated Bearer `QCI=1`, audio `AMR-WB HD`, cierre remoto en `2 ms` sin CSFB), la cadena VoLTE completa del SM-A235M opera en **5 capas bien diferenciadas**:

### 6.1 Cadena operativa VoLTE verificada en el SM-A235M

1. **Establecimiento del PDN IMS (`rmnet_data1`, `cid=2` / `mux_id=2`):**
   - El módem negocia un contexto PDN dedicado sobre `APN="ims"` en IPv6 (`MTU 1280`), asignando `<IPV6_IMS_UE>/64`, gateway link-local (`fe80::3`/`fe80::4`) y entregando la dirección del servidor **P-CSCF IPv6 (`<PCSCF_IPV6>`)** mediante el TLV P-CSCF de QMI `WDS` (`IsPcscfNeeded=1`).
   - En `libsec-ril.so` stock de Android 11, el flujo fallaba en Android 16 porque `profileId==0` omitía la asignación de perfil IMS (`mProfile=2`) y abortaba la asignación de `cid=2` (`Unavailable cid(0)`), lo cual confirma que el módem Qualcomm **sí entrega el PDN y P-CSCF estándar por QMI `WDS`** en cuanto el perfil se solicita correctamente.
2. **Autenticación ISIM AKA y resincronización SQN (`AUTS 0xDC`):**
   - Durante `SIP REGISTER`, el P-CSCF responde `401 Unauthorized` con desafío `RAND`/`AUTN`.
   - El cliente IMS solicita autenticación a la tarjeta USIM/ISIM vía QMI `UIM` (`UIM_AUTHENTICATE`, 26 peticiones observadas en `run1`+`run2`).
   - Cuando existe desincronización de contador SQN, la SIM devuelve el payload estándar 3GPP `0xDC || 0x0E || <AUTS>` (14 bytes). Es obligatorio propagar este payload junto con `RadioError::NONE (0)` hacia la pila SIP (en `libsec-ril.so` stock, `QmiUimService::RxUiccAuth` devolvía `INTERNAL_ERR (38)` en la rama `0xDC`, rompiendo el resync AKA).
3. **Túnel IPSec ESP (4 SAs `xfrm` en kernel):**
   - Con las claves `CK`/`IK` derivadas de AKA, se instalan **4 Security Associations (SAs) IPSec ESP** bidireccionales en el subsistema `xfrm` del kernel Linux (cliente$\leftrightarrow$servidor, puertos protegido/servidor) para encapsular toda la señalización SIP. En el stack Samsung actual esto lo realiza `imsd`; en Linux estándar se realiza directamente por **Netlink `NETLINK_XFRM`**.
4. **Señalización SIP y Dedicated Bearer `QCI=1`:**
   - Completado `SIP/2.0 200 OK [CSeq: 2 REGISTER]` y `SUBSCRIBE`/`NOTIFY` de estado `reg`, al cursar o recibir una llamada (`INVITE` / `183 Session Progress` / `200 OK`), la red LTE establece automáticamente el **Dedicated Bearer `QCI=1`** (`bearer_id=7`) sobre `rmnet_data1`, notificado vía QMI `QOS` (`QOS_FLOW_ENABLED`).
5. **Control del CP Audio Engine (RTP en módem Qualcomm) y puente `ISehBridge`:**
   - En el SM-A235M, el flujo de audio RTP/AMR-WB HD se procesa directamente en el DSP del módem/ADSP (`CpMediaStats TX/RX`), no en espacio de usuario.
   - En el stack propietario Samsung, `libsec-ims.so` (`CpAudioEngineClient` / `VoIpEngineProxy` / `OemIpcHandler`) controla el motor de audio enviando tramas OEM RIL raw (**`main 0x16 / sub 0x09` `IPC_IMS_ENGINE`** y **`main 0x16 / sub 0x0c` `IPC_IMS_INFO`**) por sockets UNIX abstractos `@Multiclient` (slot1) y `@Multiclient2` (slot2), con framing `record_stream` (cabecera 4 bytes Big-Endian + payload Little-Endian alineado a 4 bytes: `reqId`, `token`, `dataLen`, `payload`).
   - `libril_sem.so` recibe esas tramas vía HIDL `vendor.samsung.hardware.radio.bridge@2.0::ISehBridge::sendRequestRaw` (`code=2`, `FLAG_ONEWAY`) y devuelve las respuestas solicitadas (`sendRequestRawResponse`, `code=1`, tipo `0`) y las notificaciones asíncronas (`ISehBridgeIndication::hookRaw`, `code=1`, tipo `1`) con desplazamiento de ID de `50000` (**`61024 -> 11024`** y **`61096 -> 11096`**).
   - Al quedar `ISehBridge` sin cliente en GSI AOSP, el puente open-source temporal `McpsdBridge` enlaza `ISehBridge` (slot1/slot2) con `@Multiclient`/`@Multiclient2` para evitar timeouts (`ETIMEDOUT` 7 s) y mantener VoLTE operativo mientras se construye el reemplazo nativo.

### 6.2 Tabla comparativa: Stack Samsung actual vs. Reemplazo Open Source objetivo

| Capa funcional | Stack Samsung actual (a erradicar) | Transporte / Protocolo real | Reemplazo Open Source objetivo (Linux 6.6 + QMI/QRTR) |
| :--- | :--- | :--- | :--- |
| **Control de módem y RIL** | `rild` + `libsec-ril.so` + `libril_sem.so` + `libsec2qc_conversion.so` | `AF_QIPCRTR` $\rightarrow$ QMI (`Node 0`) | **Controlador propio en C (`a23_qmi_ctl`)** o `ModemManager`/`libqmi` sobre `AF_QIPCRTR` (`DMS`, `NAS`, `UIM`, `WDA`, `WDS`, `WMS`, `VOICE`) |
| **PDN IMS y P-CSCF** | `DataCallManager` parcheado en `libsec-ril.so` | QMI `WDA` + `WDS` (`APN="ims"`, TLV P-CSCF) + `rmnet` | Cliente QMI `WDS` propio + interfaz `rmnet_data1` vía Netlink (`CONFIG_RMNET` + `drivers/net/ipa`) |
| **Autenticación SIM / AKA (`AUTS 0xDC`)** | `QmiUimService::RxUiccAuth` parcheado en `libsec-ril.so` | QMI `UIM` (`UIM_AUTHENTICATE` sobre `Node 0`) | Cliente QMI `UIM` propio manejando respuesta `0xDB` (éxito) y `0xDC` (resync `AUTS`) nativamente |
| **Túnel IPSec ESP (4 SAs)** | `/system/bin/imsd` + `/system/bin/charon` | Kernel Linux `xfrm` (ESP) | Daemon/módulo propio sobre **`NETLINK_XFRM`** (o `strongSwan` / `libxfrm` estándar) |
| **Señalización SIP / Estado IMS** | `com.sec.imsservice` (`imsservice.apk`) + `libsec-ims.so` | SIP sobre IPSec ESP / `rmnet_data1` | Pila SIP/IMS open-source (ej. `pjsip`/`sofia-sip`/`baresip` + agente IMS) integrada con `IRadio`/Android `ImsService` o Linux `ofono`/VoIP |
| **Puente OEM / CP Audio Engine** | `ISehBridge@2.0` + `@Multiclient` + `McpsdBridge` (`0x16/0x09`, `0x16/0x0c`, `61024/61096`) | QMI `VOICE` / `QMI_IMS_*` / `QMI_QOS` + ADSP (`Node 5`, `apr_audio_svc`) | Control directo de voz/audio por QMI estándar (`VOICE` service `9`, `QOS` service `4`, servicios IMS del módem `50`/`55`/`57`) + ALSA/TinyALSA/Q6DSP (`q6voice` en Linux 6.6), eliminando por completo `ISehBridge` y `@Multiclient` |
| **Demonios base del silicio** | `/vendor/bin/{qrtr-ns,pd-mapper,rmt_storage,tftp_server}` | `AF_QIPCRTR`, `SERVREG_LOC (64)`, `RMTFS (14)`, `TFTP (4096)` | Suite **`linux-msm`** 100% open-source: `qrtr-ns`, `pd-mapper`, `rmtfs`, `tqftpserv` |

---

## 7. Dependencias de Firmware, Blobs y Perfiles (`CP` / `CSC` / `AP`)

Inspección en solo lectura del paquete de firmware stock del SM-A235M (`A235MUBSFEZB1` / `A235MOWOFEZB1`, metabuild Qualcomm `Divar.LA.2.0-00010-STD.PROD-1`, módem `MPSS.HA.1.1-00093-KD_ALL_PACK-1`). **No se redistribuye ningún binario propietario**; se documentan exclusivamente rutas, roles y requisitos para extracción local desde el dispositivo propio.

### 7.1 Contenido real de `CP` (`modem.bin` — FAT16 de 57 MB, montado en `/vendor/firmware-modem`)

| Archivo / Ruta en `modem.bin` | Tamaño aprox. | Rol técnico | ¿Obligatorio en Linux 6.6? |
| :--- | :---: | :--- | :---: |
| `image/modem.mdt` | `9.1 KB` | Cabecera ELF + firma TrustZone del firmware MPSS (`qcom_q6v5_pas`). | **SÍ (Obligatorio)** |
| `image/modem.b00`..`b12`, `b14`..`b19`, `b22`..`b29` (26 segmentos) | `53.7 MB` *(destacan `b23`: 29.3 MB, `b24`: 10.6 MB)* | Segmentos ELF ejecutables y datos del procesador Hexagon Q6 del módem. | **SÍ (Obligatorio)** |
| `image/modemr.jsn` | `562 B` | Descriptor Protection Domain (`soc: "msm"`, `domain: "modem"`, `subdomain: "root_pd"`, `qmi_instance_id: 180`, servicios `tms/servreg` y `gps/gps_service`). Leído por `pd-mapper`. | **SÍ (Obligatorio)** |
| `image/modem_pr/mcfg/configs/mcfg_hw/mbn_hw.txt` (`mbn_hw.dig`) | `< 1 KB` | Índice de perfil hardware por defecto (`mcfg_hw/generic/common/default/default/mcfg_hw.mbn`). | **Recomendado** (EFS/MCFG) |
| `image/modem_pr/mcfg/configs/mcfg_sw/oem_sw_a.txt` | `243` perfiles | Índice de perfiles MBN software de operadores (ROW, comerciales y VoLTE). | **Opcional** (el perfil activo ya persiste en `modem_fs1/fs2`) |
| `image/qdsp6m.qdb` | `5.3 MB` | Base de datos de strings de diagnóstico Q6/QXDM (`DIAG`). | **NO** (solo depuración) |
| `verinfo/ver_info.txt` | `< 1 KB` | Metadatos JSON de compilación (`MPSS.HA.1.1-00093`). | **NO** |

> **Nota crítica sobre `ipa_fws`, `adsp` y `cdsp`:** Estos firmwares **no residen en `CP` (`modem.bin`)**, sino en la partición `apnhlos` (montada en `/vendor/firmware_mnt/image/` en Android). Para arrancar el módem + plano de datos en Linux 6.6 con `qcom_q6v5_pas` y `drivers/net/ipa`, se requieren extraer localmente también desde `apnhlos`:
> - **`ipa_fws.*`** (`.mdt`/`.b*` o `.mbn` — **obligatorio** para `drivers/net/ipa`).
> - **`adsp.*` + `adspr.jsn` / `adspua.jsn`** (necesario si se requiere audio Q6DSP/voz).
> - **`cdsp.*` + `cdspr.jsn`** (opcional para telefonía básica).

### 7.2 Contenido real de `CSC` (`optics.img` / `prism.img` — perfiles de operador `OWO`)

| Ruta en `CSC` (`optics` / `prism`) | Contenido observado | ¿Obligatorio para controlador propio? | Sustitución Open Source |
| :--- | :--- | :---: | :--- |
| `optics/configs/carriers/single/TPA/conf/customer.xml` (y demás códigos `OWO`: `ARO`, `CHO`, `COL`, `GTO`, `MXO`, `PEO`, `ZTO`, etc.) | XML en texto plano con tabla de operadores (`<MCCMNC>708001</MCCMNC>`, `<NetworkName>Claro_HN</NetworkName>`) y perfiles APN/IMS (`<ProfBrowser>`, `<ProfIMS>`). | **NO** | Archivo de configuración propio (JSON/INI) o base `mobile-broadband-provider-info` (`apns-conf.xml`). |
| `optics/configs/carriers/.../conf/system/cscfeature.xml` y `customer_carrier_feature.json` | Flags de características One UI/VoLTE codificados en formato binario OMC propietario de Samsung. | **NO** | Flags de configuración propios en el controlador (p.ej. `volte_enabled=true`, `apn_ims="ims"`). |
| `optics/configs/carriers/single/{COB,COL,SAM,PNT}/conf/imsupdate.json` | Overrides de parámetros SIP/IMS para ciertos operadores LATAM. | **NO** | Parámetros SIP estándar (timers T1/T2, MTU 1280, codecs AMR-WB/AMR-NB) en la pila SIP open-source. |
| `prism/etc/carriers/*/plmn_delta.bin`, `*_keystrings.dat`, `RRO_*_stk*.apk` | Overlays visuales, códigos secretos One UI y personalización OEM. | **NO** | Descartable al 100%. |

### 7.3 Inventario de binarios y librerías del stack propietario Samsung (`AP` / `super.img` / `VoLTE_raw_files`) a erradicar

En `AP` (`super.img.lz4` de 5.1 GB, junto a `boot.img.lz4` y `dtbo.img.lz4`), las piezas de telefonía/IMS que conforman el stack propietario actual —y que serán reemplazadas progresivamente— son:

- **Capa Vendor RIL / QMI propietario (`/vendor/bin/` y `/vendor/lib64/`):**
  - Ejecutables: `hw/rild`, `secril_config_svc`, `netmgrd`, `ipacm`, `ipacm-diag`, `adpl`, `pm-service`, `pm-proxy`, `diag_*`.
  - Librerías Samsung: `libsec-ril.so`, `libril_sem.so`, `libsec2qc_conversion.so`, `libsecril-client.so`, `libsecnativefeature.so`.
  - Librerías QMI/Data Qualcomm legacy: `libqmi.so`, `libqmi_cci.so`, `libqmi_csi.so`, `libqmi_client_qmux.so`, `libqmi_encdec.so`, `libqmiservices.so`, `libqrtr.so`, `libdsi_netctrl.so`, `libnetmgr.so`, `librmnetctl.so`, `libipanat.so`, `libdiag.so`.
- **Capa System IMS / VoLTE / ePDG propietario (`/system/` y `/system_ext/`):**
  - Demonios nativos: `/system/bin/imsd`, `/system/bin/charon`, `/system/bin/eris`, `/system/bin/at_distributor`, `/system/bin/ddexe`, `/system/bin/smdexe`.
  - Librerías y frameworks: `/system/lib64/libsec-ims.so`, `/system/lib64/libresampler_ims.so`, `/system/framework/imsmanager.jar`, librerías `vendor.qti.ims.*` y `com.qualcomm.qti.imscmservice@2.*`.
  - Aplicaciones privilegiadas: `imsservice.apk` (`com.sec.imsservice`), `EpdgService.apk`, `ImsSettings.apk`, `ImsLogger.apk`, `ModemServiceMode.apk`, `SecTelephonyProvider.apk`.

**Objetivo de erradicación:** En el estado final (Fase 3 en Linux 6.6), **ninguno** de los binarios listados en la Sección 7.3 se ejecuta en el sistema; únicamente permanecen los firmwares de silicio de la Sección 7.1 (`modem.mdt`/`modem.b*`/`modemr.jsn` + `ipa_fws.*`) cargados por el kernel mainline y los 4 demonios `linux-msm` + nuestro controlador propio.

---

## 8. Hoja de ruta concreta (Fase 1, Fase 2, Fase 3)

### Fase 1 — Prototipo en C sobre `AF_QIPCRTR` (Solo lectura / Diagnóstico seguro en paralelo a `rild`)
**Meta:** Hablar directamente con `Node 0` en el teléfono actual (kernel 4.19) **sin detener ni interferir con `rild`**, validando la pila QMI propia.

1. **Capa de transporte (`qrtr_client.c`):**
   - Abrir socket datagrama: `fd = socket(AF_QIPCRTR, SOCK_DGRAM, 0);` (en Linux/Android `AF_QIPCRTR = 42`).
   - Enviar paquete `QRTR_TYPE_NEW_LOOKUP` al puerto de control (`node = local_node, port = QRTR_PORT_CTRL (0xfffe)` o `bind` + `sendto` a `qrtr-ns`) para descubrir dinámicamente `(node, port)` de cada servicio en `Node 0` (aunque en este A23 los puertos de `Node 0` son estables: `DMS=71`, `NAS=54`, `UIM=65`, `WDA=58`, `WDS=56`, `WMS=72`, `VOICE=53`, **siempre debe hacerse lookup dinámico** porque cambian tras SSR o en Linux 6.6).
2. **Capa de framing QMI (`qmi_codec.c`):**
   - Implementar la cabecera estándar QMI de 7 bytes (Little-Endian): `uint8_t flags` (`0x00` = Request, `0x02` = Response, `0x04` = Indication), `uint16_t txn_id`, `uint16_t msg_id`, `uint16_t msg_len`.
   - Implementar codificador/decodificador TLV (`uint8_t type`, `uint16_t len`, `uint8_t val[len]`), validando siempre el TLV `0x02` (`QMI_RESULT_CODE`: `result=0, error=0`).
3. **Primeras 4 consultas seguras (read-only) a `Node 0`:**
   - **DMS (`service 2`):** `DMS_GET_IDS (0x0025)` (IMEI), `DMS_GET_REVISION (0x0023)` (baseband), `DMS_GET_OPERATING_MODE (0x002D)`.
   - **UIM (`service 11`):** `UIM_GET_CARD_STATUS (0x002F)` (estado de SIM en slot 1/2 y AID de USIM).
   - **NAS (`service 3`):** `NAS_GET_SYS_INFO (0x004D)` (PLMN `708001`, RAT LTE/UMTS/GSM, TAC/LAC, Cell ID) y `NAS_GET_SIGNAL_INFO (0x004F)` (RSRP/RSRQ/RSSI/RSCP).
   - **WDS (`service 1`):** `WDS_GET_PROFILE_LIST (0x002A)` y `WDS_GET_RUNTIME_SETTINGS (0x002D)` (ver perfil activo sin modificarlo).
4. **Criterio de éxito Fase 1:** Binario C estático (`a23_qmi_ctl`) corriendo en `/data/local/tmp/` que imprime en tiempo real IMEI, estado SIM, PLMN, RAT, Cell ID, RSRP/RSRQ y perfiles APN hablando directo con `Node 0` vía `AF_QIPCRTR`.

### Fase 2 — Plano de datos propio, voz CS/SMS y reemplazo progresivo de `libsec-ril.so`
**Meta:** Control completo del módem (encender radio, levantar `rmnet_data0` con IPv4/IPv6, SMS, USSD y llamadas CS) sin `libsec-ril.so`.

1. **Inicialización del plano de datos (secuencia real verificada):**
   - Conectar a **DPM (`service 47`)** / **WDA (`service 26`)**: enviar `WDA_SET_DATA_FORMAT (0x0020)` configurando modo `raw-ip` + agregación `QMAP` (UL/DL) vinculada al endpoint IPA (`ep_type=HSUSB/BAM_DMUX/EMBEDDED`, `iface_id`).
   - Crear/activar interfaz virtual `rmnet_data0` con `mux_id=1` (en 4.19 ya existe sobre `rmnet_ipa0`; en 6.6 vía Netlink `IFLA_INFO_KIND="rmnet"`).
   - Conectar a **WDS (`service 1`)**:
     - `WDS_BIND_MUX_DATA_PORT (0x00A2)` asociando `mux_id=1` al cliente WDS.
     - `WDS_SET_IP_FAMILY (0x004D)` (`IPv4=4`, `IPv6=6`, dos clientes WDS para dual-stack `IPV4V6`).
     - `WDS_START_NETWORK_INTERFACE (0x0020)` con APN `internet.ideasclaro`.
     - `WDS_GET_CURRENT_SETTINGS (0x002D)` $\rightarrow$ extraer IPv4/IPv6, máscara, gateway, DNS y **MTU (`1300`)**, y aplicarlos a `rmnet_data0` vía Netlink (`RTM_NEWADDR` / `RTM_NEWROUTE`).
   - Suscribirse a `WDS_PKT_SRVC_STATUS_IND (0x0022)` para detectar `DORMANT`/`DISCONNECTED` y reintentar ante `NAS_SIGNALLING (0x0e)` o caída a 2G/3G.
2. **SMS, USSD y Voz CS:**
   - **WMS (`service 5`):** `WMS_SET_EVENT_REPORT (0x0001)` + `WMS_SEND_ACK (0x0023)` (exactamente lo observado en `run2`) + `WMS_RAW_SEND (0x0020)`.
   - **VOICE (`service 9`):** `VOICE_DIAL_CALL (0x0020)`, `VOICE_ANSWER_CALL (0x0022)`, `VOICE_END_CALL (0x0021)`, `VOICE_ORIG_USSD (0x003A)` + indicaciones `VOICE_ALL_CALL_STATUS_IND (0x002E)`.
3. **Integración con Android (o Linux puro):**
   - **Opción Linux puro (postmarketOS / Debian en Kernel 6.6):** Usar directamente `ModemManager` (`libqmi` sobre `qrtr://0`) o nuestro demonio `a23_qmi_ctl` + `rmtfs` + `pd-mapper` + `tqftpserv` + `qrtr-ns`.
   - **Opción Android GSI:** Implementar un HAL `IRadio` AIDL/HIDL limpio sobre nuestro motor QMI (o adaptar `rild` open-source / `libqmi`), eliminando `libsec-ril.so`, `ISehRadio`, `ISehBridge` y `McpsdBridge` (para VoLTE futuro, levantar `cid=2` con APN `ims` + P-CSCF y conectar un stack SIP/IMS open-source).

### Fase 3 — Preparación del Device Tree y Bring-up en Kernel Linux 6.6 (Mainline / GKI)
**Meta:** Arrancar el módem MPSS + IPA en `SM6225` (`bengal`) sobre Linux 6.6 con 100% drivers upstream.

1. **Base de Device Tree (`sm6225.dtsi` / `qcm2290.dtsi` / `sm6115.dtsi`):**
   - Replicar exactamente el mapa `reserved-memory` verificado en la Sección 1.1:
     - `smem_region@46000000`
     - `modem_region@49f00000` (tamaño `0x7500000` = `0x49f00000..0x51400000`, que contiene `0x4ab00000`)
     - `pil_video_region@51400000`, `pil_adsp_region@53800000`
     - `ipa_fw_region@55600000`, `ipa_gsi_region@55610000`
     - `rmtfs_mem@d0000000` (`compatible = "qcom,rmtfs-mem"`, `size = 0x6000000` / 96 MiB o la región exacta asignada a `rmtfs` en DT stock).
2. **Nodos de silicio obligatorios en el DTS de 6.6:**
   - `smem` (`qcom,smem`) + `smp2p-modem` (`qcom,smp2p`) + `glink-edge` para `modem` (`qcom,glink-smem`, `label = "modem"`).
   - `remoteproc_mpss: remoteproc@6080000` (`compatible = "qcom,sm6115-mpss-pas"` / `"qcom,sm6225-mpss-pas"`, `firmware-name = "qcom/sm6225/a23/modem.mdt"`), con reguladores (`cx`/`mx`/`mss`), relojes `xo`/`rpm`, `qcom,smem-states` y subnodo `glink-edge`.
   - `ipa@5800000` (`drivers/net/ipa`), con `iommus` hacia `apps_smmu@c600000`, `memory-region = <&ipa_fw_region>`, `interconnects` y `qcom,smem-states` para evitar `-EPROBE_DEFER` fallidos.
3. **Checklist de configuración del Kernel 6.6:**
   - `CONFIG_QCOM_SMEM=y`, `CONFIG_QCOM_SMP2P=y`, `CONFIG_RPMSG_QCOM_GLINK_SMEM=y`, `CONFIG_QCOM_SMD_RPM=y`
   - `CONFIG_QCOM_Q6V5_PAS=y`, `CONFIG_QCOM_SYSMON=y`, `CONFIG_QCOM_RMTFS_MEM=y`
   - `CONFIG_QRTR=y`, `CONFIG_QRTR_SMD=y`, `CONFIG_QRTR_TUN=y`
   - `CONFIG_QCOM_IPA=y`, `CONFIG_RMNET=y`
4. **Verificación de bring-up en 6.6:**
   - Arrancar `qrtr-ns`, `pd-mapper`, `rmtfs`, `tqftpserv`.
   - Ejecutar `echo start > /sys/class/remoteproc/remoteprocX/state` (módem).
   - Confirmar en `dmesg`: `remoteprocX: remote processor 6080000.remoteproc is now up` + `rmtfs` sirviendo `modem_fs1/fs2/fsg` + `ipa` completando `QMI_IPA_INIT_MODEM_DRIVER_REQ_V01`.
   - Ejecutar `qrtr-lookup` y nuestro `a23_qmi_ctl` de Fase 1 para validar los 45 servicios de `Node 0` y levantar `rmnet_data0` con salida a Internet.

---

## Nota de Publicación Open Source, Privacidad y Propiedad Intelectual
- **Privacidad verificada:** Este documento ha sido auditado para publicación abierta. No contiene IMEI, IMSI, ICCID, números telefónicos (MSISDN), direcciones IPv4/IPv6 de sesión de usuario, direcciones P-CSCF/DNS específicas ni identificadores geográficos exactos de radiobases (`Cell ID`, `TAC`, `LAC`), los cuales fueron reemplazados por marcadores genéricos (`<IPV4_UE>`, `<IPV6_UE>`, `<PCSCF_IPV6>`, `<TAC_HOME>`, `<CELL_ID_*>`, etc.).
- **Propiedad intelectual:** Este documento describe exclusivamente arquitectura de hardware, protocolos públicos/estándar (`QRTR`, `QMI`, `3GPP`, `SIP`, `IPSec xfrm`), rutas/nombres de firmware y diseño de software libre propio. **No incluye, incrusta ni redistribuye ningún binario, firmware ni código propietario de Samsung o Qualcomm.** Los blobs de silicio requeridos (`modem.mdt`, `modem.b*`, `modemr.jsn`, `ipa_fws.*`) deben extraerse localmente por cada usuario desde su propio dispositivo.

