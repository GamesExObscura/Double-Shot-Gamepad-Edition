# Building DoubleShot GamePad Edition

The source package contains the exact modified host, USB worker, encoder and firmware sources. App and worker are separate executables communicating through the local IPC protocol. No Nintendo SDK, system dump, ROM, pairing NVS or credentials are included.

## Windows host

Use PowerShell 7.2+, Visual Studio 2022 C++ desktop tools and Windows SDK. `Build-GamePadEdition.ps1` finds Visual Studio through vswhere. SDL2 headers, runtime and license are included. The app/worker use the static MSVC runtime.

For the encoder, install CMake 3.21+, Ninja, 64-bit MinGW GCC 13+ and NASM. Run:

```powershell
./Build-GamePadEdition.ps1 -MinGWBin 'C:/path/to/mingw/bin' -Nasm 'C:/path/to/nasm.exe'
```

Output is `build/Windows-x64`. Builds use one job at Idle priority. `-SkipEncoder` builds the app and USB worker; `-ReceiverOnly -SkipEncoder` rebuilds only the app. The encoder source includes the patched drc-x264 implementation, including the accepted native detail/packet budget changes; it does not depend on a precompiled x264 library or a patch applied outside this package.

The `tests` folder includes the actual firmware consumer/recovery function extracts and host stubs used by the USB worker's simulated transport. These are diagnostics, not substitutes for physical RF tests. `Test-GamePadEdition.ps1` runs the offline checks after a full build.

## Firmware

The firmware uses ESP-IDF v5.5.5, pinned to commit `b774170ff46c393eeb5e495ea37936038d3f4f4f`. Clone that checkout into `third_party/esp-idf`, initialize its submodules, and install the ESP32-C5 Clang toolchain with ESP-IDF's installer. For example:

```powershell
git clone https://github.com/espressif/esp-idf.git third_party/esp-idf
git -C third_party/esp-idf checkout b774170ff46c393eeb5e495ea37936038d3f4f4f
git -C third_party/esp-idf submodule update --init --recursive
./third_party/esp-idf/install.ps1 esp32c5
python ./third_party/esp-idf/tools/idf_tools.py install esp-clang
./Build-Firmware.ps1
```

The build applies the included Toffee pairing and USB backpressure patches to that checkout. It uses `firmware/sdkconfig.accepted`, retaining the tested memory, radio aggregation and USB profile. The portable CMake edits relocate dependencies; the firmware application code and project version retain the accepted implementation with firmware identity DSGP-1.0.0. The packaged firmware adds the bounded physical NFC write policy while retaining the accepted country, pairing and splash implementation.

Firmware output is `build/firmware`. Copy `firmware.bin`, `bootloader/bootloader.bin` and `partition_table/partition-table.bin` to a release `firmware` folder and regenerate its `IMAGES.json` hashes before distributing a new build. The installer stamps a unique application version and validates the image XOR/SHA256 for each actual upload. It does not erase NVS on compatible updates.

The approved splash PNG, original icon and Windows drawing script are in `tools/splash`. To rebuild its DRH asset after editing the PNG, build the encoder targets, then run `python tools/regenerate_splash.py --encoder build/encoder/splash-encode.exe` with FFmpeg on PATH. The script pads to the native coded width and retains the existing identity hold frame. Rebuild firmware to embed an edited splash.

The Windows firmware installer is `tools/install_gamepad_firmware.py`; `tools/prepare_firmware_upload.py` contains the image stamping/verification logic. The release includes relocatable CPython and esptool's dependency closure. Developers may instead use Python 3.12 with esptool 4.14.0. Complete esptool Python sources and license metadata are in `uploader-source`; other bundled dependencies keep their licenses and metadata in the runtime package.

## Emulator sources

The sibling updated Cemu source, azahar source and melonds source folders include their existing build recipes and the GamePad host integration. Build them with their normal dependencies. `GAMEPAD-EDITION.md` describes setup and pairing. Existing newer AzaharX Pokemon transfer and per-game rendering changes are retained. Keep the standalone GamePad Edition release intact and registered by its installer or first launch.

The `tests` folder contains the firmware consumer/recovery build inputs and bounded NFC/IR protocol regression tests. `Test-AccessoryProtocol.ps1` compiles the real parser/accessory module against local SDK stubs; it never opens hardware. Other legacy test programs and duplicate host-encoder files are excluded. Build outputs go under `build` and are not part of the source distribution.

The host recovery check (`tests/c5-recovery-test.cpp`) verifies reset spacing, burst limits, healthy standby and normal USB reset cancellation without physical USB. The host resets only after a dedicated firmware-feedback timeout, after all worker I/O has joined, and on the same exclusive serial handle. Firmware and its persistent storage are unchanged.

Country configuration is handled by `tools/gamepad_region.py` inside the firmware installer. A valid saved `ds_region/country` is independent of firmware/upload identity. Emulator setup contains no country dialog.

Physical NFC writes use the emulator encrypted output and a bounded, authenticated return path. User hardware confirmation covers CemuX and AzaharX scanning and native write-back; ACCESSORY-STATUS.md states the exact status. The Fit Meter vectors use synthetic payloads and public wire layouts; no proprietary game/SDK code or personal activity records are included. Test-AccessoryProtocol.ps1 tests writes and native IR without touching a device.

This menu update changes the Windows receiver. Existing 1.0.0 firmware remains compatible; a firmware flash is not required to get the new menu. Bundled firmware stays DSGP-1.0.0.
