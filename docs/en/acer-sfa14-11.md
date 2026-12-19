# Acer SFA14-11 hardware baseline

Measured on 2026-12-19 on one X1E-78-100 with 32 GB RAM and a 1 TB internal NVMe. macOS 27.3 (26C62) boots from the internal drive with Adreno acceleration, GOP timing and sRGB. Correcting the main surface row stride restored the desktop when only the pointer was visible. An ESP32 keyboard and mouse worked through a USB hub. The WCN7850 connected at 5 GHz, returned HTTP 200 over HTTPS on both IPv4 and IPv6 and reconnected after reboot and login. Built-in input reliability, sleep/wake and roaming remain unverified.

## Boot and recovery

The [UniXNU menu](../../config/acer-sfa14-11.toml) defaults to entry four, `Payloads/acer.macho`. Entry three retains the desktop without Wi-Fi using the existing `Payloads/kc-x1e.macho` and companion files. Both temporarily skip a stalled UserAccountUpdater and require normal login. Revisit this workaround before upgrading. The experimental boot arguments relax system protections. Use them only on a test machine.

## Rebuild on macOS

Start with prepared Xcode, Python 3, DroidVM, refs, a legacy DEVELOPMENT kernel and segment layout, and the matching 26C62 `build/efi/kc-x1e.macho.trustcache`. Use Ath12kWifi at `61c3fac` with the repository overlay as in [prepare-ath12k.sh](../../tools/stage5-wifi/prepare-ath12k.sh). Existing driver objects are reused.

Set `DVM_DIR`, `X1E_MACHINE_ENV`, `X1E_QCOM_FW_DIR` and `X1E_WIFI_FW_DIR` to absolute paths for DroidVM, the machine configuration, Qualcomm firmware with the Acer subtree, and Wi-Fi firmware containing amss.bin, m3.bin and board-2.bin, respectively. Disk writes require the verified APFS and iSC partition boundaries.

Run `bash tools/acer-sfa14-11/build.sh`. It checks the display driver and boot files and produces `build/acer-sfa14-11/Payloads/acer.macho` with .adt, .trustcache and .gpuaddon. Deployment and the entry-three recovery payload are outside this build. Wi-Fi requires the supplicant service installed on the target. Machine identities, firmware, system files and network credentials stay outside Git.
