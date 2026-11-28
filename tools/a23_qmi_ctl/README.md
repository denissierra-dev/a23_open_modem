# a23_qmi_ctl (Phase 1, read-only)

Lightweight static C tool that talks QMI directly over `AF_QIPCRTR` (42) to QRTR Node 0
(modem MPSS) of the Galaxy A23 (SM-A235M). No QMUX / QMI_CTL; QMI header (7 B, LE) + TLVs per datagram.
Services are discovered dynamically with `QRTR_TYPE_NEW_LOOKUP` (all waits use `poll()`, 2 s timeout).

## Build
    make                 # CC=/usr/bin/aarch64-linux-gnu-gcc, -static -O2 -Wall -Wextra -Werror
    make CC=/home/denissierra/gcc-arm64/bin/aarch64-linux-android-gcc
Requires an aarch64 libc sysroot (glibc-static or musl) for the chosen compiler.

## Usage
    a23_qmi_ctl [--node N] [--show-ids] <lookup|dms|uim|nas|wda|wds|all>

IMEI/MEID are masked unless `--show-ids`.

## Read-only guarantee
Only these message IDs exist in the code: DMS 0x23/0x25/0x2D, UIM 0x2F, NAS 0x24/0x4D/0x4F,
WDA 0x21, WDS 0x2A. No SET_/START_/STOP_/RESET_ messages.

## Notes / caveats
- NAS MCC/MNC and registration come from `NAS_GET_SERVING_SYSTEM (0x24)` (read-only, verified TLV layout);
  `NAS_GET_SYS_INFO` is parsed only for per-RAT service status (TLVs 0x12/0x13/0x14), since its
  per-RAT system-info TLV layouts vary across MPSS versions.
- TLV layouts follow libqmi definitions from memory; validate against the device before trusting.
- Test with `rild` running: queries are independent clients on separate QRTR ports.
