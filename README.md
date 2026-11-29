# a23_open_modem

Proyecto **Open Source** para construir un stack de módem libre y reproducible para el **Samsung Galaxy A23 4G (`SM-A235M` / `a23ub`, Snapdragon 680 `SM6225` / `bengal`)**, reduciendo progresivamente la dependencia del software propietario de Samsung (`libsec-ril.so`, `com.sec.imsservice`, `imsd`) hacia un controlador estándar compatible tanto con **Android 16 GSI (`4.19.157`)** como con **Kernel Linux 6.6 mainline (`net/qrtr`, `drivers/net/ipa`, `CONFIG_RMNET`)**.

---

## Arquitectura del módem en el SM-A235M (verificada en hardware real)

El módem del Galaxy A23 4G (Hexagon MPSS, `qcom,mss@6080000`, firmware `MPSS.HA.1.1`) **ya utiliza transporte estándar `AF_QIPCRTR` (`QRTR`)** —el mismo protocolo que `net/qrtr` en Linux 6.6 mainline— con la siguiente topología de nodos verificada:

- **`Node 0`:** Módem (MPSS) — expone **45 servicios QRTR**, incluidos los 7 servicios QMI estándar requeridos por `ModemManager` / `libqmi`: `WDS (1)`, `DMS (2)`, `NAS (3)`, `WMS (5)`, `VOICE (9)`, `UIM (11)` y `WDA (26)`, además de `QOS (4)`, `LOC (16)`, `DSD (42)`, `DPM (47)` e `IPA (49)`.
- **`Node 1`:** AP (Linux / Android) — `qrtr-ns`, `pd-mapper` (`SERVREG_LOC 64`), `rmt_storage` (`RMTFS 14`), `tftp_server` (`4096`) e `IPA`.
- **`Node 5`:** ADSP / LPASS (audio).
- **`Node 10`:** CDSP.
- **Plano de datos:** Acelerador hardware IPA (`qcom,ipa@0x5800000`) + interfaces `rmnet_ipa0` / `rmnet_data*` (`ipv4`, `ipv6`, `ipv4v6`).

> **Nota de privacidad y propiedad intelectual:** Este repositorio contiene únicamente documentación técnica limpia, scripts, recetas de compilación y código fuente libre propio. **No incluye ni redistribuye binarios, APKs ni firmwares propietarios de Samsung o Qualcomm.** Los firmwares firmados del silicio (`modem.mdt`, `modem.b*`, `modemr.jsn`, `ipa_fws.*`, `adsp.*`) deben extraerse localmente desde el dispositivo propio.

---

## Progreso actual

- [x] **Mapa forense del módem y Kernel 6.6:** Documentado en [`docs/MAPA_MODEM_A23_KERNEL66.md`](docs/MAPA_MODEM_A23_KERNEL66.md) a partir de capturas reales de arranque en frío, 12 horas en reposo y un recorrido de 10 km (`LTE`, `UMTS`, `HSPA`, `GSM`, `EDGE`, señal `-52` a `-122 dBm`), incluyendo mapa `reserved-memory`, nodos de Device Tree, inventario `CP`/`CSC`/`AP` y ruta de reemplazo VoLTE/IMS.
- [x] **Fase 1 — Validador QMI nativo sobre `AF_QIPCRTR` (`tools/a23_qmi_ctl/`):** Binario C estático ARM64 (`musl`, 100% read-only) validado en hardware real hablando directo con `Node 0` sin pasar por `rild` ni Samsung (`DMS`, `UIM`, `NAS`, `WDS` y `lookup` de los 45 servicios).
- [x] **Fase 2A — `libqrtr-glib 1.5.0` + `libqmi 1.39.1` + `ModemManager 1.25.95` en vivo:** Cross-compilado para `aarch64-musl` y verificado corriendo nativamente en el SM-A235M sobre `qrtr0 (qmi)` + `rmnet_ipa0 (net)` (`plugin: qcom-soc`, detección de 23 bandas 2G/3G/4G, dual-stack `ipv4v6`, SIM activa y perfil APN).
- [x] **Fase 2B (Hito 1) — Android 16 GSI `IN_SERVICE` + Llamada real sin `rild` de Samsung:** Parcheado [`GloDroid/mm-radio`](patches/mm-radio/a23_sm6225_phase2b.patch) (IMEI/baseband reales, estado de red 2G/3G/4G real sin celda falsa, señal real LTE/UMTS/GSM, `setupDataCall`/`deactivateDataCall`/`getDataCallList`, identidad de celda real desde `ModemManager.Location`, lecturas ICC vía UIM y fix de `rejectCall`) + módulo KernelSU [`a23_open_modem`](module/a23_open_modem/) con overlay VINTF (`slot1`+`slot2`) y auto-activación USIM `Primary GW`. Verificado en arranque en frío: `CLARO HND` `IN_SERVICE`, barras de señal reales y **llamada de voz real de 1 minuto con audio en auricular y altavoz (`VoiceMMode1`)** con `ril-daemon` detenido.
- [x] **Fase 2C (Hito 1) — Plano de datos QMAP/IPA en kernel 4.19:** `ModemManager` parcheado ([`patches/ModemManager`](patches/ModemManager/a23_sm6225_ipa_rmnet_pcscf.patch)) para aceptar `rmnet_ipa3`, usar endpoints IPA v4.2 (`TX=1`, `RX=9`) y crear enlaces `qmapmux` sobre `rmnet_ipa0`; `libqmi` parcheado ([`patches/libqmi`](patches/libqmi/a23_sm6225_pcscf_ipv6.patch)) para decodificar el TLV P-CSCF IPv6. Verificado en hardware: bearer IPv4/IPv6 activo sobre `qmapmux1.0`, `ping 8.8.8.8` real y `setupDataCall` del HAL devolviendo `qmapmux1.0` a Android. El PDN `ims` IPv6 también se establece; la exportación de P-CSCF está implementada, pero aún no se observó sobre UMTS (requiere LTE).
- [ ] **Fase 2C (Hito 2) — VoLTE 4G Open Source (llamadas 4G entrantes y salientes):**
  - Conectar una pila SIP/IPSec (`NETLINK_XFRM`) / `ImsService` Open Source al PDN `ims` y al P-CSCF real.
  - Integrar autenticación ISIM/AKA (`AUTS 0xDC`) en esa pila y activar `getImsRegistrationState` (hoy fijo en `false`).
  - Completar canales lógicos APDU/ISIM y los EFs de SIM que aún usan el perfil de reserva.
