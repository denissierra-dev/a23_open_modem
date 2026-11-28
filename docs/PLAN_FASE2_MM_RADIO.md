# PLAN FASE 2 — Arquitectura e Integración de `mm-radio` + `ModemManager` + `libqmi` (`qrtr://0`) en Galaxy A23 4G (`SM-A235M`)

**Estado:** Estudio técnico completo sobre código fuente real (`ModemManager`, `libqmi`, `libqrtr-glib`, `mm-radio`) y documentación forense de Fase 1 (`MAPA_MODEM_A23_KERNEL66.md`).  
**Restricción cumplida:** No se tocó el teléfono ni `/vendor`, `/efs`, `/nvdata`, `/data/adb/modules/a23_volte_ruta_a` ni `/home/denissierra/VoLTE`.

> **Convención de evidencia:**
> - **`[VERIFICADO]`**: Comprobado directamente en el código fuente clonado en `/home/denissierra/.gemini/antigravity/scratch/a23_mm_radio/`, comandos en el host, logs de Fase 1 o documentación oficial AOSP.
> - **`[INFERENCIA / POR VERIFICAR]`**: Deducción técnica pendiente de validación en el dispositivo o en compilación real.

---

## 1. Inspección de `ModemManager`, `libqmi` y `libqrtr-glib`

Repositorios inspeccionados en `/home/denissierra/.gemini/antigravity/scratch/a23_mm_radio/`:
- `ModemManager`: commit `2c0ecd7` (`main`)
- `libqmi`: commit `1cad485` (`main`)
- `libqrtr-glib`: commit `d562061` (`main`)
- `mm-radio`: commit `4149a69` (`main`)

### 1.1 Detección de `qrtr://0` en `ModemManager` (sin `udev`) `[VERIFICADO]`

1. **Soporte QRTR independiente de `udev`:**
   - En `ModemManager/src/mm-base-manager.c:2143-2165`, el bloque `#if defined WITH_QRTR` es **totalmente independiente** de `#if defined WITH_UDEV`.
   - Aunque se compile con `-Dudev=false`, `MMBaseManager` instancia `mm_qrtr_bus_watcher_new()` (`mm-base-manager.c:2155-2163`) y conecta las señales `MM_QRTR_BUS_WATCHER_DEVICE_ADDED` $\rightarrow$ `handle_qrtr_device_added()` (`mm-base-manager.c:611-623`) y `DEVICE_REMOVED` $\rightarrow$ `handle_qrtr_device_removed()` (`mm-base-manager.c:626-633`).
2. **Cómo `MMQrtrBusWatcher` descubre el módem:**
   - `ModemManager/src/mm-qrtr-bus-watcher.c:215-245` llama a `qrtr_bus_new()` (de `libqrtr-glib`, que abre directamente el socket `AF_QIPCRTR`).
   - En `handle_qrtr_node_added()` (`mm-qrtr-bus-watcher.c:91-139`), por cada nodo QRTR espera hasta `4000 ms` (`mm-qrtr-bus-watcher.c:133-138`) a que el nodo publique los 3 servicios QMI mínimos:
     - `QMI_SERVICE_WDS` (`1`), `QMI_SERVICE_NAS` (`3`), `QMI_SERVICE_DMS` (`2`) (`mm-qrtr-bus-watcher.c:99-103`).
   - En Fase 1 ya verificamos que `Node 0` del `SM-A235M` publica esos 3 servicios (y los 7 requeridos por MM/libqmi).
