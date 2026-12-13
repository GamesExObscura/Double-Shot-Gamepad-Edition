DoubleShot Gamepad Edition private firmware .27, modified 2026-12-10.

Based on Toffee, copyright 2026 Gavin Walsh, GPL-3.0. Copyright and component notices retained. Approved blue splash and accepted microphone, camera, motion, digital figure integration and transport remain unchanged.

Changes since .25: country confirmation is stored with esp_app_desc_t.version in the separate ds_region namespace. The app-only uploader stamps a fresh version for each upload, including a reinstall of the same base image; it regenerates and validates the ESP image XOR and SHA256. Ordinary power cycles retain the confirmed country. A new upload preserves the previous country as the radio default but asks for confirmation once. Existing toffee pairing keys are never erased or written by country setup.

Build with ../Build-Firmware.ps1 against the pinned patched ESP-IDF checkout described in ../BUILD.md. The firmware application and approved splash are unchanged; the host pairing window is updated separately. Unchanged partition table, application offset 0x10000. The helper backs up NVS at 0x9000 for 0x6000 bytes, then writes only the application image. No bootloader or partition-table write.