- [ ] **Fase 3 — Espejo en Kernel Linux 6.6 mainline:** Bring-up de `sm6225-samsung-a23.dts` con `qcom_q6v5_pas`, `qcom_glink_smem`, `net/qrtr`, `drivers/net/ipa` y `CONFIG_RMNET`.

---

## Estructura del repositorio

```text
a23_open_modem/
├── docs/
│   ├── MAPA_MODEM_A23_KERNEL66.md   # Mapa técnico forense del módem + DT Kernel 6.6 + VoLTE
│   └── PLAN_FASE2_MM_RADIO.md       # Auditoría de GloDroid/mm-radio y plan ModemManager/libqmi
├── patches/
│   ├── mm-radio/                    # HAL IRadio AIDL adaptado al SM-A235M
│   ├── ModemManager/                # rmnet_ipa3 + IPA v4.2 + exportación P-CSCF
│   └── libqmi/                      # TLV P-CSCF IPv6 y opción pcscf-pco
├── module/a23_open_modem/           # Módulo KernelSU v0.3-exp (scripts + VINTF + sepolicy)
└── tools/
    ├── a23_qmi_ctl/                 # Fase 1: cliente C read-only directo a Node 0 (AF_QIPCRTR)
    ├── a23_ipa_init/                # Sonda/init de pipes IPA v4.2 y formato QMAPv4
    ├── modem_spy/                   # Scripts de perfilado persistente (QRTR, RIL, tracefs, dmesg)
    ├── mm_build/                    # Receta de cross-compilación aarch64-musl y reglas 4.19
    └── mcpsd_bridge/                # Puente open-source ISehBridge <-> @Multiclient (referencia VoLTE)
```

---

## Créditos y agradecimientos

Este proyecto se apoya en el trabajo de proyectos Open Source existentes para no reinventar la rueda:

- **[GloDroid (`GloDroid/mm-radio`)](https://github.com/GloDroid/mm-radio):** Créditos especiales al equipo de GloDroid por desarrollar y publicar `mm-radio`, el puente Android `IRadio` AIDL en Rust hacia `ModemManager` que estamos auditando y usando como base arquitectónica para la Fase 2B en Android 16.
- **[Freedesktop — `ModemManager`, `libqmi` y `libqrtr-glib`](https://gitlab.freedesktop.org/mobile-broadband):** Por el stack estándar de banda ancha móvil en Linux con soporte nativo para `qrtr://0` y `qcom-soc`.
- **[`linux-msm`](https://github.com/linux-msm) (Björn Andersson y comunidad Qualcomm mainline):** Por las herramientas libres de infraestructura del silicio (`qrtr`, `pd-mapper`, `rmtfs`, `tqftpserv`) y el soporte mainline en Linux 6.6.

---

## Licencia

El código original de este repositorio se distribuye bajo licencia **MIT** (ver [`LICENSE`](LICENSE)). Los proyectos de terceros referenciados conservan sus respectivas licencias originales.