3. **Creación del dispositivo y binding al plugin `qcom-soc`:**
   - `handle_qrtr_device_added()` crea `MMKernelDeviceQrtr` (`ModemManager/src/kerneldevice/mm-kernel-device-qrtr.c:125-149`), que inyecta en memoria las propiedades:
     - `ID_MM_PORT_TYPE_QMI = "true"` (`:145`)
     - `ID_MM_CANDIDATE = "1"` (`:146`)
     - `ID_MM_QCOM_SOC = "1"` (`:148`)
     - `physdev_uid = MM_KERNEL_DEVICE_QRTR_PHYSDEV_UID` = `"qcom-soc"` (`ModemManager/src/kerneldevice/mm-kernel-device-qrtr.h:38`)
     - `subsystem = "qrtr"`, `driver = "qrtr"` (`:29,32`).
   - El plugin `qcom-soc` (`ModemManager/src/plugins/qcom-soc/mm-plugin-qcom-soc.c:70-86`) acepta `subsystems = {"wwan", "rpmsg", "net", "qrtr"}` y `udev_tags = {"ID_MM_QCOM_SOC"}`, creando `MMBroadbandModemQmiQcomSoc` (`:59-64`).
4. **Puertos `net` sin `udev` (diferencia crítica respecto a `qrtr`):**
   - `MMQrtrBusWatcher` **solo descubre el puerto de control `qrtr0`**, NO descubre interfaces de red (`/sys/class/net/rmnet_ipa0`).
   - Sin `udev`, `ModemManager` usa `MMKernelDeviceGeneric` (`ModemManager/src/kerneldevice/mm-kernel-device-generic.c`), que lee `/sys` y aplica las reglas `.rules` (p.ej. `77-mm-qcom-soc.rules`) **únicamente cuando recibe eventos** vía `--initial-kernel-events=<archivo>` (`mm-base-manager.c:802`) o vía D-Bus `ReportKernelEvent` (`mmcli --report-kernel-event`, `mm-base-manager.c:637`).

### 1.2 `QmiEndpointQrtr`, `libqrtr-glib` y `qmicli -d qrtr://0` `[VERIFICADO]`

1. **`libqrtr-glib` (`QrtrBus` / `QrtrNode` / `QrtrClient`):**
   - `libqrtr-glib/src/libqrtr-glib/qrtr-bus.c:78-160` abre un socket `AF_QIPCRTR`, consulta al nameserver QRTR del kernel los paquetes `NEW_SERVER`/`DEL_SERVER`, crea `QrtrNode` por cada `node_id` y registra `(service, port, version, instance)` en `qrtr_node_add_service_info()`.
2. **`QmiEndpointQrtr` (`libqmi/src/libqmi-glib/qmi-endpoint-qrtr.c`):**
   - Emula el multiplexado QMUX sobre `QrtrClient`: en `client_info_new()` (`:154-219`) busca el puerto QRTR con `qrtr_node_lookup_port(self->priv->node, service)` (`:188`), crea un `QrtrClient` por `(service, cid)` (`:195`), y en `client_message_cb()` (`:133-152`) reconstruye un `QmiMessage` con cabecera QMUX sintética (`qmi_message_new_from_data(service, cid, ...)`).
3. **`qmicli -d qrtr://0` (`libqmi/src/qmicli/qmicli.c`):**
   - En `make_device()` (`qmicli.c:802-837`), si la URI no es ruta local, `qrtr_get_node_for_uri(id, &node_id)` (`:822`) extrae `node_id = 0`, llama a `qrtr_bus_new(1000, ...)` (`:823`) y luego en `bus_new_ready()` (`:772-798`) obtiene `qrtr_bus_peek_node(qrtr_bus, 0)` (`:788`) y abre el dispositivo con `qmi_device_new_from_node()` (`:794`). **No requiere `udev` ni `dbus`.**

### 1.3 Manejo de `rmnet` / `IPA` / `QMAP` / `WDA` / `DPM` `[VERIFICADO]`

1. **Requisito estricto del plugin `qcom-soc` para datos:**
   - `ModemManager/src/plugins/qcom-soc/mm-broadband-modem-qmi-qcom-soc.c:114-141`: `peek_port_qmi_for_data()` inspecciona `mm_kernel_device_get_driver(net_port)` y **solo acepta `"ipa"` o `"bam-dmux"`** (`:128,131`). Cualquier otro nombre de driver devuelve `"Unsupported QMI kernel driver for 'net/%s': %s"` (`:137-139`).
   - `ModemManager/src/plugins/qcom-soc/77-mm-qcom-soc.rules:7,24` etiqueta `SUBSYSTEM=="net", DRIVERS=="ipa"` con `ENV{ID_MM_QCOM_SOC}="1"` y `ENV{ID_MM_PHYSDEV_UID}="qcom-soc"` (emparejándolo con `qrtr0`).
