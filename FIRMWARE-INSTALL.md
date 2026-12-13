# Flash the ESP32-C5-Zero

1. Extract **DoubleShot-GamePad-Edition-v1.1.0-Windows-x64.zip** to a permanent folder. Keep `Double Shot.exe`, its workers, `firmware` and `tools` together.
2. Close CemuX, AzaharX, melonDSX and DoubleShot, including any remaining GamePadBridge worker. Connect the **Waveshare ESP32-C5-Zero** to the PC using a USB data cable.
3. Double-click **Install-GamePad-Firmware.cmd**. It includes Python and esptool; no PowerShell policy change or separate Python installation is required. Select the C5 if more than one compatible USB device is found, then press Enter when prompted.
4. On first installation, select the country where the adapter will be used (**US** for the United States). This configures permitted Wi-Fi channels/power. One firmware supports the offered countries. The saved country is retained through compatible updates; emulators do not ask for it. To change it later, run `Install-GamePad-Firmware.cmd --country US` with the appropriate offered country code.
5. Wait for **SUCCESS**. The installer verifies the image, backs up pairing storage, uploads the application, verifies pairing storage is unchanged, restarts the C5, and checks/saves the country. Keep `local-backups` locally; do not share it.
6. Open the emulator and use **File > Double Shot > Set up/Pair... > GamePad**. Turn the GamePad on, press its red SYNC button, and enter the four symbols from the PC pairing window. Already paired GamePads can reconnect without re-pairing.

Normal updates write only the application and preserve pairing/settings. Blank boards receive the required bootloader and partition table automatically. If the installer identifies a different existing partition layout, it stops before writing; `--factory` is an advanced first-install option that saves a complete flash backup before installing the supported layout. It is not needed for a normal update or re-sync.

If the port is busy/access denied, close the emulator, DoubleShot, GamePadBridge and any serial monitor, then retry. Check the USB cable if no adapter is detected. Do not run two firmware installers simultaneously or unplug the C5 while writing.

This release includes the accepted firmware **DSGP-1.0.0**. Each upload is stamped with a unique application identifier for the existing recovery logic. Country and pairing live in persistent storage independently of that identifier.

Version 1.1.0 removes pairing from the GamePad menu. Pair or re-sync from the PC emulator using **File > Double Shot > Set up/Pair... > GamePad**. The bottom menu row now contains only Reconnect and Return to game.

This menu update changes the Windows receiver. Existing 1.0.0 firmware remains compatible; a firmware flash is not required to get the new menu. Bundled firmware stays DSGP-1.0.0.
