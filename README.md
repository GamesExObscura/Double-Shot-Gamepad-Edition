# DoubleShot GamePad Edition 1.1.0

<p align="center"><img src="assets/DoubleShot.png" alt="Double Shot" width="160"></p>

Use a real **Wii U GamePad** with **CemuX**, **AzaharX** and **melonDSX** through an ESP32-C5-Zero USB adapter. Pair using on-screen symbols, then use the blue GamePad menu to switch emulators and browse folders on the PC for digital amiibo and supported figures. Pairing and country settings are saved for the ESP32-C5-Zero, and automatic recovery helps restore the connection if the adapter stops responding.

<p align="center"><img src="assets/DoubleShot-GamePad-Menu.png" alt="The DoubleShot GamePad menu: CemuX, AzaharX and melonDSX tabs, NFC / digital figures, NFC file folders on PC, Controls, Microphone, Camera, Rumble, Reconnect and Return to game" width="640"></p>

This is the GamePad edition of [Double Shot](https://github.com/GamesExObscura/Double-Shot), which allows the bottom screens and gamepad screen to be streamed to a real Gamepad.
## What you need

- A Wii U GamePad.
- A Waveshare **ESP32-C5-Zero** and a USB **data** cable.
- A Windows x64 PC running [CemuX](https://github.com/GamesExObscura/CemuX) 1.3.0 or later, [AzaharX](https://github.com/GamesExObscura/AzaharX) 1.3.0 or later, or [melonDSX](https://github.com/GamesExObscura/MelonDSX) 1.2.0 or later. The PC can use Ethernet. The adapter's Wi-Fi link connects directly to the GamePad.

## Download and set up

Get **DoubleShot-GamePad-Edition-v1.1.0-Windows-x64.zip** from [Releases](../../releases) and extract it to a permanent folder. Keep `Double Shot.exe`, its workers, `firmware` and `tools` together.

1. Connect the ESP32-C5-Zero with the USB data cable.
2. Run `Install-GamePad-Firmware.cmd`. It includes Python and esptool, so nothing else needs installing. Select the adapter if asked.
3. On first installation choose the country where you will use it. Compatible updates keep the saved country and pairing.
4. Wait for **SUCCESS**.
5. In an emulator, open **File > Double Shot > Set up/Pair... > GamePad**. Turn the GamePad on, press its red **SYNC** button, and enter the four symbols shown on the PC. After that it connects automatically.

Hold **HOME for three seconds** on the GamePad to open the blue DoubleShot menu. Full steps are in [FIRMWARE-INSTALL.md](FIRMWARE-INSTALL.md), [SETUP.md](SETUP.md) and [MENU-BUTTONS.md](MENU-BUTTONS.md).

## GamePad menu

| Button | Function |
| --- | --- |
| CemuX / AzaharX / melonDSX | Connect to that emulator when open |
| NFC / digital figures | Browse supported figure files |
| NFC file folders on PC | Choose and save folders; supports subfolders |
| Controls | Open controls settings |
| Microphone / Camera | Show availability and use; activation is automatic |
| Rumble | Adjust and test vibration |
| Reconnect | Retry the connection |
| Return to game | Close the menu |

## Important: physical amiibo writes

Emulation pauses for several seconds while CemuX or AzaharX writes to a physical amiibo. **Keep the figure flat and completely still on the GamePad's NFC point until the game confirms it is finished.** Moving it early can corrupt its data and require resetting and re-registering the amiibo. See [AMIIBO-WRITING.md](AMIIBO-WRITING.md).

## What's new in 1.1.0

- Removed Pair GamePad and its pairing page from the physical GamePad menu.
- Reconnect and Return to game now fill the bottom row.
- Pair/re-sync from the PC emulator's Set up/Pair window.
- This menu update requires no firmware flash.

Features from 1.0.0:

- A blue splash and menu, symbol pairing, and automatic C5 recovery.
- Saved country and pairing, preserved across compatible updates.
- NFC folder browsing for digital amiibo and supported figures.
- Touch, microphone, camera, rumble and motion; physical amiibo read and write in CemuX and AzaharX.

## Known limits

- The DSi camera path and the Fit Meter IR bridge still need hardware confirmation.
- Windows x64 only. You must supply your own games and system files; no Nintendo system dumps, games, amiibo dumps, keys or saved pairing data are included.

## Credits and licenses

The USB worker and ESP32-C5 firmware are modified from Gavin Walsh's Toffee (GPL-3.0). The Windows receiver is GPL-2.0, the encoder is based on drc-x264, and esptool, SDL2 and ESP-IDF are bundled under their own licenses. Protocol references include libdrc and its contributors. Each component keeps its own license: see [licenses/THIRD-PARTY-NOTICES.md](licenses/THIRD-PARTY-NOTICES.md) and [LICENSE](LICENSE). Build instructions are in [BUILD.md](BUILD.md).

This project is not affiliated with or endorsed by Nintendo.

Version 1.1.0 removes pairing from the GamePad menu. Pair or re-sync from the PC emulator using **File > Double Shot > Set up/Pair... > GamePad**. The bottom menu row now contains only Reconnect and Return to game.

This menu update changes the Windows receiver. Existing 1.0.0 firmware remains compatible; a firmware flash is not required to get the new menu. Bundled firmware stays DSGP-1.0.0.