2. **Flujo completo cuando `net_driver == "ipa"`:**
   - `mm_port_net_driver_to_qmi_endpoint_type("ipa")` $\rightarrow$ `QMI_DATA_ENDPOINT_TYPE_EMBEDDED` (`ModemManager/src/mm-modem-helpers-qmi.c:2465-2466`).
   - `mm_bearer_qmi.c:2446-2447` fuerza `ctx->multiplex = MM_BEARER_MULTIPLEX_SUPPORT_REQUIRED`.
   - `mm_port_qmi.c:1182-1183, 1221-1222` asume `MM_PORT_QMI_KERNEL_DATA_MODE_MUX_RMNET`.
   - `internal_setup_data_format_context_step()` (`mm-port-qmi.c:1954-1975`):
     1) Aloca cliente **`QMI_SERVICE_DPM` (`47`)** y llama a `dpm_open_port()` (`:1850-1863`). *(El servicio `47` ya fue confirmado en `Node 0` en Fase 1: `MAPA_MODEM_A23_KERNEL66.md:150`).*
     2) Consulta y negocia `QMI_WDA_GET_DATA_FORMAT` / `QMI_WDA_SET_DATA_FORMAT` (`:1977-2031`) con `QMAP` + `RAW_IP`.
   - `mm_bearer_qmi.c:1992-1999` llama a `mm_port_qmi_setup_link()`, que invoca `qmi_device_add_link()` $\rightarrow$ `QmiNetPortManagerRmnet` (`libqmi/src/libqmi-glib/qmi-net-port-manager-rmnet.c:324-365, 488-520`):
     - Envía un mensaje **Netlink `RTM_NEWLINK`** con `IFLA_INFO_KIND = "rmnet"` (`CONFIG_RMNET` del kernel mainline) y `IFLA_RMNET_MUX_ID`, creando interfaces dinámicas `qmapmux0.0`, `qmapmux0.1`, etc.

3. **Implicación crítica: Kernel 4.19 downstream (Android 16 GSI actual) vs Kernel 6.6 mainline:**
   - **En Kernel 6.6 mainline:** `drivers/net/ipa` (`CONFIG_QCOM_IPA`) + `drivers/net/ethernet/qualcomm/rmnet/` (`CONFIG_RMNET`) implementan exactamente `driver="ipa"` + Netlink `type rmnet`, por lo que `ModemManager` + `libqmi` funcionan **nativamente sin parches**.
   - **En Kernel 4.19 downstream (`SM-A235M` actual):** Según `MAPA_MODEM_A23_KERNEL66.md:93-94,245-248`, el kernel actual usa `rmnet_ipa3` con 11 interfaces estáticas `rmnet_data0..10@rmnet_ipa0` e ioctls `rmnet_vnd_ioctl` (`0x89fa`/`0x89fb`), **no** `CONFIG_RMNET` Netlink estándar `[POR VERIFICAR en /sys/class/net/rmnet_ipa0/device/driver y /proc/config.gz]`.
   - **Consecuencia:** En Kernel 4.19, `qrtr://0` (`qmicli`, `mmcli -L`, `mmcli -m 0`, señal, SIM, SMS, USSD, voz CS) funcionará sin problemas, pero **el plano de datos en `ModemManager` fallará al intentar `RTM_NEWLINK type rmnet` o si `driver != "ipa"`**, salvo que se añada un adaptador mínimo para `rmnet_data*` en 4.19 o se migre a Kernel 6.6.

---

## 2. Auditoría completa de `mm-radio` `[VERIFICADO]`

### 2.1 Conteo exacto de `not_implemented!` por interfaz

Comando ejecutado:
```bash
grep -c "not_implemented!" /home/denissierra/.gemini/antigravity/scratch/a23_mm_radio/mm-radio/src/radio/*.rs
```

