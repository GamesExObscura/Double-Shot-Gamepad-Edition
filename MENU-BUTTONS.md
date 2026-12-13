# GamePad menu buttons

Hold **HOME for three seconds** to open DoubleShot. In CemuX a short HOME press opens the Wii U HOME menu on both displays.

| Button | Action |
| --- | --- |
| CemuX / AzaharX / melonDSX | Connect to that open emulator; the label shows its connection state. |
| NFC / digital figures | Browse digital amiibo and supported emulator portal figures, including folders/subfolders. CemuX offers Skylanders, Disney Infinity and LEGO Dimensions; AzaharX offers its existing supported Skylanders/Disney profiles, with LEGO unavailable. |
| NFC file folders on PC | Choose and save each category's PC folder using a PC folder dialog. |
| Controls | Open the GamePad controls page. |
| Microphone / Camera | Show availability and whether a game is using the device. They are available automatically on game demand, rather than manual on/off switches. |
| Rumble | Adjust vibration strength/test using the rumble page. |
| Reconnect | Retry the selected emulator; if the USB worker is stopped, open adapter selection. |
| Return to game | Close the DoubleShot menu and return to the current game stream. |
| Back / Menu | Return from the current page to the main DoubleShot menu. |

Physical amiibo do not require the digital NFC picker: use the game's own scan/write prompt. Camera and mic support depends on the game/system and emulator. melonDSX provides microphone, supported DS rumble/motion accessories and the DSi camera input path; its camera path has not received a new hardware acceptance test for this release.

The Fit Meter IR bridge is included for CemuX but has not been tested against a physical Fit Meter. Physical 3DS Skylanders/Disney IR portals are not bridged through the GamePad. Their existing emulated portal functions are preserved.

Version 1.1.0 removes pairing from the GamePad menu. Pair or re-sync from the PC emulator using **File > Double Shot > Set up/Pair... > GamePad**. The bottom menu row now contains only Reconnect and Return to game.