Resultado exacto (**99 en total**):
| Archivo | Interfaz AIDL | `not_implemented!` |
|---|---|---:|
| `src/radio/radio_config.rs` | `IRadioConfig` | 1 |
| `src/radio/radio_data.rs` | `IRadioData` | 10 |
| `src/radio/radio_messaging.rs` | `IRadioMessaging` | 19 |
| `src/radio/radio_modem.rs` | `IRadioModem` | 8 |
| `src/radio/radio_network.rs` | `IRadioNetwork` | 21 |
| `src/radio/radio_sim.rs` | `IRadioSim` | 22 |
| `src/radio/radio_voice.rs` | `IRadioVoice` | 18 |
| `src/radio/fake_icc_profile.rs` | *(helper)* | 0 |
| `src/radio/mod.rs` | *(módulo)* | 0 |
| **TOTAL** | | **99** |

### 2.2 Revisión de `radio_voice.rs`, `radio_messaging.rs`, `radio_network.rs` y `radio_data.rs`

1. **`src/radio/radio_voice.rs` (608 líneas):**
   - **Implementado vía D-Bus (`VoiceProxy` / `CallProxy` / `UssdProxy`):** `acceptCall`, `cancelPendingUssd`, `conference`, `dial`, `explicitCallTransfer`, `getCallWaiting`, `getCurrentCalls`, `hangup`, `hangupForegroundResumeBackground`, `hangupWaitingOrBackground`, `sendDtmf`, `sendUssd` (incluye `onUssd`), `separateConnection`, `setCallWaiting`, `startDtmf`, `stopDtmf` (no-op ok), `switchWaitingOrHoldingAndActive`. Escucha `call_added`/`call_deleted`/`state_changed` y emite `callStateChanged` (`:160-195, 90-115, 237-240`).
   - **Stub / Bug detectado:**
     - `getLastCallFailCause` (`:388-396`) **hardcodea** `LastCallFailCause::OUT_OF_SERVICE` / `"Out of service"`.
     - **Bug en `rejectCall` (`:449, 453`):** pasa `VoiceCall::STATE_INCOMING` / `VoiceCall::STATE_WAITING` (constantes AIDL) a `find_call()`, que compara contra `mm_call_state` (constantes de ModemManager, p.ej. `mm_call_state::RINGING_IN`).
   - **18 `not_implemented!`:** `emergencyDial`, `exitEmergencyCallbackMode`, `getCallForwardStatus`, `getClip`, `getClir`, `getMute`, `getPreferredVoicePrivacy`, `getTtyMode`, `handleStkCallSetupRequestFromSim`, `isVoNrEnabled`, `sendBurstDtmf`, `sendCdmaFeatureCode`, `setCallForward`, `setClir`, `setMute`, `setPreferredVoicePrivacy`, `setTtyMode`, `setVoNrEnabled`.

2. **`src/radio/radio_messaging.rs` (460 líneas):**
   - **Implementado vía D-Bus (`MessagingProxy` / `SmsProxy`):**
     - `sendSms` (`:346-392`): decodifica PDU (`sms_submit_decode`), crea SMS en MM y envía de forma asíncrona.
     - Recepción SMS (`:116-132, 178-261`): escucha `receive_added`, espera estado `RECEIVED`, codifica PDU (`sms_deliver_encode`), emite `newSms`, espera 5s `acknowledgeLastIncomingGsmSms` (`:275-292`) y borra el SMS de MM.
   - **19 `not_implemented!`:** `acknowledgeIncomingGsmSmsWithPdu`, `acknowledgeLastIncomingCdmaSms`, `deleteSmsOnSim`, `deleteSmsOnRuim`, `getGsmBroadcastConfig`, `getCdmaBroadcastConfig`, `getSmscAddress`, `sendCdmaSms`, `reportSmsMemoryStatus`, `sendCdmaSmsExpectMore`, `sendImsSms`, `sendSmsExpectMore`, `setCdmaBroadcastActivation`, `setCdmaBroadcastConfig`, `setGsmBroadcastActivation`, `setGsmBroadcastConfig`, `setSmscAddress`, `writeSmsToRuim`, `writeSmsToSim`.

3. **`src/radio/radio_network.rs` (464 líneas):**
   - **Implementado vía D-Bus (`Modem3gppProxy` / `SignalProxy`):** `getOperator` (`operator_name`, `operator_code`, `:221-232`), `getSignalStrength` (`:234-238`), suscripción `receive_lte_changed` (`:87-113` — **solo LTE**, ignora señal UMTS/GSM), `setSignalStrengthReportingCriteria` (`:363-388`, llama `signal_proxy.setup(10)`), `getUsageSetting`/`setUsageSetting` (solo en memoria).
   - **Valores falsos / Stubs críticos:**
     - `get_fake_cell_identity_lte()` (`:144-164`): MCC `"255"`, MNC `"01"`, CI `36079393`, TAC `8796`, `BAND_30`, `"MM-MODEM"`.
     - `getBarringInfo` (`:180-184`) y `getCellInfoList` (`:190-204`) devuelven la celda falsa.
     - `getDataRegistrationState` (`:206-209`) devuelve `Default::default()` (`NOT_REG` / `UNKNOWN`).
     - `getImsRegistrationState` (`:211-215`) fijo `false, THREE_GPP`.
     - `getNetworkSelectionMode` (`:217-219`) fijo `false`.
     - `getVoiceRadioTechnology` (`:250-253`) fijo `RadioTechnology::LTE`.
     - `getVoiceRegistrationState` (`:255-272`) fijo `REG_HOME`, `LTE`, `"25501"`, celda falsa, `isVopsSupported: true`.
     - `setIndicationFilter` (`:316-323`) no-op `okay!`.
   - **21 `not_implemented!`:** bandas, selección manual/automática, NR dual connectivity, network scan, etc.

4. **`src/radio/radio_data.rs` (189 líneas):**
   - `setupDataCall` (`:136-151`) es un **stub completo** que devuelve `Default::default()` sin llamar a `ModemManager`. `getDataCallList` devuelve `[]`; `10` métodos son `not_implemented!`.

---

## 3. Versiones AIDL en Android 16 (`BP4A`) vs `mm-radio`

- **`mm-radio` (`[VERIFICADO]`):** `mm-radio/Cargo.toml:26-33` y `rust-dep/android_hardware_radio_*_V1` implementan exclusivamente **`VERSION = 1`** (era Android 13 / T).
- **Android 15 / 16 (`[VERIFICADO]` vía AOSP):**
  - Android 14 (API 34) congeló `V2`; Android 15 (API 35) congeló **`V3`**; Android 16 (API 36, `BP4A`) usa **`V3`/`V4`** para `android.hardware.radio.{config,data,messaging,modem,network,sim,voice}`.
  - Bajo Project Treble / VINTF, Android 16 framework mantiene retrocompatibilidad con HALs AIDL congelados **si la Framework Compatibility Matrix (FCM)** de Android 16 sigue incluyendo `V1` para el `target-level` del vendor (en SM-A235M el vendor es Android 11, `FCM` heredada). `[POR VERIFICAR en el dispositivo en lectura]`: inspeccionar `/system/etc/vintf/compatibility_matrix.*.xml` y `dumpsys android.hardware.radio...` para confirmar si Android 16 GSI exige `V1` mínimo o superior, y qué `<version>` declara hoy `libsec-ril`.
  - Si se quiere soporte nativo Android 16 sin depender de compatibilidad legacy, hay que regenerar `rust-dep/android_hardware_radio_*_V3` (o `V4`) con `aidl --lang=rust` desde AOSP `hardware/interfaces/radio/aidl`.

---

## 4. Brechas reales detectadas

1. **AIDL V1 vs V3/V4 (Android 16 `BP4A`):** Crates `V1` vendorizados en `mm-radio/rust-dep/`.
2. **Plano de datos (`radio_data.rs` + `rmnet_ipa3` en 4.19 vs `CONFIG_RMNET` en 6.6):**
   - `mm-radio` no implementa `setupDataCall` / `deactivateDataCall` / `getDataCallList`.
   - `ModemManager` + `libqmi` exigen `driver="ipa"` + `CONFIG_RMNET` Netlink (`RTM_NEWLINK type rmnet`). En 6.6 mainline es nativo; en 4.19 downstream `rmnet_ipa3` probablemente falte `CONFIG_RMNET` o difiera el nombre de driver.
3. **Datos falsos en `mm-radio`:** `radio_network.rs` (MCC/MNC `25501`, `getDataRegistrationState` vacío, sin soporte señal 2G/3G), `radio_modem.rs` (IMEI devuelve ICCID), `radio_sim.rs` (`fake_icc_profile.rs`, sin ISIM), `radio_voice.rs` (bug en `rejectCall` con `VoiceCall::STATE_*` vs `mm_call_state::*`).
4. **Bug en `mm-radio/android.hardware.radio.rc:1-6`:** Faltan `interface aidl android.hardware.radio.messaging.IRadioMessaging` y `android.hardware.radio.voice.IRadioVoice` (aunque sí están en `android.hardware.radio.xml:23-30`).
5. **D-Bus en Android:** Android no incluye `dbus-daemon`; `mm-radio` usa `DBUS_SYSTEM_BUS_ADDRESS` con fallback `/mnt/var/run/dbus/system_bus_socket` (`src/main.rs:49-56`).
6. **SELinux:** `mm-radio` no incluye ninguna política `.te` / `file_contexts` / `service_contexts`.
7. **Conflicto con HAL Samsung (`libsec-ril.so`):** `vendor.ril-daemon` ya registra las instancias de radio en el `servicemanager`. No pueden convivir dos HALs registrando `IRadio*/slot1` simultáneamente.
8. **IMS/VoLTE:** `ModemManager` no implementa IMS/VoLTE (`getImsRegistrationState` fijo `false`). Mantener separado (no tocar `/data/adb/modules/a23_volte_ruta_a`).

---

## 5. Lista exacta de archivos a parchear / añadir en `mm-radio`

### Parchear en `mm-radio/`:
- `android.hardware.radio.rc` — añadir `interface aidl android.hardware.radio.messaging.IRadioMessaging` e `IRadioVoice` (y `/slot2` si se habilita dual-SIM).
- `android.hardware.radio.xml` — actualizar `<version>` si se sube a V3/V4 y añadir `slot2` si aplica.
- `src/radio/radio_data.rs` — implementar `setupDataCall`, `deactivateDataCall`, `getDataCallList`, `setDataAllowed` y `dataCallListChanged` vía `mm_simple_proxy` / `mm_bearer_proxy` (ya existen en `src/mm_zbus/`).
- `src/radio/radio_network.rs` — eliminar `get_fake_cell_identity_lte()` y `"25501"`; implementar `getDataRegistrationState`, `getVoiceRegistrationState`, `getVoiceRadioTechnology`, `getCellInfoList` reales usando `Modem3gppProxy` y `ModemProxy.access_technologies`; añadir soporte de señal UMTS/GSM además de LTE (`SignalProxy`).
- `src/radio/radio_modem.rs` — corregir `getDeviceIdentity` (`Modem3gpp.imei`) y `getBasebandVersion` (`Modem.revision`).
- `src/radio/radio_sim.rs` — leer estado real de PINs, exponer `ISIM` (`imsSubscriptionAppIndex`) si la SIM lo tiene, y reemplazar `fake_icc_profile.rs`.
- `src/radio/radio_voice.rs` — corregir `rejectCall` (`mm_call_state::RINGING_IN` / `WAITING` en lugar de `VoiceCall::STATE_*`) y `getLastCallFailCause`.
- `src/main.rs` — permitir leer la ruta del socket D-Bus desde propiedad Android o variable de entorno sin hardcode rígido.
- `Cargo.toml` y `rust-dep/android_hardware_radio_*` — *(solo si FCM de Android 16 rechaza V1)* regenerar crates V3/V4 con `aidl --lang=rust`.

### Añadir (nuevos archivos para integración en `/vendor` o módulo Magisk/KernelSU en Fase 3):
- `sepolicy/mm_radio.te` — dominio `hal_mm_radio` (`hal_server_domain(hal_mm_radio, hal_telephony)`), acceso `unix_stream_socket` al socket de `dbus-daemon`, `net_admin`/`net_raw`.
- `sepolicy/modemmanager.te` — dominio `modemmanager`, `allow modemmanager self:qipcrtr_socket create_socket_perms;` (`AF_QIPCRTR`), `netlink_route_socket` (para `QmiNetPortManagerRmnet`), lectura `/sys/class/net`, `/dev`, socket `dbus`.
- `sepolicy/dbus_daemon.te` — dominio `dbus_daemon`, socket en `/dev/socket/dbus` o `/mnt/var/run/dbus/system_bus_socket`.
- `sepolicy/file_contexts` — etiquetar `/vendor/bin/hw/android.hardware.mm-radio-service`, `/vendor/bin/ModemManager`, `/vendor/bin/dbus-daemon`, y el directorio del socket D-Bus.
- `dbus/system.conf` + `dbus/org.freedesktop.ModemManager1.conf` — políticas D-Bus permitiendo `root` y `radio`.
- `rc/dbus.rc` + `rc/modemmanager.rc` — servicios `init` con arranque previo a `vendor.radio-hal`.
- **Evitar conflicto con HAL Samsung (en Fase 3):** deshabilitar `vendor.ril-daemon` (`override` o `disabled` en `.rc`) o usar módulo overlay sin modificar partición `/vendor` física.

---

## 6. Compilación `aarch64` y Primera Prueba Reversible (`/data/local/tmp/mm/`)

### 6.1 Estado verificado del host `[VERIFICADO]`
- **Disponible:** `/home/denissierra/toolchains/aarch64-musl/bin/aarch64-linux-gcc` (GCC 14.3.0 Buildroot musl), `python3` (3.15.2), `pip3` (26.1.2), `pkg-config` (2.5.1), `file` (5.48), `readelf` (2.47).
- **Ausente:** `meson`, `ninja`, `cargo`, `rustc`, `rustup`, `docker`, `qemu-aarch64-static`, `qemu-aarch64`.

### 6.2 Pasos exactos de compilación para `aarch64` (Prueba 2a/2b en `/data/local/tmp/mm/`)

**Opción recomendada (cross-compile nativo con la toolchain musl ya instalada en el host):**
1. Instalar `meson` y `ninja` en el host (vía `pip3 install --user meson ninja` o gestor de paquetes del sistema).
2. Crear un `cross_aarch64_musl.txt` para Meson apuntando a `/home/denissierra/toolchains/aarch64-musl/bin/aarch64-linux-{gcc,g++,ar,strip}` (`cpu_family = 'aarch64'`, `system = 'linux'`).
3. Cross-compilar en un sysroot temporal (p.ej. `/tmp/mm_sysroot`, `PKG_CONFIG_LIBDIR=/tmp/mm_sysroot/lib/pkgconfig`):
   - **`libffi` + `pcre2` + `zlib` + `glib-2.0`** (dependencia base de `libqrtr-glib`, `libqmi`, `ModemManager`).
   - **`expat` + `dbus`** (`--disable-systemd --disable-tests`, `system_socket=/data/local/tmp/mm/run/system_bus_socket`).
   - **`libqrtr-glib`**:
     `meson setup build --cross-file cross_aarch64_musl.txt --prefix=/data/local/tmp/mm -Dgtk_doc=false -Dintrospection=false`
   - **`libqmi`**:
     `meson setup build --cross-file cross_aarch64_musl.txt --prefix=/data/local/tmp/mm -Dqrtr=true -Dmbim_qmux=false -Drmnet=true -Dudev=false -Dintrospection=false -Dgtk_doc=false -Dman=false -Dbash_completion=false`
   - **`ModemManager`**:
     `meson setup build --cross-file cross_aarch64_musl.txt --prefix=/data/local/tmp/mm -Dudev=false -Dudevdir=/data/local/tmp/mm/udev -Dqrtr=true -Dmbim=false -Dpolkit=no -Dsystemd_journal=false -Dsystemd_suspend_resume=false -Dintrospection=false -Dgtk_doc=false -Dman=false -Dbash_completion=false -Dtests=false -Dexamples=false -Dbuiltin_plugins=true -Ddbus_policy_dir=/data/local/tmp/mm/etc/dbus-1/system.d -Dplugin_qcom_soc=enabled -Dplugin_generic=enabled` *(deshabilitando el resto de plugins USB/PCIe innecesarios)*.
4. Verificar binarios con `file` y `readelf -d` (copiando `ld-musl-aarch64.so.1` y las `.so` a `/data/local/tmp/mm/lib/`, ejecutando con `LD_LIBRARY_PATH=/data/local/tmp/mm/lib` o `patchelf` / `-Wl,-rpath,/data/local/tmp/mm/lib`).

*(Nota: Para compilar `mm-radio` en fases posteriores se usa su `Makefile` + tarball `aospless_mm_radio.tar.gz` con `rustup` nightly + target `aarch64-linux-android` + Android NDK; no usa Meson).*

### 6.3 Primera prueba segura y reversible en `/data/local/tmp/mm/` (NO ejecutar aún)

1. **Preparación limpia:** Todo vive en `/data/local/tmp/mm/` (`bin/`, `lib/`, `etc/dbus-1/`, `udev/rules.d/`, `run/`, `logs/`). Copiar obligatoriamente `ModemManager/src/plugins/qcom-soc/77-mm-qcom-soc.rules` a `/data/local/tmp/mm/udev/rules.d/` (`MMKernelDeviceGeneric` falla con `"No rules loaded"` si `UDEVRULESDIR` está vacío). Cero cambios en `/vendor`, `/efs`, `/nvdata` o `/data/adb/modules/a23_volte_ruta_a`.
2. **Prueba 2a (solo `libqmi`, sin detener `rild`, solo lectura):**
   - `LD_LIBRARY_PATH=/data/local/tmp/mm/lib /data/local/tmp/mm/bin/qmicli -d qrtr://0 --dms-get-ids`
   - `... -d qrtr://0 --uim-get-card-status`
   - `... -d qrtr://0 --nas-get-serving-system`
   - `... -d qrtr://0 --wds-get-profile-list=3gpp`
3. **Prueba 2b (`dbus-daemon` + `ModemManager` + `mmcli` en `qrtr://0`):**
   - Configurar `etc/dbus-1/system.conf` con `<listen>unix:path=/data/local/tmp/mm/run/system_bus_socket</listen>` y política `<allow own="org.freedesktop.ModemManager1"/>` para `root`.
   - Lanzar `dbus-daemon --config-file=/data/local/tmp/mm/etc/dbus-1/system.conf --nofork` en segundo plano.
   - Exportar `DBUS_SYSTEM_BUS_ADDRESS=unix:path=/data/local/tmp/mm/run/system_bus_socket`.
   - Lanzar `ModemManager --debug --log-file=/data/local/tmp/mm/logs/mm.log` (si SELinux bloquea `AF_QIPCRTR` desde contexto shell/su, verificar `dmesg`/audit antes de decidir `setenforce 0` temporal en RAM).
   - Validar: `mmcli -L`, `mmcli -m 0`, `mmcli -m 0 --signal-get`, `mmcli -m 0 --messaging-list-sms`.
   - **Probar registro de puerto `net`:** verificar qué driver reporta `/sys/class/net/rmnet_ipa0/device/driver` y probar `mmcli --report-kernel-event="action=add,subsystem=net,name=rmnet_ipa0,uid=qcom-soc"`. **No** ejecutar `--simple-connect` mientras `rild` siga activo.
4. **Limpieza:** `pkill ModemManager dbus-daemon; rm -rf /data/local/tmp/mm`. Si se tocó `setenforce` o `ctl.stop`, todo se revierte al reiniciar.
